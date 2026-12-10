// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Navigation/PlanetGroundNavigationRecastRoute.h"
#include <ThirdParty/catch2/catch.hpp>

#if COMPILE_WITH_NAV_MESH_BUILDER

namespace
{
    PlanetGroundCollisionGeometry RouteGeometry(const Vector3& origin)
    {
        PlanetGroundCollisionGeometry geometry;
        geometry.Origin = origin;
        geometry.Vertices.Add(Float3(-10, 0, -10));
        geometry.Vertices.Add(Float3(-10, 0, 10));
        geometry.Vertices.Add(Float3(10, 0, 10));
        geometry.Vertices.Add(Float3(10, 0, -10));
        const int32 indices[] = { 0, 1, 2, 0, 2, 3 };
        for (int32 index : indices)
            geometry.Indices.Add(index);
        return geometry;
    }

    PlanetGroundRecastSettings RouteSettings()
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
        settings.MaxVertices = 4;
        settings.MaxTriangles = 2;
        settings.MaxRasterWork = 100000;
        return settings;
    }

    PlanetGroundRecastRouteBudget RouteBudget()
    {
        PlanetGroundRecastRouteBudget budget;
        budget.NearestExtents = Float3(1, 1, 1);
        budget.PortalTolerance = 0.5;
        budget.MaxPortals = 2;
        budget.MaxExpandedStates = 8;
        budget.MaxLocalQueries = 16;
        budget.MaxSearchNodes = 128;
        budget.MaxPolygons = 128;
        budget.MaxPointsPerSegment = 128;
        budget.MaxRetainedPoints = 256;
        budget.MaxOutputPoints = 256;
        return budget;
    }

    void BuildRoutePatches(PlanetGroundRecastStreamSnapshot& snapshot)
    {
        PlanetGroundPatchFrame frame;
        frame.Up = Vector3::UnitY;
        frame.Right = Vector3::UnitX;
        frame.Forward = -Vector3::UnitZ;
        auto& first = snapshot.Patches.AddOne();
        first.Coordinate = Int3(0, 0, 0);
        REQUIRE(first.Patch.Build(RouteGeometry(Vector3(-5, 0, 0)), frame, RouteSettings()) == PlanetGroundRecastBuildResult::Success);
        auto& second = snapshot.Patches.AddOne();
        second.Coordinate = Int3(1, 0, 0);
        REQUIRE(second.Patch.Build(RouteGeometry(Vector3(5, 0, 0)), frame, RouteSettings()) == PlanetGroundRecastBuildResult::Success);
    }
}

TEST_CASE("Planet Recast routing preserves output on cancellation")
{
    PlanetGroundRecastStreamSnapshot snapshot;
    BuildRoutePatches(snapshot);
    Array<PlanetGroundRecastPortal> portals;
    Array<Vector3> points;
    points.Add(Vector3(7, 8, 9));
    std::atomic<bool> cancelled{ true };
    CHECK(FindPlanetGroundRecastRoute(snapshot, portals, Int3(0, 0, 0), Vector3(-4, 0.5f, 0),
        Int3(0, 0, 0), Vector3(4, 0.5f, 0), RouteBudget(), points, &cancelled) == PlanetGroundRecastRouteResult::Cancelled);
    REQUIRE(points.Count() == 1);
    CHECK(points[0] == Vector3(7, 8, 9));
}

TEST_CASE("Planet Recast routing crosses a caller-certified directed portal")
{
    PlanetGroundRecastStreamSnapshot snapshot;
    BuildRoutePatches(snapshot);
    Array<PlanetGroundRecastPortal> portals;
    auto& portal = portals.AddOne();
    portal.FromPatch = Int3(0, 0, 0);
    portal.ToPatch = Int3(1, 0, 0);
    portal.From = Vector3(0, 0.2f, 0);
    portal.To = Vector3(0, 0.2f, 0);
    Array<Vector3> points;
    REQUIRE(FindPlanetGroundRecastRoute(snapshot, portals, portal.FromPatch, Vector3(-10, 0.5f, 0),
        portal.ToPatch, Vector3(10, 0.5f, 0), RouteBudget(), points) == PlanetGroundRecastRouteResult::Success);
    REQUIRE(points.Count() >= 4);
    CHECK((double)points[0].X == Approx(-10.0).margin(0.1));
    CHECK((double)points.Last().X == Approx(10.0).margin(0.1));
    points.Clear();
    points.Add(Vector3(7, 8, 9));
    CHECK(FindPlanetGroundRecastRoute(snapshot, portals, portal.ToPatch, Vector3(10, 0.5f, 0),
        portal.FromPatch, Vector3(-10, 0.5f, 0), RouteBudget(), points) == PlanetGroundRecastRouteResult::NoKnownPath);
    REQUIRE(points.Count() == 1);
    CHECK(points[0] == Vector3(7, 8, 9));
    portal.Bidirectional = true;
    CHECK(FindPlanetGroundRecastRoute(snapshot, portals, portal.ToPatch, Vector3(10, 0.5f, 0),
        portal.FromPatch, Vector3(-10, 0.5f, 0), RouteBudget(), points) == PlanetGroundRecastRouteResult::Success);
}

TEST_CASE("Planet Recast routing reports missing links and exhausted budgets")
{
    PlanetGroundRecastStreamSnapshot snapshot;
    BuildRoutePatches(snapshot);
    Array<PlanetGroundRecastPortal> portals;
    const Int3 from(0, 0, 0), to(1, 0, 0);
    const Vector3 start(-10, 0.5f, 0), goal(10, 0.5f, 0);
    Array<Vector3> points;
    points.Add(Vector3(7, 8, 9));
    CHECK(FindPlanetGroundRecastRoute(snapshot, portals, from, start, to, goal, RouteBudget(), points) == PlanetGroundRecastRouteResult::NoKnownPath);
    auto& portal = portals.AddOne();
    portal.FromPatch = from;
    portal.ToPatch = to;
    portal.From = Vector3(0, 0.2f, 0);
    portal.To = Vector3(0, 0.2f, 0);
    auto budget = RouteBudget();
    budget.MaxLocalQueries = 1;
    CHECK(FindPlanetGroundRecastRoute(snapshot, portals, from, start, to, goal, budget, points) == PlanetGroundRecastRouteResult::BudgetExceeded);
    budget = RouteBudget();
    budget.MaxOutputPoints = 1;
    CHECK(FindPlanetGroundRecastRoute(snapshot, portals, from, start, to, goal, budget, points) == PlanetGroundRecastRouteResult::BudgetExceeded);
    budget = RouteBudget();
    budget.MaxPortals = 0;
    CHECK(FindPlanetGroundRecastRoute(snapshot, portals, from, start, to, goal, budget, points) == PlanetGroundRecastRouteResult::BudgetExceeded);
    REQUIRE(points.Count() == 1);
    CHECK(points[0] == Vector3(7, 8, 9));
    portal.ToPatch = Int3(2, 0, 0);
    CHECK(FindPlanetGroundRecastRoute(snapshot, portals, from, start, to, goal, RouteBudget(), points) == PlanetGroundRecastRouteResult::InvalidPortal);
    CHECK(points[0] == Vector3(7, 8, 9));
}

TEST_CASE("Planet Recast routing selects the shorter multi-patch portal chain")
{
    PlanetGroundRecastStreamSnapshot snapshot;
    BuildRoutePatches(snapshot);
    PlanetGroundPatchFrame frame;
    frame.Up = Vector3::UnitY;
    frame.Right = Vector3::UnitX;
    frame.Forward = -Vector3::UnitZ;
    auto& third = snapshot.Patches.AddOne();
    third.Coordinate = Int3(2, 0, 0);
    REQUIRE(third.Patch.Build(RouteGeometry(Vector3(15, 0, 0)), frame, RouteSettings()) == PlanetGroundRecastBuildResult::Success);
    Array<PlanetGroundRecastPortal> portals;
    PlanetGroundRecastPortal portal;
    portal.FromPatch = Int3(0, 0, 0);
    portal.ToPatch = Int3(1, 0, 0);
    portal.From = portal.To = Vector3(0, 0.2f, 6);
    portals.Add(portal);
    portal.From = portal.To = Vector3(0, 0.2f, 0);
    portals.Add(portal);
    portal.FromPatch = Int3(1, 0, 0);
    portal.ToPatch = Int3(2, 0, 0);
    portal.From = portal.To = Vector3(10, 0.2f, 0);
    portals.Add(portal);
    auto budget = RouteBudget();
    budget.MaxPortals = 3;
    budget.MaxExpandedStates = 16;
    budget.MaxLocalQueries = 64;
    budget.MaxRetainedPoints = 1024;
    Array<Vector3> points;
    REQUIRE(FindPlanetGroundRecastRoute(snapshot, portals, Int3(0, 0, 0), Vector3(-10, 0.5f, 0),
        Int3(2, 0, 0), Vector3(22, 0.5f, 0), budget, points) == PlanetGroundRecastRouteResult::Success);
    bool shortSeam = false, longSeam = false, secondSeam = false;
    for (const auto& point : points)
    {
        shortSeam |= point == Vector3(0, 0.2f, 0);
        longSeam |= point == Vector3(0, 0.2f, 6);
        secondSeam |= point == Vector3(10, 0.2f, 0);
    }
    CHECK(shortSeam);
    CHECK_FALSE(longSeam);
    CHECK(secondSeam);
}

TEST_CASE("Planet Recast routing preserves distinct gravity frames across a certified portal")
{
    PlanetGroundRecastStreamSnapshot snapshot;
    PlanetGroundPatchFrame firstFrame;
    firstFrame.Up = Vector3::UnitY;
    firstFrame.Right = Vector3::UnitX;
    firstFrame.Forward = -Vector3::UnitZ;
    auto& first = snapshot.Patches.AddOne();
    first.Coordinate = Int3(0, 0, 0);
    REQUIRE(first.Patch.Build(RouteGeometry(Vector3::Zero), firstFrame, RouteSettings()) == PlanetGroundRecastBuildResult::Success);
    PlanetGroundPatchFrame secondFrame;
    secondFrame.Up = Vector3::UnitX;
    secondFrame.Right = Vector3::UnitY;
    secondFrame.Forward = Vector3::UnitZ;
    auto geometry = RouteGeometry(Vector3::Zero);
    for (Float3& vertex : geometry.Vertices)
        vertex = Float3(0, vertex.X, -vertex.Z);
    auto& second = snapshot.Patches.AddOne();
    second.Coordinate = Int3(1, 0, 0);
    REQUIRE(second.Patch.Build(geometry, secondFrame, RouteSettings()) == PlanetGroundRecastBuildResult::Success);
    Array<PlanetGroundRecastPortal> portals;
    auto& portal = portals.AddOne();
    portal.FromPatch = Int3(0, 0, 0);
    portal.ToPatch = Int3(1, 0, 0);
    portal.From = Vector3(0, 0.2f, 0);
    portal.To = Vector3(0.2f, 0, 0);
    Array<Vector3> points;
    REQUIRE(FindPlanetGroundRecastRoute(snapshot, portals, portal.FromPatch, Vector3(-4, 0.5f, 0),
        portal.ToPatch, Vector3(0.5f, 4, 0), RouteBudget(), points) == PlanetGroundRecastRouteResult::Success);
    REQUIRE(points.Count() >= 4);
    CHECK((double)points[0].X == Approx(-4.0).margin(0.1));
    CHECK((double)points.Last().Y == Approx(4.0).margin(0.1));
}

#endif
