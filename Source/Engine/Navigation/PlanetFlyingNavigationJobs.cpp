// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetFlyingNavigationJobs.h"
#include "PlanetFlyingNavigationStream.h"
#include "Engine/Threading/JobSystem.h"
#include "Engine/Threading/Threading.h"

struct PlanetFlyingNavigationJobs::State
{
    std::shared_ptr<const PlanetFlyingNavigation> Snapshot;
    Array<PlanetFlyingPathRequest> Requests;
    Array<PlanetFlyingPathResponse> Responses;
    std::atomic<int32> Remaining{ 0 };
    std::atomic<bool> Cancelled{ false };
    bool UserCancelled = false;
    bool Stale = false;
};

PlanetFlyingNavigationJobs::~PlanetFlyingNavigationJobs()
{
    if (_state)
        _state->Cancelled.store(true, std::memory_order_relaxed);
}

PlanetFlyingBatchSubmitResult PlanetFlyingNavigationJobs::Submit(const PlanetFlyingNavigationStream& stream,
    const Array<PlanetFlyingPathRequest>& requests, int64 maxTotalExpanded, int32& invalidIndex)
{
    invalidIndex = -1;
    if (!IsInMainThread())
        return PlanetFlyingBatchSubmitResult::WrongThread;
    if (_state)
        return PlanetFlyingBatchSubmitResult::Busy;
    if (requests.Count() <= 0 || requests.Count() > MaxRequests)
        return PlanetFlyingBatchSubmitResult::InvalidCount;
    if (maxTotalExpanded <= 0)
        return PlanetFlyingBatchSubmitResult::InvalidBudget;
    int64 remainingBudget = maxTotalExpanded;
    for (int32 i = 0; i < requests.Count(); i++)
    {
        const int32 budget = requests[i].MaxExpanded;
        if (budget <= 0 || budget > MAX_int32 / 6 || (int64)budget > remainingBudget)
        {
            invalidIndex = i;
            return PlanetFlyingBatchSubmitResult::InvalidBudget;
        }
        remainingBudget -= budget;
    }
    auto snapshot = stream.GetSnapshot();
    if (!snapshot)
        return PlanetFlyingBatchSubmitResult::SnapshotUnavailable;
    auto state = std::make_shared<State>();
    state->Snapshot = snapshot;
    state->Requests = requests;
    state->Responses.Resize(requests.Count());
    state->Remaining.store(requests.Count(), std::memory_order_relaxed);
    _state = state;
    const Function<void(int32)> job = [state](int32 index)
    {
        const auto& request = state->Requests[index];
        auto& response = state->Responses[index];
        response.Id = request.Id;
        response.Result = state->Snapshot->FindPath(request.Start, request.Goal, request.MaxExpanded,
            response.Path, &state->Cancelled);
        // Chain worker writes through the final decrement read by TryTake.
        state->Remaining.fetch_sub(1, std::memory_order_acq_rel);
    };
    JobSystem::Dispatch(job, requests.Count());
    return PlanetFlyingBatchSubmitResult::Submitted;
}

PlanetFlyingBatchCancelResult PlanetFlyingNavigationJobs::Cancel()
{
    if (!IsInMainThread())
        return PlanetFlyingBatchCancelResult::WrongThread;
    if (!_state)
        return PlanetFlyingBatchCancelResult::NoBatch;
    _state->UserCancelled = true;
    _state->Cancelled.store(true, std::memory_order_relaxed);
    return PlanetFlyingBatchCancelResult::Success;
}

PlanetFlyingBatchTakeResult PlanetFlyingNavigationJobs::TryTake(const PlanetFlyingNavigationStream& stream,
    Array<PlanetFlyingPathResponse>& responses, std::shared_ptr<const PlanetFlyingNavigation>& snapshot)
{
    if (!IsInMainThread())
        return PlanetFlyingBatchTakeResult::WrongThread;
    if (!_state)
        return PlanetFlyingBatchTakeResult::NoBatch;
    if (!_state->UserCancelled && !stream.IsCurrent(_state->Snapshot))
    {
        _state->Stale = true;
        _state->Cancelled.store(true, std::memory_order_relaxed);
    }
    if (_state->Remaining.load(std::memory_order_acquire) != 0)
        return PlanetFlyingBatchTakeResult::Pending;
    if (_state->UserCancelled)
    {
        _state.reset();
        return PlanetFlyingBatchTakeResult::Cancelled;
    }
    if (_state->Stale)
    {
        _state.reset();
        return PlanetFlyingBatchTakeResult::Stale;
    }
    responses.Swap(_state->Responses);
    snapshot = _state->Snapshot;
    _state.reset();
    return PlanetFlyingBatchTakeResult::Ready;
}
