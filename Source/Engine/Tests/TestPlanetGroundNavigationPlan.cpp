// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Navigation/PlanetGroundNavigationPlan.h"
#include "Engine/Navigation/PlanetGroundNavigationBuilder.h"
#include "Engine/Threading/JobSystem.h"
#include <ThirdParty/catch2/catch.hpp>
#include <limits>

namespace
{
    PlanetNavigationInvokerSnapshot GroundPlanInvoker(const Vector3& position)
    {
        PlanetNavigationInvokerSnapshot invoker;
        invoker.Position = position;
        invoker.Settings.GenerationRadius = 0.5;
        invoker.Settings.RemovalRadius = 2.0;
        invoker.Settings.Ground = true;
        invoker.Settings.Flying = false;
        return invoker;
    }
}

TEST_CASE("Planet ground invokers plan generation and retention cells")
{
    Array<PlanetNavigationInvokerSnapshot> invokers;
    invokers.Add(GroundPlanInvoker(Vector3(0.5f, 0.5f, 0.5f)));
    invokers.Add(GroundPlanInvoker(Vector3(0.5f, 0.5f, 0.5f)));
    auto flyingOnly = invokers[0];
    flyingOnly.Settings.Ground = false;
    flyingOnly.Settings.Flying = true;
    flyingOnly.Settings.GenerationRadius = -1.0;
    invokers.Add(flyingOnly);
    auto disabled = invokers[0];
    disabled.Settings.Enabled = false;
    disabled.Position.X = std::numeric_limits<Real>::quiet_NaN();
    invokers.Add(disabled);
    Array<Int3> existing;
    existing.Add(Int3(1, 0, 0));
    existing.Add(Int3(2, 0, 0));
    existing.Add(Int3(5, 0, 0));
    Array<PlanetGroundPatchPlan> plans;
    const auto report = PlanPlanetGroundNavigationPatches(Vector3::Zero, 1.0, 256, 36, invokers, existing, plans);
    REQUIRE(report.Result == PlanetGroundPlanResult::Success);
    CHECK(report.CellResult == PlanetNavigationCellResult::Success);
    CHECK(report.RegionResult == PlanetNavigationRegionResult::Success);
    CHECK(report.InvalidIndex == -1);
    REQUIRE(plans.Count() == 9);
    CHECK(plans[0].Coordinate == existing[0]);
    CHECK(plans[0].Action == PlanetNavigationRegionAction::Retain);
    CHECK(plans[0].InGenerationRange);
    CHECK(plans[1].Coordinate == existing[1]);
    CHECK(plans[1].Action == PlanetNavigationRegionAction::Retain);
    CHECK_FALSE(plans[1].InGenerationRange);
    CHECK(plans[2].Coordinate == existing[2]);
    CHECK(plans[2].Action == PlanetNavigationRegionAction::Remove);
    CHECK_FALSE(plans[2].InGenerationRange);
    int32 generated = 0;
    for (int32 i = 3; i < plans.Count(); i++)
    {
        CHECK(plans[i].Action == PlanetNavigationRegionAction::Generate);
        CHECK(plans[i].InGenerationRange);
        BoundingBox bounds;
        REQUIRE(TryGetPlanetNavigationCellBounds(Vector3::Zero, 1.0, plans[i].Coordinate, bounds));
        CHECK(plans[i].Bounds.Minimum == bounds.Minimum);
        CHECK(plans[i].Bounds.Maximum == bounds.Maximum);
        generated++;
        for (int32 j = 0; j < i; j++)
            CHECK(plans[i].Coordinate != plans[j].Coordinate);
    }
    CHECK(generated == 6);
}

TEST_CASE("Planet ground plan reports errors without replacing output")
{
    Array<PlanetNavigationInvokerSnapshot> invokers;
    auto ignored = GroundPlanInvoker(Vector3::Zero);
    ignored.Settings.Ground = false;
    ignored.Settings.Flying = true;
    invokers.Add(ignored);
    invokers.Add(GroundPlanInvoker(Vector3(0.5f, 0.5f, 0.5f)));
    invokers.Add(GroundPlanInvoker(Vector3(0.5f, 0.5f, 0.5f)));
    Array<Int3> existing;
    existing.Add(Int3(1, 0, 0));
    existing.Add(Int3(2, 0, 0));
    existing.Add(Int3(5, 0, 0));
    Array<PlanetGroundPatchPlan> plans;
    plans.AddOne().Coordinate = Int3(99, 99, 99);

    auto report = PlanPlanetGroundNavigationPatches(Vector3::Zero, 1.0, 256, 35, invokers, existing, plans);
    CHECK(report.Result == PlanetGroundPlanResult::RegionWorkLimitExceeded);
    CHECK(report.InvalidIndex == -1);
    report = PlanPlanetGroundNavigationPatches(Vector3::Zero, 1.0, 256, 0, invokers, existing, plans);
    CHECK(report.Result == PlanetGroundPlanResult::InvalidConfiguration);
    report = PlanPlanetGroundNavigationPatches(Vector3::Zero, 0.0, 256, 36, invokers, existing, plans);
    CHECK(report.Result == PlanetGroundPlanResult::CollectionFailed);
    CHECK(report.CellResult == PlanetNavigationCellResult::InvalidGrid);
    report = PlanPlanetGroundNavigationPatches(Vector3::Zero, 1.0, 2, 36, invokers, existing, plans);
    CHECK(report.Result == PlanetGroundPlanResult::CollectionFailed);
    CHECK(report.CellResult == PlanetNavigationCellResult::WorkLimitExceeded);
    CHECK(report.InvalidIndex == -1);
    invokers[2].Settings.RemovalRadius = 0.1;
    report = PlanPlanetGroundNavigationPatches(Vector3::Zero, 1.0, 256, 36, invokers, existing, plans);
    CHECK(report.Result == PlanetGroundPlanResult::CollectionFailed);
    CHECK(report.CellResult == PlanetNavigationCellResult::InvalidInvoker);
    CHECK(report.InvalidIndex == 2);
    invokers[2] = invokers[1];
    invokers[2].Position = Vector3((Real)1e20, 0, 0);
    report = PlanPlanetGroundNavigationPatches(Vector3::Zero, 1.0, 256, 36, invokers, existing, plans);
    CHECK(report.Result == PlanetGroundPlanResult::CollectionFailed);
    CHECK(report.CellResult == PlanetNavigationCellResult::CoordinateOutOfRange);
    CHECK(report.InvalidIndex == 2);
    invokers.Clear();
    existing.Clear();
    existing.Add(Int3(1, 0, 0));
    existing.Add(Int3(1, 0, 0));
    report = PlanPlanetGroundNavigationPatches(Vector3::Zero, 1.0, 10, 1, invokers, existing, plans);
    CHECK(report.Result == PlanetGroundPlanResult::CollectionFailed);
    CHECK(report.CellResult == PlanetNavigationCellResult::InvalidExistingCell);
    CHECK(report.InvalidIndex == 1);
    REQUIRE(plans.Count() == 1);
    CHECK(plans[0].Coordinate == Int3(99, 99, 99));
}

TEST_CASE("Planet ground scheduling cells hand off to explicit probe layouts")
{
    Array<PlanetNavigationInvokerSnapshot> invokers;
    auto invoker = GroundPlanInvoker(Vector3(125, 5, 5));
    invoker.Settings.GenerationRadius = 1.0;
    invoker.Settings.RemovalRadius = 2.0;
    invokers.Add(invoker);
    Array<Int3> existing;
    Array<PlanetGroundPatchPlan> plans;
    auto report = PlanPlanetGroundNavigationPatches(Vector3::Zero, 10.0, 100, 2, invokers, existing, plans);
    REQUIRE(report.Result == PlanetGroundPlanResult::Success);
    REQUIRE(plans.Count() == 1);
    CHECK(plans[0].Coordinate == Int3(12, 0, 0));
    CHECK(plans[0].Action == PlanetNavigationRegionAction::Generate);
    CHECK(plans[0].InGenerationRange);
    Array<PlanetGroundProbe> probes;
    PlanetGroundPatchFrame frame;
    const Vector3 chosenAnchor(125, 5, 5);
    REQUIRE(CreatePlanetGroundProbePatch(Vector3::Zero, chosenAnchor, 3, 1.0, 10.0f, 9,
        probes, frame) == PlanetGroundPatchResult::Success);
    REQUIRE(probes.Count() == 9);
    CHECK(probes[4].Origin == chosenAnchor);
    for (const auto& probe : probes)
        CHECK_FALSE(probe.GeometryReady);
    existing.Add(plans[0].Coordinate);
    invokers.Clear();
    report = PlanPlanetGroundNavigationPatches(Vector3::Zero, 10.0, 1, 1, invokers, existing, plans);
    REQUIRE(report.Result == PlanetGroundPlanResult::Success);
    REQUIRE(plans.Count() == 1);
    CHECK(plans[0].Action == PlanetNavigationRegionAction::Remove);
    CHECK_FALSE(plans[0].InGenerationRange);
}

TEST_CASE("Planet ground invoker planning accepts worker snapshots")
{
    if (JobSystem::GetThreadsCount() == 0)
        return;
    Array<PlanetNavigationInvokerSnapshot> invokers;
    invokers.Add(GroundPlanInvoker(Vector3(0.5f, 0.5f, 0.5f)));
    Array<Int3> existing;
    Array<PlanetGroundPatchPlan> plans;
    PlanetGroundPlanReport report;
    const Function<void(int32)> job = [&](int32)
    {
        report = PlanPlanetGroundNavigationPatches(Vector3::Zero, 1.0, 100, 14, invokers, existing, plans);
    };
    JobSystem::Dispatch(job);
    JobSystem::Wait();
    CHECK(report.Result == PlanetGroundPlanResult::Success);
    REQUIRE(plans.Count() == 7);
    for (const auto& plan : plans)
    {
        CHECK(plan.Action == PlanetNavigationRegionAction::Generate);
        CHECK(plan.InGenerationRange);
    }
}
