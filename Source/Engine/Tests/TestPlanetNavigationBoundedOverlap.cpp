// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Navigation/PlanetGroundNavigationGeometry.h"
#include "Engine/Physics/Physics.h"
#include "Engine/Physics/PhysicsBackend.h"
#include "Engine/Physics/PhysicsScene.h"
#include <ThirdParty/catch2/catch.hpp>
#include <limits>

TEST_CASE("Planet navigation bounded overlap reports complete results or overflow")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("PlanetNavigationBoundedOverlapTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    const Vector3 center(100, 0, 0);
    const Vector3 halfExtents(20, 20, 20);
    Array<PhysicsColliderActor*> results;
    results.Add(nullptr);
    CHECK(scene->OverlapBoxBounded(center, halfExtents, 0, results, 2, false) == PhysicsBoundedOverlapResult::InvalidInput);
    CHECK(scene->OverlapBoxBounded(center, Vector3::Zero, 1, results, 2, false) == PhysicsBoundedOverlapResult::InvalidInput);
    CHECK(scene->OverlapBoxBounded(Vector3(std::numeric_limits<Real>::quiet_NaN(), 0, 0), halfExtents, 1, results, 2, false) == PhysicsBoundedOverlapResult::InvalidInput);
    REQUIRE(results.Count() == 1);
    const BoundingBox bounds(center - halfExtents, center + halfExtents);
    BoundingBox queriedBounds;
    const Function<bool(const BoundingBox&)> ready = [&](const BoundingBox& value)
    {
        queriedBounds = value;
        return true;
    };
    const Function<bool(const BoundingBox&)> pending = [](const BoundingBox&) { return false; };
    const Function<bool(const BoundingBox&)> missingCallback;
    CHECK(CollectPlanetGroundCollisionActors(nullptr, bounds, 2, 1, ready, results) == PlanetGroundGeometryCollectionResult::InvalidScene);
    CHECK(CollectPlanetGroundCollisionActors(scene, bounds, 2, 1, missingCallback, results) == PlanetGroundGeometryCollectionResult::InvalidConfiguration);
    CHECK(CollectPlanetGroundCollisionActors(scene, bounds, 2, 1, pending, results) == PlanetGroundGeometryCollectionResult::PendingGeometry);
    REQUIRE(results.Count() == 1);

    scene->SetOrigin(Vector3(50, 0, 0));
    const auto support = scene->OverlapBoxBounded(center, halfExtents, 1, results, 2, false);
    if (support == PhysicsBoundedOverlapResult::UnsupportedBackend)
    {
        CHECK(CollectPlanetGroundCollisionActors(scene, bounds, 2, 1, ready, results) == PlanetGroundGeometryCollectionResult::UnsupportedBackend);
        REQUIRE(results.Count() == 1);
        return;
    }
    REQUIRE(support == PhysicsBoundedOverlapResult::Success);
    REQUIRE(CollectPlanetGroundCollisionActors(scene, bounds, 2, 1, ready, results) == PlanetGroundGeometryCollectionResult::Success);
    CHECK(results.IsEmpty());
    CHECK(queriedBounds.Minimum.X < bounds.Minimum.X);
    CHECK(queriedBounds.Maximum.X > bounds.Maximum.X);
    REQUIRE(scene->OverlapBoxBounded(center, halfExtents, 1, results, 2, false) == PhysicsBoundedOverlapResult::Success);
    CHECK(results.IsEmpty());

    void* actor = PhysicsBackend::CreateRigidStaticActor(nullptr, center, Quaternion::Identity, scene->GetPhysicsScene());
    REQUIRE(actor);
    SCOPE_EXIT { PhysicsBackend::DestroyActor(actor); PhysicsBackend::FlushRequests(); };
    Array<void*> shapes;
    SCOPE_EXIT { for (void* shape : shapes) PhysicsBackend::DestroyShape(shape); };
    CollisionShape geometry;
    geometry.SetSphere(1.0f);
    JsonAsset* material = nullptr;
    for (int32 i = 0; i < 257; i++)
    {
        void* shape = PhysicsBackend::CreateShape(nullptr, geometry, Span<JsonAsset*>(&material, 1), true, false);
        REQUIRE(shape);
        shapes.Add(shape);
        PhysicsBackend::SetShapeFilterMask(shape, 2, MAX_uint32);
        PhysicsBackend::AttachShape(shape, actor);
    }
    PhysicsBackend::AddSceneActor(scene->GetPhysicsScene(), actor);
    SCOPE_EXIT { PhysicsBackend::RemoveSceneActor(scene->GetPhysicsScene(), actor, true); };

    REQUIRE(scene->OverlapBoxBounded(center, halfExtents, 257, results, 2, false) == PhysicsBoundedOverlapResult::Success);
    REQUIRE(results.Count() == 257);
    for (auto* result : results)
        CHECK(result == nullptr);
    Array<PhysicsShapeOverlapHit> shapeHits;
    REQUIRE(scene->OverlapBoxShapesBounded(center, halfExtents, 257, shapeHits, 2, false) == PhysicsBoundedOverlapResult::Success);
    REQUIRE(shapeHits.Count() == 257);
    for (const auto& hit : shapeHits)
    {
        CHECK(hit.Actor == nullptr);
        CHECK(shapes.Contains(hit.Shape));
    }
    CHECK(scene->OverlapBoxShapesBounded(center, halfExtents, 256, shapeHits, 2, false) == PhysicsBoundedOverlapResult::BudgetExceeded);
    CHECK(shapeHits.Count() == 257);
    CHECK(scene->OverlapBoxBounded(center, halfExtents, 256, results, 2, false) == PhysicsBoundedOverlapResult::BudgetExceeded);
    CHECK(results.Count() == 257);
    CHECK(scene->OverlapBoxBounded(center, halfExtents, 1, results, 2, false) == PhysicsBoundedOverlapResult::BudgetExceeded);
    CHECK(results.Count() == 257);
    CHECK(CollectPlanetGroundCollisionActors(scene, bounds, 2, 256, ready, results) == PlanetGroundGeometryCollectionResult::WorkLimitExceeded);
    CHECK(results.Count() == 257);
    CHECK(CollectPlanetGroundCollisionActors(scene, bounds, 2, 257, ready, results) == PlanetGroundGeometryCollectionResult::UnidentifiedShape);
    CHECK(results.Count() == 257);
    REQUIRE(scene->OverlapBoxBounded(center, halfExtents, 1, results, 1, false) == PhysicsBoundedOverlapResult::Success);
    CHECK(results.IsEmpty());
}
