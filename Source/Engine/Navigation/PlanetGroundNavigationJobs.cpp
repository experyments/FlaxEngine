// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationJobs.h"
#include "Engine/Threading/JobSystem.h"
#include "Engine/Threading/Threading.h"

PlanetGroundPublishResult PlanetGroundNavigationStore::Publish(int32 sideCount, int32 maxNodes,
    const Array<PlanetGroundNode>& nodes, PlanetGroundSnapshotResult& validation, int32& invalidIndex)
{
    invalidIndex = -1;
    if (!IsInMainThread())
        return PlanetGroundPublishResult::WrongThread;
    auto replacement = std::make_shared<PlanetGroundNavigation>();
    validation = replacement->Reset(sideCount, maxNodes, nodes, invalidIndex);
    if (validation != PlanetGroundSnapshotResult::Success)
        return PlanetGroundPublishResult::InvalidSnapshot;
    _snapshot = replacement;
    return PlanetGroundPublishResult::Success;
}

bool PlanetGroundNavigationStore::Invalidate()
{
    if (!IsInMainThread())
        return false;
    _snapshot.reset();
    return true;
}

std::shared_ptr<const PlanetGroundNavigation> PlanetGroundNavigationStore::GetSnapshot() const
{
    ASSERT(IsInMainThread());
    return _snapshot;
}

bool PlanetGroundNavigationStore::IsCurrent(const std::shared_ptr<const PlanetGroundNavigation>& snapshot) const
{
    ASSERT(IsInMainThread());
    return snapshot && snapshot == _snapshot;
}

PlanetGroundNearestResult PlanetGroundNavigationStore::FindNearestNode(
    const std::shared_ptr<const PlanetGroundNavigation>& snapshot, const Vector3& position,
    double maxDistance, int32 maxVisited, int32& index, double& distance, int32& visitedNodes) const
{
    if (!IsInMainThread())
        return PlanetGroundNearestResult::WrongThread;
    visitedNodes = 0;
    if (!IsCurrent(snapshot))
        return PlanetGroundNearestResult::StaleSnapshot;
    return snapshot->FindNearestNode(position, maxDistance, maxVisited, index, distance, visitedNodes);
}

PlanetGroundPathPointsResult PlanetGroundNavigationStore::GetPathPoints(
    const std::shared_ptr<const PlanetGroundNavigation>& snapshot, const Array<int32>& path,
    int32 maxPoints, Array<Vector3>& points, int32& invalidIndex) const
{
    if (!IsInMainThread())
        return PlanetGroundPathPointsResult::WrongThread;
    invalidIndex = -1;
    if (!IsCurrent(snapshot))
        return PlanetGroundPathPointsResult::StaleSnapshot;
    return snapshot->GetPathPoints(path, maxPoints, points, invalidIndex);
}

struct PlanetGroundNavigationJobs::State
{
    std::shared_ptr<const PlanetGroundNavigation> Snapshot;
    Array<PlanetGroundPathRequest> Requests;
    Array<PlanetGroundPathResponse> Responses;
    std::atomic<int32> Remaining{ 0 };
    std::atomic<bool> Cancelled{ false };
    bool UserCancelled = false;
    bool Stale = false;
};

PlanetGroundNavigationJobs::~PlanetGroundNavigationJobs()
{
    if (_state)
        _state->Cancelled.store(true, std::memory_order_relaxed);
}

PlanetGroundBatchSubmitResult PlanetGroundNavigationJobs::Submit(const PlanetGroundNavigationStore& store,
    const Array<PlanetGroundPathRequest>& requests, int64 maxTotalExpanded, int32& invalidIndex)
{
    invalidIndex = -1;
    if (!IsInMainThread())
        return PlanetGroundBatchSubmitResult::WrongThread;
    if (_state)
        return PlanetGroundBatchSubmitResult::Busy;
    if (requests.Count() <= 0 || requests.Count() > MaxRequests)
        return PlanetGroundBatchSubmitResult::InvalidCount;
    if (maxTotalExpanded <= 0)
        return PlanetGroundBatchSubmitResult::InvalidBudget;
    int64 remainingBudget = maxTotalExpanded;
    for (int32 i = 0; i < requests.Count(); i++)
    {
        const int32 budget = requests[i].MaxExpanded;
        if (budget <= 0 || budget > MAX_int32 / 4 || (int64)budget > remainingBudget)
        {
            invalidIndex = i;
            return PlanetGroundBatchSubmitResult::InvalidBudget;
        }
        remainingBudget -= budget;
    }
    auto snapshot = store.GetSnapshot();
    if (!snapshot)
        return PlanetGroundBatchSubmitResult::SnapshotUnavailable;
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
    return PlanetGroundBatchSubmitResult::Submitted;
}

PlanetGroundBatchCancelResult PlanetGroundNavigationJobs::Cancel()
{
    if (!IsInMainThread())
        return PlanetGroundBatchCancelResult::WrongThread;
    if (!_state)
        return PlanetGroundBatchCancelResult::NoBatch;
    _state->UserCancelled = true;
    _state->Cancelled.store(true, std::memory_order_relaxed);
    return PlanetGroundBatchCancelResult::Success;
}

PlanetGroundBatchTakeResult PlanetGroundNavigationJobs::TryTake(const PlanetGroundNavigationStore& store,
    Array<PlanetGroundPathResponse>& responses, std::shared_ptr<const PlanetGroundNavigation>& snapshot)
{
    if (!IsInMainThread())
        return PlanetGroundBatchTakeResult::WrongThread;
    if (!_state)
        return PlanetGroundBatchTakeResult::NoBatch;
    if (!_state->UserCancelled && !store.IsCurrent(_state->Snapshot))
    {
        _state->Stale = true;
        _state->Cancelled.store(true, std::memory_order_relaxed);
    }
    if (_state->Remaining.load(std::memory_order_acquire) != 0)
        return PlanetGroundBatchTakeResult::Pending;
    if (_state->UserCancelled)
    {
        _state.reset();
        return PlanetGroundBatchTakeResult::Cancelled;
    }
    if (_state->Stale)
    {
        _state.reset();
        return PlanetGroundBatchTakeResult::Stale;
    }
    responses.Swap(_state->Responses);
    snapshot = _state->Snapshot;
    _state.reset();
    return PlanetGroundBatchTakeResult::Ready;
}
