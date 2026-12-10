// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigationRecast.h"
#include "Engine/Core/Math/Int3.h"

/// <summary>Owned geometry and build configuration for one invoker scheduling cell.</summary>
struct PlanetGroundRecastBuildRequest
{
    Int3 Coordinate = Int3(0, 0, 0);
    uint64 Id = 0;
    PlanetGroundCollisionGeometry Geometry;
    PlanetGroundPatchFrame Frame;
    PlanetGroundRecastSettings Settings;
    /// <summary>Optional conservative dependency bounds; invalid bounds mean unknown.</summary>
    BoundingBox DependencyBounds = BoundingBox(Vector3::One, Vector3::Zero);
};

/// <summary>Aggregate upper bounds for one concurrent worker build batch.</summary>
struct PlanetGroundRecastBatchBudget
{
    int64 MaxVertices = 0;
    int64 MaxIndices = 0;
    int64 MaxCells = 0;
    int64 MaxRasterWork = 0;
};

/// <summary>One build response, ordered like the submitted requests.</summary>
struct PlanetGroundRecastBuildResponse
{
    Int3 Coordinate = Int3(0, 0, 0);
    uint64 Id = 0;
    PlanetGroundRecastBuildResult Result = PlanetGroundRecastBuildResult::InvalidConfiguration;
    PlanetGroundRecastPatch Patch;
};

enum class PlanetGroundRecastBatchSubmitResult : uint8
{
    Submitted,
    WrongThread,
    Busy,
    InvalidCount,
    InvalidBudget,
};

enum class PlanetGroundRecastBatchCancelResult : uint8
{
    Success,
    WrongThread,
    NoBatch,
};

enum class PlanetGroundRecastBatchTakeResult : uint8
{
    Ready,
    Pending,
    Stale,
    Cancelled,
    NoBatch,
    WrongThread,
};

/// <summary>Runs a bounded batch of captured Recast patch builds on the job system.</summary>
/// <remarks>
/// All control methods and destruction run on the main thread. The batch owns copies of its inputs;
/// workers never access the registry, physics scene, actors, or the input arrays. The caller collects
/// geometry on the main thread before submission and must certify its completeness and readiness.
/// Coordinate and Id are caller correlation values, not evidence that a scheduling cell is covered.
///
/// generation must identify all inputs that can invalidate the batch, including geometry, streaming
/// readiness, origin, planet/frame, and settings. The caller advances it before any relevant change,
/// passes the current generation to TryTake, and rejects previously taken patches and paths too. This
/// class does not observe scene changes, manage invokers, publish patches, or stitch them together.
/// A generation cannot be reused while a batch or any dependent result can still exist.
///
/// One batch, including cancellation, may be outstanding per instance. Destruction cancels without
/// waiting; worker state remains alive until jobs finish. The caller must bound the number of instances,
/// finish all workers before navigation/job-system shutdown, and dispatch only while the job system is
/// accepting work. Dispatch may wait for queue space or execute inline when there are no worker threads.
/// Recast cancellation is cooperative and cannot interrupt every build phase.
/// </remarks>
class FLAXENGINE_API PlanetGroundRecastBuildJobs
{
public:
    static constexpr int32 MaxRequests = 64;

    PlanetGroundRecastBuildJobs() = default;
    ~PlanetGroundRecastBuildJobs();
    PlanetGroundRecastBuildJobs(const PlanetGroundRecastBuildJobs&) = delete;
    PlanetGroundRecastBuildJobs& operator=(const PlanetGroundRecastBuildJobs&) = delete;

    /// <summary>Copies and submits 1..MaxRequests builds if their aggregate budgets fit.</summary>
    /// <remarks>
    /// Each budget is positive. Vertices and indices bound the copied input; cells and raster work
    /// bound the sum of each request's configured MaxCells and MaxRasterWork, not CPU time or all
    /// temporary memory. Per-build limits must be positive, actual input counts must fit, and each
    /// MaxRasterWork must be at most 0xffffff. InvalidIndex is -1 for global failures and identifies
    /// the first request exceeding a limit otherwise. Build configuration and geometry validation
    /// are reported individually in the responses. Off-thread calls set InvalidIndex to -1.
    /// </remarks>
    PlanetGroundRecastBatchSubmitResult Submit(const Array<PlanetGroundRecastBuildRequest>& requests,
        uint64 generation, const PlanetGroundRecastBatchBudget& budget, int32& invalidIndex);

    /// <summary>Requests cancellation even if workers already finished.</summary>
    PlanetGroundRecastBatchCancelResult Cancel();

    /// <summary>Polls without waiting and consumes a completed batch.</summary>
    /// <remarks>
    /// A generation mismatch makes the batch permanently stale and requests cancellation. Pending is
    /// returned until all jobs finish; then Stale is returned. Explicit cancellation takes precedence.
    /// Only Ready replaces responses. Ready, Stale and Cancelled consume the batch; other outcomes leave
    /// responses unchanged. A Ready response may contain failed builds, each with its own status.
    /// Recheck generation before publication and before accepting or following derived paths.
    /// </remarks>
    PlanetGroundRecastBatchTakeResult TryTake(uint64 currentGeneration, Array<PlanetGroundRecastBuildResponse>& responses);

private:
    struct State;
    std::shared_ptr<State> _state;
};
