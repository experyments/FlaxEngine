// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationRecastStream.h"
#include "Engine/Core/Collections/Dictionary.h"
#include "Engine/Threading/Threading.h"
#include <cmath>

namespace
{
    bool ValidDependencyBounds(const BoundingBox& bounds)
    {
        return !bounds.Minimum.IsNanOrInfinity() && !bounds.Maximum.IsNanOrInfinity() &&
            bounds.Minimum.X <= bounds.Maximum.X && bounds.Minimum.Y <= bounds.Maximum.Y &&
            bounds.Minimum.Z <= bounds.Maximum.Z;
    }
}

bool PlanetGroundRecastStream::Reset(const Vector3& gridOrigin, double cellSize)
{
    if (!IsInMainThread() || gridOrigin.IsNanOrInfinity() || !std::isfinite(cellSize) || cellSize <= 0.0)
        return false;
    if (_batchInFlight)
        _jobs.Cancel();
    _snapshot.reset();
    _entries.Clear();
    _gridOrigin = gridOrigin;
    _cellSize = cellSize;
    _hasGeneration = false;
    _nextPrepareIndex = 0;
    _allInvalidated = true;
    return true;
}

void PlanetGroundRecastStream::NotifyUnboundedChange()
{
    _unboundedChange.store(true, std::memory_order_release);
}

bool PlanetGroundRecastStream::BeginExternalChange()
{
    if (!IsInMainThread() || _externalChanges == MAX_int32)
        return false;
    _externalChanges++;
    return true;
}

bool PlanetGroundRecastStream::EndExternalChange()
{
    if (!IsInMainThread() || _externalChanges == 0)
        return false;
    _externalChanges--;
    return true;
}

bool PlanetGroundRecastStream::InvalidateAll()
{
    if (!IsInMainThread())
        return false;
    if (_allInvalidated)
        return true;
    if (_batchInFlight)
        _jobs.Cancel();
    _snapshot.reset();
    for (auto& entry : _entries)
    {
        entry.Patch = PlanetGroundRecastPatch();
        entry.Ready = false;
        entry.Finished = false;
        entry.Building = false;
    }
    _allInvalidated = true;
    return true;
}

PlanetGroundRecastStreamInvalidationResult PlanetGroundRecastStream::InvalidateBounds(
    const BoundingBox& changedBounds, int32& count)
{
    if (!IsInMainThread())
        return PlanetGroundRecastStreamInvalidationResult::WrongThread;
    if (_cellSize <= 0.0)
        return PlanetGroundRecastStreamInvalidationResult::NotConfigured;
    if (!ValidDependencyBounds(changedBounds))
    {
        InvalidateAll();
        return PlanetGroundRecastStreamInvalidationResult::InvalidBounds;
    }
    if (_allInvalidated)
    {
        count = 0;
        return PlanetGroundRecastStreamInvalidationResult::Success;
    }
    int32 invalidated = 0;
    bool publishedChanged = false;
    for (auto& entry : _entries)
    {
        if ((!entry.Finished && !entry.Building) ||
            (ValidDependencyBounds(entry.DependencyBounds) && !entry.DependencyBounds.Intersects(changedBounds)))
            continue;
        publishedChanged = publishedChanged || entry.Ready;
        entry.Patch = PlanetGroundRecastPatch();
        entry.Ready = false;
        entry.Finished = false;
        entry.Building = false;
        invalidated++;
    }
    if (publishedChanged)
        _snapshot.reset();
    count = invalidated;
    return PlanetGroundRecastStreamInvalidationResult::Success;
}

std::shared_ptr<const PlanetGroundRecastStreamSnapshot> PlanetGroundRecastStream::GetSnapshot(uint64 currentGeneration) const
{
    ASSERT(IsInMainThread());
    return _externalChanges == 0 && !_unboundedChange.load(std::memory_order_acquire) && _hasGeneration && currentGeneration == _generation ? _snapshot : nullptr;
}

bool PlanetGroundRecastStream::IsCurrent(const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot,
    uint64 currentGeneration) const
{
    ASSERT(IsInMainThread());
    return _externalChanges == 0 && !_unboundedChange.load(std::memory_order_acquire) && snapshot && _hasGeneration && currentGeneration == _generation && snapshot == _snapshot;
}

PlanetGroundRecastStreamReport PlanetGroundRecastStream::Update(const Array<PlanetNavigationInvokerSnapshot>& invokers,
    uint64 generation, int32 maxPlanningWork, int64 maxRegionChecks, int32 maxStarts,
    const PlanetGroundRecastBatchBudget& batchBudget,
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)>& prepare)
{
    PlanetGroundRecastStreamReport report;
    if (!IsInMainThread())
    {
        report.Result = PlanetGroundRecastStreamResult::WrongThread;
        return report;
    }
    if (_externalChanges != 0)
    {
        report.Result = PlanetGroundRecastStreamResult::SceneBusy;
        return report;
    }
    if (_unboundedChange.exchange(false, std::memory_order_acq_rel))
        InvalidateAll();
    _allInvalidated = false;
    if (_cellSize <= 0.0 || maxPlanningWork <= 0 || maxRegionChecks <= 0 || maxStarts < 0 ||
        maxStarts > PlanetGroundRecastBuildJobs::MaxRequests || !prepare.IsBinded() ||
        batchBudget.MaxVertices <= 0 || batchBudget.MaxIndices <= 0 || batchBudget.MaxCells <= 0 || batchBudget.MaxRasterWork <= 0)
    {
        if (_batchInFlight)
            _jobs.Cancel();
        _entries.Clear();
        _snapshot.reset();
        _hasGeneration = false;
        report.Result = PlanetGroundRecastStreamResult::InvalidConfiguration;
        return report;
    }

    bool changed = false;
    if (!_hasGeneration || generation != _generation)
    {
        if (_batchInFlight)
            _jobs.Cancel();
        _entries.Clear();
        _snapshot.reset();
        _generation = generation;
        _hasGeneration = true;
        _nextPrepareIndex = 0;
        changed = true;
    }

    if (_batchInFlight)
    {
        Array<PlanetGroundRecastBuildResponse> responses;
        const auto take = _jobs.TryTake(generation, responses);
        if (take != PlanetGroundRecastBatchTakeResult::Pending)
        {
            _batchInFlight = false;
            if (take == PlanetGroundRecastBatchTakeResult::Ready)
            {
                Dictionary<Int3, int32> indices;
                for (int32 i = 0; i < _entries.Count(); i++)
                    indices.Add(_entries[i].Coordinate, i);
                for (const auto& response : responses)
                {
                    int32 index;
                    if (!indices.TryGet(response.Coordinate, index))
                        continue;
                    auto& entry = _entries[index];
                    if (!entry.Building || entry.BuildId != response.Id)
                        continue;
                    entry.Building = false;
                    if (response.Result == PlanetGroundRecastBuildResult::Success)
                    {
                        entry.Patch = response.Patch;
                        entry.Ready = true;
                        entry.Finished = true;
                        changed = true;
                    }
                    else if (response.Result == PlanetGroundRecastBuildResult::NoWalkableSurface)
                    {
                        entry.Finished = true;
                    }
                    else if (report.Result == PlanetGroundRecastStreamResult::Success)
                    {
                        report.Result = PlanetGroundRecastStreamResult::BuildFailed;
                        report.Build = response.Result;
                        report.Coordinate = response.Coordinate;
                    }
                }
            }
            else if (take != PlanetGroundRecastBatchTakeResult::Cancelled && take != PlanetGroundRecastBatchTakeResult::Stale)
            {
                _snapshot.reset();
                _entries.Clear();
                report.Result = PlanetGroundRecastStreamResult::SubmitFailed;
                return report;
            }
            else
            {
                for (auto& entry : _entries)
                    entry.Building = false;
            }
        }
    }

    Array<Int3> existing;
    Dictionary<Int3, int32> oldIndices;
    for (int32 i = 0; i < _entries.Count(); i++)
    {
        existing.Add(_entries[i].Coordinate);
        oldIndices.Add(_entries[i].Coordinate, i);
    }
    Array<PlanetGroundPatchPlan> plans;
    report.Plan = PlanPlanetGroundNavigationPatches(_gridOrigin, _cellSize, maxPlanningWork, maxRegionChecks,
        invokers, existing, plans);
    if (report.Plan.Result != PlanetGroundPlanResult::Success)
    {
        if (_batchInFlight)
            _jobs.Cancel();
        _entries.Clear();
        _snapshot.reset();
        report.Result = PlanetGroundRecastStreamResult::PlanningFailed;
        report.InvalidIndex = report.Plan.InvalidIndex;
        return report;
    }

    Array<Entry> next;
    Dictionary<Int3, int32> nextIndices;
    for (const auto& plan : plans)
    {
        if (plan.Action != PlanetNavigationRegionAction::Generate && plan.Action != PlanetNavigationRegionAction::Retain)
            continue;
        Entry entry;
        int32 oldIndex;
        if (oldIndices.TryGet(plan.Coordinate, oldIndex))
            entry = _entries[oldIndex];
        else
            entry.Coordinate = plan.Coordinate;
        nextIndices.Add(entry.Coordinate, next.Count());
        next.Add(entry);
    }
    for (const auto& entry : _entries)
        if (entry.Ready && !nextIndices.ContainsKey(entry.Coordinate))
            changed = true;
    _entries.Swap(next);

    if (!_batchInFlight && maxStarts > 0 && report.Result == PlanetGroundRecastStreamResult::Success)
    {
        Array<PlanetGroundRecastBuildRequest> requests;
        const int32 count = plans.Count();
        const int32 start = count > 0 ? _nextPrepareIndex % count : 0;
        int32 attempts = 0;
        for (int32 scanned = 0; scanned < count; scanned++)
        {
            const int32 planIndex = (int32)(((int64)start + scanned) % count);
            const auto& plan = plans[planIndex];
            int32 index;
            if (!plan.InGenerationRange || !nextIndices.TryGet(plan.Coordinate, index) ||
                _entries[index].Finished || _entries[index].Building)
                continue;
            PlanetGroundRecastBuildRequest request;
            attempts++;
            _nextPrepareIndex = (planIndex + 1) % count;
            const auto preparation = prepare(plan, request);
            if (preparation == PlanetGroundRecastPrepareResult::Pending)
            {
                if (attempts == maxStarts)
                    break;
                continue;
            }
            if (preparation != PlanetGroundRecastPrepareResult::Ready)
            {
                report.Result = PlanetGroundRecastStreamResult::PrepareFailed;
                report.Coordinate = plan.Coordinate;
                break;
            }
            if (_nextBuildId == MAX_uint64)
            {
                report.Result = PlanetGroundRecastStreamResult::IdentifierExhausted;
                break;
            }
            request.Coordinate = plan.Coordinate;
            request.Id = ++_nextBuildId;
            requests.Add(MoveTemp(request));
            if (attempts == maxStarts)
                break;
        }
        if (!requests.IsEmpty() && report.Result == PlanetGroundRecastStreamResult::Success)
        {
            report.Submit = _jobs.Submit(requests, generation, batchBudget, report.InvalidIndex);
            if (report.Submit != PlanetGroundRecastBatchSubmitResult::Submitted)
            {
                report.Result = PlanetGroundRecastStreamResult::SubmitFailed;
                if (report.InvalidIndex >= 0 && report.InvalidIndex < requests.Count())
                    report.Coordinate = requests[report.InvalidIndex].Coordinate;
            }
            else
            {
                _batchInFlight = true;
                for (const auto& request : requests)
                {
                    int32 index;
                    if (nextIndices.TryGet(request.Coordinate, index))
                    {
                        _entries[index].Building = true;
                        _entries[index].BuildId = request.Id;
                        _entries[index].DependencyBounds = request.DependencyBounds;
                    }
                }
            }
        }
    }

    if (changed || !_snapshot)
    {
        auto snapshot = std::make_shared<PlanetGroundRecastStreamSnapshot>();
        snapshot->Generation = generation;
        snapshot->GridOrigin = _gridOrigin;
        snapshot->CellSize = _cellSize;
        for (const auto& entry : _entries)
        {
            if (entry.Ready)
            {
                auto& patch = snapshot->Patches.AddOne();
                patch.Coordinate = entry.Coordinate;
                patch.Patch = entry.Patch;
            }
        }
        _snapshot = snapshot;
    }
    report.TrackedCells = _entries.Count();
    for (const auto& entry : _entries)
    {
        if (entry.Ready)
            report.ReadyPatches++;
        else if (!entry.Finished)
            report.PendingCells++;
    }
    report.BatchInFlight = _batchInFlight;
    return report;
}
