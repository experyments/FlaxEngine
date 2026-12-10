// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Navigation/PlanetGroundNavigationGeometry.h"
#include "Engine/Physics/Physics.h"
#include "Engine/Physics/PhysicsBackend.h"
#include <ThirdParty/catch2/catch.hpp>

#if COMPILE_WITH_PHYSX && COMPILE_WITH_PHYSICS_COOKING
#include "Engine/Content/Content.h"
#include "Engine/Physics/CollisionData.h"
#include "Engine/Threading/JobSystem.h"
#endif

TEST_CASE("Planet ground geometry capture preserves pending output")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("PlanetGroundGeometryCaptureTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    const BoundingBox bounds(Vector3(-10, -10, -10), Vector3(10, 10, 10));
    const Function<bool(const BoundingBox&)> ready = [](const BoundingBox&) { return true; };
    const Function<bool(const BoundingBox&)> pending = [](const BoundingBox&) { return false; };
    PlanetGroundCollisionGeometry geometry;
    geometry.Origin = Vector3(1, 2, 3);
    geometry.Vertices.Add(Float3(4, 5, 6));
    geometry.Indices.Add(7);

    auto report = CapturePlanetGroundCollisionGeometry(scene, bounds, Vector3::Zero, 1, 1, 8, 36, pending, geometry);
    CHECK(report.Result == PlanetGroundGeometryCaptureResult::CollectionFailed);
    CHECK(report.CollectionResult == PlanetGroundGeometryCollectionResult::PendingGeometry);
    CHECK(geometry.Origin == Vector3(1, 2, 3));
    REQUIRE(geometry.Vertices.Count() == 1);
    CHECK(geometry.Vertices[0] == Float3(4, 5, 6));
    REQUIRE(geometry.Indices.Count() == 1);
    CHECK(geometry.Indices[0] == 7);
    report = CapturePlanetGroundCollisionGeometry(scene, bounds, Vector3::Zero, 1, 1, 0, 36, ready, geometry);
    CHECK(report.Result == PlanetGroundGeometryCaptureResult::InvalidConfiguration);
    CHECK(geometry.Origin == Vector3(1, 2, 3));
    report = CapturePlanetGroundCollisionGeometry(nullptr, bounds, Vector3::Zero, 1, 1, 8, 36, ready, geometry, true);
    CHECK(report.Result == PlanetGroundGeometryCaptureResult::CollectionFailed);
    CHECK(report.CollectionResult == PlanetGroundGeometryCollectionResult::InvalidScene);
    CHECK(geometry.Origin == Vector3(1, 2, 3));

    report = CapturePlanetGroundCollisionGeometry(scene, bounds, Vector3(10, 20, 30), 1, 1, 8, 36, ready, geometry);
    if (report.CollectionResult == PlanetGroundGeometryCollectionResult::UnsupportedBackend)
    {
        CHECK(report.Result == PlanetGroundGeometryCaptureResult::CollectionFailed);
        CHECK(geometry.Origin == Vector3(1, 2, 3));
    }
    else
    {
        REQUIRE(report.Result == PlanetGroundGeometryCaptureResult::Success);
        CHECK(geometry.Origin == Vector3(10, 20, 30));
        CHECK(geometry.Vertices.IsEmpty());
        CHECK(geometry.Indices.IsEmpty());
    }
}

TEST_CASE("Physics captures actual box pose within vertex and index budgets")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("PlanetGroundBoxCaptureTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    scene->SetOrigin(Vector3(50, 0, 0));
    Array<PhysicsColliderActor*> overlaps;
    if (scene->OverlapBoxBounded(Vector3::Zero, Vector3(1, 1, 1), 1, overlaps) == PhysicsBoundedOverlapResult::UnsupportedBackend)
        return;

    Quaternion actorRotation, localRotation;
    Quaternion::RotationAxis(Float3::UnitY, 1.57079632679f, actorRotation);
    Quaternion::RotationAxis(Float3::UnitX, 1.57079632679f, localRotation);
    const Vector3 actorPosition(100, 0, 0);
    const Vector3 localOffset(3, 0, 0);
    const Vector3 origin(90, 0, 0);
    void* actor = PhysicsBackend::CreateRigidStaticActor(nullptr, actorPosition, actorRotation, scene->GetPhysicsScene());
    REQUIRE(actor);
    SCOPE_EXIT { PhysicsBackend::DestroyActor(actor); PhysicsBackend::FlushRequests(); };
    CollisionShape box;
    float halfExtents[] = { 2, 3, 4 };
    box.SetBox(halfExtents);
    JsonAsset* material = nullptr;
    void* shape = PhysicsBackend::CreateShape(nullptr, box, Span<JsonAsset*>(&material, 1), true, false);
    REQUIRE(shape);
    SCOPE_EXIT { PhysicsBackend::DestroyShape(shape); };
    PhysicsBackend::SetShapeLocalPose(shape, localOffset, localRotation);
    PhysicsBackend::AttachShape(shape, actor);
    PhysicsBackend::AddSceneActor(scene->GetPhysicsScene(), actor);
    SCOPE_EXIT { PhysicsBackend::RemoveSceneActor(scene->GetPhysicsScene(), actor, true); };

    Array<Float3> vertices;
    Array<int32> indices;
    vertices.Add(Float3(9, 8, 7));
    indices.Add(99);
    CHECK(scene->CaptureShapeTriangles(shape, nullptr, origin, 7, 36, vertices, indices) == PhysicsShapeCaptureResult::WorkLimitExceeded);
    CHECK(scene->CaptureShapeTriangles(shape, nullptr, origin, 8, 35, vertices, indices) == PhysicsShapeCaptureResult::WorkLimitExceeded);
    REQUIRE(vertices.Count() == 1);
    CHECK(vertices[0] == Float3(9, 8, 7));
    REQUIRE(indices.Count() == 1);
    CHECK(indices[0] == 99);
    REQUIRE(scene->CaptureShapeTriangles(shape, nullptr, origin, 8, 36, vertices, indices) == PhysicsShapeCaptureResult::Success);
    REQUIRE(vertices.Count() == 8);
    REQUIRE(indices.Count() == 36);
    const Vector3 expected = Vector3::Transform(Vector3::Transform(Vector3(2, 3, 4), localRotation) + localOffset, actorRotation) + actorPosition - origin;
    CHECK(vertices[0].X == Approx((double)expected.X).margin(0.001));
    CHECK(vertices[0].Y == Approx((double)expected.Y).margin(0.001));
    CHECK(vertices[0].Z == Approx((double)expected.Z).margin(0.001));
    CHECK(indices[0] == 3);
    CHECK(indices[1] == 1);
    CHECK(indices[2] == 2);
#if COMPILE_WITH_PHYSX
    Array<Float3> boundedVertices;
    Array<int32> boundedIndices;
    REQUIRE(scene->CaptureShapeTrianglesWithinBox(shape, nullptr, actorPosition, Vector3(20), origin,
        8, 36, boundedVertices, boundedIndices) == PhysicsShapeCaptureResult::Success);
    CHECK(boundedVertices.Count() == vertices.Count());
    CHECK(boundedIndices.Count() == indices.Count());
    BoundingBox bounds;
    REQUIRE(scene->TryGetShapeBounds(shape, bounds) == PhysicsShapeBoundsResult::Success);
    for (const auto& vertex : vertices)
    {
        const Vector3 world = origin + Vector3(vertex);
        CHECK(world.X >= bounds.Minimum.X);
        CHECK(world.Y >= bounds.Minimum.Y);
        CHECK(world.Z >= bounds.Minimum.Z);
        CHECK(world.X <= bounds.Maximum.X);
        CHECK(world.Y <= bounds.Maximum.Y);
        CHECK(world.Z <= bounds.Maximum.Z);
    }
    const BoundingBox previous = bounds;
    CHECK(scene->TryGetShapeBounds(nullptr, bounds) == PhysicsShapeBoundsResult::InvalidInput);
    CHECK(bounds.Minimum == previous.Minimum);
    CHECK(bounds.Maximum == previous.Maximum);
#endif
    CHECK(scene->CaptureShapeTriangles(nullptr, nullptr, origin, 8, 36, vertices, indices) == PhysicsShapeCaptureResult::InvalidInput);
    CHECK(vertices.Count() == 8);
}

#if COMPILE_WITH_PHYSX && COMPILE_WITH_PHYSICS_COOKING

TEST_CASE("Physics selects bounded installed triangle-mesh faces")
{
    if (JobSystem::GetThreadsCount() == 0)
        return;
    float xScale = 1.0f;
    SECTION("ordinary scale") {}
    SECTION("mirrored scale") { xScale = -1.0f; }
    auto* data = Content::CreateVirtualAsset<CollisionData>();
    REQUIRE(data);
    SCOPE_EXIT { Content::DeleteAsset(data); };
    Float3 source[] = {
        Float3(0, 0, 0), Float3(10, 0, 0), Float3(0, 0, 10), Float3(10, 0, 10),
        Float3(100, 0, 0), Float3(110, 0, 0), Float3(100, 0, 10),
    };
    uint32 sourceIndices[] = { 0, 2, 1, 1, 2, 3, 4, 6, 5 };
    bool cookingFailed = true;
    const Function<void(int32)> cook = [&](int32)
    {
        cookingFailed = data->CookCollision(CollisionDataType::TriangleMesh,
            Span<Float3>(source, 7), Span<uint32>(sourceIndices, 9));
    };
    const int64 label = JobSystem::Dispatch(cook);
    JobSystem::Wait(label);
    REQUIRE_FALSE(cookingFailed);
    REQUIRE(data->IsLoaded());
    auto* scene = Physics::FindOrCreateScene(TEXT("PlanetGroundBoundedMeshTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    scene->SetOrigin(Vector3(50, 0, 0));
    Quaternion actorRotation, localRotation;
    Quaternion::RotationAxis(Float3::UnitY, 1.57079632679f, actorRotation);
    Quaternion::RotationAxis(Float3::UnitY, 1.57079632679f, localRotation);
    const Vector3 actorPosition(100, 20, -30), localOffset(3, 1, 7), origin(90, 10, -20);
    void* actor = PhysicsBackend::CreateRigidStaticActor(nullptr, actorPosition, actorRotation, scene->GetPhysicsScene());
    REQUIRE(actor);
    SCOPE_EXIT { PhysicsBackend::DestroyActor(actor); PhysicsBackend::FlushRequests(); };
    float scale[] = { xScale, 1.0f, 1.0f };
    CollisionShape mesh;
    mesh.SetTriangleMesh(data->GetTriangle(), scale);
    JsonAsset* material = nullptr;
    void* shape = PhysicsBackend::CreateShape(nullptr, mesh, Span<JsonAsset*>(&material, 1), true, false);
    REQUIRE(shape);
    SCOPE_EXIT { PhysicsBackend::DestroyShape(shape); };
    PhysicsBackend::SetShapeLocalPose(shape, localOffset, localRotation);
    PhysicsBackend::AttachShape(shape, actor);
    PhysicsBackend::AddSceneActor(scene->GetPhysicsScene(), actor);
    SCOPE_EXIT { PhysicsBackend::RemoveSceneActor(scene->GetPhysicsScene(), actor, true); };
    const Vector3 center = Vector3::Transform(Vector3::Transform(Vector3(5 * xScale, 0, 5), localRotation) + localOffset, actorRotation) + actorPosition;
    Array<Float3> vertices;
    Array<int32> indices;
    vertices.Add(Float3(9, 8, 7));
    indices.Add(99);
    CHECK(scene->CaptureShapeTriangles(shape, data, origin, 4, 6, vertices, indices) == PhysicsShapeCaptureResult::WorkLimitExceeded);
    CHECK(scene->CaptureShapeTrianglesWithinBox(shape, data, center, Vector3(20, 2, 20), origin,
        4, 3, vertices, indices) == PhysicsShapeCaptureResult::WorkLimitExceeded);
    CHECK(scene->CaptureShapeTrianglesWithinBox(shape, data, center, Vector3(20, 2, 20), origin,
        3, 6, vertices, indices) == PhysicsShapeCaptureResult::WorkLimitExceeded);
    REQUIRE(vertices.Count() == 1);
    CHECK(vertices[0] == Float3(9, 8, 7));
    REQUIRE(indices.Count() == 1);
    CHECK(indices[0] == 99);
    REQUIRE(scene->CaptureShapeTrianglesWithinBox(shape, data, center, Vector3(20, 2, 20), origin,
        4, 6, vertices, indices) == PhysicsShapeCaptureResult::Success);
    REQUIRE(vertices.Count() == 4);
    REQUIRE(indices.Count() == 6);
    Array<Float3> wholeVertices;
    Array<int32> wholeIndices;
    REQUIRE(scene->CaptureShapeTriangles(shape, data, origin, 7, 9, wholeVertices, wholeIndices) == PhysicsShapeCaptureResult::Success);
    for (const int32 index : indices)
        REQUIRE((index >= 0 && index < vertices.Count()));
    for (int32 i = 0; i < indices.Count(); i += 3)
    {
        const Vector3 a(vertices[indices[i]]), b(vertices[indices[i + 1]]), c(vertices[indices[i + 2]]);
        CHECK(Vector3::Cross(b - a, c - a).Y > 0);
        bool matchesWholeTriangle = false;
        for (int32 j = 0; j < wholeIndices.Count(); j += 3)
        {
            if (vertices[indices[i]] == wholeVertices[wholeIndices[j]] &&
                vertices[indices[i + 1]] == wholeVertices[wholeIndices[j + 1]] &&
                vertices[indices[i + 2]] == wholeVertices[wholeIndices[j + 2]])
                matchesWholeTriangle = true;
        }
        CHECK(matchesWholeTriangle);
    }
    for (const auto& vertex : vertices)
    {
        const Vector3 world = origin + Vector3(vertex);
        CHECK(Math::Abs(world.X - center.X) <= 6.0);
        CHECK(Math::Abs(world.Z - center.Z) <= 6.0);
        CHECK((double)world.Y == Approx(21.0).margin(0.01));
    }
    CHECK(scene->CaptureShapeTrianglesWithinBox(shape, nullptr, center, Vector3(20, 2, 20), origin,
        4, 6, vertices, indices) == PhysicsShapeCaptureResult::GeometryUnavailable);
    CHECK(vertices.Count() == 4);
    CHECK(indices.Count() == 6);
    REQUIRE(scene->CaptureShapeTrianglesWithinBox(shape, data, center + Vector3(0, 100, 0), Vector3(1), origin,
        4, 6, vertices, indices) == PhysicsShapeCaptureResult::Success);
    CHECK(vertices.IsEmpty());
    CHECK(indices.IsEmpty());
}

TEST_CASE("Physics captures cooked mesh geometry with physical winding and transforms")
{
    if (JobSystem::GetThreadsCount() == 0)
        return;
    bool convex = false;
    float xScale = 2.0f;
    SECTION("triangle mesh") {}
    SECTION("mirrored triangle mesh") { xScale = -2.0f; }
    SECTION("convex mesh") { convex = true; }

    auto* data = Content::CreateVirtualAsset<CollisionData>();
    REQUIRE(data);
    SCOPE_EXIT { Content::DeleteAsset(data); };
    Float3 source[] = { Float3(0, 0, 0), Float3(100, 0, 0), Float3(0, 100, 0), Float3(0, 0, 100) };
    uint32 sourceIndices[] = { 1, 2, 3 };
    bool cookingFailed = true;
    const Function<void(int32)> cook = [&](int32)
    {
        cookingFailed = data->CookCollision(convex ? CollisionDataType::ConvexMesh : CollisionDataType::TriangleMesh,
            Span<Float3>(source, 4), Span<uint32>(sourceIndices, 3));
    };
    const int64 label = JobSystem::Dispatch(cook);
    JobSystem::Wait(label);
    REQUIRE_FALSE(cookingFailed);
    REQUIRE(data->IsLoaded());

    auto* scene = Physics::FindOrCreateScene(TEXT("PlanetGroundMeshCaptureTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    scene->SetOrigin(Vector3(50, 0, 0));
    Quaternion actorRotation, localRotation;
    Quaternion::RotationAxis(Float3::UnitY, 1.57079632679f, actorRotation);
    Quaternion::RotationAxis(Float3::UnitX, 1.57079632679f, localRotation);
    const Vector3 actorPosition(100, 20, -30);
    const Vector3 localOffset(3, 4, 5);
    const Vector3 origin(90, 10, -20);
    void* actor = PhysicsBackend::CreateRigidStaticActor(nullptr, actorPosition, actorRotation, scene->GetPhysicsScene());
    REQUIRE(actor);
    SCOPE_EXIT { PhysicsBackend::DestroyActor(actor); PhysicsBackend::FlushRequests(); };
    float scale[] = { xScale, 1.0f, 1.0f };
    CollisionShape shapeGeometry;
    if (convex)
        shapeGeometry.SetConvexMesh(data->GetConvex(), scale);
    else
        shapeGeometry.SetTriangleMesh(data->GetTriangle(), scale);
    JsonAsset* material = nullptr;
    void* shape = PhysicsBackend::CreateShape(nullptr, shapeGeometry, Span<JsonAsset*>(&material, 1), true, false);
    REQUIRE(shape);
    SCOPE_EXIT { PhysicsBackend::DestroyShape(shape); };
    PhysicsBackend::SetShapeLocalPose(shape, localOffset, localRotation);
    PhysicsBackend::AttachShape(shape, actor);
    PhysicsBackend::AddSceneActor(scene->GetPhysicsScene(), actor);
    SCOPE_EXIT { PhysicsBackend::RemoveSceneActor(scene->GetPhysicsScene(), actor, true); };

    Array<Float3> vertices;
    Array<int32> indices;
    vertices.Add(Float3(9, 8, 7));
    indices.Add(99);
    CHECK(scene->CaptureShapeTriangles(shape, nullptr, origin, 100, 100, vertices, indices) == PhysicsShapeCaptureResult::GeometryUnavailable);
    CHECK(scene->CaptureShapeTriangles(shape, data, origin, 1, 100, vertices, indices) == PhysicsShapeCaptureResult::WorkLimitExceeded);
    CHECK(scene->CaptureShapeTriangles(shape, data, origin, 100, 1, vertices, indices) == PhysicsShapeCaptureResult::WorkLimitExceeded);
    REQUIRE(vertices.Count() == 1);
    CHECK(vertices[0] == Float3(9, 8, 7));
    REQUIRE(indices.Count() == 1);
    CHECK(indices[0] == 99);
    REQUIRE(scene->CaptureShapeTriangles(shape, data, origin, 100, 100, vertices, indices) == PhysicsShapeCaptureResult::Success);
    REQUIRE(vertices.Count() >= 3);
    REQUIRE(indices.Count() >= 3);
    for (const int32 index : indices)
        CHECK(index >= 0);
    for (const int32 index : indices)
        CHECK(index < vertices.Count());

    BoundingBox bounds;
    REQUIRE(scene->TryGetShapeBounds(shape, bounds) == PhysicsShapeBoundsResult::Success);
    for (const auto& vertex : vertices)
    {
        const Vector3 world = origin + Vector3(vertex);
        CHECK(world.X >= bounds.Minimum.X);
        CHECK(world.Y >= bounds.Minimum.Y);
        CHECK(world.Z >= bounds.Minimum.Z);
        CHECK(world.X <= bounds.Maximum.X);
        CHECK(world.Y <= bounds.Maximum.Y);
        CHECK(world.Z <= bounds.Maximum.Z);
    }

    if (!convex)
    {
        for (const auto& vertex : vertices)
        {
            bool matchesSource = false;
            for (const auto& sourceVertex : source)
            {
                const Vector3 scaled(sourceVertex.X * xScale, sourceVertex.Y, sourceVertex.Z);
                const Vector3 expected = Vector3::Transform(Vector3::Transform(scaled, localRotation) + localOffset, actorRotation) + actorPosition - origin;
                if (Math::Abs(vertex.X - expected.X) < 0.001 && Math::Abs(vertex.Y - expected.Y) < 0.001 &&
                    Math::Abs(vertex.Z - expected.Z) < 0.001)
                    matchesSource = true;
            }
            CHECK(matchesSource);
        }
        Vector3 normal;
        REQUIRE(PhysicsBackend::TryGetShapeFaceNormal(shape, 0, normal));
        const Vector3 a(vertices[indices[0]]), b(vertices[indices[1]]), c(vertices[indices[2]]);
        Vector3 capturedNormal = Vector3::Cross(b - a, c - a);
        capturedNormal.Normalize();
        CHECK(Vector3::Dot(capturedNormal, normal) == Approx(1.0).margin(0.001));
    }
}

#endif
