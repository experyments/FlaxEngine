// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Navigation/PlanetGroundNavigationRecast.h"
#include <ThirdParty/catch2/catch.hpp>

#if COMPILE_WITH_NAV_MESH_BUILDER

namespace
{
    PlanetGroundRecastSettings GroundRecastSettings()
    {
        PlanetGroundRecastSettings settings;
        settings.Minimum = Float3(-10, -2, -10);
        settings.Width = 40;
        settings.Depth = 40;
        settings.HeightVoxels = 40;
        settings.CellSize = 0.5f;
        settings.CellHeight = 0.2f;
        settings.AgentRadius = 0.3f;
        settings.AgentHeight = 1.5f;
        settings.MaxClimb = 0.4f;
        settings.MaxSlopeDegrees = 45.0f;
        settings.MaxCells = 2000;
        settings.MaxVertices = 100;
        settings.MaxTriangles = 100;
        settings.MaxRasterWork = 100000;
        return settings;
    }

    void AddGroundRectangle(PlanetGroundCollisionGeometry& geometry, const PlanetGroundPatchFrame& frame,
        float minX, float maxX, float minZ, float maxZ, bool reverse = false)
    {
        const int32 base = geometry.Vertices.Count();
        const float xs[] = { minX, minX, maxX, maxX };
        const float zs[] = { minZ, maxZ, maxZ, minZ };
        for (int32 i = 0; i < 4; i++)
        {
            const Vector3 offset = frame.Right * xs[i] - frame.Forward * zs[i];
            geometry.Vertices.Add(Float3((float)offset.X, (float)offset.Y, (float)offset.Z));
        }
        const int32 indices[] = { 0, 1, 2, 0, 2, 3 };
        for (int32 i = 0; i < 6; i += 3)
        {
            geometry.Indices.Add(base + indices[i]);
            geometry.Indices.Add(base + indices[i + (reverse ? 2 : 1)]);
            geometry.Indices.Add(base + indices[i + (reverse ? 1 : 2)]);
        }
    }

    Vector3 GroundRecastPoint(const PlanetGroundCollisionGeometry& geometry, const PlanetGroundPatchFrame& frame, float x)
    {
        return geometry.Origin + frame.Right * x + frame.Up * 0.5f;
    }

    void AddGroundBox(PlanetGroundCollisionGeometry& geometry)
    {
        const int32 base = geometry.Vertices.Count();
        const Float3 vertices[] = {
            Float3(-1, 0, -1), Float3(-1, 0, 1), Float3(1, 0, 1), Float3(1, 0, -1),
            Float3(-1, 3, -1), Float3(-1, 3, 1), Float3(1, 3, 1), Float3(1, 3, -1)
        };
        for (const Float3& vertex : vertices)
            geometry.Vertices.Add(vertex);
        const int32 indices[] = {
            0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7,
            0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5,
            2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7
        };
        for (int32 index : indices)
            geometry.Indices.Add(base + index);
    }
}

TEST_CASE("Planet Recast patch respects gravity frame and physical triangle winding")
{
    PlanetGroundPatchFrame frame;
    SECTION("Y up")
    {
        frame.Up = Vector3::UnitY;
        frame.Right = Vector3::UnitX;
        frame.Forward = -Vector3::UnitZ;
    }
    SECTION("X up")
    {
        frame.Up = Vector3::UnitX;
        frame.Right = Vector3::UnitY;
        frame.Forward = Vector3::UnitZ;
    }
    PlanetGroundCollisionGeometry geometry;
    geometry.Origin = Vector3(100, 200, 300);
    AddGroundRectangle(geometry, frame, -10, 10, -10, 10);
    PlanetGroundRecastPatch patch;
    REQUIRE(patch.Build(geometry, frame, GroundRecastSettings()) == PlanetGroundRecastBuildResult::Success);
    Array<Vector3> points;
    const Vector3 start = GroundRecastPoint(geometry, frame, -4);
    const Vector3 goal = GroundRecastPoint(geometry, frame, 4);
    REQUIRE(patch.FindPath(start, goal, Float3(1, 1, 1), 128, 128, 128, points) == PlanetGroundRecastPathResult::Success);
    REQUIRE(points.Count() >= 2);
    CHECK((double)Vector3::Dot(points[0] - geometry.Origin, frame.Right) == Approx(-4.0).margin(0.1));
    CHECK((double)Vector3::Dot(points.Last() - geometry.Origin, frame.Right) == Approx(4.0).margin(0.1));
    for (const Vector3& point : points)
        CHECK((double)Vector3::Dot(point - geometry.Origin, frame.Up) == Approx(0.0).margin(0.3));

    PlanetGroundCollisionGeometry backFaces;
    backFaces.Origin = geometry.Origin;
    AddGroundRectangle(backFaces, frame, -10, 10, -10, 10, true);
    CHECK(patch.Build(backFaces, frame, GroundRecastSettings()) == PlanetGroundRecastBuildResult::NoWalkableSurface);
    CHECK(patch.FindPath(start, goal, Float3(1, 1, 1), 128, 128, 128, points) == PlanetGroundRecastPathResult::Success);
}

TEST_CASE("Planet Recast patch rejects partial paths and preserves output")
{
    PlanetGroundPatchFrame frame;
    frame.Up = Vector3::UnitY;
    frame.Right = Vector3::UnitX;
    frame.Forward = -Vector3::UnitZ;
    PlanetGroundCollisionGeometry geometry;
    AddGroundRectangle(geometry, frame, -10, -1, -10, 10);
    AddGroundRectangle(geometry, frame, 1, 10, -10, 10);
    PlanetGroundRecastPatch patch;
    REQUIRE(patch.Build(geometry, frame, GroundRecastSettings()) == PlanetGroundRecastBuildResult::Success);
    Array<Vector3> points;
    points.Add(Vector3(50, 60, 70));
    const Vector3 start = GroundRecastPoint(geometry, frame, -4);
    const Vector3 goal = GroundRecastPoint(geometry, frame, 4);
    CHECK(patch.FindPath(start, goal, Float3(0.5f, 1, 0.5f), 128, 128, 128, points) == PlanetGroundRecastPathResult::NoPath);
    REQUIRE(points.Count() == 1);
    CHECK(points[0] == Vector3(50, 60, 70));
    CHECK(patch.FindPath(start, start, Float3(0.5f, 1, 0.5f), 3, 128, 128, points) == PlanetGroundRecastPathResult::InvalidInput);
    CHECK(points[0] == Vector3(50, 60, 70));
    const Vector3 aboveStart = geometry.Origin + frame.Right * -4.0f + frame.Up * 4.0f;
    CHECK(patch.FindPath(aboveStart, goal, Float3(0.1f, 0.1f, 0.1f), 128, 128, 128, points) == PlanetGroundRecastPathResult::StartNotFound);
    CHECK(points[0] == Vector3(50, 60, 70));
    const Vector3 aboveGoal = geometry.Origin + frame.Right * 4.0f + frame.Up * 4.0f;
    CHECK(patch.FindPath(start, aboveGoal, Float3(0.5f, 1, 0.5f), 128, 128, 128, points) == PlanetGroundRecastPathResult::GoalNotFound);
    CHECK(points[0] == Vector3(50, 60, 70));
}

TEST_CASE("Planet Recast routes around an obstacle rather than through it")
{
    PlanetGroundPatchFrame frame;
    frame.Up = Vector3::UnitY;
    frame.Right = Vector3::UnitX;
    frame.Forward = -Vector3::UnitZ;
    PlanetGroundCollisionGeometry geometry;
    AddGroundRectangle(geometry, frame, -10, 10, -10, 10);
    AddGroundBox(geometry);
    PlanetGroundRecastPatch patch;
    REQUIRE(patch.Build(geometry, frame, GroundRecastSettings()) == PlanetGroundRecastBuildResult::Success);
    Array<Vector3> points;
    const Vector3 start = GroundRecastPoint(geometry, frame, -4);
    const Vector3 goal = GroundRecastPoint(geometry, frame, 4);
    REQUIRE(patch.FindPath(start, goal, Float3(1, 1, 1), 128, 128, 128, points) == PlanetGroundRecastPathResult::Success);
    bool detoured = false;
    for (const Vector3& point : points)
        detoured = detoured || point.Z < -1.0f || point.Z > 1.0f;
    CHECK(detoured);
}

TEST_CASE("Planet Recast excludes surfaces without headroom inside the patch")
{
    PlanetGroundPatchFrame frame;
    frame.Up = Vector3::UnitY;
    frame.Right = Vector3::UnitX;
    frame.Forward = -Vector3::UnitZ;
    PlanetGroundCollisionGeometry geometry;
    AddGroundRectangle(geometry, frame, -10, 10, -10, 10);
    for (Float3& vertex : geometry.Vertices)
        vertex.Y += 5.5f;
    PlanetGroundRecastPatch patch;
    CHECK(patch.Build(geometry, frame, GroundRecastSettings()) == PlanetGroundRecastBuildResult::NoWalkableSurface);
}

TEST_CASE("Planet Recast patch validates budgets and preserves previous snapshot")
{
    PlanetGroundPatchFrame frame;
    frame.Up = Vector3::UnitY;
    frame.Right = Vector3::UnitX;
    frame.Forward = -Vector3::UnitZ;
    PlanetGroundCollisionGeometry geometry;
    AddGroundRectangle(geometry, frame, -10, 10, -10, 10);
    PlanetGroundRecastPatch patch;
    PlanetGroundRecastSettings settings = GroundRecastSettings();
    REQUIRE(patch.Build(geometry, frame, settings) == PlanetGroundRecastBuildResult::Success);
    const PlanetGroundRecastPatch snapshot = patch;
    settings.MaxCells = 1000;
    CHECK(patch.Build(geometry, frame, settings) == PlanetGroundRecastBuildResult::WorkLimitExceeded);
    settings = GroundRecastSettings();
    settings.MaxTriangles = 1;
    CHECK(patch.Build(geometry, frame, settings) == PlanetGroundRecastBuildResult::WorkLimitExceeded);
    settings = GroundRecastSettings();
    settings.MaxRasterWork = 10;
    CHECK(patch.Build(geometry, frame, settings) == PlanetGroundRecastBuildResult::WorkLimitExceeded);
    settings = GroundRecastSettings();
    settings.AgentRadius = 64.0f;
    CHECK(patch.Build(geometry, frame, settings) == PlanetGroundRecastBuildResult::InvalidConfiguration);
    settings = GroundRecastSettings();
    std::atomic<bool> cancelled(true);
    CHECK(patch.Build(geometry, frame, settings, &cancelled) == PlanetGroundRecastBuildResult::Cancelled);
    PlanetGroundPatchFrame mirroredFrame = frame;
    mirroredFrame.Forward = -mirroredFrame.Forward;
    CHECK(patch.Build(geometry, mirroredFrame, settings) == PlanetGroundRecastBuildResult::InvalidConfiguration);
    geometry.Indices[0] = 100;
    CHECK(patch.Build(geometry, frame, settings) == PlanetGroundRecastBuildResult::InvalidGeometry);
    Array<Vector3> points;
    const Vector3 start = GroundRecastPoint(geometry, frame, -4);
    const Vector3 goal = GroundRecastPoint(geometry, frame, 4);
    CHECK(snapshot.FindPath(start, goal, Float3(1, 1, 1), 128, 128, 128, points) == PlanetGroundRecastPathResult::Success);
    points.Clear();
    points.Add(Vector3(7, 8, 9));
    CHECK(patch.FindPath(start, goal, Float3(1, 1, 1), 128, 128, 1, points) == PlanetGroundRecastPathResult::BudgetExceeded);
    REQUIRE(points.Count() == 1);
    CHECK(points[0] == Vector3(7, 8, 9));
}

#endif
