// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigationPlan.h"
#include "PlanetGroundNavigationRecastJobs.h"
#include <atomic>

enum class PlanetGroundRecastPrepareResult : uint8
{
    Ready,
    Pending,
    Failed,
};

enum class PlanetGroundRecastStreamResult : uint8
{
    Success,
    WrongThread,
    SceneBusy,
    InvalidConfiguration,
    PlanningFailed,
    PrepareFailed,
    SubmitFailed,
    BuildFailed,
    IdentifierExhausted,
};

enum class PlanetGroundRecastStreamInvalidationResult : uint8
{
    Success,
    WrongThread,
    NotConfigured,
    InvalidBounds,
};

struct PlanetGroundRecastStreamReport
{
    PlanetGroundRecastStreamResult Result = PlanetGroundRecastStreamResult::Success;
    PlanetGroundPlanReport Plan;
    PlanetGroundRecastBatchSubmitResult Submit = PlanetGroundRecastBatchSubmitResult::Submitted;
    PlanetGroundRecastBuildResult Build = PlanetGroundRecastBuildResult::Success;
    Int3 Coordinate = Int3(0, 0, 0);
    int32 InvalidIndex = -1;
    int32 TrackedCells = 0;
    int32 ReadyPatches = 0;
    int32 PendingCells = 0;
    bool BatchInFlight = false;
};

struct PlanetGroundRecastStreamPatch
{
    Int3 Coordinate = Int3(0, 0, 0);
    PlanetGroundRecastPatch Patch;
};

/// <summary>Immutable set of completed single-cell patch builds.</summary>
struct PlanetGroundRecastStreamSnapshot
{
    uint64 Generation = 0;
    Array<PlanetGroundRecastStreamPatch> Patches;
    /// <summary>Scheduling grid used to produce patch coordinates, not a guarantee of surface coverage.</summary>
    Vector3 GridOrigin = Vector3::Zero;
    double CellSize = 0.0;
};

/// <summary>Plans invoker cells and streams bounded batches of caller-prepared ground patches.</summary>
/// <remarks>
/// Except for NotifyUnboundedChange, methods and destruction are main-thread only. Use CollectPlanetNavigationInvokers to make a
/// value snapshot from the game-owned registry, then call Update at a safe scene synchronization point.
/// Prepare runs on the main thread for pending cells in generation range. It chooses the patch origin,
/// gravity frame, local bounds, agent settings and complete geometry (e.g. using
/// CapturePlanetGroundCollisionGeometry). It returns Pending while inputs are unavailable or Failed on
/// an error. It must not mutate this stream or change the scene, invokers or generation. A cell is only
/// a scheduling key: it can be buried or contain multiple levels, so the callback must arrange suitable
/// patch coverage and cannot assume the cell center is a surface anchor. The stream overrides request
/// Coordinate and Id. CapturePlanetGroundRecastGeometry can populate request.Geometry and its padded
/// DependencyBounds; its nested PendingGeometry result maps to Pending, while other failures must be
/// surfaced rather than submitted. PreparePlanetGroundRecastBuild combines frame creation and capture
/// for a caller-selected anchor and up vector. PreparePlanetGroundRadialRecastBuild can instead probe
/// a radial planet surface, provided the caller supplies the ray range, layer masks, and full-volume
/// readiness and handles missed or duplicate anchors. Builds run on workers after preparation and publish only completed patches.
///
/// The caller supplies a non-reused generation covering geometry and readiness changes not handled by
/// InvalidateBounds, and all scene, origin, gravity/frame and configuration changes. Advance it before
/// a global or otherwise untracked change and pass the
/// current value on every call, including GetSnapshot and IsCurrent. The stream automatically cancels
/// and discards prior work when it observes a new generation. It does not subscribe to scene events
/// itself; optional lifecycle and collider observers cover selected changes, with conservative fallback
/// to whole-stream invalidation. Snapshot users must reject stale results, discard paths already in use, and
/// validate entity generations and relevance. Do not query or retain old results after a change.
///
/// This stream does not create or certify seams, guarantee complete coverage, or perform collision-free
/// movement. DiscoverPlanetGroundRecastPortals proposes candidates for independent certification;
/// DiscoverPlanetGroundRecastApproximatePortals offers an explicitly unverified alternative requiring
/// physics-aware movement. FindPlanetGroundRecastRoute can use either set between patches.
/// The preparation callback must certify geometry completeness and usable
/// bounds, and consumers must follow the limitations of PlanetGroundRecastPatch. Planning scans all
/// tracked cells synchronously. maxStarts bounds preparation attempts per Update, including pending
/// attempts; attempts rotate through the plan so pending cells do not starve other candidates. The batch budget bounds copied
/// inputs and configured Recast work. Only one batch is outstanding. Destroy or reset cancels without
/// waiting; finish workers before navigation and job-system shutdown.
/// </remarks>
class FLAXENGINE_API PlanetGroundRecastStream
{
public:
    PlanetGroundRecastStream() = default;
    PlanetGroundRecastStream(const PlanetGroundRecastStream&) = delete;
    PlanetGroundRecastStream& operator=(const PlanetGroundRecastStream&) = delete;

    /// <summary>Discards tracked cells and configures the scheduling grid.</summary>
    /// <returns>False off the main thread or for an invalid grid; state is unchanged on failure.</returns>
    bool Reset(const Vector3& gridOrigin, double cellSize);

    /// <summary>Invalidates patch builds whose dependency bounds intersect changed world bounds.</summary>
    /// <remarks>
    /// Main thread only, before a geometry change. Include both old and new conservative physics bounds
    /// and all changed prefab colliders. DependencyBounds in each prepared request must contain the entire
    /// padded capture/readiness volume and every other spatial dependency; CapturePlanetGroundRecastGeometry
    /// returns its padded capture bounds for this purpose. Invalid or missing dependency bounds are treated
    /// as unknown and always invalidated. Pending worker results for affected cells are discarded. Any
    /// affected published patch invalidates the entire snapshot and all associated routes and portals;
    /// unaffected patches are republished on the next successful Update. This method does not observe
    /// scene changes. Do not Update between this notification and completion of the change.
    /// Invalid changedBounds invalidate all cells and snapshots, return InvalidBounds, and leave count
    /// unchanged. WrongThread and NotConfigured leave state and count unchanged.
    /// </remarks>
    PlanetGroundRecastStreamInvalidationResult InvalidateBounds(const BoundingBox& changedBounds, int32& count);

    /// <summary>Invalidates all tracked cells and cancels pending builds.</summary>
    /// <returns>False off the main thread; otherwise true.</returns>
    bool InvalidateAll();

    /// <summary>Marks an unbounded change from any thread, immediately rejecting current snapshots.</summary>
    /// <remarks>
    /// The caller must keep this stream alive until all notifications finish. The next main-thread
    /// Update invalidates all tracked work before planning. Do not Update during a scene mutation or
    /// physics simulation, and discard already accepted paths after any relevant change. This does not
    /// detect changes itself. A notification concurrent with Update leaves snapshots stale until a later
    /// Update consumes it; scene and preparation access must still obey their own threading rules.
    /// </remarks>
    void NotifyUnboundedChange();

    /// <summary>Temporarily rejects snapshots and updates during an external scene mutation.</summary>
    /// <remarks>
    /// Main thread only. Calls must be balanced, including when several observers share a stream.
    /// This does not invalidate data: report every relevant change separately. The stream must outlive
    /// the matching EndExternalChange. False means wrong thread, overflow, or an unmatched end.
    /// </remarks>
    bool BeginExternalChange();
    bool EndExternalChange();

    /// <summary>Plans, polls completed work and submits up to maxStarts pending builds.</summary>
    /// <remarks>
    /// maxStarts may be zero; prepare and positive planner and batch limits are still required.
    /// SceneBusy means an external-change gate is active; no work is polled or submitted.
    /// A successful call can have pending or in-flight cells. NoWalkableSurface is cached until the
    /// generation changes. Other build failures are reported and retried on a later update. A planning
    /// failure invalidates all published patches; preparation and submission failures preserve other
    /// ready patches. InvalidIndex in the report identifies the planner or failed batch request when
    /// applicable. A callback returning an unrecognized result is treated as Failed.
    /// </remarks>
    PlanetGroundRecastStreamReport Update(const Array<PlanetNavigationInvokerSnapshot>& invokers,
        uint64 generation, int32 maxPlanningWork, int64 maxRegionChecks, int32 maxStarts,
        const PlanetGroundRecastBatchBudget& batchBudget,
        const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)>& prepare);

    /// <summary>Gets the current immutable set, or null if not current or not yet published.</summary>
    std::shared_ptr<const PlanetGroundRecastStreamSnapshot> GetSnapshot(uint64 currentGeneration) const;

    /// <summary>Checks identity and generation immediately before using a result.</summary>
    bool IsCurrent(const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot, uint64 currentGeneration) const;

private:
    struct Entry
    {
        Int3 Coordinate = Int3(0, 0, 0);
        PlanetGroundRecastPatch Patch;
        uint64 BuildId = 0;
        BoundingBox DependencyBounds = BoundingBox(Vector3::One, Vector3::Zero);
        bool Ready = false;
        bool Finished = false;
        bool Building = false;
    };

    Vector3 _gridOrigin = Vector3::Zero;
    double _cellSize = 0.0;
    uint64 _generation = 0;
    uint64 _nextBuildId = 0;
    int32 _nextPrepareIndex = 0;
    bool _hasGeneration = false;
    bool _batchInFlight = false;
    bool _allInvalidated = true;
    int32 _externalChanges = 0;
    std::atomic<bool> _unboundedChange{ false };
    Array<Entry> _entries;
    std::shared_ptr<const PlanetGroundRecastStreamSnapshot> _snapshot;
    PlanetGroundRecastBuildJobs _jobs;
};
