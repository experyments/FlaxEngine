// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetFlyingNavigationBuilder.h"
#include "PlanetNavigationRegions.h"
#include "Engine/Core/Delegate.h"
#include <memory>

enum class PlanetFlyingStreamResult : uint8
{
    Success,
    WrongThread,
    InvalidConfiguration,
    PlanningFailed,
    ClassificationFailed,
    SnapshotFailed,
};

enum class PlanetFlyingInvalidationResult : uint8
{
    Success,
    WrongThread,
    InvalidBounds,
    NotConfigured,
};

enum class PlanetFlyingWorldResult : uint8
{
    Success,
    WrongThread,
    NotConfigured,
    InvalidPosition,
    StaleSnapshot,
    EmptyPath,
    InvalidCell,
};

/// <summary>Detailed outcome and progress of one stream update.</summary>
struct PlanetFlyingStreamUpdate
{
    PlanetFlyingStreamResult Result = PlanetFlyingStreamResult::Success;
    PlanetNavigationCellResult PlanningResult = PlanetNavigationCellResult::Success;
    PlanetNavigationRegionResult RegionResult = PlanetNavigationRegionResult::Success;
    PlanetFlyingBuildResult BuildResult = PlanetFlyingBuildResult::Success;
    PlanetFlyingSnapshotResult SnapshotResult = PlanetFlyingSnapshotResult::Success;
    int32 InvalidIndex = -1;
    int32 TrackedCells = 0;
    int32 ReadyCells = 0;
    int32 PendingCells = 0;
};

/// <summary>Streams collision-classified flying cells around invoker snapshots.</summary>
/// <remarks>
/// All methods, including snapshot acquisition and IsCurrent, are main-thread only. A copy of the
/// returned shared pointer may be handed to workers; query it without mutation and check IsCurrent
/// on the main thread before accepting a result. Before scene geometry or readiness changes, use
/// InvalidateBounds with conservative world bounds of all changed geometry, or InvalidateAll when
/// those bounds are unknown. For movement, include both old and new bounds. Use InvalidateAll for
/// physics scene, its origin, or planet transform changes. Discard paths already in use as well as pending results
/// when invalidated. Call Reset before changing grid, clearance, or layers.
/// Publishing any changed set of ready cells also makes earlier snapshots non-current, including when
/// cells are only added. The caller must handle and resubmit results rejected as stale.
/// The readiness callback must certify that all geometry in the actual padded physics query box is
/// present and that it is not an inaccessible solid interior. Use TryGetPlanetFlyingQueryBounds with
/// the scene's current origin to obtain this box. See ClassifyPlanetFlyingCells for limitations.
/// Callback must not mutate this stream, the physics scene, or the input. This class does not own
/// the registry, scene, colliders, or jobs and does not provide avoidance or automatic notifications.
/// Planning and snapshot publication scan tracked cells synchronously; only physics sample count is
/// limited per update. CollectPlanetNavigationCells also enforces its separate planning-work limit.
/// </remarks>
class FLAXENGINE_API PlanetFlyingNavigationStream
{
public:
    PlanetFlyingNavigationStream() = default;
    PlanetFlyingNavigationStream(const PlanetFlyingNavigationStream&) = delete;
    PlanetFlyingNavigationStream& operator=(const PlanetFlyingNavigationStream&) = delete;

    /// <summary>Replaces configuration and discards all cells and previously published snapshots.</summary>
    /// <returns>False for invalid configuration or a call off the main thread; state is unchanged on failure.</returns>
    bool Reset(const Vector3& gridOrigin, double cellSize, double clearance, uint32 layerMask);

    /// <summary>Marks all classifications unknown and invalidates published snapshots.</summary>
    /// <returns>False off the main thread; state is unchanged on failure.</returns>
    bool InvalidateAll();

    /// <summary>Invalidates ready cells whose physics query boxes touch the changed world bounds.</summary>
    /// <remarks>
    /// Supply conservative bounds before each change, including old and new bounds for movement and
    /// every collider in a prefab, including conservative physics-representation rounding. Touching
    /// counts as overlap. Already-pending cells need no action.
    /// Do not call Update between invalidation and completing the corresponding scene change.
    /// Affected ready cells become pending; other classifications are preserved. If any ready cell
    /// is affected, the current snapshot becomes unavailable until the next successful Update and
    /// every previously acquired snapshot is stale. If none are affected the snapshot is unchanged.
    /// This scans all tracked cells synchronously. Invalid bounds invalidate all classifications and
    /// leave invalidated unchanged. Off-thread calls leave state unchanged: retry on the main thread
    /// before making the change. If not configured, state and invalidated are unchanged.
    /// </remarks>
    PlanetFlyingInvalidationResult InvalidateBounds(const BoundingBox& changedBounds, int32& invalidated);

    /// <summary>Plans invoker ranges and samples at most maxSamples ready pending cells.</summary>
    /// <remarks>
    /// maxSamples may be zero. isGeometryReady is required even with a zero sample budget and is
    /// called on the main thread for each retained cell using its unexpanded bounds and clearance.
    /// Disabled and ground-only invokers are ignored. On any main-thread failure all classifications
    /// and published snapshots are invalidated; inspect the detailed result and retry. A successful
    /// update may still have pending cells; these are absent from the published snapshot. Work is
    /// retried on later calls only within a generation range. isGeometryReady returning false
    /// invalidates a previously ready cell. Planning failure indices refer to the flying-enabled
    /// invokers after filtering, to the internal existing-cell list, or to the candidate list depending
    /// on the stage; classification failure indices refer to that update's sample batch. The detailed
    /// stage status identifies the cause.
    /// </remarks>
    PlanetFlyingStreamUpdate Update(PhysicsScene* scene, const Array<PlanetNavigationInvokerSnapshot>& invokers,
        int32 maxPlanningWork, int32 maxSamples, const Function<bool(const BoundingBox&, double)>& isGeometryReady);

    /// <summary>Gets the current snapshot, or null before a successful update or after invalidation.</summary>
    std::shared_ptr<const PlanetFlyingNavigation> GetSnapshot() const;

    /// <summary>Whether a non-null snapshot is still the current published version.</summary>
    bool IsCurrent(const std::shared_ptr<const PlanetFlyingNavigation>& snapshot) const;

    /// <summary>Maps a world position to a cell in this stream's configured grid.</summary>
    /// <remarks>Does not check that navigation exists or is clear. On failure coordinate is unchanged.</remarks>
    PlanetFlyingWorldResult GetCellAtPosition(const Vector3& position, Int3& coordinate) const;

    /// <summary>Converts a successful cell path into world-space cell centers.</summary>
    /// <remarks>
    /// Pass the exact snapshot returned with the successful path; stale or null snapshots are rejected.
    /// The caller must pass an unmodified successful path from that snapshot. This does not verify its
    /// classifications or adjacency. Output is unchanged on failure; invalidIndex is -1 except when
    /// a cell cannot be represented, in which case it identifies that cell; off-thread calls leave it
    /// unchanged. Recheck IsCurrent before following the path. Movement between consecutive centers
    /// stays in the corresponding clear cells;
    /// arbitrary shortcuts, or motion outside them, need separate collision validation. Endpoint movement
    /// should stay within the clear endpoint cells and must use the same clearance as the stream.
    /// </remarks>
    PlanetFlyingWorldResult GetPathCenters(const std::shared_ptr<const PlanetFlyingNavigation>& snapshot,
        const Array<Int3>& cells, Array<Vector3>& centers, int32& invalidIndex) const;

private:
    struct Entry
    {
        Int3 Coordinate;
        BoundingBox Bounds;
        BoundingBox QueryBounds = BoundingBox(Vector3::Zero);
        PlanetFlyingCellState State = PlanetFlyingCellState::Blocked;
        bool Ready = false;
    };

    Vector3 _gridOrigin = Vector3::Zero;
    double _cellSize = 0.0;
    double _clearance = 0.0;
    uint32 _layerMask = 0;
    PhysicsScene* _scene = nullptr;
    Array<Entry> _entries;
    std::shared_ptr<const PlanetFlyingNavigation> _snapshot;
};
