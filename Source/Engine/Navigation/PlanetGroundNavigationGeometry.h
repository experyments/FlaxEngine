// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Core/Collections/Array.h"
#include "Engine/Core/Delegate.h"
#include "Engine/Core/Math/BoundingBox.h"
#include "Engine/Core/Types/Guid.h"
#include "Engine/Physics/PhysicsScene.h"

class PhysicsScene;
class PhysicsColliderActor;

enum class PlanetGroundGeometryCollectionResult : uint8
{
    Success,
    WrongThread,
    InvalidScene,
    InvalidConfiguration,
    InvalidBounds,
    PendingGeometry,
    UnsupportedBackend,
    WorkLimitExceeded,
    UnidentifiedShape,
    PhysicsQueryFailed,
};

/// <summary>Collects currently overlapping physics actors for a ground-build volume.</summary>
/// <remarks>
/// Main thread only, outside simulation, with no concurrent scene, asset or input changes. The caller
/// supplies the full geometry volume needed by the build, including any border, vertical range and
/// agent clearance; invoker scheduling-cell bounds alone are not sufficient. isGeometryReady is
/// required and is called with the conservatively padded physics query bounds. It must certify that
/// all relevant geometry there is loaded and installed, including planet collision patches and spawned
/// prefabs. A false result returns PendingGeometry without querying. Triggers are ignored; layerMask
/// must include all ground and obstacles. maxShapeHits bounds physics shape hits before deduplication.
///
/// This includes dynamic as well as static physics actors and does not rely on StaticFlags::Navigation.
/// It returns unique actor pointers in unspecified order, only on Success; all failures preserve output.
/// An unmapped shape or a collider hit not matching its installed shape fails the entire collection.
/// The pointers are transient: capture needed
/// geometry before scene changes and never send actor pointers to workers. The caller must handle
/// unsupported shapes, collision-data readiness, extraction limits, transforms and scene invalidation.
/// Overlap finds surfaces intersecting the volume; it cannot detect missing colliders or prove the
/// volume is outside a triangle-mesh solid. Success is not a walkability or geometry-completeness proof
/// by itself, and this function does not build, publish or stitch navigation patches.
/// </remarks>
FLAXENGINE_API PlanetGroundGeometryCollectionResult CollectPlanetGroundCollisionActors(PhysicsScene* scene,
    const BoundingBox& bounds, uint32 layerMask, int32 maxShapeHits,
    const Function<bool(const BoundingBox&)>& isGeometryReady, Array<PhysicsColliderActor*>& actors);

/// <summary>Owned triangle data with float vertices relative to a world-space origin.</summary>
struct PlanetGroundCollisionGeometry
{
    Vector3 Origin = Vector3::Zero;
    Array<Float3> Vertices;
    Array<int32> Indices;
};

enum class PlanetGroundGeometryCaptureResult : uint8
{
    Success,
    InvalidConfiguration,
    CollectionFailed,
    UnsupportedActor,
    ShapeCaptureFailed,
};

struct PlanetGroundGeometryCaptureReport
{
    PlanetGroundGeometryCaptureResult Result = PlanetGroundGeometryCaptureResult::Success;
    PlanetGroundGeometryCollectionResult CollectionResult = PlanetGroundGeometryCollectionResult::Success;
    PhysicsShapeCaptureResult ShapeResult = PhysicsShapeCaptureResult::Success;
    /// <summary>Index into the collector's unspecified actor order, or -1 for global failures.</summary>
    int32 InvalidActorIndex = -1;
    /// <summary>Identity of the failing actor, or Guid::Empty for global failures.</summary>
    Guid InvalidActorId = Guid::Empty;
};

/// <summary>Collects physics actors and copies their installed collision triangles for a ground build.</summary>
/// <remarks>
/// Follows CollectPlanetGroundCollisionActors' thread, scene, streaming, query-volume and invalidation
/// requirements. Only BoxCollider and MeshCollider with loaded, currently installed triangle or convex
/// collision data are supported; any other actor fails the entire capture. By default whole intersecting
/// meshes are copied. If clipTriangleMeshes is enabled, PhysX selects only triangle-mesh faces touching
/// the padded query box; selected triangles are copied whole, and box and convex shapes remain whole.
/// Selection uses approximate physics queries, so choose sufficient margin for query, rasterization,
/// agent clearance and rounding. maxVertices and maxIndices bound the combined
/// output and each extraction before allocation. maxShapeHits bounds raw overlap hits. All limits must
/// be positive. Empty geometry can be returned when no shapes overlap; it is not proof of empty space.
/// Geometry readiness is certified only for the padded query volume, not the portions of copied meshes
/// outside it; consumers must not treat those exterior portions as a complete representation of the scene.
///
/// Vertices are float offsets from origin in world-axis orientation and indices form triangle triples.
/// The returned arrays own their contents and may be handed to workers without actor or asset pointers.
/// Float conversion and later rasterization introduce error; consumers must account for it. No path,
/// mesh building, stitching, solid-interior detection or automatic invalidation is performed. Output is
/// unchanged on any failure. Do not query or retain old geometry after any relevant change.
/// </remarks>
FLAXENGINE_API PlanetGroundGeometryCaptureReport CapturePlanetGroundCollisionGeometry(PhysicsScene* scene,
    const BoundingBox& bounds, const Vector3& origin, uint32 layerMask, int32 maxShapeHits,
    int32 maxVertices, int32 maxIndices, const Function<bool(const BoundingBox&)>& isGeometryReady,
    PlanetGroundCollisionGeometry& geometry, bool clipTriangleMeshes = false);
