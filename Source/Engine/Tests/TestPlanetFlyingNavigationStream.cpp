// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Navigation/PlanetFlyingNavigationStream.h"
#include "Engine/Physics/Physics.h"
#include "Engine/Physics/PhysicsBackend.h"
#include "Engine/Physics/PhysicsScene.h"
#include <ThirdParty/catch2/catch.hpp>
#include <cmath>
#include <limits>

TEST_CASE("Planet flying navigation streaming")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("FlyingNavigationStreamTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    PlanetFlyingNavigationStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 1.0, 0.0, MAX_uint32));
    Array<PlanetNavigationInvokerSnapshot> invokers;
    PlanetNavigationInvokerSnapshot invoker;
    invoker.Position = Vector3(0.5f, 0.5f, 0.5f);
    invoker.Settings.GenerationRadius = 0.5;
    invoker.Settings.RemovalRadius = 5.0;
    invoker.Settings.Ground = false;
    invoker.Settings.Flying = true;
    invokers.Add(invoker);
    bool geometryReady = true;
    const Function<bool(const BoundingBox&, double)> ready = [&geometryReady](const BoundingBox&, double) { return geometryReady; };

    if (!scene->SupportsSceneQueries())
    {
        const auto result = stream.Update(scene, invokers, 100, 1, ready);
        CHECK(result.Result == PlanetFlyingStreamResult::ClassificationFailed);
        CHECK(result.BuildResult == PlanetFlyingBuildResult::PhysicsUnavailable);
        CHECK_FALSE(stream.GetSnapshot());
        return;
    }

    SECTION("publishes budgeted immutable snapshots and invalidates when geometry is unavailable")
    {
        auto result = stream.Update(scene, invokers, 100, 2, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        CHECK(result.TrackedCells == 7);
        CHECK(result.ReadyCells == 2);
        CHECK(result.PendingCells == 5);
        auto first = stream.GetSnapshot();
        REQUIRE(first);
        CHECK(stream.IsCurrent(first));
        Array<Int3> path;
        CHECK(first->FindPath(Int3(0, 0, -1), Int3(0, 0, -1), 1, path) == PlanetFlyingPathResult::Success);
        result = stream.Update(scene, invokers, 100, 2, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        CHECK(result.ReadyCells == 4);
        CHECK_FALSE(stream.IsCurrent(first));
        CHECK(first->FindPath(Int3(0, 0, -1), Int3(0, 0, -1), 1, path) == PlanetFlyingPathResult::Success);
        auto second = stream.GetSnapshot();
        REQUIRE(second);
        result = stream.Update(scene, invokers, 100, 0, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        CHECK(stream.IsCurrent(second));
        geometryReady = false;
        result = stream.Update(scene, invokers, 100, 2, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        CHECK(result.ReadyCells == 0);
        CHECK(result.PendingCells == 7);
        CHECK_FALSE(stream.IsCurrent(second));
        auto empty = stream.GetSnapshot();
        REQUIRE(empty);
        CHECK(empty->FindPath(Int3(0, 0, -1), Int3(0, 0, -1), 1, path) == PlanetFlyingPathResult::StartUnavailable);
    }

    SECTION("does not build pending cells that are only inside retention range")
    {
        auto result = stream.Update(scene, invokers, 100, 0, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        CHECK(result.PendingCells == 7);
        invokers[0].Position = Vector3(-1.6f, 0.5f, 0.5f);
        result = stream.Update(scene, invokers, 300, 100, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        auto snapshot = stream.GetSnapshot();
        REQUIRE(snapshot);
        Array<Int3> path;
        CHECK(snapshot->FindPath(Int3(1, 0, 0), Int3(1, 0, 0), 1, path) == PlanetFlyingPathResult::StartUnavailable);
        CHECK(result.PendingCells > 0);
    }

    SECTION("explicit invalidation and planning errors invalidate old snapshots")
    {
        auto result = stream.Update(scene, invokers, 100, 7, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        auto snapshot = stream.GetSnapshot();
        REQUIRE(snapshot);
        REQUIRE(stream.InvalidateAll());
        CHECK_FALSE(stream.IsCurrent(snapshot));
        CHECK_FALSE(stream.GetSnapshot());
        result = stream.Update(scene, invokers, 100, 7, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        snapshot = stream.GetSnapshot();
        invokers[0].Settings.RemovalRadius = 0.1;
        result = stream.Update(scene, invokers, 100, 7, ready);
        CHECK(result.Result == PlanetFlyingStreamResult::PlanningFailed);
        CHECK(result.PlanningResult == PlanetNavigationCellResult::InvalidInvoker);
        CHECK_FALSE(stream.IsCurrent(snapshot));
        CHECK_FALSE(stream.GetSnapshot());
    }

    SECTION("dirty bounds invalidate only overlapping query boxes and preserve other cells")
    {
        REQUIRE(stream.Reset(Vector3::Zero, 1.0, 0.25, MAX_uint32));
        auto result = stream.Update(scene, invokers, 100, 7, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        REQUIRE(result.ReadyCells == 7);
        auto first = stream.GetSnapshot();
        REQUIRE(first);
        int32 invalidated = -1;
        REQUIRE(stream.InvalidateBounds(BoundingBox(Vector3(10, 10, 10)), invalidated) == PlanetFlyingInvalidationResult::Success);
        CHECK(invalidated == 0);
        CHECK(stream.IsCurrent(first));

        // This point is outside the center cell, but inside its clearance-expanded query box.
        const BoundingBox dirty(Vector3(1.25f, 0.5f, 0.5f));
        REQUIRE(stream.InvalidateBounds(dirty, invalidated) == PlanetFlyingInvalidationResult::Success);
        CHECK(invalidated == 2);
        CHECK_FALSE(stream.IsCurrent(first));
        CHECK_FALSE(stream.GetSnapshot());
        REQUIRE(stream.InvalidateBounds(dirty, invalidated) == PlanetFlyingInvalidationResult::Success);
        CHECK(invalidated == 0);
        result = stream.Update(scene, invokers, 100, 0, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        CHECK(result.ReadyCells == 5);
        CHECK(result.PendingCells == 2);
        auto partial = stream.GetSnapshot();
        REQUIRE(partial);
        Array<Int3> path;
        CHECK(partial->FindPath(Int3(0, 0, 0), Int3(0, 0, 0), 1, path) == PlanetFlyingPathResult::StartUnavailable);
        CHECK(partial->FindPath(Int3(-1, 0, 0), Int3(-1, 0, 0), 1, path) == PlanetFlyingPathResult::Success);
        result = stream.Update(scene, invokers, 100, 7, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        CHECK(result.ReadyCells == 7);
        CHECK_FALSE(stream.IsCurrent(partial));
        CHECK(stream.GetSnapshot()->FindPath(Int3(0, 0, 0), Int3(0, 0, 0), 1, path) == PlanetFlyingPathResult::Success);
    }

    SECTION("invalid bounds invalidate all ready cells")
    {
        PlanetFlyingNavigationStream unconfigured;
        int32 unconfiguredCount = 42;
        CHECK(unconfigured.InvalidateBounds(BoundingBox(Vector3::Zero), unconfiguredCount) == PlanetFlyingInvalidationResult::NotConfigured);
        CHECK(unconfiguredCount == 42);
        REQUIRE(stream.Update(scene, invokers, 100, 7, ready).Result == PlanetFlyingStreamResult::Success);
        auto first = stream.GetSnapshot();
        int32 invalidated = 42;
        const BoundingBox invalid(Vector3(1, 0, 0), Vector3(0, 1, 1));
        CHECK(stream.InvalidateBounds(invalid, invalidated) == PlanetFlyingInvalidationResult::InvalidBounds);
        CHECK(invalidated == 42);
        CHECK_FALSE(stream.IsCurrent(first));
        CHECK_FALSE(stream.GetSnapshot());
        auto result = stream.Update(scene, invokers, 100, 0, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        CHECK(result.ReadyCells == 0);
        CHECK(result.PendingCells == 7);
        first = stream.GetSnapshot();
        const BoundingBox nanBounds(Vector3(std::numeric_limits<Real>::quiet_NaN(), 0, 0));
        CHECK(stream.InvalidateBounds(nanBounds, invalidated) == PlanetFlyingInvalidationResult::InvalidBounds);
        CHECK_FALSE(stream.IsCurrent(first));
    }

    SECTION("query padding is included in invalidation")
    {
        REQUIRE(stream.Update(scene, invokers, 100, 7, ready).Result == PlanetFlyingStreamResult::Success);
        const float justBeyondCell = std::nextafter(1.0f, std::numeric_limits<float>::infinity());
        int32 invalidated = -1;
        REQUIRE(stream.InvalidateBounds(BoundingBox(Vector3(justBeyondCell, 0.5f, 0.5f)), invalidated) == PlanetFlyingInvalidationResult::Success);
        CHECK(invalidated == 2);
        const auto result = stream.Update(scene, invokers, 100, 0, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        CHECK(result.ReadyCells == 5);
        Array<Int3> path;
        CHECK(stream.GetSnapshot()->FindPath(Int3(0, 0, 0), Int3(0, 0, 0), 1, path) == PlanetFlyingPathResult::StartUnavailable);
    }

    SECTION("resamples an added and removed collider")
    {
        REQUIRE(stream.Update(scene, invokers, 100, 7, ready).Result == PlanetFlyingStreamResult::Success);
        auto before = stream.GetSnapshot();
        Array<Int3> path;
        REQUIRE(before->FindPath(Int3(0, 0, 0), Int3(0, 0, 0), 1, path) == PlanetFlyingPathResult::Success);
        void* actor = PhysicsBackend::CreateRigidStaticActor(nullptr, Vector3(0.5f, 0.5f, 0.5f), Quaternion::Identity, scene->GetPhysicsScene());
        REQUIRE(actor);
        SCOPE_EXIT { PhysicsBackend::DestroyActor(actor); PhysicsBackend::FlushRequests(); };
        CollisionShape geometry;
        geometry.SetSphere(0.1f);
        JsonAsset* material = nullptr;
        void* shape = PhysicsBackend::CreateShape(nullptr, geometry, Span<JsonAsset*>(&material, 1), true, false);
        REQUIRE(shape);
        SCOPE_EXIT { PhysicsBackend::DestroyShape(shape); };
        PhysicsBackend::SetShapeFilterMask(shape, 2, MAX_uint32);
        PhysicsBackend::AttachShape(shape, actor);
        const BoundingBox dirty(Vector3(0.39f, 0.39f, 0.39f), Vector3(0.61f, 0.61f, 0.61f));
        int32 invalidated = -1;
        REQUIRE(stream.InvalidateBounds(dirty, invalidated) == PlanetFlyingInvalidationResult::Success);
        CHECK(invalidated == 1);
        CHECK_FALSE(stream.IsCurrent(before));
        PhysicsBackend::AddSceneActor(scene->GetPhysicsScene(), actor);
        bool added = true;
        SCOPE_EXIT { if (added) PhysicsBackend::RemoveSceneActor(scene->GetPhysicsScene(), actor, true); };
        auto result = stream.Update(scene, invokers, 100, 7, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        auto blocked = stream.GetSnapshot();
        REQUIRE(blocked);
        CHECK(blocked->FindPath(Int3(0, 0, 0), Int3(0, 0, 0), 1, path) == PlanetFlyingPathResult::StartBlocked);
        REQUIRE(stream.InvalidateBounds(dirty, invalidated) == PlanetFlyingInvalidationResult::Success);
        CHECK(invalidated == 1);
        CHECK_FALSE(stream.IsCurrent(blocked));
        PhysicsBackend::RemoveSceneActor(scene->GetPhysicsScene(), actor, true);
        added = false;
        result = stream.Update(scene, invokers, 100, 7, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        CHECK(stream.GetSnapshot()->FindPath(Int3(0, 0, 0), Int3(0, 0, 0), 1, path) == PlanetFlyingPathResult::Success);
    }

    SECTION("removes cells when no flying invokers remain")
    {
        REQUIRE(stream.Update(scene, invokers, 100, 7, ready).Result == PlanetFlyingStreamResult::Success);
        auto snapshot = stream.GetSnapshot();
        invokers[0].Settings.Flying = false;
        auto result = stream.Update(scene, invokers, 100, 7, ready);
        REQUIRE(result.Result == PlanetFlyingStreamResult::Success);
        CHECK(result.TrackedCells == 0);
        CHECK_FALSE(stream.IsCurrent(snapshot));
    }
}
