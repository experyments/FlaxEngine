// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetFlyingNavigationStream.h"
#include "Engine/Physics/PhysicsScene.h"
#include "Engine/Threading/Threading.h"
#include <cmath>

bool PlanetFlyingNavigationStream::Reset(const Vector3& gridOrigin, double cellSize, double clearance, uint32 layerMask)
{
    if (!IsInMainThread() || gridOrigin.IsNanOrInfinity() || !std::isfinite(cellSize) || cellSize <= 0.0 ||
        !std::isfinite(clearance) || clearance < 0.0)
        return false;
    _snapshot.reset();
    _entries.Clear();
    _gridOrigin = gridOrigin;
    _cellSize = cellSize;
    _clearance = clearance;
    _layerMask = layerMask;
    _scene = nullptr;
    return true;
}

PlanetFlyingInvalidationResult PlanetFlyingNavigationStream::InvalidateBounds(const BoundingBox& changedBounds, int32& invalidated)
{
    if (!IsInMainThread())
        return PlanetFlyingInvalidationResult::WrongThread;
    if (_cellSize <= 0.0)
        return PlanetFlyingInvalidationResult::NotConfigured;
    if (changedBounds.Minimum.IsNanOrInfinity() || changedBounds.Maximum.IsNanOrInfinity() ||
        changedBounds.Minimum.X > changedBounds.Maximum.X || changedBounds.Minimum.Y > changedBounds.Maximum.Y ||
        changedBounds.Minimum.Z > changedBounds.Maximum.Z)
    {
        InvalidateAll();
        return PlanetFlyingInvalidationResult::InvalidBounds;
    }
    int32 count = 0;
    for (auto& entry : _entries)
    {
        if (entry.Ready && entry.QueryBounds.Minimum.X <= changedBounds.Maximum.X && entry.QueryBounds.Maximum.X >= changedBounds.Minimum.X &&
            entry.QueryBounds.Minimum.Y <= changedBounds.Maximum.Y && entry.QueryBounds.Maximum.Y >= changedBounds.Minimum.Y &&
            entry.QueryBounds.Minimum.Z <= changedBounds.Maximum.Z && entry.QueryBounds.Maximum.Z >= changedBounds.Minimum.Z)
        {
            entry.Ready = false;
            count++;
        }
    }
    if (count > 0)
        _snapshot.reset();
    invalidated = count;
    return PlanetFlyingInvalidationResult::Success;
}

bool PlanetFlyingNavigationStream::InvalidateAll()
{
    if (!IsInMainThread())
        return false;
    _snapshot.reset();
    for (auto& entry : _entries)
        entry.Ready = false;
    return true;
}

std::shared_ptr<const PlanetFlyingNavigation> PlanetFlyingNavigationStream::GetSnapshot() const
{
    ASSERT(IsInMainThread());
    return _snapshot;
}

bool PlanetFlyingNavigationStream::IsCurrent(const std::shared_ptr<const PlanetFlyingNavigation>& snapshot) const
{
    ASSERT(IsInMainThread());
    return snapshot && snapshot == _snapshot;
}

PlanetFlyingWorldResult PlanetFlyingNavigationStream::GetCellAtPosition(const Vector3& position, Int3& coordinate) const
{
    if (!IsInMainThread())
        return PlanetFlyingWorldResult::WrongThread;
    if (_cellSize <= 0.0)
        return PlanetFlyingWorldResult::NotConfigured;
    return TryGetPlanetNavigationCellAtPosition(_gridOrigin, _cellSize, position, coordinate)
        ? PlanetFlyingWorldResult::Success : PlanetFlyingWorldResult::InvalidPosition;
}

PlanetFlyingWorldResult PlanetFlyingNavigationStream::GetPathCenters(const std::shared_ptr<const PlanetFlyingNavigation>& snapshot,
    const Array<Int3>& cells, Array<Vector3>& centers, int32& invalidIndex) const
{
    if (!IsInMainThread())
        return PlanetFlyingWorldResult::WrongThread;
    invalidIndex = -1;
    if (!IsCurrent(snapshot))
        return PlanetFlyingWorldResult::StaleSnapshot;
    if (cells.IsEmpty())
        return PlanetFlyingWorldResult::EmptyPath;
    Array<Vector3> result;
    for (int32 i = 0; i < cells.Count(); i++)
    {
        Vector3 center;
        if (!TryGetPlanetNavigationCellCenter(_gridOrigin, _cellSize, cells[i], center))
        {
            invalidIndex = i;
            return PlanetFlyingWorldResult::InvalidCell;
        }
        result.Add(center);
    }
    centers.Swap(result);
    return PlanetFlyingWorldResult::Success;
}

PlanetFlyingStreamUpdate PlanetFlyingNavigationStream::Update(PhysicsScene* scene,
    const Array<PlanetNavigationInvokerSnapshot>& invokers, int32 maxPlanningWork, int32 maxSamples,
    const Function<bool(const BoundingBox&, double)>& isGeometryReady)
{
    PlanetFlyingStreamUpdate result;
    if (!IsInMainThread())
    {
        result.Result = PlanetFlyingStreamResult::WrongThread;
        return result;
    }

    if (_cellSize <= 0.0 || maxPlanningWork <= 0 || maxSamples < 0 || !isGeometryReady.IsBinded())
    {
        InvalidateAll();
        result.Result = PlanetFlyingStreamResult::InvalidConfiguration;
        return result;
    }
    if (_scene && _scene != scene)
        InvalidateAll();

    Array<PlanetFlyingCellRequest> emptyRequests;
    Array<PlanetFlyingCell> emptyOutput;
    result.BuildResult = ClassifyPlanetFlyingCells(scene, _gridOrigin, _cellSize, _clearance, _layerMask,
        emptyRequests, emptyOutput, result.InvalidIndex);
    if (result.BuildResult != PlanetFlyingBuildResult::Success)
    {
        InvalidateAll();
        result.Result = PlanetFlyingStreamResult::ClassificationFailed;
        return result;
    }

    Array<PlanetNavigationInvokerSnapshot> flyingInvokers;
    for (const auto& invoker : invokers)
    {
        if (invoker.Settings.Enabled && invoker.Settings.Flying)
        {
            auto copy = invoker;
            copy.Settings.Ground = false;
            flyingInvokers.Add(copy);
        }
    }
    Array<PlanetNavigationCellKey> existing;
    Dictionary<Int3, int32> oldIndices;
    for (int32 i = 0; i < _entries.Count(); i++)
    {
        PlanetNavigationCellKey key;
        key.Coordinate = _entries[i].Coordinate;
        key.Type = PlanetNavigationRegionType::Flying;
        existing.Add(key);
        oldIndices.Add(key.Coordinate, i);
    }
    Array<PlanetNavigationCell> candidates;
    result.PlanningResult = CollectPlanetNavigationCells(_gridOrigin, _cellSize, maxPlanningWork,
        flyingInvokers, existing, candidates, result.InvalidIndex);
    if (result.PlanningResult != PlanetNavigationCellResult::Success)
    {
        InvalidateAll();
        result.Result = PlanetFlyingStreamResult::PlanningFailed;
        return result;
    }
    Array<PlanetNavigationRegion> regions;
    for (const auto& candidate : candidates)
        regions.Add(candidate.Region);
    Array<PlanetNavigationRegionAction> actions;
    result.RegionResult = PlanPlanetNavigationRegions(flyingInvokers, regions, actions, result.InvalidIndex);
    if (result.RegionResult != PlanetNavigationRegionResult::Success)
    {
        InvalidateAll();
        result.Result = PlanetFlyingStreamResult::PlanningFailed;
        return result;
    }

    for (auto& region : regions)
        region.Existing = false;
    Array<PlanetNavigationRegionAction> generationActions;
    result.RegionResult = PlanPlanetNavigationRegions(flyingInvokers, regions, generationActions, result.InvalidIndex);
    if (result.RegionResult != PlanetNavigationRegionResult::Success)
    {
        InvalidateAll();
        result.Result = PlanetFlyingStreamResult::PlanningFailed;
        return result;
    }

    Array<Entry> next;
    Array<PlanetFlyingCellRequest> requests;
    Array<int32> requestIndices;
    Dictionary<Int3, int32> nextIndices;
    for (int32 i = 0; i < candidates.Count(); i++)
    {
        if (actions[i] != PlanetNavigationRegionAction::Generate && actions[i] != PlanetNavigationRegionAction::Retain)
            continue;
        const auto& candidate = candidates[i];
        Entry entry;
        entry.Coordinate = candidate.Key.Coordinate;
        entry.Bounds = candidate.Region.Bounds;
        int32 oldIndex;
        if (oldIndices.TryGet(entry.Coordinate, oldIndex))
        {
            entry.State = _entries[oldIndex].State;
            entry.Ready = _entries[oldIndex].Ready;
            if (entry.Ready)
                entry.QueryBounds = _entries[oldIndex].QueryBounds;
        }
        const bool ready = isGeometryReady(entry.Bounds, _clearance);
        if (!ready)
            entry.Ready = false;
        else if (!entry.Ready && generationActions[i] == PlanetNavigationRegionAction::Generate && requests.Count() < maxSamples)
        {
            PlanetFlyingCellRequest request;
            request.Coordinate = entry.Coordinate;
            request.GeometryReady = true;
            requests.Add(request);
            requestIndices.Add(next.Count());
        }
        nextIndices.Add(entry.Coordinate, next.Count());
        next.Add(entry);
    }

    Array<PlanetFlyingCell> classified;
    result.BuildResult = ClassifyPlanetFlyingCells(scene, _gridOrigin, _cellSize, _clearance, _layerMask,
        requests, classified, result.InvalidIndex);
    if (result.BuildResult != PlanetFlyingBuildResult::Success)
    {
        InvalidateAll();
        result.Result = PlanetFlyingStreamResult::ClassificationFailed;
        return result;
    }
    for (int32 i = 0; i < classified.Count(); i++)
    {
        auto& entry = next[requestIndices[i]];
        if (!TryGetPlanetFlyingQueryBounds(entry.Bounds, scene->GetOrigin(), _clearance, entry.QueryBounds))
        {
            InvalidateAll();
            result.Result = PlanetFlyingStreamResult::ClassificationFailed;
            result.BuildResult = PlanetFlyingBuildResult::InvalidCell;
            result.InvalidIndex = i;
            return result;
        }
        entry.State = classified[i].State;
        entry.Ready = true;
    }

    bool changed = !_snapshot;
    for (const auto& entry : _entries)
    {
        int32 index;
        if (entry.Ready && (!nextIndices.TryGet(entry.Coordinate, index) ||
            !next[index].Ready || next[index].State != entry.State))
            changed = true;
    }
    Array<PlanetFlyingCell> readyCells;
    for (const auto& entry : next)
    {
        if (!entry.Ready)
            continue;
        int32 index;
        if (!oldIndices.TryGet(entry.Coordinate, index) || !_entries[index].Ready || _entries[index].State != entry.State)
            changed = true;
        PlanetFlyingCell cell;
        cell.Coordinate = entry.Coordinate;
        cell.State = entry.State;
        readyCells.Add(cell);
    }
    if (changed)
    {
        auto snapshot = std::make_shared<PlanetFlyingNavigation>();
        result.SnapshotResult = snapshot->Reset(readyCells, result.InvalidIndex);
        if (result.SnapshotResult != PlanetFlyingSnapshotResult::Success)
        {
            InvalidateAll();
            result.Result = PlanetFlyingStreamResult::SnapshotFailed;
            return result;
        }
        _snapshot = snapshot;
    }
    _entries.Swap(next);
    _scene = scene;
    result.TrackedCells = _entries.Count();
    result.ReadyCells = readyCells.Count();
    result.PendingCells = result.TrackedCells - result.ReadyCells;
    return result;
}
