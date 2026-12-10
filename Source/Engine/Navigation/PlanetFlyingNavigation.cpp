// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetFlyingNavigation.h"
#include <queue>
#include <vector>

namespace
{
    struct FlyingSearchNode
    {
        Int3 Coordinate;
        int64 Cost;
        int32 Parent;
        bool Closed;
    };

    struct FlyingQueueItem
    {
        int64 Score;
        int64 Cost;
        int32 Node;

        bool operator<(const FlyingQueueItem& other) const
        {
            return Score == other.Score ? Cost < other.Cost : Score > other.Score;
        }
    };

    int64 ManhattanDistance(const Int3& a, const Int3& b)
    {
        int64 result = 0;
        for (int32 axis = 0; axis < 3; axis++)
        {
            const int64 delta = (int64)a.Raw[axis] - (int64)b.Raw[axis];
            result += delta < 0 ? -delta : delta;
        }
        return result;
    }
}

PlanetFlyingSnapshotResult PlanetFlyingNavigation::Reset(const Array<PlanetFlyingCell>& cells, int32& invalidIndex)
{
    invalidIndex = -1;
    Dictionary<Int3, PlanetFlyingCellState> replacement;
    for (int32 i = 0; i < cells.Count(); i++)
    {
        const auto& cell = cells[i];
        if (cell.State != PlanetFlyingCellState::Clear && cell.State != PlanetFlyingCellState::Blocked)
        {
            invalidIndex = i;
            return PlanetFlyingSnapshotResult::InvalidCell;
        }
        if (replacement.ContainsKey(cell.Coordinate))
        {
            invalidIndex = i;
            return PlanetFlyingSnapshotResult::DuplicateCell;
        }
        replacement.Add(cell.Coordinate, cell.State);
    }
    _cells = MoveTemp(replacement);
    return PlanetFlyingSnapshotResult::Success;
}

PlanetFlyingPathResult PlanetFlyingNavigation::FindPath(const Int3& start, const Int3& goal, int32 maxExpanded, Array<Int3>& path) const
{
    return FindPath(start, goal, maxExpanded, path, nullptr);
}

PlanetFlyingPathResult PlanetFlyingNavigation::FindPath(const Int3& start, const Int3& goal, int32 maxExpanded,
    Array<Int3>& path, const std::atomic<bool>* cancelled) const
{
    if (maxExpanded <= 0 || maxExpanded > MAX_int32 / 6)
        return PlanetFlyingPathResult::InvalidBudget;
    if (cancelled && cancelled->load(std::memory_order_relaxed))
        return PlanetFlyingPathResult::Cancelled;
    PlanetFlyingCellState state;
    if (!_cells.TryGet(start, state))
        return PlanetFlyingPathResult::StartUnavailable;
    if (state == PlanetFlyingCellState::Blocked)
        return PlanetFlyingPathResult::StartBlocked;
    if (!_cells.TryGet(goal, state))
        return PlanetFlyingPathResult::GoalUnavailable;
    if (state == PlanetFlyingCellState::Blocked)
        return PlanetFlyingPathResult::GoalBlocked;

    Array<FlyingSearchNode> nodes;
    Dictionary<Int3, int32> indices;
    std::priority_queue<FlyingQueueItem> open;
    nodes.Add({ start, 0, -1, false });
    indices.Add(start, 0);
    open.push({ ManhattanDistance(start, goal), 0, 0 });
    bool missing = false;
    int32 expanded = 0;
    while (!open.empty())
    {
        if (cancelled && cancelled->load(std::memory_order_relaxed))
            return PlanetFlyingPathResult::Cancelled;
        const FlyingQueueItem item = open.top();
        open.pop();
        if (nodes[item.Node].Closed || nodes[item.Node].Cost != item.Cost)
            continue;
        if (nodes[item.Node].Coordinate == goal)
        {
            Array<Int3> result;
            for (int32 index = item.Node; index != -1; index = nodes[index].Parent)
            {
                if (cancelled && cancelled->load(std::memory_order_relaxed))
                    return PlanetFlyingPathResult::Cancelled;
                result.Add(nodes[index].Coordinate);
            }
            result.Reverse();
            path.Swap(result);
            return PlanetFlyingPathResult::Success;
        }
        if (expanded == maxExpanded)
            return PlanetFlyingPathResult::BudgetExceeded;
        expanded++;
        nodes[item.Node].Closed = true;
        const Int3 current = nodes[item.Node].Coordinate;
        const int64 newCost = item.Cost + 1;
        for (int32 axis = 0; axis < 3; axis++)
        {
            for (int32 direction = -1; direction <= 1; direction += 2)
            {
                if ((direction < 0 && current.Raw[axis] == MIN_int32) ||
                    (direction > 0 && current.Raw[axis] == MAX_int32))
                    continue;
                Int3 neighbor = current;
                neighbor.Raw[axis] += direction;
                if (!_cells.TryGet(neighbor, state))
                {
                    missing = true;
                    continue;
                }
                if (state == PlanetFlyingCellState::Blocked)
                    continue;
                int32 index;
                if (!indices.TryGet(neighbor, index))
                {
                    index = nodes.Count();
                    nodes.Add({ neighbor, newCost, item.Node, false });
                    indices.Add(neighbor, index);
                    open.push({ newCost + ManhattanDistance(neighbor, goal), newCost, index });
                }
                else if (!nodes[index].Closed && newCost < nodes[index].Cost)
                {
                    nodes[index].Cost = newCost;
                    nodes[index].Parent = item.Node;
                    open.push({ newCost + ManhattanDistance(neighbor, goal), newCost, index });
                }
            }
        }
    }
    return missing ? PlanetFlyingPathResult::DataUnavailable : PlanetFlyingPathResult::NoPath;
}
