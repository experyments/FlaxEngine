// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationPlan.h"
#include <cmath>

PlanetGroundPlanReport PlanPlanetGroundNavigationPatches(const Vector3& gridOrigin, double cellSize,
    int32 maxPlanningWork, int64 maxRegionChecks, const Array<PlanetNavigationInvokerSnapshot>& invokers,
    const Array<Int3>& existingCoordinates, Array<PlanetGroundPatchPlan>& plans)
{
    PlanetGroundPlanReport report;
    if (maxRegionChecks <= 0)
    {
        report.Result = PlanetGroundPlanResult::InvalidConfiguration;
        return report;
    }
    if (gridOrigin.IsNanOrInfinity() || !std::isfinite(cellSize) || cellSize <= 0.0 ||
        maxPlanningWork <= 0 || maxPlanningWork > MAX_int32 / 2)
    {
        report.Result = PlanetGroundPlanResult::CollectionFailed;
        report.CellResult = PlanetNavigationCellResult::InvalidGrid;
        return report;
    }

    Array<PlanetNavigationInvokerSnapshot> groundInvokers;
    Array<int32> invokerIndices;
    for (int32 i = 0; i < invokers.Count(); i++)
    {
        const auto& invoker = invokers[i];
        if (!invoker.Settings.Enabled || !invoker.Settings.Ground)
            continue;
        if (invoker.Position.IsNanOrInfinity() ||
            ValidatePlanetNavigationInvoker(invoker.Settings) != PlanetNavigationInvokerCollectionResult::Success)
        {
            report.Result = PlanetGroundPlanResult::CollectionFailed;
            report.CellResult = PlanetNavigationCellResult::InvalidInvoker;
            report.InvalidIndex = i;
            return report;
        }
        auto copy = invoker;
        copy.Settings.Flying = false;
        groundInvokers.Add(copy);
        invokerIndices.Add(i);
    }
    if (existingCoordinates.Count() > maxPlanningWork)
    {
        report.Result = PlanetGroundPlanResult::CollectionFailed;
        report.CellResult = PlanetNavigationCellResult::WorkLimitExceeded;
        return report;
    }
    Array<PlanetNavigationCellKey> existing;
    for (const auto& coordinate : existingCoordinates)
    {
        PlanetNavigationCellKey key;
        key.Coordinate = coordinate;
        key.Type = PlanetNavigationRegionType::Ground;
        existing.Add(key);
    }

    Array<PlanetNavigationCell> candidates;
    report.CellResult = CollectPlanetNavigationCells(gridOrigin, cellSize, maxPlanningWork,
        groundInvokers, existing, candidates, report.InvalidIndex);
    if (report.CellResult != PlanetNavigationCellResult::Success)
    {
        report.Result = PlanetGroundPlanResult::CollectionFailed;
        if (report.InvalidIndex >= 0 && report.CellResult != PlanetNavigationCellResult::InvalidExistingCell)
            report.InvalidIndex = invokerIndices[report.InvalidIndex];
        return report;
    }
    if (!groundInvokers.IsEmpty() && (int64)candidates.Count() > maxRegionChecks / 2 / groundInvokers.Count())
    {
        report.Result = PlanetGroundPlanResult::RegionWorkLimitExceeded;
        return report;
    }

    Array<PlanetNavigationRegion> regions;
    for (const auto& candidate : candidates)
        regions.Add(candidate.Region);
    Array<PlanetNavigationRegionAction> actions;
    report.RegionResult = PlanPlanetNavigationRegions(groundInvokers, regions, actions, report.InvalidIndex);
    if (report.RegionResult != PlanetNavigationRegionResult::Success)
    {
        report.Result = PlanetGroundPlanResult::RegionPlanningFailed;
        if (report.RegionResult == PlanetNavigationRegionResult::InvalidInvoker && report.InvalidIndex >= 0)
            report.InvalidIndex = invokerIndices[report.InvalidIndex];
        return report;
    }
    for (auto& region : regions)
        region.Existing = false;
    Array<PlanetNavigationRegionAction> generationActions;
    report.RegionResult = PlanPlanetNavigationRegions(groundInvokers, regions, generationActions, report.InvalidIndex);
    if (report.RegionResult != PlanetNavigationRegionResult::Success)
    {
        report.Result = PlanetGroundPlanResult::RegionPlanningFailed;
        if (report.RegionResult == PlanetNavigationRegionResult::InvalidInvoker && report.InvalidIndex >= 0)
            report.InvalidIndex = invokerIndices[report.InvalidIndex];
        return report;
    }

    Array<PlanetGroundPatchPlan> result;
    result.EnsureCapacity(candidates.Count());
    for (int32 i = 0; i < candidates.Count(); i++)
    {
        auto& plan = result.AddOne();
        plan.Coordinate = candidates[i].Key.Coordinate;
        plan.Bounds = candidates[i].Region.Bounds;
        plan.Action = actions[i];
        plan.InGenerationRange = generationActions[i] == PlanetNavigationRegionAction::Generate;
    }
    plans.Swap(result);
    return report;
}
