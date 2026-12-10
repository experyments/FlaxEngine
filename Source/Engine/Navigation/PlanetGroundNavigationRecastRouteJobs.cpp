// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationRecastRouteJobs.h"
#include "PlanetGroundNavigationRecastRouteInternal.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Threading/JobSystem.h"
#include "Engine/Threading/Threading.h"
#include <cmath>

namespace
{
    bool FitsProduct(int64 limit, int64 a, int64 b, int64 c = 1)
    {
        if (a == 0 || b == 0 || c == 0)
            return true;
        if (a > limit / b)
            return false;
        const int64 product = a * b;
        return c <= limit / product;
    }

    PlanetGroundRecastRouteResult SelectPatch(const PlanetGroundRecastStreamSnapshot& snapshot,
        const PlanetGroundRecastRouteIndex& index, const Vector3& position, const Float3& extents,
        double maxDistance, const std::atomic<bool>& cancelled, Int3& coordinate)
    {
        using Result = PlanetGroundRecastRouteResult;
        using Projection = PlanetGroundRecastProjectionResult;
        if (position.IsNanOrInfinity() || !std::isfinite(maxDistance) || maxDistance < 0.0)
            return Result::InvalidInput;
        if (index.SnapshotResult != Result::Success)
            return index.SnapshotResult;
        Int3 cell;
        if (!TryGetPlanetNavigationCellAtPosition(snapshot.GridOrigin, snapshot.CellSize, position, cell))
            return Result::InvalidInput;

        for (int32 pass = 0; pass < 2; pass++)
        for (int32 dx = -1; dx <= 1; dx++)
        for (int32 dy = -1; dy <= 1; dy++)
        for (int32 dz = -1; dz <= 1; dz++)
        {
            const bool center = dx == 0 && dy == 0 && dz == 0;
            if ((pass == 0) != center)
                continue;
            if (cancelled.load(std::memory_order_relaxed))
                return Result::Cancelled;
            const int64 x = (int64)cell.X + dx;
            const int64 y = (int64)cell.Y + dy;
            const int64 z = (int64)cell.Z + dz;
            if (x < MIN_int32 || x > MAX_int32 || y < MIN_int32 || y > MAX_int32 || z < MIN_int32 || z > MAX_int32)
                continue;
            const Int3 candidate((int32)x, (int32)y, (int32)z);
            int32 patchIndex;
            if (!index.PatchIndices.TryGet(candidate, patchIndex))
                continue;
            const auto& patch = snapshot.Patches[patchIndex].Patch;
            BoundingBox bounds;
            if (!patch.TryGetSearchBounds(bounds))
                return Result::QueryFailed;
            if (position.X < bounds.Minimum.X || position.X > bounds.Maximum.X ||
                position.Y < bounds.Minimum.Y || position.Y > bounds.Maximum.Y ||
                position.Z < bounds.Minimum.Z || position.Z > bounds.Maximum.Z)
                continue;
            Vector3 projected;
            const auto result = patch.ProjectPoint(position, extents, projected);
            if (result == Projection::OutsideBounds || result == Projection::NotFound)
                continue;
            if (result == Projection::InvalidInput)
                return Result::InvalidInput;
            if (result != Projection::Success)
                return Result::QueryFailed;
            const double distance = std::hypot(std::hypot((double)position.X - (double)projected.X,
                (double)position.Y - (double)projected.Y), (double)position.Z - (double)projected.Z);
            if (!std::isfinite(distance))
                return Result::QueryFailed;
            if (distance <= maxDistance)
            {
                coordinate = candidate;
                return Result::Success;
            }
        }
        return Result::PatchUnavailable;
    }
}

struct PlanetGroundRecastRouteJobs::State
{
    std::shared_ptr<const PlanetGroundRecastStreamSnapshot> Snapshot;
    PlanetGroundRecastRouteIndex Index;
    Array<PlanetGroundRecastRouteRequest> Requests;
    Array<PlanetGroundRecastRouteResponse> Responses;
    PlanetGroundRecastRouteBudget Budget;
    std::atomic<int32> Next{ 0 };
    std::atomic<int32> Remaining{ 0 };
    std::atomic<bool> Cancelled{ false };
    bool UserCancelled = false;
    bool Stale = false;
};

PlanetGroundRecastRouteJobs::~PlanetGroundRecastRouteJobs()
{
    if (_state)
        _state->Cancelled.store(true, std::memory_order_relaxed);
}

PlanetGroundRecastRouteSubmitResult PlanetGroundRecastRouteJobs::Submit(const PlanetGroundRecastStream& stream,
    const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot, uint64 currentGeneration,
    const Array<PlanetGroundRecastPortal>& portals, const Array<PlanetGroundRecastRouteRequest>& requests,
    const PlanetGroundRecastRouteBudget& budget, const PlanetGroundRecastRouteBatchLimits& limits)
{
    using Result = PlanetGroundRecastRouteSubmitResult;
    if (!IsInMainThread())
        return Result::WrongThread;
    if (_state)
        return Result::Busy;
    if (!stream.IsCurrent(snapshot, currentGeneration))
        return Result::StaleSnapshot;
    if (requests.IsEmpty() || requests.Count() > MaxRequests)
        return Result::InvalidCount;
    if (!IsPlanetGroundRecastRouteBudgetValid(budget) || limits.MaxWorkers <= 0 ||
        limits.MaxSnapshotPatchVisits <= 0 || limits.MaxPortalStates <= 0 || limits.MaxStateVisits <= 0 ||
        limits.MaxLocalQueries <= 0 || limits.MaxSearchNodeVisits <= 0 || limits.MaxBufferElements <= 0)
        return Result::InvalidBudget;
    if (portals.Count() > (MAX_int32 - 2) / 2 || portals.Count() > budget.MaxPortals)
        return Result::WorkLimitExceeded;

    const int64 count = requests.Count();
    const int64 patchCount = snapshot->Patches.Count();
    const int64 states = 2 + (int64)portals.Count() * 2;
    const int64 scans = 2 * (int64)budget.MaxExpandedStates + 1;
    const int64 sharedBuffers = 2 * patchCount + 3 * (int64)portals.Count();
    const int64 buffers = 3 * states + budget.MaxSearchNodes + (int64)budget.MaxPolygons +
        (int64)budget.MaxPointsPerSegment * 3 + 2 + budget.MaxRetainedPoints + (int64)budget.MaxOutputPoints;
    int64 automaticCount = 0;
    for (const auto& request : requests)
        automaticCount += request.SelectPatchesFromPosition ? 1 : 0;
    const int64 projectionQueries = automaticCount * 54;
    const int64 projectionNodes = projectionQueries * 4;
    if (patchCount > limits.MaxSnapshotPatchVisits || sharedBuffers > limits.MaxBufferElements ||
        !FitsProduct(limits.MaxPortalStates, count, states) ||
        !FitsProduct(limits.MaxStateVisits, count, states, scans) ||
        projectionQueries > limits.MaxLocalQueries || projectionNodes > limits.MaxSearchNodeVisits ||
        !FitsProduct(limits.MaxLocalQueries - projectionQueries, count, budget.MaxLocalQueries) ||
        !FitsProduct(limits.MaxSearchNodeVisits - projectionNodes, count, budget.MaxLocalQueries, budget.MaxSearchNodes) ||
        !FitsProduct(limits.MaxBufferElements - sharedBuffers, count, buffers))
        return Result::WorkLimitExceeded;

    auto state = std::make_shared<State>();
    state->Snapshot = snapshot;
    BuildPlanetGroundRecastRouteIndex(*snapshot, portals, nullptr, state->Index);
    state->Requests = requests;
    state->Budget = budget;
    state->Responses.Resize(requests.Count());
    const int32 workers = Math::Min(limits.MaxWorkers, requests.Count());
    state->Remaining.store(workers, std::memory_order_relaxed);
    _state = state;
    const Function<void(int32)> job = [state](int32)
    {
        while (!state->Cancelled.load(std::memory_order_relaxed))
        {
            const int32 index = state->Next.fetch_add(1, std::memory_order_relaxed);
            if (index >= state->Requests.Count())
                break;
            const auto& request = state->Requests[index];
            auto& response = state->Responses[index];
            response.Id = request.Id;
            Int3 startPatch = request.StartPatch;
            Int3 goalPatch = request.GoalPatch;
            if (request.SelectPatchesFromPosition)
            {
                response.Result = SelectPatch(*state->Snapshot, state->Index, request.Start,
                    state->Budget.NearestExtents, request.MaxEndpointProjectionDistance, state->Cancelled, startPatch);
                if (response.Result != PlanetGroundRecastRouteResult::Success)
                    continue;
                response.Result = SelectPatch(*state->Snapshot, state->Index, request.Goal,
                    state->Budget.NearestExtents, request.MaxEndpointProjectionDistance, state->Cancelled, goalPatch);
                if (response.Result != PlanetGroundRecastRouteResult::Success)
                    continue;
            }
            response.Result = FindPlanetGroundRecastIndexedRoute(*state->Snapshot, state->Index,
                startPatch, request.Start, goalPatch, request.Goal,
                state->Budget, response.Points, &state->Cancelled);
        }
        state->Remaining.fetch_sub(1, std::memory_order_acq_rel);
    };
    JobSystem::Dispatch(job, workers);
    return Result::Submitted;
}

PlanetGroundRecastRouteCancelResult PlanetGroundRecastRouteJobs::Cancel()
{
    if (!IsInMainThread())
        return PlanetGroundRecastRouteCancelResult::WrongThread;
    if (!_state)
        return PlanetGroundRecastRouteCancelResult::NoBatch;
    _state->UserCancelled = true;
    _state->Cancelled.store(true, std::memory_order_relaxed);
    return PlanetGroundRecastRouteCancelResult::Success;
}

PlanetGroundRecastRouteTakeResult PlanetGroundRecastRouteJobs::TryTake(const PlanetGroundRecastStream& stream,
    uint64 currentGeneration, Array<PlanetGroundRecastRouteResponse>& responses,
    std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot)
{
    if (!IsInMainThread())
        return PlanetGroundRecastRouteTakeResult::WrongThread;
    if (!_state)
        return PlanetGroundRecastRouteTakeResult::NoBatch;
    if (!_state->UserCancelled && !stream.IsCurrent(_state->Snapshot, currentGeneration))
    {
        _state->Stale = true;
        _state->Cancelled.store(true, std::memory_order_relaxed);
    }
    if (_state->Remaining.load(std::memory_order_acquire) != 0)
        return PlanetGroundRecastRouteTakeResult::Pending;
    if (_state->UserCancelled)
    {
        _state.reset();
        return PlanetGroundRecastRouteTakeResult::Cancelled;
    }
    if (_state->Stale)
    {
        _state.reset();
        return PlanetGroundRecastRouteTakeResult::Stale;
    }
    responses.Swap(_state->Responses);
    snapshot = _state->Snapshot;
    _state.reset();
    return PlanetGroundRecastRouteTakeResult::Ready;
}
