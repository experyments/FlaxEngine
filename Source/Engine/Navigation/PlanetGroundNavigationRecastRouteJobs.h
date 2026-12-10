// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigationRecastRoute.h"

/// <summary>A value-only route request. Id is a caller-owned correlation token.</summary>
struct PlanetGroundRecastRouteRequest
{
    uint64 Id = 0;
    Int3 StartPatch = Int3(0, 0, 0);
    Vector3 Start = Vector3::Zero;
    Int3 GoalPatch = Int3(0, 0, 0);
    Vector3 Goal = Vector3::Zero;
    /// <summary>Find endpoint patches from the positions rather than using StartPatch and GoalPatch.</summary>
    bool SelectPatchesFromPosition = false;
    /// <summary>Finite nonnegative maximum distance from each endpoint to its selected surface; used only for automatic selection.</summary>
    double MaxEndpointProjectionDistance = 0.0;
};

struct PlanetGroundRecastRouteResponse
{
    uint64 Id = 0;
    PlanetGroundRecastRouteResult Result = PlanetGroundRecastRouteResult::InvalidInput;
    Array<Vector3> Points;
};

/// <summary>Aggregate upper bounds for one route batch, not execution-time or byte guarantees.</summary>
struct PlanetGroundRecastRouteBatchLimits
{
    int32 MaxWorkers = 0;
    int64 MaxSnapshotPatchVisits = 0;
    int64 MaxPortalStates = 0;
    int64 MaxStateVisits = 0;
    int64 MaxLocalQueries = 0;
    int64 MaxSearchNodeVisits = 0;
    int64 MaxBufferElements = 0;
};

enum class PlanetGroundRecastRouteSubmitResult : uint8
{
    Submitted,
    WrongThread,
    Busy,
    StaleSnapshot,
    InvalidCount,
    InvalidBudget,
    WorkLimitExceeded,
};

enum class PlanetGroundRecastRouteCancelResult : uint8
{
    Success,
    WrongThread,
    NoBatch,
};

enum class PlanetGroundRecastRouteTakeResult : uint8
{
    Ready,
    Pending,
    Stale,
    Cancelled,
    NoBatch,
    WrongThread,
};

/// <summary>Runs cross-patch Recast routes in a bounded group of worker jobs.</summary>
/// <remarks>
/// All methods and destruction are main-thread only. Requests are copied once. Submit indexes the
/// snapshot and copies/validates portals once on the main thread; workers share this immutable index
/// and snapshot and never access the registry, actors, or physics.
/// The caller either certifies portals for this snapshot, agent and geometry, or explicitly chooses
/// approximate portals and validates movement against physics. See FindPlanetGroundRecastRoute and
/// DiscoverPlanetGroundRecastApproximatePortals. Paths may need endpoint, steering and collision validation.
/// Requests can opt into bounded endpoint patch selection on workers. It tries the position's scheduling
/// cell first, then its 26 neighbors, and picks the first patch with a projection within the requested
/// distance. This does not search the whole snapshot, choose the correct floor, or retry alternative
/// patches when a route fails. Radially anchored patches may not cover their scheduling cells. Prefer
/// explicit patch keys when known and validate endpoint transitions against the game world. A missing
/// candidate returns PatchUnavailable; invalid grid coordinates or projection settings return InvalidInput.
///
/// Supply the same live stream and its non-reused current generation to Submit and TryTake. Submit
/// accepts only the stream's current snapshot. A snapshot replacement or generation mismatch makes
/// the batch permanently stale; only a Ready batch returns responses. Recheck stream.IsCurrent with
/// the returned snapshot immediately before accepting or following paths, discard paths when it changes,
/// and validate each entity's generation and request relevance. Portal safety and all unobserved
/// geometry/readiness changes remain the caller's responsibility. Do not query during scene changes.
///
/// One batch, including cancellation, may be outstanding. MaxWorkers bounds dispatched jobs, not CPU
/// cores; each repeatedly claims requests. Cancellation is cooperative and cannot interrupt a running
/// Detour query. Destruction cancels without waiting; finish workers before navigation or job-system
/// shutdown. Dispatch can wait for queue space or run inline when no workers are available. Bound the
/// number of job instances, dispatch only while the job system accepts work, and reuse paths where possible.
/// </remarks>
class FLAXENGINE_API PlanetGroundRecastRouteJobs
{
public:
    static constexpr int32 MaxRequests = 4096;

    PlanetGroundRecastRouteJobs() = default;
    ~PlanetGroundRecastRouteJobs();
    PlanetGroundRecastRouteJobs(const PlanetGroundRecastRouteJobs&) = delete;
    PlanetGroundRecastRouteJobs& operator=(const PlanetGroundRecastRouteJobs&) = delete;

    /// <summary>Submits routes with one shared per-route budget and portal set.</summary>
    /// <remarks>
    /// All limits must be positive. MaxSnapshotPatchVisits bounds the one-time main-thread snapshot
    /// index. The other aggregate checks multiply the request count by: route state count (2 + 2 *
    /// portals); state count * (2 * MaxExpandedStates + 1); MaxLocalQueries; and MaxLocalQueries *
    /// MaxSearchNodes. Automatic endpoint selection additionally reserves up to 54 projection queries
    /// per request and four search nodes per projection. The state-visit preflight retains its previous
    /// scan-based formula; it is not a bound on heap comparisons or total CPU work.
    /// MaxBufferElements includes two elements per indexed patch, three per indexed portal, three per
    /// route state (state, heap and reconstruction chain), and per-request search nodes, polygon/waypoint
    /// scratch, retained and output points. These are logical configuration
    /// bounds, not a byte limit or complete CPU bound. Portal indexing is bounded by the portal-state
    /// limit. Per-request input and portal errors are reported by workers. Failure starts no work.
    /// </remarks>
    PlanetGroundRecastRouteSubmitResult Submit(const PlanetGroundRecastStream& stream,
        const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot, uint64 currentGeneration,
        const Array<PlanetGroundRecastPortal>& portals, const Array<PlanetGroundRecastRouteRequest>& requests,
        const PlanetGroundRecastRouteBudget& budget, const PlanetGroundRecastRouteBatchLimits& limits);

    PlanetGroundRecastRouteCancelResult Cancel();

    /// <summary>Polls without waiting; only Ready replaces both outputs, in submission order.</summary>
    /// <remarks>
    /// Explicit cancellation takes precedence over staleness. A stale or cancelled batch remains
    /// Pending until its workers finish; Ready, Stale and Cancelled consume it. A Ready response can
/// contain an individual route failure and can become stale again immediately after this call. Do not
/// poll during a scene-change gate: IsCurrent reports false and a completed batch is consumed as stale.
    /// </remarks>
    PlanetGroundRecastRouteTakeResult TryTake(const PlanetGroundRecastStream& stream, uint64 currentGeneration,
        Array<PlanetGroundRecastRouteResponse>& responses,
        std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot);

private:
    struct State;
    std::shared_ptr<State> _state;
};
