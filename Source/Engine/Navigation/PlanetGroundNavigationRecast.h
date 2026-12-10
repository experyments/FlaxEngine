// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigationBuilder.h"
#include "PlanetGroundNavigationGeometry.h"
#include <atomic>
#include <memory>

/// <summary>Local gravity-frame voxel bounds and agent/build limits for one ground patch.</summary>
struct PlanetGroundRecastSettings
{
    /// <summary>Minimum local coordinates; local X is Right, Y is Up, Z is minus Forward.</summary>
    Float3 Minimum = Float3::Zero;
    int32 Width = 0;
    int32 Depth = 0;
    int32 HeightVoxels = 0;
    float CellSize = 0.0f;
    float CellHeight = 0.0f;
    float AgentRadius = 0.0f;
    float AgentHeight = 0.0f;
    float MaxClimb = 0.0f;
    float MaxSlopeDegrees = 0.0f;
    int32 MaxCells = 0;
    int32 MaxVertices = 0;
    int32 MaxTriangles = 0;
    int64 MaxRasterWork = 0;
};

enum class PlanetGroundRecastCaptureResult : uint8
{
    Success,
    InvalidBounds,
    CaptureFailed,
};

struct PlanetGroundRecastCaptureReport
{
    PlanetGroundRecastCaptureResult Result = PlanetGroundRecastCaptureResult::Success;
    PlanetGroundGeometryCaptureReport Geometry;
};

/// <summary>Computes a world-axis box containing a Recast patch's local voxel volume.</summary>
/// <remarks>
/// Local axes match PlanetGroundRecastPatch: Right, Up and -Forward. margin is a finite nonnegative
/// world-space expansion on every axis. Bounds use the inverse frame (not an assumed exact transpose),
/// include conservative floating-point arithmetic expansion, and are unchanged on failure. This only
/// validates the frame, voxel dimensions and bounds needed for this calculation, not every build setting.
/// Callers must choose an additional margin for geometry capture and rasterization precision, agent
/// clearance, collision rounding, and any border they require. A valid box does not certify readiness,
/// scene completeness, a surface anchor, traversability, or coverage of a scheduling cell.
/// </remarks>
FLAXENGINE_API bool TryGetPlanetGroundRecastCaptureBounds(const Vector3& origin,
    const PlanetGroundPatchFrame& frame, const PlanetGroundRecastSettings& settings, double margin,
    BoundingBox& bounds);

/// <summary>Captures installed collision triangles for a gravity-aligned Recast volume.</summary>
/// <remarks>
/// Main thread only and subject to CapturePlanetGroundCollisionGeometry's scene, geometry readiness,
/// collider support, and invalidation requirements. The readiness callback receives the padded physics
/// query bounds. The caller must choose a conservative margin and layer mask, certify all scene and
/// streaming geometry within the required volume, and prevent changes during capture. The function
/// neither selects a patch nor detects scene changes. On any failure both outputs remain unchanged;
/// on success bounds is the conservatively padded physics query box and geometry owns its triangles.
/// clipTriangleMeshes opts into approximate per-face selection within that box; the margin must also
/// cover triangle-selection rounding and all geometry needed by Recast. The default copies whole meshes.
/// </remarks>
FLAXENGINE_API PlanetGroundRecastCaptureReport CapturePlanetGroundRecastGeometry(PhysicsScene* scene,
    const Vector3& origin, const PlanetGroundPatchFrame& frame, const PlanetGroundRecastSettings& settings,
    double margin, uint32 layerMask, int32 maxShapeHits, int32 maxVertices, int32 maxIndices,
    const Function<bool(const BoundingBox&)>& isGeometryReady, BoundingBox& bounds,
    PlanetGroundCollisionGeometry& geometry, bool clipTriangleMeshes = false);

enum class PlanetGroundRecastBuildResult : uint8
{
    Success,
    Unsupported,
    InvalidConfiguration,
    InvalidGeometry,
    WorkLimitExceeded,
    TooManyLayers,
    NoWalkableSurface,
    RecastFailed,
    DetourFailed,
    Cancelled,
};

enum class PlanetGroundRecastPathResult : uint8
{
    Success,
    PatchUnavailable,
    InvalidInput,
    StartNotFound,
    GoalNotFound,
    NoPath,
    BudgetExceeded,
    QueryFailed,
};

enum class PlanetGroundRecastProjectionResult : uint8
{
    Success,
    PatchUnavailable,
    InvalidInput,
    OutsideBounds,
    NotFound,
    QueryFailed,
};

/// <summary>A reusable immutable Detour mesh for one gravity-aligned ground patch.</summary>
/// <remarks>
/// Build consumes the owned world-axis offsets from CapturePlanetGroundCollisionGeometry, and a frame
/// from CreatePlanetGroundProbePatch. Its origin is geometry.Origin; Recast X/Y/Z are frame.Right,
/// frame.Up, and -frame.Forward. Gravity is fixed to frame.Up throughout the patch, so the caller must
/// limit patch size and account for gravity variation and curvature. Recast voxelization, slope,
/// erosion, ledge and clearance filters are approximations, not a proof of collision-free movement.
/// Surfaces without voxelized agent headroom inside the upper patch boundary are excluded.
/// Capture must include all geometry in the entire patch and relevant margin, and the caller must
/// validate agent dimensions, dynamic obstacles, steering, endpoint transitions and approximation error.
///
/// This builds one patch only; PlanetGroundRecastStream can schedule patches from invoker snapshots,
/// and FindPlanetGroundRecastRoute can use separately certified or explicitly approximate cross-patch
/// portals. Approximate portals require physics-aware movement and may be incorrect. These APIs do not
/// observe scene changes. Invalidate this patch and all paths when source geometry, readiness,
/// planet frame, origin or agent settings change. It may be built or queried on a worker with immutable
/// inputs and separate outputs. Copies share an immutable mesh; concurrent const queries are safe.
/// Build, assignment and destruction must not overlap operations on the same object. Keep a copy alive
/// for each worker and use caller-owned generation checks before accepting results. Build and query only
/// after navigation service initialization, and release all patches and finish workers before shutdown;
/// Recast/Detour allocator callbacks must not change while their allocations are alive.
/// </remarks>
class FLAXENGINE_API PlanetGroundRecastPatch
{
public:
    /// <summary>Builds a single-patch mesh; a failure leaves the previous mesh unchanged.</summary>
    /// <remarks>
    /// The caller must guarantee geometry completeness for the patch volume. Input counts, voxel cells,
    /// and conservative triangle bounding-box raster work are limited by the settings; MaxRasterWork
    /// must not exceed 0xffffff to bound possible compact spans. Detour's BV tree also limits each patch
    /// extent to approximately 65530 cell sizes. Recast phases may still perform more work than those
    /// counts. Large meshes intersecting a patch may exceed these limits even when only a
    /// small part is used. Cancellation is cooperative between phases and during triangle rasterization,
    /// not inside Recast's other operations. The cancellation flag must outlive the call.
    /// </remarks>
    PlanetGroundRecastBuildResult Build(const PlanetGroundCollisionGeometry& geometry,
        const PlanetGroundPatchFrame& frame, const PlanetGroundRecastSettings& settings,
        const std::atomic<bool>* cancelled = nullptr);

    /// <summary>Finds a complete polygon-corridor route and returns world-space surface waypoints.</summary>
    /// <remarks>
    /// start and goal must lie within the patch's local voxel bounds. nearestExtents is a positive local
    /// X/Y/Z search half-size no greater than the corresponding patch dimension. Nearest-poly lookup is
    /// geometric: it can select the wrong floor or cross a wall, so caller validates both transitions.
    /// maxSearchNodes is in [4,65535]; maxPolygons and maxPoints are positive. Exhausted node, polygon or
    /// waypoint budgets return BudgetExceeded; Detour can report a waypoint buffer filled exactly to
    /// capacity as exhausted. Disconnected or partial paths return NoPath. Output is
    /// unchanged on failure. Waypoints follow polygon crossings but are not a physical collision check
    /// or a guarantee of surface height along every segment. This call allocates an independent Detour
    /// query and buffers; bound concurrent calls and reuse results when many agents share a goal.
    /// </remarks>
    PlanetGroundRecastPathResult FindPath(const Vector3& start, const Vector3& goal,
        const Float3& nearestExtents, int32 maxSearchNodes, int32 maxPolygons, int32 maxPoints,
        Array<Vector3>& points) const;

    /// <summary>Returns a conservative world-axis box for this patch's voxel volume.</summary>
    /// <returns>False for an unavailable patch or unrepresentable bounds; output is unchanged.</returns>
    bool TryGetSearchBounds(BoundingBox& bounds) const;

    /// <summary>Projects a point to the nearest polygon using the same lookup as FindPath.</summary>
    /// <remarks>
    /// The point must lie in the patch voxel volume and nearestExtents must fit the patch dimensions.
    /// A successful projection does not prove a safe physical transition or identify the correct floor.
    /// Output is unchanged on failure. May run on a worker with immutable inputs and separate output.
    /// </remarks>
    PlanetGroundRecastProjectionResult ProjectPoint(const Vector3& point, const Float3& nearestExtents,
        Vector3& projected) const;

private:
    struct Data;
    std::shared_ptr<const Data> _data;
};
