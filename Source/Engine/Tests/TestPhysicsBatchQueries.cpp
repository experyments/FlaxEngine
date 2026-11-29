// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Physics/Physics.h"
#include "Engine/Physics/PhysicsBackend.h"
#include "Engine/Physics/PhysicsScene.h"
#include <ThirdParty/catch2/catch.hpp>
#include <limits>

TEST_CASE("Physics batch casts match single queries")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("BatchQueryTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);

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
    PhysicsBatchRayCast rays[4];
    for (auto& ray : rays)
    {
        ray.Origin = Vector3::Zero;
        ray.Direction = Vector3::UnitX;
        ray.MaxDistance = 150.0f;
        ray.LayerMask = 2;
    }
    rays[1].LayerMask = 1;
    rays[2].Direction = Vector3::Zero;
    rays[3].MaxDistance = 50.0f;
    PhysicsBatchQueryResult results[4];
    REQUIRE(scene->RayCastBatch(Span<const PhysicsBatchRayCast>(rays, 4), Span<PhysicsBatchQueryResult>(results, 4)));
    CHECK(results[0].Status == PhysicsBatchQueryStatus::Hit);
    CHECK(results[1].Status == PhysicsBatchQueryStatus::Miss);
    CHECK(results[2].Status == PhysicsBatchQueryStatus::InvalidInput);
    CHECK(results[3].Status == PhysicsBatchQueryStatus::Miss);
    RayCastHit expected{};
    REQUIRE(scene->RayCast(rays[0].Origin, rays[0].Direction, expected, rays[0].MaxDistance, rays[0].LayerMask, rays[0].HitTriggers));
    CHECK(results[0].Hit.Distance == Approx(90.0f));
    CHECK(results[0].Hit.Distance == Approx(expected.Distance));
    CHECK(results[0].Hit.Point.X == Approx(expected.Point.X));
    CHECK(results[0].Hit.Normal.X == Approx(expected.Normal.X));
    CHECK(results[0].Hit.Material == expected.Material);

    PhysicsBatchSphereCast spheres[4];
    for (auto& sphere : spheres)
    {
        sphere.Center = Vector3::Zero;
        sphere.Direction = Vector3::UnitX;
        sphere.Radius = 5.0f;
        sphere.MaxDistance = 150.0f;
        sphere.LayerMask = 2;
    }
    spheres[1].LayerMask = 1;
    spheres[2].Radius = 0.0f;
    spheres[3].MaxDistance = std::numeric_limits<float>::quiet_NaN();
    REQUIRE(scene->SphereCastBatch(Span<const PhysicsBatchSphereCast>(spheres, 4), Span<PhysicsBatchQueryResult>(results, 4)));
    CHECK(results[0].Status == PhysicsBatchQueryStatus::Hit);
    CHECK(results[1].Status == PhysicsBatchQueryStatus::Miss);
    CHECK(results[2].Status == PhysicsBatchQueryStatus::InvalidInput);
    CHECK(results[3].Status == PhysicsBatchQueryStatus::InvalidInput);
    CHECK(results[1].Hit.Material == nullptr);
    REQUIRE(scene->SphereCast(spheres[0].Center, spheres[0].Radius, spheres[0].Direction, expected, spheres[0].MaxDistance, spheres[0].LayerMask, spheres[0].HitTriggers));
    CHECK(results[0].Hit.Distance == Approx(85.0f));
    CHECK(results[0].Hit.Distance == Approx(expected.Distance));
    CHECK(results[0].Hit.Point.X == Approx(expected.Point.X));
    CHECK(results[0].Hit.Normal.X == Approx(expected.Normal.X));

    spheres[0].Center = Vector3(100, 0, 0);
    REQUIRE(scene->SphereCastBatch(Span<const PhysicsBatchSphereCast>(spheres, 1), Span<PhysicsBatchQueryResult>(results, 1)));
    const bool overlapHit = scene->SphereCast(spheres[0].Center, spheres[0].Radius, spheres[0].Direction, expected, spheres[0].MaxDistance, spheres[0].LayerMask, spheres[0].HitTriggers);
    CHECK((results[0].Status == PhysicsBatchQueryStatus::Hit) == overlapHit);
    if (overlapHit)
        CHECK(results[0].Hit.Distance == Approx(expected.Distance));
    spheres[0].Center = Vector3::Zero;

    PhysicsBackend::SetShapeState(shape, true, true);
    for (bool hitTriggers : { false, true })
    {
        rays[0].HitTriggers = hitTriggers;
        REQUIRE(scene->RayCastBatch(Span<const PhysicsBatchRayCast>(rays, 1), Span<PhysicsBatchQueryResult>(results, 1)));
        const bool hit = scene->RayCast(rays[0].Origin, rays[0].Direction, expected, rays[0].MaxDistance, rays[0].LayerMask, hitTriggers);
        CHECK((results[0].Status == PhysicsBatchQueryStatus::Hit) == hit);
        if (!hitTriggers)
            CHECK(results[0].Status == PhysicsBatchQueryStatus::Miss);
        spheres[0].HitTriggers = hitTriggers;
        REQUIRE(scene->SphereCastBatch(Span<const PhysicsBatchSphereCast>(spheres, 1), Span<PhysicsBatchQueryResult>(results, 1)));
        const bool sphereHit = scene->SphereCast(spheres[0].Center, spheres[0].Radius, spheres[0].Direction, expected, spheres[0].MaxDistance, spheres[0].LayerMask, hitTriggers);
        CHECK((results[0].Status == PhysicsBatchQueryStatus::Hit) == sphereHit);
        if (!hitTriggers)
            CHECK(results[0].Status == PhysicsBatchQueryStatus::Miss);
    }

    REQUIRE(scene->RayCastBatch(Span<const PhysicsBatchRayCast>(), Span<PhysicsBatchQueryResult>()));
    REQUIRE(scene->SphereCastBatch(Span<const PhysicsBatchSphereCast>(), Span<PhysicsBatchQueryResult>()));
    results[0].Status = PhysicsBatchQueryStatus::Hit;
    CHECK_FALSE(scene->RayCastBatch(Span<const PhysicsBatchRayCast>(rays, 1), Span<PhysicsBatchQueryResult>(results, 0)));
    CHECK(results[0].Status == PhysicsBatchQueryStatus::Hit);

    rays[0].LayerMask = 0;
    spheres[0].LayerMask = 0;
    REQUIRE(Physics::RayCastBatch(Span<const PhysicsBatchRayCast>(rays, 1), Span<PhysicsBatchQueryResult>(results, 1)));
    CHECK(results[0].Status == PhysicsBatchQueryStatus::Miss);
    REQUIRE(Physics::SphereCastBatch(Span<const PhysicsBatchSphereCast>(spheres, 1), Span<PhysicsBatchQueryResult>(results, 1)));
    CHECK(results[0].Status == PhysicsBatchQueryStatus::Miss);
}
