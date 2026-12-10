// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetNavigationRegions.h"

/// <summary>One scheduling cell and its desired ground-patch action.</summary>
struct PlanetGroundPatchPlan
{
    Int3 Coordinate = Int3(0, 0, 0);
    BoundingBox Bounds = BoundingBox(Vector3::Zero);
    PlanetNavigationRegionAction Action = PlanetNavigationRegionAction::Ignore;
    /// <summary>Whether this cell intersects at least one ground generation sphere.</summary>
    bool InGenerationRange = false;
};

enum class PlanetGroundPlanResult : uint8
{
    Success,
    InvalidConfiguration,
    CollectionFailed,
    RegionWorkLimitExceeded,
    RegionPlanningFailed,
};

/// <summary>Detailed outcome of planning invoker-driven ground scheduling cells.</summary>
struct PlanetGroundPlanReport
{
    PlanetGroundPlanResult Result = PlanetGroundPlanResult::Success;
    PlanetNavigationCellResult CellResult = PlanetNavigationCellResult::Success;
    PlanetNavigationRegionResult RegionResult = PlanetNavigationRegionResult::Success;
    int32 InvalidIndex = -1;
};

/// <summary>Plans ground scheduling cells from value-only invoker snapshots.</summary>
/// <remarks>
/// Invokers may come from CollectPlanetNavigationInvokers on the game-owned registry. The caller
/// supplies every existing, queued or building ground cell by coordinate, without
/// duplicates. gridOrigin and cellSize must remain fixed for those identities. Existing cells are
/// returned first in input order; newly discovered cells follow in unspecified order. Overlapping
/// enabled ground invokers are deduplicated by cell; flying-only and disabled invokers are ignored. Generate
/// indicates a new cell in generation range; Retain preserves an existing cell inside a removal
/// range, and Remove identifies an existing cell outside all removal ranges. InGenerationRange is
/// also reported for retained cells so pending work is not started in the hysteresis band.
///
/// maxPlanningWork bounds the existing keys and 3D grid-coordinate visits as in
/// CollectPlanetNavigationCells. maxRegionChecks is positive and bounds the worst-case number of
/// invoker-region intersection tests for the two action passes. Planning also scans invokers and
/// candidates and uses memory proportional to them; this is a fixed 3D uniform grid, not an octree.
/// On error plans is unchanged. For collection failures, InvalidIndex refers to the original input
/// invoker or existing coordinate according to CellResult; for region failures it refers to the
/// original input invoker or the candidate according to RegionResult. Global failures use -1.
/// Inputs must not change during the call. Safe to run on a worker with independent outputs.
///
/// These cells are scheduling volumes, not surface patches, probe anchors, geometry-readiness bounds,
/// or proof of coverage. A cell can be inside terrain or contain multiple levels. The caller must
/// select suitable outside-geometry ray anchors, generate and certify patches, avoid gaps and handle
/// overlapping patches. This function performs no physics, publication, stitching, automatic scene
/// notifications, or traversal certification. Invalidate retained data on relevant scene, origin,
/// planet or configuration changes and discard paths derived from it before applying new data.
/// </remarks>
FLAXENGINE_API PlanetGroundPlanReport PlanPlanetGroundNavigationPatches(const Vector3& gridOrigin,
    double cellSize, int32 maxPlanningWork, int64 maxRegionChecks,
    const Array<PlanetNavigationInvokerSnapshot>& invokers, const Array<Int3>& existingCoordinates,
    Array<PlanetGroundPatchPlan>& plans);
