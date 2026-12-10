// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Navigation/PlanetGroundNavigationRecast.h"
#include "Engine/Navigation/PlanetGroundNavigationRecastPrepare.h"
#include "Engine/Physics/Physics.h"
#include "Engine/Physics/PhysicsBackend.h"
#include <ThirdParty/catch2/catch.hpp>

namespace
{
    PlanetGroundRecastSettings CaptureSettings()
    {
        PlanetGroundRecastSettings settings;
        settings.Minimum = Float3(-10, -2, -6);
        settings.Width = 40;
        settings.Depth = 24;
        settings.HeightVoxels = 40;
        settings.CellSize = 0.5f;
        settings.CellHeight = 0.2f;
        return settings;
    }

TEST_CASE("Planet radial Recast preparation tracks probe readiness and dependencies")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("PlanetGroundRadialPrepareTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    if (!scene->SupportsSceneQueries())
        return;
    scene->SetOrigin(Vector3(50, 0, 0));
    void* actor = PhysicsBackend::CreateRigidStaticActor(nullptr, Vector3(100, 10, 0), Quaternion::Identity, scene->GetPhysicsScene());
    REQUIRE(actor);
    SCOPE_EXIT { PhysicsBackend::DestroyActor(actor); PhysicsBackend::FlushRequests(); };
    float halfExtents[] = { 5, 1, 5 };
    CollisionShape shapeGeometry;
    shapeGeometry.SetBox(halfExtents);
    JsonAsset* material = nullptr;
    void* shape = PhysicsBackend::CreateShape(nullptr, shapeGeometry, Span<JsonAsset*>(&material, 1), true, false);
    REQUIRE(shape);
    SCOPE_EXIT { PhysicsBackend::DestroyShape(shape); };
    PhysicsBackend::SetShapeFilterMask(shape, 2, MAX_uint32);
    PhysicsBackend::AttachShape(shape, actor);
    PhysicsBackend::AddSceneActor(scene->GetPhysicsScene(), actor);
    SCOPE_EXIT { PhysicsBackend::RemoveSceneActor(scene->GetPhysicsScene(), actor, true); };

    auto settings = CaptureSettings();
    settings.MaxVertices = 8;
    settings.MaxTriangles = 12;
    PlanetGroundRecastBuildRequest request;
    request.Coordinate = Int3(1, 2, 3);
    request.Id = 42;
    request.Geometry.Origin = Vector3(1, 2, 3);
    request.DependencyBounds = BoundingBox(Vector3(10), Vector3(20));
    const Vector3 center(100, 0, 0), direction(100, 30, 0);
    int32 checks = 0;
    BoundingBox firstBounds;
    const Function<bool(const BoundingBox&)> probePending = [&](const BoundingBox& bounds)
    {
        checks++;
        firstBounds = bounds;
        return false;
    };
    auto report = PreparePlanetGroundRadialRecastBuild(scene, center, direction, 20, 2, 0.9, 2,
        settings, 1, 1, 8, probePending, request, true);
    CHECK(report.Result == PlanetGroundRecastPrepareResult::Pending);
    CHECK(checks == 1);
    CHECK(firstBounds.Minimum.Y < 2);
    CHECK(firstBounds.Maximum.Y > 20);
    CHECK(request.Geometry.Origin == Vector3(1, 2, 3));
    CHECK(request.DependencyBounds.Minimum == Vector3(10));
    report = PreparePlanetGroundRadialRecastBuild(scene, center, center, 20, 2, 0.9, 2,
        settings, 1, 1, 8, probePending, request, true);
    CHECK(report.Error == PlanetGroundRadialPrepareError::InvalidConfiguration);
    report = PreparePlanetGroundRadialRecastBuild(scene, center, direction, 2, 20, 0.9, 2,
        settings, 1, 1, 8, probePending, request, true);
    CHECK(report.Error == PlanetGroundRadialPrepareError::InvalidConfiguration);
    CHECK(checks == 1);

    checks = 0;
    const Function<bool(const BoundingBox&)> capturePending = [&](const BoundingBox&)
    {
        return ++checks == 1;
    };
    report = PreparePlanetGroundRadialRecastBuild(scene, center, direction, 20, 2, 0.9, 2,
        settings, 1, 1, 8, capturePending, request, true);
    CHECK(report.Result == PlanetGroundRecastPrepareResult::Pending);
    CHECK(checks == 2);
    CHECK(request.Geometry.Origin == Vector3(1, 2, 3));
    CHECK(request.DependencyBounds.Minimum == Vector3(10));

    const Function<bool(const BoundingBox&)> ready = [](const BoundingBox&) { return true; };
    report = PreparePlanetGroundRadialRecastBuild(scene, center, direction, 20, 2, 0.9, 4,
        settings, 1, 1, 8, ready, request, true);
    CHECK(report.Result == PlanetGroundRecastPrepareResult::Failed);
    CHECK(report.Error == PlanetGroundRadialPrepareError::NoGround);
    CHECK(request.Geometry.Origin == Vector3(1, 2, 3));

    report = PreparePlanetGroundRadialRecastBuild(scene, center, direction, 20, 2, 0.9, 2,
        settings, 1, 1, 8, ready, request, true);
    REQUIRE(report.Result == PlanetGroundRecastPrepareResult::Ready);
    CHECK(request.Id == 42);
    CHECK(request.Coordinate == Int3(1, 2, 3));
    CHECK((double)request.Geometry.Origin.Y == Approx(11.0).margin(0.01));
    CHECK(request.Frame.Up == Vector3::UnitY);
    CHECK(request.DependencyBounds.Minimum.Y <= firstBounds.Minimum.Y);
    CHECK(request.DependencyBounds.Maximum.Y >= firstBounds.Maximum.Y);
}

TEST_CASE("Planet Recast preparation preserves requests until gravity-aligned capture succeeds")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("PlanetGroundRecastPrepareTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    auto settings = CaptureSettings();
    settings.MaxVertices = 8;
    settings.MaxTriangles = 12;
    PlanetGroundRecastBuildRequest request;
    request.Coordinate = Int3(1, 2, 3);
    request.Id = 42;
    request.Geometry.Origin = Vector3(1, 2, 3);
    request.Geometry.Vertices.Add(Float3(4, 5, 6));
    request.Geometry.Indices.Add(7);
    request.DependencyBounds = BoundingBox(Vector3(10), Vector3(20));
    const Function<bool(const BoundingBox&)> pending = [](const BoundingBox&) { return false; };
    auto report = PreparePlanetGroundRecastBuild(scene, Vector3(100, 200, 300), Vector3::Zero,
        settings, 1, 1, 8, pending, request);
    CHECK(report.Error == PlanetGroundRecastPrepareError::InvalidUp);
    report = PreparePlanetGroundRecastBuild(scene, Vector3(100, 200, 300), Vector3(0, 5, 0),
        settings, 1, 1, 8, pending, request);
    CHECK(report.Result == PlanetGroundRecastPrepareResult::Pending);
    CHECK(report.Error == PlanetGroundRecastPrepareError::None);
    CHECK(request.Coordinate == Int3(1, 2, 3));
    CHECK(request.Id == 42);
    CHECK(request.Geometry.Origin == Vector3(1, 2, 3));
    REQUIRE(request.Geometry.Vertices.Count() == 1);
    CHECK(request.Geometry.Vertices[0] == Float3(4, 5, 6));
    CHECK(request.DependencyBounds.Minimum == Vector3(10));
    CHECK(request.DependencyBounds.Maximum == Vector3(20));
    const Function<bool(const BoundingBox&)> ready = [](const BoundingBox&) { return true; };
    report = PreparePlanetGroundRecastBuild(scene, Vector3(100, 200, 300), Vector3(0, 5, 0),
        settings, 1, 1, 8, ready, request);
    if (report.Capture.Geometry.CollectionResult == PlanetGroundGeometryCollectionResult::UnsupportedBackend)
    {
        CHECK(report.Result == PlanetGroundRecastPrepareResult::Failed);
        CHECK(report.Error == PlanetGroundRecastPrepareError::CaptureFailed);
        CHECK(request.Geometry.Origin == Vector3(1, 2, 3));
    }
    else
    {
        REQUIRE(report.Result == PlanetGroundRecastPrepareResult::Ready);
        CHECK(request.Id == 42);
        CHECK(request.Coordinate == Int3(1, 2, 3));
        CHECK(request.Frame.Up == Vector3::UnitY);
        CHECK(request.Frame.Right == Vector3::UnitZ);
        CHECK(request.Frame.Forward == Vector3::UnitX);
        CHECK(request.Geometry.Origin == Vector3(100, 200, 300));
        CHECK(request.Geometry.Vertices.IsEmpty());
        CHECK(request.Geometry.Indices.IsEmpty());
        CHECK(request.DependencyBounds.Minimum.Y < 198);
        CHECK(request.DependencyBounds.Maximum.Y > 206);
    }
}

TEST_CASE("Planet Recast capture bounds invert an approximately orthogonal frame")
{
    PlanetGroundPatchFrame frame;
    frame.Up = Vector3::UnitY;
    frame.Right = Vector3(1, 0.00008, 0);
    frame.Forward = -Vector3::UnitZ;
    BoundingBox bounds;
    REQUIRE(TryGetPlanetGroundRecastCaptureBounds(Vector3::Zero, frame, CaptureSettings(), 0.0, bounds));
    CHECK((double)bounds.Maximum.X >= 10.00015);
    CHECK((double)bounds.Minimum.X <= -10.00047);
}
}

TEST_CASE("Planet Recast capture bounds follow the gravity frame and margin")
{
    PlanetGroundPatchFrame frame;
    frame.Up = Vector3::UnitX;
    frame.Right = Vector3::UnitY;
    frame.Forward = Vector3::UnitZ;
    const Vector3 origin(100, 200, 300);
    BoundingBox bounds(Vector3(1), Vector3(2));
    REQUIRE(TryGetPlanetGroundRecastCaptureBounds(origin, frame, CaptureSettings(), 2.0, bounds));
    CHECK((double)bounds.Minimum.X <= 96.0);
    CHECK((double)bounds.Maximum.X >= 108.0);
    CHECK((double)bounds.Minimum.Y <= 188.0);
    CHECK((double)bounds.Maximum.Y >= 212.0);
    CHECK((double)bounds.Minimum.Z <= 292.0);
    CHECK((double)bounds.Maximum.Z >= 308.0);
    CHECK((double)bounds.Minimum.X == Approx(96.0).margin(0.01));
    CHECK((double)bounds.Maximum.X == Approx(108.0).margin(0.01));

    const BoundingBox previous = bounds;
    frame.Forward = -frame.Forward;
    CHECK_FALSE(TryGetPlanetGroundRecastCaptureBounds(origin, frame, CaptureSettings(), 2.0, bounds));
    CHECK(bounds.Minimum == previous.Minimum);
    CHECK(bounds.Maximum == previous.Maximum);
    frame.Forward = -frame.Forward;
    CHECK_FALSE(TryGetPlanetGroundRecastCaptureBounds(origin, frame, CaptureSettings(), -1.0, bounds));
    auto invalid = CaptureSettings();
    invalid.Width = 0;
    CHECK_FALSE(TryGetPlanetGroundRecastCaptureBounds(origin, frame, invalid, 0.0, bounds));
    CHECK(bounds.Minimum == previous.Minimum);
    CHECK(bounds.Maximum == previous.Maximum);
}

TEST_CASE("Planet Recast geometry capture preserves pending output")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("PlanetGroundRecastCaptureTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    PlanetGroundPatchFrame frame;
    frame.Up = Vector3::UnitY;
    frame.Right = Vector3::UnitX;
    frame.Forward = -Vector3::UnitZ;
    BoundingBox bounds(Vector3(10), Vector3(20));
    PlanetGroundCollisionGeometry geometry;
    geometry.Origin = Vector3(1, 2, 3);
    geometry.Vertices.Add(Float3(4, 5, 6));
    geometry.Indices.Add(7);
    BoundingBox checkedBounds;
    bool called = false;
    const Function<bool(const BoundingBox&)> pending = [&](const BoundingBox& query)
    {
        called = true;
        checkedBounds = query;
        return false;
    };
    const auto report = CapturePlanetGroundRecastGeometry(scene, Vector3::Zero, frame, CaptureSettings(), 1.0,
        1, 8, 8, 36, pending, bounds, geometry);
    CHECK(report.Result == PlanetGroundRecastCaptureResult::CaptureFailed);
    CHECK(report.Geometry.CollectionResult == PlanetGroundGeometryCollectionResult::PendingGeometry);
    CHECK(called);
    CHECK(checkedBounds.Minimum.X <= -11.0);
    CHECK(checkedBounds.Maximum.X >= 11.0);
    CHECK(bounds.Minimum == Vector3(10));
    CHECK(bounds.Maximum == Vector3(20));
    CHECK(geometry.Origin == Vector3(1, 2, 3));
    REQUIRE(geometry.Vertices.Count() == 1);
    CHECK(geometry.Vertices[0] == Float3(4, 5, 6));
    REQUIRE(geometry.Indices.Count() == 1);
    CHECK(geometry.Indices[0] == 7);
    const Function<bool(const BoundingBox&)> ready = [](const BoundingBox&) { return true; };
    const auto success = CapturePlanetGroundRecastGeometry(scene, Vector3::Zero, frame, CaptureSettings(), 1.0,
        1, 8, 8, 36, ready, bounds, geometry);
    if (success.Geometry.CollectionResult == PlanetGroundGeometryCollectionResult::UnsupportedBackend)
    {
        CHECK(success.Result == PlanetGroundRecastCaptureResult::CaptureFailed);
        CHECK(bounds.Minimum == Vector3(10));
    }
    else
    {
        REQUIRE(success.Result == PlanetGroundRecastCaptureResult::Success);
        CHECK(bounds.Minimum.X <= -11.0);
        CHECK(bounds.Maximum.X >= 11.0);
        CHECK(geometry.Origin == Vector3::Zero);
        CHECK(geometry.Vertices.IsEmpty());
        CHECK(geometry.Indices.IsEmpty());
    }
}
