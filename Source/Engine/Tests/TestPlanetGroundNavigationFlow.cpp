// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Navigation/PlanetGroundNavigationFlow.h"
#include "Engine/Threading/JobSystem.h"
#include <ThirdParty/catch2/catch.hpp>

namespace
{
    Array<PlanetGroundNode> MakeFlowNodes()
    {
        Array<PlanetGroundNode> nodes;
        nodes.Resize(9);
        for (int32 i = 0; i < nodes.Count(); i++)
        {
            auto& node = nodes[i];
            node.Sample.Status = PlanetGroundSampleStatus::Candidate;
            node.Sample.Position = Vector3(i % 3, i / 3, 100);
            node.Sample.Normal = Vector3::UnitZ;
            node.Sample.Up = Vector3::UnitZ;
            node.State = PlanetGroundTraversalState::Clear;
            if (i % 3 != 2)
                node.Right = PlanetGroundTraversalState::Blocked;
            if (i / 3 != 2)
                node.Forward = PlanetGroundTraversalState::Blocked;
        }
        nodes[1].State = PlanetGroundTraversalState::Blocked;
        nodes[6].State = PlanetGroundTraversalState::Unknown;
        nodes[6].Sample.Status = PlanetGroundSampleStatus::PendingGeometry;
        nodes[0].Forward = PlanetGroundTraversalState::Clear;
        nodes[3].Right = PlanetGroundTraversalState::Clear;
        nodes[4].Right = PlanetGroundTraversalState::Clear;
        nodes[2].Forward = PlanetGroundTraversalState::Clear;
        nodes[7].Right = PlanetGroundTraversalState::Unknown;
        return nodes;
    }
}

TEST_CASE("Planet ground flow fields share shortest routes")
{
    PlanetGroundNavigationStore store;
    auto nodes = MakeFlowNodes();
    PlanetGroundSnapshotResult validation;
    int32 invalidIndex = -1;
    REQUIRE(store.Publish(3, 9, nodes, validation, invalidIndex) == PlanetGroundPublishResult::Success);
    const auto snapshot = store.GetSnapshot();
    PlanetGroundFlowField field;
    REQUIRE(field.Build(snapshot, 2, 9, 5) == PlanetGroundFlowBuildResult::Success);
    CHECK(field.GetSnapshot() == snapshot);
    CHECK(field.GetGoal() == 2);
    CHECK(field.GetReachableCount() == 5);

    const int32 starts[] = { 0, 3, 4, 5, 2 };
    for (const int32 start : starts)
    {
        Array<int32> flowPath;
        Array<int32> shortestPath;
        REQUIRE(field.FindPath(start, 5, flowPath) == PlanetGroundFlowQueryResult::Success);
        REQUIRE(snapshot->FindPath(start, 2, 9, shortestPath) == PlanetGroundPathResult::Success);
        REQUIRE(flowPath.Count() == shortestPath.Count());
        CHECK(flowPath[0] == start);
        CHECK(flowPath.Last() == 2);
        Array<Vector3> points;
        REQUIRE(snapshot->GetPathPoints(flowPath, 5, points, invalidIndex) == PlanetGroundPathPointsResult::Success);
        for (int32 i = 0; i < flowPath.Count(); i++)
        {
            int32 next = -1;
            REQUIRE(field.FindNext(flowPath[i], next) == PlanetGroundFlowQueryResult::Success);
            CHECK(next == (i + 1 < flowPath.Count() ? flowPath[i + 1] : 2));
        }
    }

    int32 next = 99;
    CHECK(field.FindNext(-1, next) == PlanetGroundFlowQueryResult::InvalidStart);
    CHECK(field.FindNext(9, next) == PlanetGroundFlowQueryResult::InvalidStart);
    CHECK(field.FindNext(1, next) == PlanetGroundFlowQueryResult::StartBlocked);
    CHECK(field.FindNext(6, next) == PlanetGroundFlowQueryResult::StartUnavailable);
    CHECK(field.FindNext(7, next) == PlanetGroundFlowQueryResult::NoKnownPath);
    CHECK(next == 99);

    Array<int32> output;
    output.Add(99);
    CHECK(field.FindPath(0, 4, output) == PlanetGroundFlowQueryResult::BudgetExceeded);
    CHECK(field.FindPath(0, 0, output) == PlanetGroundFlowQueryResult::InvalidBudget);
    CHECK(field.FindPath(7, 5, output) == PlanetGroundFlowQueryResult::NoKnownPath);
    std::atomic<bool> cancelled{ true };
    CHECK(field.FindPath(0, 5, output, &cancelled) == PlanetGroundFlowQueryResult::Cancelled);
    REQUIRE(output.Count() == 1);
    CHECK(output[0] == 99);
}

TEST_CASE("Planet ground flow field builds are bounded and transactional")
{
    PlanetGroundNavigationStore store;
    auto nodes = MakeFlowNodes();
    PlanetGroundSnapshotResult validation;
    int32 invalidIndex = -1;
    REQUIRE(store.Publish(3, 9, nodes, validation, invalidIndex) == PlanetGroundPublishResult::Success);
    const auto snapshot = store.GetSnapshot();
    PlanetGroundFlowField field;
    int32 next = 99;
    CHECK(field.FindNext(0, next) == PlanetGroundFlowQueryResult::FieldUnavailable);
    REQUIRE(field.Build(snapshot, 2, 9, 5) == PlanetGroundFlowBuildResult::Success);
    CHECK(field.Build(nullptr, 2, 9, 5) == PlanetGroundFlowBuildResult::SnapshotUnavailable);
    CHECK(field.Build(snapshot, 2, 0, 5) == PlanetGroundFlowBuildResult::InvalidBudget);
    CHECK(field.Build(snapshot, 2, 9, 0) == PlanetGroundFlowBuildResult::InvalidBudget);
    CHECK(field.Build(snapshot, 2, 8, 5) == PlanetGroundFlowBuildResult::WorkLimitExceeded);
    CHECK(field.Build(snapshot, -1, 9, 5) == PlanetGroundFlowBuildResult::InvalidGoal);
    CHECK(field.Build(snapshot, 9, 9, 5) == PlanetGroundFlowBuildResult::InvalidGoal);
    CHECK(field.Build(snapshot, 1, 9, 5) == PlanetGroundFlowBuildResult::GoalBlocked);
    CHECK(field.Build(snapshot, 6, 9, 5) == PlanetGroundFlowBuildResult::GoalUnavailable);
    CHECK(field.Build(snapshot, 2, 9, 4) == PlanetGroundFlowBuildResult::BudgetExceeded);
    std::atomic<bool> cancelled{ true };
    CHECK(field.Build(snapshot, 2, 9, 5, &cancelled) == PlanetGroundFlowBuildResult::Cancelled);
    CHECK(field.GetSnapshot() == snapshot);
    CHECK(field.GetGoal() == 2);
    CHECK(field.GetReachableCount() == 5);
    REQUIRE(field.FindNext(0, next) == PlanetGroundFlowQueryResult::Success);
    CHECK(next == 3);

    nodes[4].Right = PlanetGroundTraversalState::Unknown;
    REQUIRE(store.Publish(3, 9, nodes, validation, invalidIndex) == PlanetGroundPublishResult::Success);
    CHECK_FALSE(store.IsCurrent(field.GetSnapshot()));
    REQUIRE(field.Build(store.GetSnapshot(), 2, 9, 2) == PlanetGroundFlowBuildResult::Success);
    CHECK(field.GetReachableCount() == 2);
    CHECK(field.FindNext(0, next) == PlanetGroundFlowQueryResult::NoKnownPath);
}

TEST_CASE("Planet ground flow fields find shortest routes in a cyclic patch")
{
    auto nodes = MakeFlowNodes();
    for (int32 i = 0; i < nodes.Count(); i++)
    {
        nodes[i].State = PlanetGroundTraversalState::Clear;
        nodes[i].Sample.Status = PlanetGroundSampleStatus::Candidate;
        if (i % 3 != 2)
            nodes[i].Right = PlanetGroundTraversalState::Clear;
        if (i / 3 != 2)
            nodes[i].Forward = PlanetGroundTraversalState::Clear;
    }
    PlanetGroundNavigationStore store;
    PlanetGroundSnapshotResult validation;
    int32 invalidIndex = -1;
    REQUIRE(store.Publish(3, 9, nodes, validation, invalidIndex) == PlanetGroundPublishResult::Success);
    const auto snapshot = store.GetSnapshot();
    for (int32 goal = 0; goal < 9; goal++)
    {
        PlanetGroundFlowField field;
        REQUIRE(field.Build(snapshot, goal, 9, 9) == PlanetGroundFlowBuildResult::Success);
        CHECK(field.GetReachableCount() == 9);
        for (int32 start = 0; start < 9; start++)
        {
            Array<int32> path;
            REQUIRE(field.FindPath(start, 9, path) == PlanetGroundFlowQueryResult::Success);
            CHECK(path.Count() == Math::Abs(start % 3 - goal % 3) + Math::Abs(start / 3 - goal / 3) + 1);
            CHECK(path[0] == start);
            CHECK(path.Last() == goal);
            Array<Vector3> points;
            CHECK(snapshot->GetPathPoints(path, 9, points, invalidIndex) == PlanetGroundPathPointsResult::Success);
        }
    }
}

TEST_CASE("Planet ground flow jobs publish only current successful fields")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundNavigationStore store;
    auto nodes = MakeFlowNodes();
    PlanetGroundSnapshotResult validation;
    int32 invalidIndex = -1;
    PlanetGroundFlowJob job;
    PlanetGroundFlowBuildResult result = PlanetGroundFlowBuildResult::InvalidGoal;
    std::shared_ptr<const PlanetGroundFlowField> field;
    CHECK(job.Submit(store, 2, 0, 5) == PlanetGroundFlowSubmitResult::InvalidBudget);
    CHECK(job.Submit(store, 2, 9, 5) == PlanetGroundFlowSubmitResult::SnapshotUnavailable);
    CHECK(job.Cancel() == PlanetGroundBatchCancelResult::NoBatch);
    REQUIRE(store.Publish(3, 9, nodes, validation, invalidIndex) == PlanetGroundPublishResult::Success);

    SECTION("builds a reusable field")
    {
        REQUIRE(job.Submit(store, 2, 9, 5) == PlanetGroundFlowSubmitResult::Submitted);
        CHECK(job.Submit(store, 2, 9, 5) == PlanetGroundFlowSubmitResult::Busy);
        JobSystem::Wait();
        REQUIRE(job.TryTake(store, result, field) == PlanetGroundBatchTakeResult::Ready);
        REQUIRE(result == PlanetGroundFlowBuildResult::Success);
        REQUIRE(field);
        CHECK(store.IsCurrent(field->GetSnapshot()));
        int32 next = -1;
        REQUIRE(field->FindNext(0, next) == PlanetGroundFlowQueryResult::Success);
        CHECK(next == 3);
    }

    SECTION("reports a build failure without publishing a field")
    {
        REQUIRE(job.Submit(store, 1, 9, 5) == PlanetGroundFlowSubmitResult::Submitted);
        JobSystem::Wait();
        REQUIRE(job.TryTake(store, result, field) == PlanetGroundBatchTakeResult::Ready);
        CHECK(result == PlanetGroundFlowBuildResult::GoalBlocked);
        CHECK_FALSE(field);
    }

    SECTION("rejects an invalidated snapshot")
    {
        REQUIRE(job.Submit(store, 2, 9, 5) == PlanetGroundFlowSubmitResult::Submitted);
        REQUIRE(store.Invalidate());
        JobSystem::Wait();
        CHECK(job.TryTake(store, result, field) == PlanetGroundBatchTakeResult::Stale);
        CHECK(result == PlanetGroundFlowBuildResult::InvalidGoal);
        CHECK_FALSE(field);
    }

    SECTION("cancellation wins even after completion")
    {
        REQUIRE(job.Submit(store, 2, 9, 5) == PlanetGroundFlowSubmitResult::Submitted);
        JobSystem::Wait();
        REQUIRE(job.Cancel() == PlanetGroundBatchCancelResult::Success);
        CHECK(job.TryTake(store, result, field) == PlanetGroundBatchTakeResult::Cancelled);
        CHECK(result == PlanetGroundFlowBuildResult::InvalidGoal);
        CHECK_FALSE(field);
    }
}
