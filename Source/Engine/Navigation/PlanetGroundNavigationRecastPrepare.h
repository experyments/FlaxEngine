// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigationRecastStream.h"

enum class PlanetGroundRecastPrepareError : uint8
{
    None,
    WrongThread,
    InvalidUp,
    InvalidLimits,
    CaptureFailed,
};

struct PlanetGroundRecastPrepareReport
{
    PlanetGroundRecastPrepareResult Result = PlanetGroundRecastPrepareResult::Failed;
    PlanetGroundRecastPrepareError Error = PlanetGroundRecastPrepareError::None;
    PlanetGroundRecastCaptureReport Capture;
};

/// <summary>Prepares one gravity-aligned stream build from a caller-selected world anchor.</summary>
/// <remarks>
/// Main thread only, outside physics simulation, with no concurrent scene or input changes. anchor
/// is the Recast local origin, not automatically a surface point. up is opposite local gravity and
/// can be any finite nonzero vector. settings.Minimum and dimensions are relative to that origin in
/// Right, Up, -Forward axes. Choose them for complete surface coverage, clearance, patch overlap and
/// gravity variation; an invoker scheduling cell or its center is not proof of suitable coverage.
///
/// This builds the frame, captures installed geometry, and fills request.Settings, Frame, Geometry and
/// DependencyBounds. The stream may use report.Result directly as its preparation callback result;
/// retain and surface Error and Capture when Failed. Pending means only geometry-readiness callback
/// reported incomplete. request, including its Coordinate and Id, is unchanged on Pending or Failed;
/// on Ready Coordinate and Id are preserved. DependencyBounds covers the padded geometry query only.
/// If anchor selection or other inputs have spatial dependencies outside it, expand the bounds before
/// submission or track those changes with the caller's global generation.
///
/// Capture uses settings.MaxVertices and MaxTriangles (times three) as limits; those and maxShapeHits
/// must be positive and the index limit representable in int32. Other build settings are checked by
/// the Recast worker. The caller must certify readiness, choose a conservative margin and layer mask,
/// observe all relevant changes and obey the geometry capture and stream contracts. This neither
/// selects anchors, generates portals nor proves continuous or collision-free traversal.
/// clipTriangleMeshes opts into bounded per-face selection; use a margin sufficient for physics
/// query rounding and all Recast dependencies. The default preserves whole-mesh capture.
/// </remarks>
FLAXENGINE_API PlanetGroundRecastPrepareReport PreparePlanetGroundRecastBuild(PhysicsScene* scene,
    const Vector3& anchor, const Vector3& up, const PlanetGroundRecastSettings& settings, double margin,
    uint32 layerMask, int32 maxShapeHits, const Function<bool(const BoundingBox&)>& isGeometryReady,
    PlanetGroundRecastBuildRequest& request, bool clipTriangleMeshes = false);

enum class PlanetGroundRadialPrepareError : uint8
{
    None,
    WrongThread,
    InvalidScene,
    InvalidConfiguration,
    InvalidProbeBounds,
    ProbeFailed,
    NoGround,
    GroundTooSteep,
    CaptureFailed,
};

struct PlanetGroundRadialPrepareReport
{
    PlanetGroundRecastPrepareResult Result = PlanetGroundRecastPrepareResult::Failed;
    PlanetGroundRadialPrepareError Error = PlanetGroundRadialPrepareError::None;
    PlanetGroundBuildResult Probe = PlanetGroundBuildResult::Success;
    PlanetGroundRecastPrepareReport Capture;
};

/// <summary>Probes a radial planet surface and prepares a gravity-aligned ground build at the hit.</summary>
/// <remarks>
/// Main thread only, outside simulation, with no concurrent changes. directionPosition selects the
/// ray direction from planetCenter; it need not be on the surface. The ray starts at outerRadius and
/// ends near innerRadius. Both must be positive, finite, and enclose the intended surface. The caller
/// must ensure the start is outside all queried shapes and groundLayerMask selects the intended planet
/// support rather than a nearer prefab, overhang or another planet. minUpDot is the minimum accepted
/// radial slope dot product in [0,1]. A miss or steep hit fails explicitly, not as empty coverage.
///
/// isGeometryReady must certify every relevant loaded and installed collider, including quad-sphere
/// collision patches and spawned prefabs, throughout each bounds passed to it. Directional
/// QuadSphereActor::IsGroundReady alone is not a volume-readiness certificate. The callback first
/// receives the padded radial probe bounds, then the capture bounds. Pending leaves request unchanged.
/// On Ready, DependencyBounds encloses both volumes so localized invalidation also covers the anchor
/// selection. Observe readiness and geometry changes in both volumes, or advance the stream generation.
///
/// The returned anchor and up use the nearest radial hit. A single ray is not proof that the scheduling
/// cell is covered, that all floors are represented, that another ray would hit the same surface, or
/// that the patch is traversable. Choose scheduling, overlap, radius, settings, masks and margins for
/// the planet and agent; handle misses and duplicate anchors deliberately. Other contracts of
/// PreparePlanetGroundRecastBuild apply, including clipped-mesh selection when explicitly enabled.
/// </remarks>
FLAXENGINE_API PlanetGroundRadialPrepareReport PreparePlanetGroundRadialRecastBuild(PhysicsScene* scene,
    const Vector3& planetCenter, const Vector3& directionPosition, double outerRadius, double innerRadius,
    double minUpDot, uint32 groundLayerMask, const PlanetGroundRecastSettings& settings, double margin,
    uint32 layerMask, int32 maxShapeHits, const Function<bool(const BoundingBox&)>& isGeometryReady,
    PlanetGroundRecastBuildRequest& request, bool clipTriangleMeshes = false);
