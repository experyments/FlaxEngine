// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigation.h"
#include "Engine/Core/Collections/Dictionary.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <vector>

namespace
{
    bool IsValidState(PlanetGroundTraversalState state)
    {
        return state == PlanetGroundTraversalState::Unknown || state == PlanetGroundTraversalState::Blocked ||
            state == PlanetGroundTraversalState::Clear;
    }

    bool IsValidSample(const PlanetGroundSample& sample)
    {
        if (sample.Status == PlanetGroundSampleStatus::PendingGeometry || sample.Status == PlanetGroundSampleStatus::NoHit)
            return true;
        if (sample.Status != PlanetGroundSampleStatus::Candidate && sample.Status != PlanetGroundSampleStatus::TooSteep)
            return false;
        return !sample.Position.IsNanOrInfinity() && !sample.Normal.IsNanOrInfinity() &&
            !sample.Up.IsNanOrInfinity() && sample.Normal.IsNormalized() && sample.Up.IsNormalized();
    }

    struct GroundSearchNode
    {
        int32 Index;
        int64 Cost;
        int32 Parent;
        bool Closed;
    };

    struct GroundQueueItem
    {
        int64 Score;
        int64 Cost;
        int32 Node;

        bool operator<(const GroundQueueItem& other) const
        {
            return Score == other.Score ? Cost < other.Cost : Score > other.Score;
        }
    };

    int64 GroundDistance(int32 a, int32 b, int32 side)
    {
        const int64 dx = (int64)(a % side) - b % side;
        const int64 dy = (int64)(a / side) - b / side;
        return (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
    }

    void BuildGroundSpatialIndex(int32* indices, const Array<PlanetGroundNode>& nodes, int32 begin, int32 end, int32 depth)
    {
        if (begin >= end)
            return;
        const int32 middle = begin + (end - begin) / 2;
        const int32 axis = depth % 3;
        std::nth_element(indices + begin, indices + middle, indices + end, [&](int32 a, int32 b)
        {
            const Real left = nodes[a].Sample.Position.Raw[axis];
            const Real right = nodes[b].Sample.Position.Raw[axis];
            return left == right ? a < b : left < right;
        });
        BuildGroundSpatialIndex(indices, nodes, begin, middle, depth + 1);
        BuildGroundSpatialIndex(indices, nodes, middle + 1, end, depth + 1);
    }

    struct GroundSpatialRange
    {
        int32 Begin;
        int32 End;
        int32 Depth;
        double MinimumDistance;
    };
}

PlanetGroundSnapshotResult PlanetGroundNavigation::Reset(int32 sideCount, int32 maxNodes,
    const Array<PlanetGroundNode>& nodes, int32& invalidIndex)
{
    invalidIndex = -1;
    if (sideCount <= 0 || sideCount % 2 == 0 || maxNodes <= 0)
        return PlanetGroundSnapshotResult::InvalidConfiguration;
    const int64 count = (int64)sideCount * sideCount;
    if (count > maxNodes || count > MAX_int32)
        return PlanetGroundSnapshotResult::WorkLimitExceeded;
    if (nodes.Count() != count)
        return PlanetGroundSnapshotResult::InvalidConfiguration;
    int32 clearCount = 0;
    for (int32 i = 0; i < nodes.Count(); i++)
    {
        const auto& node = nodes[i];
        if (!IsValidState(node.State) || !IsValidSample(node.Sample) ||
            (node.State == PlanetGroundTraversalState::Clear && node.Sample.Status != PlanetGroundSampleStatus::Candidate))
        {
            invalidIndex = i;
            return PlanetGroundSnapshotResult::InvalidNode;
        }
        if (node.State == PlanetGroundTraversalState::Clear)
            clearCount++;
        if (!IsValidState(node.Right) || !IsValidState(node.Forward) ||
            (i % sideCount == sideCount - 1 && node.Right != PlanetGroundTraversalState::Unknown) ||
            (i / sideCount == sideCount - 1 && node.Forward != PlanetGroundTraversalState::Unknown))
        {
            invalidIndex = i;
            return PlanetGroundSnapshotResult::InvalidConnection;
        }
    }
    for (int32 i = 0; i < nodes.Count(); i++)
    {
        const auto& node = nodes[i];
        if ((node.Right == PlanetGroundTraversalState::Clear &&
                (node.State != PlanetGroundTraversalState::Clear || nodes[i + 1].State != PlanetGroundTraversalState::Clear)) ||
            (node.Forward == PlanetGroundTraversalState::Clear &&
                (node.State != PlanetGroundTraversalState::Clear || nodes[i + sideCount].State != PlanetGroundTraversalState::Clear)))
        {
            invalidIndex = i;
            return PlanetGroundSnapshotResult::InvalidConnection;
        }
    }
    Array<int32> spatialIndices;
    if (clearCount > 0)
    {
        spatialIndices.EnsureCapacity(clearCount);
        for (int32 i = 0; i < nodes.Count(); i++)
        {
            if (nodes[i].State == PlanetGroundTraversalState::Clear)
                spatialIndices.Add(i);
        }
        BuildGroundSpatialIndex(spatialIndices.Get(), nodes, 0, spatialIndices.Count(), 0);
    }
    Array<PlanetGroundNode> replacement(nodes);
    _nodes.Swap(replacement);
    _spatialIndices.Swap(spatialIndices);
    _sideCount = sideCount;
    return PlanetGroundSnapshotResult::Success;
}

bool PlanetGroundNavigation::TryGetPoint(int32 index, Vector3& point) const
{
    if (index < 0 || index >= _nodes.Count() || _nodes[index].State != PlanetGroundTraversalState::Clear)
        return false;
    point = _nodes[index].Sample.Position;
    return true;
}

PlanetGroundNearestResult PlanetGroundNavigation::FindNearestNode(const Vector3& position, double maxDistance,
    int32 maxVisited, int32& index, double& distance, int32& visitedNodes) const
{
    visitedNodes = 0;
    if (position.IsNanOrInfinity())
        return PlanetGroundNearestResult::InvalidPosition;
    if (!std::isfinite(maxDistance) || maxDistance < 0.0)
        return PlanetGroundNearestResult::InvalidRadius;
    if (maxVisited <= 0)
        return PlanetGroundNearestResult::InvalidBudget;

    Array<GroundSpatialRange, InlinedAllocation<32>> pending;
    if (!_spatialIndices.IsEmpty())
        pending.Add({ 0, _spatialIndices.Count(), 0, 0.0 });
    double bestDistance = maxDistance;
    int32 bestIndex = -1;
    while (!pending.IsEmpty())
    {
        const auto range = pending.Last();
        pending.RemoveLast();
        if (range.MinimumDistance > std::nextafter(bestDistance, std::numeric_limits<double>::infinity()))
            continue;
        if (visitedNodes == maxVisited)
            return PlanetGroundNearestResult::BudgetExceeded;
        const int32 middle = range.Begin + (range.End - range.Begin) / 2;
        const int32 candidate = _spatialIndices[middle];
        const Vector3& point = _nodes[candidate].Sample.Position;
        const double dx = (double)position.X - (double)point.X;
        const double dy = (double)position.Y - (double)point.Y;
        const double dz = (double)position.Z - (double)point.Z;
        const double candidateDistance = std::hypot(dx, dy, dz);
        visitedNodes++;
        if (candidateDistance <= bestDistance &&
            (bestIndex < 0 || candidateDistance < bestDistance || candidate < bestIndex))
        {
            bestDistance = candidateDistance;
            bestIndex = candidate;
        }

        const int32 axis = range.Depth % 3;
        const double axisDelta = (double)position.Raw[axis] - (double)point.Raw[axis];
        double planeDistance = std::abs(axisDelta);
        if (std::isfinite(planeDistance) && planeDistance > 0.0)
            planeDistance = std::nextafter(planeDistance, 0.0);
        const double farMinimum = Math::Max(range.MinimumDistance, planeDistance);
        if (axisDelta <= 0.0)
        {
            if (middle + 1 < range.End)
                pending.Add({ middle + 1, range.End, range.Depth + 1, farMinimum });
            if (range.Begin < middle)
                pending.Add({ range.Begin, middle, range.Depth + 1, range.MinimumDistance });
        }
        else
        {
            if (range.Begin < middle)
                pending.Add({ range.Begin, middle, range.Depth + 1, farMinimum });
            if (middle + 1 < range.End)
                pending.Add({ middle + 1, range.End, range.Depth + 1, range.MinimumDistance });
        }
    }
    if (bestIndex < 0)
        return PlanetGroundNearestResult::NotFound;
    index = bestIndex;
    distance = bestDistance;
    return PlanetGroundNearestResult::Success;
}

PlanetGroundPathPointsResult PlanetGroundNavigation::GetPathPoints(const Array<int32>& path, int32 maxPoints,
    Array<Vector3>& points, int32& invalidIndex) const
{
    invalidIndex = -1;
    if (maxPoints <= 0)
        return PlanetGroundPathPointsResult::InvalidBudget;
    if (path.Count() > maxPoints)
        return PlanetGroundPathPointsResult::WorkLimitExceeded;
    if (path.IsEmpty())
        return PlanetGroundPathPointsResult::EmptyPath;

    Array<Vector3> result;
    result.EnsureCapacity(path.Count());
    for (int32 i = 0; i < path.Count(); i++)
    {
        const int32 current = path[i];
        if (current < 0 || current >= _nodes.Count() || _nodes[current].State != PlanetGroundTraversalState::Clear)
        {
            invalidIndex = i;
            return PlanetGroundPathPointsResult::InvalidNode;
        }
        if (i > 0)
        {
            const int32 previous = path[i - 1];
            const int64 delta = (int64)current - previous;
            PlanetGroundTraversalState connection = PlanetGroundTraversalState::Unknown;
            if (delta == 1 && previous / _sideCount == current / _sideCount)
                connection = _nodes[previous].Right;
            else if (delta == -1 && previous / _sideCount == current / _sideCount)
                connection = _nodes[current].Right;
            else if (delta == _sideCount)
                connection = _nodes[previous].Forward;
            else if (delta == -(int64)_sideCount)
                connection = _nodes[current].Forward;
            if (connection != PlanetGroundTraversalState::Clear)
            {
                invalidIndex = i;
                return PlanetGroundPathPointsResult::InvalidConnection;
            }
        }
        result.Add(_nodes[current].Sample.Position);
    }
    points.Swap(result);
    return PlanetGroundPathPointsResult::Success;
}

bool PlanetGroundNavigation::TryGetNeighbor(int32 current, int32 direction, int32& neighbor,
    PlanetGroundTraversalState& connection) const
{
    const int32 column = current % _sideCount;
    const int32 row = current / _sideCount;
    if (direction == 0 && column > 0)
    {
        neighbor = current - 1;
        connection = _nodes[neighbor].Right;
    }
    else if (direction == 1 && column < _sideCount - 1)
    {
        neighbor = current + 1;
        connection = _nodes[current].Right;
    }
    else if (direction == 2 && row > 0)
    {
        neighbor = current - _sideCount;
        connection = _nodes[neighbor].Forward;
    }
    else if (direction == 3 && row < _sideCount - 1)
    {
        neighbor = current + _sideCount;
        connection = _nodes[current].Forward;
    }
    else
        return false;
    return true;
}

PlanetGroundPathResult PlanetGroundNavigation::FindPath(int32 start, int32 goal, int32 maxExpanded,
    Array<int32>& path, const std::atomic<bool>* cancelled) const
{
    if (maxExpanded <= 0 || maxExpanded > MAX_int32 / 4)
        return PlanetGroundPathResult::InvalidBudget;
    if (cancelled && cancelled->load(std::memory_order_relaxed))
        return PlanetGroundPathResult::Cancelled;
    if (start < 0 || start >= _nodes.Count() || goal < 0 || goal >= _nodes.Count())
        return PlanetGroundPathResult::InvalidEndpoint;
    if (_nodes[start].State == PlanetGroundTraversalState::Unknown)
        return PlanetGroundPathResult::StartUnavailable;
    if (_nodes[start].State == PlanetGroundTraversalState::Blocked)
        return PlanetGroundPathResult::StartBlocked;
    if (_nodes[goal].State == PlanetGroundTraversalState::Unknown)
        return PlanetGroundPathResult::GoalUnavailable;
    if (_nodes[goal].State == PlanetGroundTraversalState::Blocked)
        return PlanetGroundPathResult::GoalBlocked;

    Array<GroundSearchNode> visited;
    Dictionary<int32, int32> indices;
    std::priority_queue<GroundQueueItem> open;
    visited.Add({ start, 0, -1, false });
    indices.Add(start, 0);
    open.push({ GroundDistance(start, goal, _sideCount), 0, 0 });
    bool missing = false;
    int32 expanded = 0;
    while (!open.empty())
    {
        if (cancelled && cancelled->load(std::memory_order_relaxed))
            return PlanetGroundPathResult::Cancelled;
        const auto item = open.top();
        open.pop();
        if (visited[item.Node].Closed || visited[item.Node].Cost != item.Cost)
            continue;
        if (visited[item.Node].Index == goal)
        {
            Array<int32> result;
            for (int32 index = item.Node; index != -1; index = visited[index].Parent)
            {
                if (cancelled && cancelled->load(std::memory_order_relaxed))
                    return PlanetGroundPathResult::Cancelled;
                result.Add(visited[index].Index);
            }
            result.Reverse();
            path.Swap(result);
            return PlanetGroundPathResult::Success;
        }
        if (expanded == maxExpanded)
            return PlanetGroundPathResult::BudgetExceeded;
        expanded++;
        visited[item.Node].Closed = true;
        const int32 current = visited[item.Node].Index;
        const int64 newCost = item.Cost + 1;
        for (int32 direction = 0; direction < 4; direction++)
        {
            int32 neighbor;
            PlanetGroundTraversalState connection;
            if (!TryGetNeighbor(current, direction, neighbor, connection))
                continue;
            const auto state = _nodes[neighbor].State;
            if (state == PlanetGroundTraversalState::Blocked || connection == PlanetGroundTraversalState::Blocked)
                continue;
            if (state == PlanetGroundTraversalState::Unknown || connection == PlanetGroundTraversalState::Unknown)
            {
                missing = true;
                continue;
            }
            int32 index;
            if (!indices.TryGet(neighbor, index))
            {
                index = visited.Count();
                visited.Add({ neighbor, newCost, item.Node, false });
                indices.Add(neighbor, index);
                open.push({ newCost + GroundDistance(neighbor, goal, _sideCount), newCost, index });
            }
            else if (!visited[index].Closed && newCost < visited[index].Cost)
            {
                visited[index].Cost = newCost;
                visited[index].Parent = item.Node;
                open.push({ newCost + GroundDistance(neighbor, goal, _sideCount), newCost, index });
            }
        }
    }
    return missing ? PlanetGroundPathResult::DataUnavailable : PlanetGroundPathResult::NoPath;
}
