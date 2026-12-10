// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationFlow.h"
#include "Engine/Threading/JobSystem.h"
#include "Engine/Threading/Threading.h"

PlanetGroundFlowBuildResult PlanetGroundFlowField::Build(const std::shared_ptr<const PlanetGroundNavigation>& snapshot,
    int32 goal, int32 maxNodes, int32 maxVisited, const std::atomic<bool>* cancelled)
{
    if (maxNodes <= 0 || maxVisited <= 0)
        return PlanetGroundFlowBuildResult::InvalidBudget;
    if (cancelled && cancelled->load(std::memory_order_relaxed))
        return PlanetGroundFlowBuildResult::Cancelled;
    if (!snapshot)
        return PlanetGroundFlowBuildResult::SnapshotUnavailable;
    const int32 count = snapshot->_nodes.Count();
    if (count > maxNodes)
        return PlanetGroundFlowBuildResult::WorkLimitExceeded;
    if (goal < 0 || goal >= count)
        return PlanetGroundFlowBuildResult::InvalidGoal;
    if (snapshot->_nodes[goal].State == PlanetGroundTraversalState::Unknown)
        return PlanetGroundFlowBuildResult::GoalUnavailable;
    if (snapshot->_nodes[goal].State == PlanetGroundTraversalState::Blocked)
        return PlanetGroundFlowBuildResult::GoalBlocked;

    Array<int32> next;
    next.Resize(count);
    for (int32 i = 0; i < count; i++)
    {
        if ((i & 1023) == 0 && cancelled && cancelled->load(std::memory_order_relaxed))
            return PlanetGroundFlowBuildResult::Cancelled;
        next[i] = -1;
    }
    Array<int32> queue;
    queue.EnsureCapacity(Math::Min(count, maxVisited));
    next[goal] = goal;
    queue.Add(goal);
    for (int32 head = 0; head < queue.Count(); head++)
    {
        if (cancelled && cancelled->load(std::memory_order_relaxed))
            return PlanetGroundFlowBuildResult::Cancelled;
        const int32 current = queue[head];
        for (int32 direction = 0; direction < 4; direction++)
        {
            int32 neighbor;
            PlanetGroundTraversalState connection;
            if (!snapshot->TryGetNeighbor(current, direction, neighbor, connection) ||
                connection != PlanetGroundTraversalState::Clear ||
                snapshot->_nodes[neighbor].State != PlanetGroundTraversalState::Clear || next[neighbor] >= 0)
                continue;
            if (queue.Count() == maxVisited)
                return PlanetGroundFlowBuildResult::BudgetExceeded;
            next[neighbor] = current;
            queue.Add(neighbor);
        }
    }
    if (cancelled && cancelled->load(std::memory_order_relaxed))
        return PlanetGroundFlowBuildResult::Cancelled;
    _next.Swap(next);
    _snapshot = snapshot;
    _goal = goal;
    _reachableCount = queue.Count();
    return PlanetGroundFlowBuildResult::Success;
}

PlanetGroundFlowQueryResult PlanetGroundFlowField::FindNext(int32 start, int32& next) const
{
    if (!_snapshot)
        return PlanetGroundFlowQueryResult::FieldUnavailable;
    if (start < 0 || start >= _next.Count())
        return PlanetGroundFlowQueryResult::InvalidStart;
    if (_snapshot->_nodes[start].State == PlanetGroundTraversalState::Unknown)
        return PlanetGroundFlowQueryResult::StartUnavailable;
    if (_snapshot->_nodes[start].State == PlanetGroundTraversalState::Blocked)
        return PlanetGroundFlowQueryResult::StartBlocked;
    if (_next[start] < 0)
        return PlanetGroundFlowQueryResult::NoKnownPath;
    next = _next[start];
    return PlanetGroundFlowQueryResult::Success;
}

PlanetGroundFlowQueryResult PlanetGroundFlowField::FindPath(int32 start, int32 maxPathNodes,
    Array<int32>& path, const std::atomic<bool>* cancelled) const
{
    if (maxPathNodes <= 0)
        return PlanetGroundFlowQueryResult::InvalidBudget;
    if (cancelled && cancelled->load(std::memory_order_relaxed))
        return PlanetGroundFlowQueryResult::Cancelled;
    int32 next;
    const auto result = FindNext(start, next);
    if (result != PlanetGroundFlowQueryResult::Success)
        return result;
    Array<int32> replacement;
    int32 current = start;
    while (true)
    {
        if (cancelled && cancelled->load(std::memory_order_relaxed))
            return PlanetGroundFlowQueryResult::Cancelled;
        if (replacement.Count() == maxPathNodes)
            return PlanetGroundFlowQueryResult::BudgetExceeded;
        replacement.Add(current);
        if (current == _goal)
            break;
        current = _next[current];
    }
    if (cancelled && cancelled->load(std::memory_order_relaxed))
        return PlanetGroundFlowQueryResult::Cancelled;
    path.Swap(replacement);
    return PlanetGroundFlowQueryResult::Success;
}

struct PlanetGroundFlowJob::State
{
    std::shared_ptr<const PlanetGroundNavigation> Snapshot;
    std::shared_ptr<PlanetGroundFlowField> Field;
    PlanetGroundFlowBuildResult Result = PlanetGroundFlowBuildResult::SnapshotUnavailable;
    std::atomic<bool> Done{ false };
    std::atomic<bool> Cancelled{ false };
    bool UserCancelled = false;
    bool Stale = false;
};

PlanetGroundFlowJob::~PlanetGroundFlowJob()
{
    if (_state)
        _state->Cancelled.store(true, std::memory_order_relaxed);
}

PlanetGroundFlowSubmitResult PlanetGroundFlowJob::Submit(const PlanetGroundNavigationStore& store,
    int32 goal, int32 maxNodes, int32 maxVisited)
{
    if (!IsInMainThread())
        return PlanetGroundFlowSubmitResult::WrongThread;
    if (_state)
        return PlanetGroundFlowSubmitResult::Busy;
    if (maxNodes <= 0 || maxVisited <= 0)
        return PlanetGroundFlowSubmitResult::InvalidBudget;
    auto snapshot = store.GetSnapshot();
    if (!snapshot)
        return PlanetGroundFlowSubmitResult::SnapshotUnavailable;
    auto state = std::make_shared<State>();
    state->Snapshot = snapshot;
    state->Field = std::make_shared<PlanetGroundFlowField>();
    _state = state;
    const Function<void(int32)> job = [state, goal, maxNodes, maxVisited](int32)
    {
        state->Result = state->Field->Build(state->Snapshot, goal, maxNodes, maxVisited, &state->Cancelled);
        state->Done.store(true, std::memory_order_release);
    };
    JobSystem::Dispatch(job);
    return PlanetGroundFlowSubmitResult::Submitted;
}

PlanetGroundBatchCancelResult PlanetGroundFlowJob::Cancel()
{
    if (!IsInMainThread())
        return PlanetGroundBatchCancelResult::WrongThread;
    if (!_state)
        return PlanetGroundBatchCancelResult::NoBatch;
    _state->UserCancelled = true;
    _state->Cancelled.store(true, std::memory_order_relaxed);
    return PlanetGroundBatchCancelResult::Success;
}

PlanetGroundBatchTakeResult PlanetGroundFlowJob::TryTake(const PlanetGroundNavigationStore& store,
    PlanetGroundFlowBuildResult& buildResult, std::shared_ptr<const PlanetGroundFlowField>& field)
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
    if (!_state->Done.load(std::memory_order_acquire))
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
    buildResult = _state->Result;
    if (buildResult == PlanetGroundFlowBuildResult::Success)
        field = _state->Field;
    _state.reset();
    return PlanetGroundBatchTakeResult::Ready;
}
