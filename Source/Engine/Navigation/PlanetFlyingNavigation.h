// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Core/Collections/Array.h"
#include "Engine/Core/Collections/Dictionary.h"
#include "Engine/Core/Math/Int3.h"
#include <atomic>

/// <summary>Clearance classification for a flying navigation cell.</summary>
enum class PlanetFlyingCellState : uint8
{
    Clear,
    Blocked,
};

/// <summary>A completed classification for a cell in a fixed planetary navigation grid.</summary>
struct PlanetFlyingCell
{
    Int3 Coordinate = Int3(0, 0, 0);
    PlanetFlyingCellState State = PlanetFlyingCellState::Blocked;
};

enum class PlanetFlyingSnapshotResult : uint8
{
    Success,
    InvalidCell,
    DuplicateCell,
};

enum class PlanetFlyingPathResult : uint8
{
    Success,
    InvalidBudget,
    StartUnavailable,
    GoalUnavailable,
    StartBlocked,
    GoalBlocked,
    DataUnavailable,
    NoPath,
    BudgetExceeded,
    Cancelled,
};

/// <summary>A sparse snapshot of ready flying cells with six-connected A* queries.</summary>
/// <remarks>
/// The caller classifies a cell Clear only when its entire closed world-space box, expanded by the
/// ship's collision radius and any safety margin, is free of obstacles. Cells pending or lacking
/// geometry must be omitted, not marked Clear. All cells must use the same fixed grid and clearance;
/// separate ship sizes require separate snapshots. Query results contain cell coordinates including
/// start and goal. TryGetPlanetNavigationCellAtPosition and TryGetPlanetNavigationCellCenter map
/// between grid cells and world coordinates. A stream also provides snapshot-checked path conversion.
/// Travel through successive cell centers stays inside the union of clear cells;
/// arbitrary shortcuts and movement outside the cells require separate collision validation.
/// Reset and destruction must not overlap any queries. After Reset, concurrent const queries are safe
/// provided the caller keeps the snapshot alive and uses separate output arrays. The caller owns
/// scheduling, scene sampling, versioning, and cancellation; paths must be discarded when their
/// snapshot becomes stale due to geometry, streaming, grid, clearance, or planet movement changes.
/// </remarks>
class FLAXENGINE_API PlanetFlyingNavigation
{
public:
    /// <summary>Replaces all classifications; on failure the previous snapshot is unchanged.</summary>
    /// <param name="invalidIndex">The invalid input index on error, or -1 on success.</param>
    PlanetFlyingSnapshotResult Reset(const Array<PlanetFlyingCell>& cells, int32& invalidIndex);

    /// <summary>Finds a shortest six-connected path through known clear cells.</summary>
    /// <remarks>
    /// maxExpanded is the maximum number of expanded cells, and must be positive and no greater than
    /// MAX_int32 / 6. An absent endpoint reports unavailable; an exhausted search that touches missing
    /// cells reports DataUnavailable rather than NoPath. A successful route is shortest only within
    /// known clear cells; missing cells could contain a shorter route. Output is unchanged unless Success is returned.
    /// Temporary search memory scales with visited cells; the snapshot is never modified by queries.
    /// </remarks>
    PlanetFlyingPathResult FindPath(const Int3& start, const Int3& goal, int32 maxExpanded, Array<Int3>& path) const;

    /// <summary>Finds a path with cooperative cancellation checked during search and reconstruction.</summary>
    /// <remarks>The cancellation flag must remain alive during the call. Output is unchanged on cancellation.</remarks>
    PlanetFlyingPathResult FindPath(const Int3& start, const Int3& goal, int32 maxExpanded, Array<Int3>& path,
        const std::atomic<bool>* cancelled) const;

private:
    Dictionary<Int3, PlanetFlyingCellState> _cells;
};
