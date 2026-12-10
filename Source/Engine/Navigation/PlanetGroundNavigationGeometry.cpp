// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationGeometry.h"
#include "PlanetFlyingNavigationBuilder.h"
#include "PlanetNavigationPhysics.h"
#include "Engine/Core/Collections/HashSet.h"
#include "Engine/Physics/PhysicsScene.h"
#include "Engine/Physics/Colliders/BoxCollider.h"
#include "Engine/Physics/Colliders/MeshCollider.h"
#include "Engine/Threading/Threading.h"

PlanetGroundGeometryCollectionResult CollectPlanetGroundCollisionActors(PhysicsScene* scene,
    const BoundingBox& bounds, uint32 layerMask, int32 maxShapeHits,
    const Function<bool(const BoundingBox&)>& isGeometryReady, Array<PhysicsColliderActor*>& actors)
{
    if (!IsInMainThread())
        return PlanetGroundGeometryCollectionResult::WrongThread;
    if (!scene || !scene->GetPhysicsScene() || scene->IsDuringSimulation() || scene->GetOrigin().IsNanOrInfinity())
        return PlanetGroundGeometryCollectionResult::InvalidScene;
    if (maxShapeHits <= 0 || !isGeometryReady.IsBinded())
        return PlanetGroundGeometryCollectionResult::InvalidConfiguration;
    BoundingBox padded;
    Vector3 center, halfExtents;
    if (!TryGetPlanetFlyingQueryBounds(bounds, scene->GetOrigin(), 0.0, padded) ||
        !PlanetNavigationPhysics::GetQueryBox(bounds, scene->GetOrigin(), 0.0, center, halfExtents))
        return PlanetGroundGeometryCollectionResult::InvalidBounds;
    if (!isGeometryReady(padded))
        return PlanetGroundGeometryCollectionResult::PendingGeometry;

    Array<PhysicsShapeOverlapHit> hits;
    const auto queryResult = scene->OverlapBoxShapesBounded(center, halfExtents, maxShapeHits, hits, layerMask, false);
    switch (queryResult)
    {
    case PhysicsBoundedOverlapResult::Success:
        break;
    case PhysicsBoundedOverlapResult::WrongThread:
        return PlanetGroundGeometryCollectionResult::WrongThread;
    case PhysicsBoundedOverlapResult::InvalidScene:
        return PlanetGroundGeometryCollectionResult::InvalidScene;
    case PhysicsBoundedOverlapResult::UnsupportedBackend:
        return PlanetGroundGeometryCollectionResult::UnsupportedBackend;
    case PhysicsBoundedOverlapResult::InvalidInput:
        return PlanetGroundGeometryCollectionResult::InvalidBounds;
    case PhysicsBoundedOverlapResult::BudgetExceeded:
        return PlanetGroundGeometryCollectionResult::WorkLimitExceeded;
    default:
        return PlanetGroundGeometryCollectionResult::PhysicsQueryFailed;
    }
    HashSet<PhysicsColliderActor*> seen;
    Array<PhysicsColliderActor*> replacement;
    for (const auto& hit : hits)
    {
        if (!hit.Shape || !hit.Actor)
            return PlanetGroundGeometryCollectionResult::UnidentifiedShape;
        const auto* collider = dynamic_cast<const Collider*>(hit.Actor);
        if (collider && collider->GetPhysicsShape() != hit.Shape)
            return PlanetGroundGeometryCollectionResult::UnidentifiedShape;
        if (seen.Add(hit.Actor))
            replacement.Add(hit.Actor);
    }
    actors.Swap(replacement);
    return PlanetGroundGeometryCollectionResult::Success;
}

PlanetGroundGeometryCaptureReport CapturePlanetGroundCollisionGeometry(PhysicsScene* scene,
    const BoundingBox& bounds, const Vector3& origin, uint32 layerMask, int32 maxShapeHits,
    int32 maxVertices, int32 maxIndices, const Function<bool(const BoundingBox&)>& isGeometryReady,
    PlanetGroundCollisionGeometry& geometry, bool clipTriangleMeshes)
{
    PlanetGroundGeometryCaptureReport report;
    if (origin.IsNanOrInfinity() || maxVertices <= 0 || maxIndices <= 0)
    {
        report.Result = PlanetGroundGeometryCaptureResult::InvalidConfiguration;
        return report;
    }

    Array<PhysicsColliderActor*> actors;
    report.CollectionResult = CollectPlanetGroundCollisionActors(scene, bounds, layerMask, maxShapeHits,
        isGeometryReady, actors);
    if (report.CollectionResult != PlanetGroundGeometryCollectionResult::Success)
    {
        report.Result = PlanetGroundGeometryCaptureResult::CollectionFailed;
        return report;
    }

    Vector3 queryCenter, queryHalfExtents;
    if (clipTriangleMeshes && !PlanetNavigationPhysics::GetQueryBox(bounds, scene->GetOrigin(), 0.0, queryCenter, queryHalfExtents))
    {
        report.Result = PlanetGroundGeometryCaptureResult::CollectionFailed;
        report.CollectionResult = PlanetGroundGeometryCollectionResult::InvalidBounds;
        return report;
    }

    PlanetGroundCollisionGeometry replacement;
    replacement.Origin = origin;
    for (int32 i = 0; i < actors.Count(); i++)
    {
        auto* collider = dynamic_cast<Collider*>(actors[i]);
        auto* box = dynamic_cast<BoxCollider*>(actors[i]);
        auto* mesh = dynamic_cast<MeshCollider*>(actors[i]);
        if (!collider || (!box && !mesh))
        {
            report.Result = PlanetGroundGeometryCaptureResult::UnsupportedActor;
            report.InvalidActorIndex = i;
            report.InvalidActorId = actors[i]->GetID();
            return report;
        }
        const CollisionData* expected = mesh ? mesh->CollisionData.Get() : nullptr;
        if (mesh && (!expected || !expected->IsLoaded()))
        {
            report.Result = PlanetGroundGeometryCaptureResult::ShapeCaptureFailed;
            report.ShapeResult = PhysicsShapeCaptureResult::GeometryUnavailable;
            report.InvalidActorIndex = i;
            report.InvalidActorId = actors[i]->GetID();
            return report;
        }
        const int32 remainingVertices = maxVertices - replacement.Vertices.Count();
        const int32 remainingIndices = maxIndices - replacement.Indices.Count();
        if (remainingVertices <= 0 || remainingIndices <= 0)
        {
            report.Result = PlanetGroundGeometryCaptureResult::ShapeCaptureFailed;
            report.ShapeResult = PhysicsShapeCaptureResult::WorkLimitExceeded;
            report.InvalidActorIndex = i;
            report.InvalidActorId = actors[i]->GetID();
            return report;
        }
        Array<Float3> vertices;
        Array<int32> indices;
        report.ShapeResult = clipTriangleMeshes
            ? scene->CaptureShapeTrianglesWithinBox(collider->GetPhysicsShape(), expected, queryCenter, queryHalfExtents,
                origin, remainingVertices, remainingIndices, vertices, indices)
            : scene->CaptureShapeTriangles(collider->GetPhysicsShape(), expected, origin,
                remainingVertices, remainingIndices, vertices, indices);
        if (report.ShapeResult != PhysicsShapeCaptureResult::Success)
        {
            report.Result = PlanetGroundGeometryCaptureResult::ShapeCaptureFailed;
            report.InvalidActorIndex = i;
            report.InvalidActorId = actors[i]->GetID();
            return report;
        }
        const int32 baseVertex = replacement.Vertices.Count();
        replacement.Vertices.Add(vertices);
        replacement.Indices.EnsureCapacity(replacement.Indices.Count() + indices.Count());
        for (const int32 index : indices)
            replacement.Indices.Add(baseVertex + index);
    }
    geometry.Origin = replacement.Origin;
    geometry.Vertices.Swap(replacement.Vertices);
    geometry.Indices.Swap(replacement.Indices);
    return report;
}
