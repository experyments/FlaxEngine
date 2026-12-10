// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigationJobs.h"

enum class PlanetGroundFlowBuildResult : uint8
{
    Success,
    SnapshotUnavailable,
    InvalidBudget,
    WorkLimitExceeded,
    InvalidGoal,
    GoalUnavailable,
    GoalBlocked,
    BudgetExceeded,
    Cancelled,
};

enum class PlanetGroundFlowQueryResult : uint8
{
    Success,
    FieldUnavailable,
    InvalidBudget,
    InvalidStart,
    StartUnavailable,
    StartBlocked,
    NoKnownPath,
    BudgetExceeded,
    Cancelled,
};

/// <summary>A reusable shortest-link routing field for a single goal in one certified patch.</summary>
/// <remarks>
/// Build traverses only Clear nodes and bidirectional Clear links. It takes O(node count + reachable
/// links) time and O(node count + reachable nodes) temporary memory; the retained field takes O(node
/// count) memory. FindNext is O(1), so many agents can follow the same field without individual A*
/// searches or path allocations. Different goals, agent settings and snapshots require separate fields;
/// the caller must bound the number retained. Ties are resolved by the fixed neighbor traversal order.
///
/// A successful field proves only routes through already certified links, not that unknown links or
/// nodes are blocked. NoKnownPath is not a proof of unreachability. The graph's certification,
/// endpoint, steering, freshness and single-patch limitations still apply. In particular, recheck
/// store.IsCurrent(GetSnapshot()) on the main thread before using the field and discard it and any
/// derived routes after invalidation. Build may run on a worker using a retained immutable snapshot;
/// Build or destruction must not overlap any other operation on this field. Concurrent const queries
/// are safe with separate outputs. The caller must not mutate the snapshot through another alias.
/// </remarks>
class FLAXENGINE_API PlanetGroundFlowField
{
public:
    /// <summary>Builds a complete field for the goal's known-clear connected component.</summary>
    /// <remarks>
    /// maxNodes bounds the snapshot's total node count and retained-array allocation; maxVisited
    /// bounds the number of reached nodes, including the goal. Both must be positive. Exceeding either
    /// limit or cancelling leaves the previous field unchanged; partial fields are never published.
    /// The optional cancellation flag must remain alive throughout the call.
    /// </remarks>
    PlanetGroundFlowBuildResult Build(const std::shared_ptr<const PlanetGroundNavigation>& snapshot,
        int32 goal, int32 maxNodes, int32 maxVisited, const std::atomic<bool>* cancelled = nullptr);

    /// <summary>Gets the next certified node toward the goal, or the goal itself when already there.</summary>
    /// <remarks>next is changed only on Success; NoKnownPath can include unknown ground.</remarks>
    PlanetGroundFlowQueryResult FindNext(int32 start, int32& next) const;

    /// <summary>Materializes a route including start and goal, bounded by maxPathNodes.</summary>
    /// <remarks>path is unchanged on failure. The cancellation flag must outlive the call.</remarks>
    PlanetGroundFlowQueryResult FindPath(int32 start, int32 maxPathNodes, Array<int32>& path,
        const std::atomic<bool>* cancelled = nullptr) const;

    std::shared_ptr<const PlanetGroundNavigation> GetSnapshot() const { return _snapshot; }
    int32 GetGoal() const { return _goal; }
    int32 GetReachableCount() const { return _reachableCount; }

private:
    std::shared_ptr<const PlanetGroundNavigation> _snapshot;
    Array<int32> _next;
    int32 _goal = -1;
    int32 _reachableCount = 0;
};

enum class PlanetGroundFlowSubmitResult : uint8
{
    Submitted,
    WrongThread,
    Busy,
    SnapshotUnavailable,
    InvalidBudget,
};

/// <summary>Builds one flow field on the job system, retaining its immutable snapshot.</summary>
/// <remarks>
/// Control and destruction are main-thread only. One build may be outstanding, including during
/// cancellation. Destruction requests cancellation without waiting; jobs keep their data alive.
/// Dispatch can wait for queue space and may run inline without worker threads. Submit only when
/// the job system is accepting work; bound job instances and cancel them before shutdown.
/// </remarks>
class FLAXENGINE_API PlanetGroundFlowJob
{
public:
    PlanetGroundFlowJob() = default;
    ~PlanetGroundFlowJob();
    PlanetGroundFlowJob(const PlanetGroundFlowJob&) = delete;
    PlanetGroundFlowJob& operator=(const PlanetGroundFlowJob&) = delete;

    /// <summary>Submits a build against the current snapshot; endpoint validation happens in the job.</summary>
    PlanetGroundFlowSubmitResult Submit(const PlanetGroundNavigationStore& store, int32 goal,
        int32 maxNodes, int32 maxVisited);

    /// <summary>Requests cancellation even if the worker has already finished.</summary>
    PlanetGroundBatchCancelResult Cancel();

    /// <summary>Polls without waiting, consuming a completed job.</summary>
    /// <remarks>
    /// Pass the same live store used at submission. A stale snapshot requests cancellation; Pending
    /// is returned until the worker finishes, then Stale. Explicit cancellation takes precedence.
    /// Ready sets buildResult; only a successful build replaces field. Other outcomes leave outputs
    /// unchanged. Recheck store.IsCurrent(field->GetSnapshot()) when accepting or using a field.
    /// </remarks>
    PlanetGroundBatchTakeResult TryTake(const PlanetGroundNavigationStore& store,
        PlanetGroundFlowBuildResult& buildResult, std::shared_ptr<const PlanetGroundFlowField>& field);

private:
    struct State;
    std::shared_ptr<State> _state;
};
