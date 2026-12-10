// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetNavigationInvoker.h"
#include "Engine/Core/Math/BoundingBox.h"

/// <summary>The kind of navigation represented by a candidate region.</summary>
enum class PlanetNavigationRegionType : uint8
{
    Ground,
    Flying,
};

/// <summary>A world-space candidate region supplied by a navigation backend.</summary>
struct PlanetNavigationRegion
{
    BoundingBox Bounds = BoundingBox(Vector3(1.0f), Vector3(0.0f));
    PlanetNavigationRegionType Type = PlanetNavigationRegionType::Ground;
    /// <summary>Whether this region already has data or an outstanding build.</summary>
    bool Existing = false;
};

/// <summary>Desired action for one candidate region.</summary>
enum class PlanetNavigationRegionAction : uint8
{
    Ignore,
    Generate,
    Retain,
    Remove,
};

/// <summary>Result of planning region actions.</summary>
enum class PlanetNavigationRegionResult : uint8
{
    Success,
    InvalidInvoker,
    InvalidRegion,
};

/// <summary>Plans actions for candidate regions against the union of enabled invoker ranges.</summary>
/// <remarks>
/// Regions intersecting a generation sphere are generated if not already present. Existing regions
/// intersecting a matching removal sphere are retained; other existing regions are removed. A region
/// not yet present is ignored outside the generation spheres, even if inside a removal sphere.
/// Touching the sphere counts as intersection. Output actions follow the input region order.
/// The backend supplies candidate bounds, including all existing regions and all potential new regions
/// intersecting the generation spheres. It owns identity, spatial indexing, build state, invalidation,
/// and application of the actions. Existing must include queued and in-progress builds. This routine
/// only plans; it neither builds navigation nor tracks changes. Inputs must remain unchanged during
/// the call. On error actions is unchanged, and invalidIndex identifies the invalid invoker or region;
/// on success invalidIndex is unchanged. Complexity is O(invokers * regions).
/// </remarks>
FLAXENGINE_API PlanetNavigationRegionResult PlanPlanetNavigationRegions(
    const Array<PlanetNavigationInvokerSnapshot>& invokers, const Array<PlanetNavigationRegion>& regions,
    Array<PlanetNavigationRegionAction>& actions, int32& invalidIndex);

/// <summary>Stable cell identity within one fixed grid and navigation mode.</summary>
struct PlanetNavigationCellKey
{
    Int3 Coordinate = Int3(0, 0, 0);
    PlanetNavigationRegionType Type = PlanetNavigationRegionType::Ground;

    bool operator==(const PlanetNavigationCellKey& other) const
    {
        return Coordinate == other.Coordinate && Type == other.Type;
    }

    friend uint32 GetHash(const PlanetNavigationCellKey& key)
    {
        return (GetHash(key.Coordinate) * 16777619u) ^ (uint32)key.Type;
    }
};

/// <summary>A cell and the corresponding input for PlanPlanetNavigationRegions.</summary>
struct PlanetNavigationCell
{
    PlanetNavigationCellKey Key;
    PlanetNavigationRegion Region;
};

/// <summary>Computes a cell's closed world-space bounds for the given fixed grid.</summary>
/// <returns>False for invalid grid parameters or bounds that cannot be represented; bounds is unchanged on failure.</returns>
FLAXENGINE_API bool TryGetPlanetNavigationCellBounds(const Vector3& origin, double cellSize, const Int3& coordinate, BoundingBox& bounds);

/// <summary>Maps a world position to a grid cell, using lower-inclusive, upper-exclusive represented bounds.</summary>
/// <remarks>
/// A point on a shared face belongs to the cell on its positive side. Classification uses closed
/// boxes, but this ownership rule makes endpoint selection deterministic. The cell must have finite,
/// representable nonzero bounds and an int32 coordinate. Very large origins, small cells, and rounding
/// may make a position unrepresentable or ambiguous; such cases return false. This checks only grid
/// geometry, not whether the cell has navigation data or is clear. Output is unchanged on failure.
/// </remarks>
FLAXENGINE_API bool TryGetPlanetNavigationCellAtPosition(const Vector3& origin, double cellSize, const Vector3& position, Int3& coordinate);

/// <summary>Gets a representable world-space point strictly inside a cell.</summary>
/// <remarks>
/// The returned midpoint is based on the represented cell bounds and maps back to coordinate. Returns
/// false if bounds, an interior point, or its mapping cannot be represented. Output is unchanged on failure.
/// </remarks>
FLAXENGINE_API bool TryGetPlanetNavigationCellCenter(const Vector3& origin, double cellSize, const Int3& coordinate, Vector3& center);

/// <summary>Result of enumerating grid candidates.</summary>
enum class PlanetNavigationCellResult : uint8
{
    Success,
    InvalidGrid,
    InvalidInvoker,
    InvalidExistingCell,
    CoordinateOutOfRange,
    WorkLimitExceeded,
};

/// <summary>Enumerates a fixed world-space grid intersecting invoker generation spheres.</summary>
/// <remarks>
/// existingCells must contain every ready, queued, or building cell, without duplicate keys. Those
/// cells are included even when outside every invoker. New cells are emitted separately per requested
/// mode and overlapping invokers are deduplicated. Bounds are closed, so boundary-touching cells are
/// included. The caller must keep origin and cellSize unchanged for the lifetime of existing keys,
/// and explicitly discard/rebuild data if the grid or planet transform changes. Existing cells are
/// returned first, in input order; new cells follow in unspecified order. maxWork bounds the number
/// of existing keys plus grid-coordinate visits, including duplicates and cells outside the spheres.
/// Each visit may emit two cells. A work-limit error returns no partial result: increase cell size or
/// budget, reduce invoker ranges, or partition work in the caller. This is a uniform grid, not an
/// octree or navmesh builder. Inputs must not change during the call. On error cells is unchanged;
/// invalidIndex identifies the invoker for invalid-invoker, coordinate-range, or invoker work-limit
/// failures and the existing cell for invalid-existing-cell failures; otherwise it is -1.
/// On success invalidIndex is -1. This function can run on a worker with caller-owned snapshots.
/// </remarks>
FLAXENGINE_API PlanetNavigationCellResult CollectPlanetNavigationCells(
    const Vector3& origin, double cellSize, int32 maxWork,
    const Array<PlanetNavigationInvokerSnapshot>& invokers, const Array<PlanetNavigationCellKey>& existingCells,
    Array<PlanetNavigationCell>& cells, int32& invalidIndex);

/// <summary>Computes radial up at a world-space sample, opposite to gravity towards planetCenter.</summary>
/// <returns>False for non-finite inputs, coincident points, or an unrepresentable difference; up is unchanged on failure.</returns>
FLAXENGINE_API bool TryGetPlanetNavigationUp(const Vector3& planetCenter, const Vector3& position, Vector3& up);
