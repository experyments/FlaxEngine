// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Navigation/PlanetFlyingNavigationBuilder.h"
#include "Engine/Physics/Physics.h"
#include "Engine/Physics/PhysicsBackend.h"
#include "Engine/Physics/PhysicsScene.h"
#include <ThirdParty/catch2/catch.hpp>
#include <limits>

TEST_CASE("Planet flying navigation query bounds include clearance and padding")
{
    const BoundingBox cell(Vector3::Zero, Vector3(1, 1, 1));
    BoundingBox bounds;
    REQUIRE(TryGetPlanetFlyingQueryBounds(cell, Vector3(50, -20, 10), 0.25, bounds));
    CHECK(bounds.Minimum.X < -0.25);
    CHECK(bounds.Minimum.Y < -0.25);
    CHECK(bounds.Minimum.Z < -0.25);
    CHECK(bounds.Maximum.X > 1.25);
    CHECK(bounds.Maximum.Y > 1.25);
    CHECK(bounds.Maximum.Z > 1.25);
    const BoundingBox previous = bounds;
    CHECK_FALSE(TryGetPlanetFlyingQueryBounds(cell, Vector3::Zero, -1.0, bounds));
    CHECK(bounds.Minimum == previous.Minimum);
    CHECK(bounds.Maximum == previous.Maximum);
    CHECK_FALSE(TryGetPlanetFlyingQueryBounds(BoundingBox(Vector3(1, 0, 0), Vector3::Zero), Vector3::Zero, 0.0, bounds));
    CHECK(bounds.Minimum == previous.Minimum);
    CHECK(bounds.Maximum == previous.Maximum);
}

TEST_CASE("Planet flying navigation classifies physics cells")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("FlyingNavigationBuilderTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    if (!scene->SupportsSceneQueries())
    {
        Array<PlanetFlyingCellRequest> requests;
        Array<PlanetFlyingCell> output;
        int32 index = -1;
        CHECK(ClassifyPlanetFlyingCells(scene, Vector3::Zero, 20.0, 0.0, 2, requests, output, index) == PlanetFlyingBuildResult::PhysicsUnavailable);
        return;
    }

    void* actor = PhysicsBackend::CreateRigidStaticActor(nullptr, Vector3(100, 0, 0), Quaternion::Identity, scene->GetPhysicsScene());
    REQUIRE(actor);
    SCOPE_EXIT { PhysicsBackend::DestroyActor(actor); PhysicsBackend::FlushRequests(); };
    CollisionShape geometry;
    geometry.SetSphere(10.0f);
    JsonAsset* material = nullptr;
    void* shape = PhysicsBackend::CreateShape(nullptr, geometry, Span<JsonAsset*>(&material, 1), true, false);
    REQUIRE(shape);
    SCOPE_EXIT { PhysicsBackend::DestroyShape(shape); };
    PhysicsBackend::SetShapeFilterMask(shape, 2, MAX_uint32);
    PhysicsBackend::AttachShape(shape, actor);
    PhysicsBackend::AddSceneActor(scene->GetPhysicsScene(), actor);
    SCOPE_EXIT { PhysicsBackend::RemoveSceneActor(scene->GetPhysicsScene(), actor, true); };
    scene->SetOrigin(Vector3(50, 0, 0));

    Array<PlanetFlyingCellRequest> requests;
    PlanetFlyingCellRequest request;
    request.GeometryReady = true;
    request.Coordinate = Int3(4, 0, 0);
    requests.Add(request);
    request.Coordinate = Int3(3, 0, 0);
    requests.Add(request);
    request.Coordinate = Int3(0, 0, 0);
    requests.Add(request);
    request.Coordinate = Int3(10, 0, 0);
    request.GeometryReady = false;
    requests.Add(request);
    Array<PlanetFlyingCell> output;
    int32 invalidIndex = -1;

    SECTION("overlap and clearance mark colliders blocked while missing data stays unavailable")
    {
        REQUIRE(ClassifyPlanetFlyingCells(scene, Vector3::Zero, 20.0, 15.0, 2, requests, output, invalidIndex) == PlanetFlyingBuildResult::Success);
        REQUIRE(output.Count() == 3);
        CHECK(output[0].Coordinate == Int3(4, 0, 0));
        CHECK(output[0].State == PlanetFlyingCellState::Blocked);
        CHECK(output[1].State == PlanetFlyingCellState::Blocked);
        CHECK(output[2].State == PlanetFlyingCellState::Clear);
        CHECK(invalidIndex == -1);
        PlanetFlyingNavigation navigation;
        REQUIRE(navigation.Reset(output, invalidIndex) == PlanetFlyingSnapshotResult::Success);
        Array<Int3> path;
        CHECK(navigation.FindPath(Int3(0, 0, 0), Int3(10, 0, 0), 10, path) == PlanetFlyingPathResult::GoalUnavailable);
    }

    SECTION("layer masks and clearance change classifications")
    {
        REQUIRE(ClassifyPlanetFlyingCells(scene, Vector3::Zero, 20.0, 0.0, 2, requests, output, invalidIndex) == PlanetFlyingBuildResult::Success);
        REQUIRE(output.Count() == 3);
        CHECK(output[0].State == PlanetFlyingCellState::Blocked);
        CHECK(output[1].State == PlanetFlyingCellState::Clear);
        REQUIRE(ClassifyPlanetFlyingCells(scene, Vector3::Zero, 20.0, 15.0, 1, requests, output, invalidIndex) == PlanetFlyingBuildResult::Success);
        CHECK(output[0].State == PlanetFlyingCellState::Clear);
        CHECK(output[1].State == PlanetFlyingCellState::Clear);
    }

    SECTION("errors do not publish partial classifications")
    {
        output.Resize(1);
        output[0].Coordinate = Int3(99, 0, 0);
        CHECK(ClassifyPlanetFlyingCells(scene, Vector3::Zero, 20.0, -1.0, 2, requests, output, invalidIndex) == PlanetFlyingBuildResult::InvalidClearance);
        CHECK(invalidIndex == -1);
        request.Coordinate = Int3(4, 0, 0);
        requests.Add(request);
        CHECK(ClassifyPlanetFlyingCells(scene, Vector3::Zero, 20.0, 0.0, 2, requests, output, invalidIndex) == PlanetFlyingBuildResult::DuplicateCell);
        CHECK(invalidIndex == 4);
        REQUIRE(output.Count() == 1);
        CHECK(output[0].Coordinate == Int3(99, 0, 0));
        requests.RemoveLast();
        CHECK(ClassifyPlanetFlyingCells(scene, Vector3::Zero, std::numeric_limits<double>::quiet_NaN(), 0.0, 2, requests, output, invalidIndex) == PlanetFlyingBuildResult::InvalidGrid);
        CHECK(ClassifyPlanetFlyingCells(nullptr, Vector3::Zero, 20.0, 0.0, 2, requests, output, invalidIndex) == PlanetFlyingBuildResult::InvalidScene);
    }
}
