// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Physics/Physics.h"
#include "Engine/Physics/PhysicsBackend.h"
#include <ThirdParty/catch2/catch.hpp>

TEST_CASE("Physics face normal rejects invalid hits")
{
    RayCastHit hit{};
    Vector3 normal(1, 2, 3);
    CHECK_FALSE(Physics::TryGetFaceNormal(hit, normal));
    CHECK(normal == Vector3(1, 2, 3));
    CHECK_FALSE(PhysicsBackend::TryGetShapeFaceNormal(nullptr, MAX_uint32, normal));
    CHECK(normal == Vector3(1, 2, 3));
}

#if COMPILE_WITH_PHYSX && COMPILE_WITH_PHYSICS_COOKING

#include "Engine/Content/Content.h"
#include "Engine/Core/ScopeExit.h"
#include "Engine/Physics/CollisionData.h"
#include "Engine/Physics/PhysicsScene.h"

TEST_CASE("Physics mesh face normals use cooked geometry and shape pose")
{
    bool convex = false;
    float xScale = 2.0f;
    SECTION("Triangle mesh") {}
    SECTION("Mirrored triangle mesh") { xScale = -2.0f; }
    SECTION("Convex mesh") { convex = true; }

    auto* data = Content::CreateVirtualAsset<CollisionData>();
    REQUIRE(data);
    SCOPE_EXIT { Content::DeleteAsset(data); };
    Float3 vertices[] = { Float3(0, 0, 0), Float3(100, 0, 0), Float3(0, 100, 0), Float3(0, 0, 100) };
    uint32 indices[] = { 1, 2, 3 };
    REQUIRE_FALSE(data->CookCollision(convex ? CollisionDataType::ConvexMesh : CollisionDataType::TriangleMesh,
                                     Span<Float3>(vertices, 4), Span<uint32>(indices, 3)));
    REQUIRE(convex ? data->GetConvex() : data->GetTriangle());

    auto* scene = Physics::FindOrCreateScene(TEXT("FaceNormalTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    Quaternion actorRotation, localRotation;
    Quaternion::RotationAxis(Float3::UnitY, 1.57079632679f, actorRotation);
    Quaternion::RotationAxis(Float3::UnitX, 1.57079632679f, localRotation);
    void* actor = PhysicsBackend::CreateRigidStaticActor(nullptr, Vector3::Zero, actorRotation, scene->GetPhysicsScene());
    REQUIRE(actor);
    SCOPE_EXIT { PhysicsBackend::DestroyActor(actor); PhysicsBackend::FlushRequests(); };

    float scale[] = { xScale, 1.0f, 1.0f };
    CollisionShape geometry;
    if (convex)
        geometry.SetConvexMesh(data->GetConvex(), scale);
    else
        geometry.SetTriangleMesh(data->GetTriangle(), scale);
    JsonAsset* material = nullptr;
    void* shape = PhysicsBackend::CreateShape(nullptr, geometry, Span<JsonAsset*>(&material, 1), true, false);
    REQUIRE(shape);
    SCOPE_EXIT { PhysicsBackend::DestroyShape(shape); };
    PhysicsBackend::SetShapeLocalPose(shape, Vector3::Zero, localRotation);
    PhysicsBackend::SetShapeFilterMask(shape, 2, MAX_uint32);
    PhysicsBackend::AttachShape(shape, actor);
    PhysicsBackend::AddSceneActor(scene->GetPhysicsScene(), actor);
    SCOPE_EXIT { PhysicsBackend::RemoveSceneActor(scene->GetPhysicsScene(), actor, true); };

    Vector3 expected(xScale > 0.0f ? 1.0f / 3.0f : -1.0f / 3.0f, 2.0f / 3.0f, 2.0f / 3.0f);
    expected = Vector3::Transform(Vector3::Transform(expected, localRotation), actorRotation);
    Vector3 center(xScale * 100.0f / 3.0f, 100.0f / 3.0f, 100.0f / 3.0f);
    center = Vector3::Transform(Vector3::Transform(center, localRotation), actorRotation);
    RayCastHit hit{};
    REQUIRE(scene->SphereCast(center + expected * 40.0f, 5.0f, -expected, hit, 100.0f, 2, false));
    REQUIRE(hit.FaceIndex != MAX_uint32);
    Vector3 normal(1, 2, 3);
    REQUIRE(PhysicsBackend::TryGetShapeFaceNormal(shape, hit.FaceIndex, normal));
    CHECK(normal.X == Approx(expected.X).margin(0.0001));
    CHECK(normal.Y == Approx(expected.Y).margin(0.0001));
    CHECK(normal.Z == Approx(expected.Z).margin(0.0001));
    normal = Vector3(1, 2, 3);
    CHECK_FALSE(PhysicsBackend::TryGetShapeFaceNormal(shape, MAX_uint32, normal));
    CHECK(normal == Vector3(1, 2, 3));
    CHECK_FALSE(PhysicsBackend::TryGetShapeFaceNormal(shape, 1000000, normal));
    CHECK(normal == Vector3(1, 2, 3));
}

TEST_CASE("Physics primitive shapes have no mesh face normal")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("PrimitiveFaceNormalTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    void* actor = PhysicsBackend::CreateRigidStaticActor(nullptr, Vector3::Zero, Quaternion::Identity, scene->GetPhysicsScene());
    REQUIRE(actor);
    SCOPE_EXIT { PhysicsBackend::DestroyActor(actor); PhysicsBackend::FlushRequests(); };
    CollisionShape geometry;
    geometry.SetSphere(10.0f);
    JsonAsset* material = nullptr;
    void* shape = PhysicsBackend::CreateShape(nullptr, geometry, Span<JsonAsset*>(&material, 1), true, false);
    REQUIRE(shape);
    SCOPE_EXIT { PhysicsBackend::DestroyShape(shape); };
    PhysicsBackend::AttachShape(shape, actor);
    Vector3 normal(1, 2, 3);
    CHECK_FALSE(PhysicsBackend::TryGetShapeFaceNormal(shape, 0, normal));
    CHECK(normal == Vector3(1, 2, 3));
}

#endif
