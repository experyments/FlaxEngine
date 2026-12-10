// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetFlyingNavigation.h"
#include <memory>

class PlanetFlyingNavigationStream;

/// <summary>A value-only path request; Id is an opaque caller-owned correlation token.</summary>
struct PlanetFlyingPathRequest
{
    uint64 Id = 0;
    Int3 Start = Int3(0, 0, 0);
    Int3 Goal = Int3(0, 0, 0);
    int32 MaxExpanded = 0;
};

/// <summary>The result of one request, in the same order as the submitted batch.</summary>
struct PlanetFlyingPathResponse
{
    uint64 Id = 0;
    PlanetFlyingPathResult Result = PlanetFlyingPathResult::InvalidBudget;
    Array<Int3> Path;
};

enum class PlanetFlyingBatchSubmitResult : uint8
{
    Submitted,
    WrongThread,
    Busy,
    SnapshotUnavailable,
    InvalidCount,
    InvalidBudget,
};

enum class PlanetFlyingBatchCancelResult : uint8
{
    Success,
    WrongThread,
    NoBatch,
};

enum class PlanetFlyingBatchTakeResult : uint8
{
    Ready,
    Pending,
    Stale,
    Cancelled,
    NoBatch,
    WrongThread,
};

/// <summary>Runs a bounded batch of flying path requests using the engine job system.</summary>
/// <remarks>
/// All methods and destruction are main-thread only. The batch holds no registry or scene references;
/// requests are copied and workers retain an immutable snapshot. The caller must validate the entity
/// generation, request relevance, and any active path before applying responses. The opaque Id is
/// neither interpreted nor required to be unique. Check IsCurrent on the returned snapshot whenever
/// using a previously accepted path; changes after TryTake can invalidate it. Each instance holds at most one
/// batch until it is taken, including while cancellation is completing. Destroying the instance
/// requests cancellation without waiting; jobs keep their data alive until they finish.
/// The caller controls the number of instances and total outstanding work. Cancel and discard batches
/// before job-system shutdown. JobSystem::Dispatch can wait when its queue is full and runs inline on
/// platforms without worker threads, so submission is not guaranteed nonblocking on every platform.
/// Only submit while the engine job system is initialized and accepting work.
/// Use the stream's GetCellAtPosition to prepare endpoints and GetPathCenters with the returned snapshot
/// to obtain waypoints. These methods do not handle entity lifetime, steering, or obstacle avoidance.
/// </remarks>
class FLAXENGINE_API PlanetFlyingNavigationJobs
{
public:
    static constexpr int32 MaxRequests = 4096;

    PlanetFlyingNavigationJobs() = default;
    ~PlanetFlyingNavigationJobs();
    PlanetFlyingNavigationJobs(const PlanetFlyingNavigationJobs&) = delete;
    PlanetFlyingNavigationJobs& operator=(const PlanetFlyingNavigationJobs&) = delete;

    /// <summary>Submits a batch against the stream's current snapshot.</summary>
    /// <remarks>
    /// There must be 1..MaxRequests requests. Each MaxExpanded must be valid for FindPath, and their
    /// sum must not exceed the positive maxTotalExpanded. These bounds limit search work but not the
    /// number of instances. invalidIndex is -1 for global failures and otherwise identifies the first
    /// request with an invalid budget or causing the total budget to be exceeded. A failure starts no work.
    /// </remarks>
    PlanetFlyingBatchSubmitResult Submit(const PlanetFlyingNavigationStream& stream,
        const Array<PlanetFlyingPathRequest>& requests, int64 maxTotalExpanded, int32& invalidIndex);

    /// <summary>Requests cancellation of the entire batch, even if its workers have already finished.</summary>
    PlanetFlyingBatchCancelResult Cancel();

    /// <summary>Polls without waiting and consumes a completed batch.</summary>
    /// <remarks>
    /// Pass the same live stream used for submission. A stale snapshot requests cancellation; polling
    /// returns Pending until all workers finish, then Stale. Explicit cancellation takes precedence
    /// and returns Cancelled when finished. Only Ready replaces responses and snapshot; all other
    /// outcomes leave them unchanged. Ready, Stale and Cancelled consume the batch and allow another submission.
    /// </remarks>
    PlanetFlyingBatchTakeResult TryTake(const PlanetFlyingNavigationStream& stream, Array<PlanetFlyingPathResponse>& responses,
        std::shared_ptr<const PlanetFlyingNavigation>& snapshot);

private:
    struct State;
    std::shared_ptr<State> _state;
};
