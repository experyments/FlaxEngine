// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationRecastRoute.h"
#include "PlanetGroundNavigationRecastRouteInternal.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
    struct GroundRouteState
    {
        int32 Patch = -1;
        Vector3 Position = Vector3::Zero;
        double Cost = std::numeric_limits<double>::infinity();
        int32 Parent = -1;
        int32 HeapIndex = -1;
        bool Closed = false;
        Array<Vector3> Segment;
    };

    double RouteDistance(const Vector3& a, const Vector3& b)
    {
        const double x = (double)a.X - (double)b.X;
        const double y = (double)a.Y - (double)b.Y;
        const double z = (double)a.Z - (double)b.Z;
        const double scale = std::max(std::abs(x), std::max(std::abs(y), std::abs(z)));
        if (!std::isfinite(scale))
            return std::numeric_limits<double>::infinity();
        if (scale == 0.0)
            return 0.0;
        const double sx = x / scale, sy = y / scale, sz = z / scale;
        return scale * std::sqrt(sx * sx + sy * sy + sz * sz);
    }
}

bool IsPlanetGroundRecastRouteBudgetValid(const PlanetGroundRecastRouteBudget& budget)
{
    return !(budget.NearestExtents.IsNanOrInfinity() ||
        budget.NearestExtents.X <= 0 || budget.NearestExtents.Y <= 0 || budget.NearestExtents.Z <= 0 ||
        !std::isfinite(budget.PortalTolerance) || budget.PortalTolerance < 0 ||
        budget.MaxPortals < 0 || budget.MaxExpandedStates <= 0 || budget.MaxLocalQueries <= 0 ||
        budget.MaxSearchNodes < 4 || budget.MaxSearchNodes > 65535 || budget.MaxPolygons <= 0 ||
        budget.MaxPointsPerSegment < 2 || budget.MaxPointsPerSegment > MAX_int32 / 3 ||
        budget.MaxRetainedPoints <= 0 || budget.MaxOutputPoints <= 0);
}

void BuildPlanetGroundRecastRouteIndex(const PlanetGroundRecastStreamSnapshot& snapshot,
    const Array<PlanetGroundRecastPortal>& portals, const std::atomic<bool>* cancelled,
    PlanetGroundRecastRouteIndex& index)
{
    using Result = PlanetGroundRecastRouteResult;
    index.PatchEndpoints.Resize(snapshot.Patches.Count());
    for (int32 i = 0; i < snapshot.Patches.Count(); i++)
    {
        if (cancelled && cancelled->load(std::memory_order_relaxed))
        {
            index.SnapshotResult = Result::Cancelled;
            return;
        }
        const auto& coordinate = snapshot.Patches[i].Coordinate;
        if (index.PatchIndices.ContainsKey(coordinate))
        {
            index.SnapshotResult = Result::InvalidInput;
            return;
        }
        index.PatchIndices.Add(coordinate, i);
    }
    for (int32 i = 0; i < portals.Count(); i++)
    {
        if (cancelled && cancelled->load(std::memory_order_relaxed))
        {
            index.SnapshotResult = Result::Cancelled;
            return;
        }
        const auto& portal = portals[i];
        int32 from, to;
        const double distance = RouteDistance(portal.From, portal.To);
        if (portal.From.IsNanOrInfinity() || portal.To.IsNanOrInfinity() || portal.FromPatch == portal.ToPatch ||
            !index.PatchIndices.TryGet(portal.FromPatch, from) || !index.PatchIndices.TryGet(portal.ToPatch, to) ||
            !std::isfinite(distance))
        {
            index.PortalResult = Result::InvalidPortal;
            return;
        }
        auto& indexed = index.Portals.AddOne();
        indexed.FromPatch = from;
        indexed.ToPatch = to;
        indexed.From = portal.From;
        indexed.To = portal.To;
        indexed.Distance = distance;
        indexed.Bidirectional = portal.Bidirectional;
        index.PatchEndpoints[from].Add(2 + i * 2);
        index.PatchEndpoints[to].Add(3 + i * 2);
    }
}

PlanetGroundRecastRouteResult FindPlanetGroundRecastRoute(const PlanetGroundRecastStreamSnapshot& snapshot,
    const Array<PlanetGroundRecastPortal>& portals, const Int3& startPatch, const Vector3& start,
    const Int3& goalPatch, const Vector3& goal, const PlanetGroundRecastRouteBudget& budget, Array<Vector3>& points,
    const std::atomic<bool>* cancelled)
{
    using Result = PlanetGroundRecastRouteResult;
    if (start.IsNanOrInfinity() || goal.IsNanOrInfinity() || !IsPlanetGroundRecastRouteBudgetValid(budget) ||
        portals.Count() > (MAX_int32 - 2) / 2)
        return Result::InvalidInput;
    if (portals.Count() > budget.MaxPortals)
        return Result::BudgetExceeded;
    if (cancelled && cancelled->load(std::memory_order_relaxed))
        return Result::Cancelled;
    PlanetGroundRecastRouteIndex index;
    BuildPlanetGroundRecastRouteIndex(snapshot, portals, cancelled, index);
    return FindPlanetGroundRecastIndexedRoute(snapshot, index, startPatch, start, goalPatch, goal,
        budget, points, cancelled);
}

PlanetGroundRecastRouteResult FindPlanetGroundRecastIndexedRoute(const PlanetGroundRecastStreamSnapshot& snapshot,
    const PlanetGroundRecastRouteIndex& index, const Int3& startPatch, const Vector3& start,
    const Int3& goalPatch, const Vector3& goal, const PlanetGroundRecastRouteBudget& budget,
    Array<Vector3>& points, const std::atomic<bool>* cancelled)
{
    using Result = PlanetGroundRecastRouteResult;
    if (start.IsNanOrInfinity() || goal.IsNanOrInfinity() || !IsPlanetGroundRecastRouteBudgetValid(budget))
        return Result::InvalidInput;
    if (cancelled && cancelled->load(std::memory_order_relaxed))
        return Result::Cancelled;
    if (index.SnapshotResult != Result::Success)
        return index.SnapshotResult;
    int32 startIndex, goalIndex;
    if (!index.PatchIndices.TryGet(startPatch, startIndex) || !index.PatchIndices.TryGet(goalPatch, goalIndex))
        return Result::PatchUnavailable;
    if (index.PortalResult != Result::Success)
        return index.PortalResult;

    Array<GroundRouteState> states;
    states.Resize(2 + index.Portals.Count() * 2);
    states[0].Patch = startIndex;
    states[0].Position = start;
    states[0].Cost = 0.0;
    states[1].Patch = goalIndex;
    states[1].Position = goal;
    for (int32 i = 0; i < index.Portals.Count(); i++)
    {
        if (cancelled && cancelled->load(std::memory_order_relaxed))
            return Result::Cancelled;
        const auto& portal = index.Portals[i];
        states[2 + i * 2].Patch = portal.FromPatch;
        states[2 + i * 2].Position = portal.From;
        states[3 + i * 2].Patch = portal.ToPatch;
        states[3 + i * 2].Position = portal.To;
    }

    Array<int32> heap;
    const auto less = [&](int32 a, int32 b)
    {
        return states[a].Cost < states[b].Cost || (states[a].Cost == states[b].Cost && a < b);
    };
    const auto swapHeap = [&](int32 a, int32 b)
    {
        const int32 tmp = heap[a];
        heap[a] = heap[b];
        heap[b] = tmp;
        states[heap[a]].HeapIndex = a;
        states[heap[b]].HeapIndex = b;
    };
    const auto enqueue = [&](int32 state)
    {
        int32 position = states[state].HeapIndex;
        if (position < 0)
        {
            position = heap.Count();
            heap.Add(state);
            states[state].HeapIndex = position;
        }
        while (position > 0)
        {
            const int32 parent = (position - 1) / 2;
            if (!less(heap[position], heap[parent]))
                break;
            swapHeap(position, parent);
            position = parent;
        }
    };
    const auto dequeue = [&]()
    {
        const int32 result = heap[0];
        const int32 last = heap.Last();
        heap.RemoveLast();
        states[result].HeapIndex = -1;
        if (!heap.IsEmpty())
        {
            heap[0] = last;
            states[last].HeapIndex = 0;
            int32 position = 0;
            while (position < heap.Count() / 2)
            {
                const int32 left = position * 2 + 1;
                const int32 right = left + 1;
                const int32 child = right < heap.Count() && less(heap[right], heap[left]) ? right : left;
                if (!less(heap[child], heap[position]))
                    break;
                swapHeap(position, child);
                position = child;
            }
        }
        return result;
    };
    enqueue(0);
    int32 expanded = 0;
    int32 localQueries = 0;
    int64 retainedPoints = 0;
    for (;;)
    {
        if (cancelled && cancelled->load(std::memory_order_relaxed))
            return Result::Cancelled;
        if (heap.IsEmpty())
            return Result::NoKnownPath;
        const int32 current = dequeue();
        if (current == 1)
            break;
        if (expanded == budget.MaxExpandedStates)
            return Result::BudgetExceeded;
        expanded++;
        states[current].Closed = true;

        const auto relax = [&](int32 target, Array<Vector3>& segment, double cost) -> Result
        {
            if (!std::isfinite(cost))
                return Result::QueryFailed;
            const double nextCost = states[current].Cost + cost;
            if (!std::isfinite(nextCost))
                return Result::QueryFailed;
            auto& destination = states[target];
            if (destination.Closed || nextCost >= destination.Cost)
                return Result::Success;
            const int64 nextRetained = retainedPoints - destination.Segment.Count() + segment.Count();
            if (nextRetained > budget.MaxRetainedPoints)
                return Result::BudgetExceeded;
            retainedPoints = nextRetained;
            destination.Cost = nextCost;
            destination.Parent = current;
            destination.Segment.Swap(segment);
            enqueue(target);
            return Result::Success;
        };

        if (current >= 2)
        {
            const int32 portalIndex = (current - 2) / 2;
            const bool forward = (current - 2) % 2 == 0;
            if (forward || index.Portals[portalIndex].Bidirectional)
            {
                const int32 target = forward ? current + 1 : current - 1;
                Array<Vector3> segment;
                segment.Add(states[current].Position);
                segment.Add(states[target].Position);
                const Result relaxed = relax(target, segment, index.Portals[portalIndex].Distance);
                if (relaxed != Result::Success)
                    return relaxed;
            }
        }

        const auto& endpoints = index.PatchEndpoints[states[current].Patch];
        for (int32 endpoint = -1; endpoint < endpoints.Count(); endpoint++)
        {
            const int32 target = endpoint < 0 ? 1 : endpoints[endpoint];
            if (target == current || states[target].Closed || states[target].Patch != states[current].Patch)
                continue;
            if (cancelled && cancelled->load(std::memory_order_relaxed))
                return Result::Cancelled;
            if (localQueries == budget.MaxLocalQueries)
                return Result::BudgetExceeded;
            localQueries++;
            Array<Vector3> segment;
            const auto localResult = snapshot.Patches[states[current].Patch].Patch.FindPath(
                states[current].Position, states[target].Position, budget.NearestExtents,
                budget.MaxSearchNodes, budget.MaxPolygons, budget.MaxPointsPerSegment, segment);
            if (localResult == PlanetGroundRecastPathResult::BudgetExceeded)
                return Result::BudgetExceeded;
            if (localResult == PlanetGroundRecastPathResult::InvalidInput)
                return Result::InvalidInput;
            if (localResult == PlanetGroundRecastPathResult::PatchUnavailable || localResult == PlanetGroundRecastPathResult::QueryFailed)
                return Result::QueryFailed;
            if (localResult != PlanetGroundRecastPathResult::Success)
                continue;
            if (segment.IsEmpty())
                return Result::QueryFailed;
            const double fromOffset = RouteDistance(states[current].Position, segment[0]);
            const double toOffset = RouteDistance(states[target].Position, segment.Last());
            if (!std::isfinite(fromOffset) || !std::isfinite(toOffset))
                return Result::QueryFailed;
            if ((current >= 2 && fromOffset > budget.PortalTolerance) ||
                (target >= 2 && toOffset > budget.PortalTolerance))
                continue;
            double cost = fromOffset + toOffset;
            for (int32 i = 1; i < segment.Count(); i++)
                cost += RouteDistance(segment[i - 1], segment[i]);
            if (current >= 2)
                segment.Insert(0, states[current].Position);
            if (target >= 2)
                segment.Add(states[target].Position);
            const Result relaxed = relax(target, segment, cost);
            if (relaxed != Result::Success)
                return relaxed;
        }
    }

    Array<int32> chain;
    for (int32 state = 1; state != 0; state = states[state].Parent)
    {
        if (state < 0 || chain.Count() >= states.Count())
            return Result::QueryFailed;
        chain.Add(state);
    }
    int64 totalPoints = 0;
    for (const int32 state : chain)
    {
        totalPoints += states[state].Segment.Count();
        if (totalPoints > budget.MaxOutputPoints || totalPoints > MAX_int32)
            return Result::BudgetExceeded;
    }
    Array<Vector3> result;
    result.EnsureCapacity((int32)totalPoints);
    for (int32 i = chain.Count() - 1; i >= 0; i--)
        result.Add(states[chain[i]].Segment);
    if (cancelled && cancelled->load(std::memory_order_relaxed))
        return Result::Cancelled;
    points.Swap(result);
    return Result::Success;
}
