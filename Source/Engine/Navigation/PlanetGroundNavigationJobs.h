// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigation.h"
#include <memory>

enum class PlanetGroundPublishResult : uint8
{
    Success,
    WrongThread,
    InvalidSnapshot,
};

/// <summary>Publishes immutable versions of one caller-certified ground patch.</summary>
/// <remarks>
/// All methods and destruction are main-thread only. Workers may query a returned snapshot without
/// mutation. The caller must invalidate before geometry, streaming readiness, planet transform,
/// agent settings, or other certification inputs change, and discard already accepted paths too.
/// Invalidation and publication do not detect scene changes or certify samples or links. A failed
/// publication preserves the previous snapshot, so invalidate first if it is no longer safe. Every
/// successful publication replaces the version even if its contents are identical. A store represents
/// just one patch and agent configuration, not an invoker-driven or planet-wide navigation stream.
/// </remarks>
class FLAXENGINE_API PlanetGroundNavigationStore
{
public:
    PlanetGroundNavigationStore() = default;
    PlanetGroundNavigationStore(const PlanetGroundNavigationStore&) = delete;
    PlanetGroundNavigationStore& operator=(const PlanetGroundNavigationStore&) = delete;

    /// <summary>Validates and publishes a new copy of the certified node graph.</summary>
    /// <remarks>
    /// validation receives the graph validation result on the main thread; invalidIndex identifies a
    /// bad node or connection when applicable, otherwise -1. Off-thread calls leave validation
    /// unchanged and set invalidIndex to -1. On failure the current snapshot remains unchanged.
    /// </remarks>
    PlanetGroundPublishResult Publish(int32 sideCount, int32 maxNodes, const Array<PlanetGroundNode>& nodes,
        PlanetGroundSnapshotResult& validation, int32& invalidIndex);

    /// <summary>Invalidates the current snapshot; returns false off the main thread.</summary>
    bool Invalidate();

    /// <summary>Gets the current immutable snapshot, or null when none is published.</summary>
    std::shared_ptr<const PlanetGroundNavigation> GetSnapshot() const;

    /// <summary>Whether a non-null snapshot is still this store's current version.</summary>
    bool IsCurrent(const std::shared_ptr<const PlanetGroundNavigation>& snapshot) const;

    /// <summary>Checks snapshot freshness and finds a nearby clear ground node.</summary>
    /// <remarks>
    /// Pass the snapshot that will be used for path requests. A stale or null snapshot returns
    /// StaleSnapshot and sets visitedNodes to zero; off-thread calls leave all outputs unchanged.
    /// Other behavior matches PlanetGroundNavigation::FindNearestNode. Validate the connection from
    /// position to the node, floor selection and entity relevance separately. Check IsCurrent
    /// immediately before submitting indices to the jobs API, which takes the store's then-current
    /// snapshot, and again before accepting a path or after any relevant change.
    /// </remarks>
    PlanetGroundNearestResult FindNearestNode(const std::shared_ptr<const PlanetGroundNavigation>& snapshot,
        const Vector3& position, double maxDistance, int32 maxVisited, int32& index, double& distance,
        int32& visitedNodes) const;

    /// <summary>Checks snapshot freshness and converts a certified node path to contact points.</summary>
    /// <remarks>
    /// Pass the exact snapshot used for the path. On stale or null snapshots, points is unchanged and
    /// invalidIndex is -1. Off-thread calls leave both outputs unchanged. Other behavior and limits
    /// match PlanetGroundNavigation::GetPathPoints. Recheck IsCurrent before following an accepted
    /// path and discard it after invalidation; conversion does not make arbitrary endpoint movements
    /// or shortcuts safe.
    /// </remarks>
    PlanetGroundPathPointsResult GetPathPoints(const std::shared_ptr<const PlanetGroundNavigation>& snapshot,
        const Array<int32>& path, int32 maxPoints, Array<Vector3>& points, int32& invalidIndex) const;

private:
    std::shared_ptr<const PlanetGroundNavigation> _snapshot;
};

/// <summary>A value-only path request within one patch. Id is a caller-owned correlation token.</summary>
struct PlanetGroundPathRequest
{
    uint64 Id = 0;
    int32 Start = 0;
    int32 Goal = 0;
    int32 MaxExpanded = 0;
};

/// <summary>One response in submission order, using row-major node indices.</summary>
struct PlanetGroundPathResponse
{
    uint64 Id = 0;
    PlanetGroundPathResult Result = PlanetGroundPathResult::InvalidBudget;
    Array<int32> Path;
};

enum class PlanetGroundBatchSubmitResult : uint8
{
    Submitted,
    WrongThread,
    Busy,
    SnapshotUnavailable,
    InvalidCount,
    InvalidBudget,
};

enum class PlanetGroundBatchCancelResult : uint8
{
    Success,
    WrongThread,
    NoBatch,
};

enum class PlanetGroundBatchTakeResult : uint8
{
    Ready,
    Pending,
    Stale,
    Cancelled,
    NoBatch,
    WrongThread,
};

/// <summary>Runs a bounded batch of ground path requests on an immutable patch snapshot.</summary>
/// <remarks>
/// All methods and destruction are main-thread only. A batch copies its requests, retains its
/// snapshot, and never accesses the game registry or physics scene. Id need not be unique. The caller
/// must validate entity generations and request relevance and recheck store.IsCurrent before using
/// an accepted path. Use the store's GetPathPoints to convert a path against that snapshot. Movement from
/// those points, shortcuts, patch stitching and scene changes require separate validation.
///
/// One batch may be outstanding per instance, including during cancellation. Destruction requests
/// cancellation without waiting; jobs keep their data alive. The caller bounds the number of job
/// instances and cancels/discards them before job-system shutdown. Dispatch can wait for queue space
/// and may run inline without worker threads. Submit only when the job system is accepting work.
/// </remarks>
class FLAXENGINE_API PlanetGroundNavigationJobs
{
public:
    static constexpr int32 MaxRequests = 4096;

    PlanetGroundNavigationJobs() = default;
    ~PlanetGroundNavigationJobs();
    PlanetGroundNavigationJobs(const PlanetGroundNavigationJobs&) = delete;
    PlanetGroundNavigationJobs& operator=(const PlanetGroundNavigationJobs&) = delete;

    /// <summary>Submits 1..MaxRequests paths against the store's current snapshot.</summary>
    /// <remarks>
    /// Each MaxExpanded must be valid for FindPath and their sum must fit the positive
    /// maxTotalExpanded. invalidIndex identifies the first invalid request budget or the one that
    /// exceeds the total, and is -1 for global failures. Failure starts no work.
    /// </remarks>
    PlanetGroundBatchSubmitResult Submit(const PlanetGroundNavigationStore& store,
        const Array<PlanetGroundPathRequest>& requests, int64 maxTotalExpanded, int32& invalidIndex);

    /// <summary>Requests cancellation of the batch, even if workers already finished.</summary>
    PlanetGroundBatchCancelResult Cancel();

    /// <summary>Polls without waiting and consumes a completed batch.</summary>
    /// <remarks>
    /// Pass the same live store used at submission. A stale snapshot requests cancellation; Pending
    /// is returned until workers finish, then Stale. Explicit cancellation takes precedence. Only
    /// Ready replaces responses and snapshot; other outcomes preserve them. Ready, Stale and
    /// Cancelled consume the batch. A store can become stale again after Ready.
    /// </remarks>
    PlanetGroundBatchTakeResult TryTake(const PlanetGroundNavigationStore& store,
        Array<PlanetGroundPathResponse>& responses, std::shared_ptr<const PlanetGroundNavigation>& snapshot);

private:
    struct State;
    std::shared_ptr<State> _state;
};
