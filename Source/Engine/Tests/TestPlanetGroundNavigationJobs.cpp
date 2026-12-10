// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Navigation/PlanetGroundNavigationJobs.h"
#include "Engine/Threading/JobSystem.h"
#include <ThirdParty/catch2/catch.hpp>

namespace
{
    Array<PlanetGroundNode> MakeGroundJobNodes()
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
        nodes[0].Forward = PlanetGroundTraversalState::Clear;
        nodes[3].Right = PlanetGroundTraversalState::Clear;
        nodes[4].Right = PlanetGroundTraversalState::Clear;
        nodes[2].Forward = PlanetGroundTraversalState::Clear;
        return nodes;
    }
}

TEST_CASE("Planet ground navigation snapshot publication")
{
    PlanetGroundNavigationStore store;
    auto nodes = MakeGroundJobNodes();
    PlanetGroundSnapshotResult validation = PlanetGroundSnapshotResult::InvalidNode;
    int32 invalidIndex = 99;
    CHECK_FALSE(store.GetSnapshot());
    REQUIRE(store.Publish(3, 9, nodes, validation, invalidIndex) == PlanetGroundPublishResult::Success);
    CHECK(validation == PlanetGroundSnapshotResult::Success);
    CHECK(invalidIndex == -1);
    const auto first = store.GetSnapshot();
    REQUIRE(first);
    CHECK(store.IsCurrent(first));

    nodes[0].Sample.Position = Vector3(9, 9, 9);
    Vector3 point;
    REQUIRE(first->TryGetPoint(0, point));
    CHECK(point == Vector3(0, 0, 100));
    nodes[0].Right = PlanetGroundTraversalState::Clear;
    CHECK(store.Publish(3, 9, nodes, validation, invalidIndex) == PlanetGroundPublishResult::InvalidSnapshot);
    CHECK(validation == PlanetGroundSnapshotResult::InvalidConnection);
    CHECK(invalidIndex == 0);
    CHECK(store.IsCurrent(first));
    CHECK(store.Publish(2, 9, nodes, validation, invalidIndex) == PlanetGroundPublishResult::InvalidSnapshot);
    CHECK(validation == PlanetGroundSnapshotResult::InvalidConfiguration);
    CHECK(invalidIndex == -1);
    CHECK(store.IsCurrent(first));

    nodes = MakeGroundJobNodes();
    REQUIRE(store.Publish(3, 9, nodes, validation, invalidIndex) == PlanetGroundPublishResult::Success);
    const auto second = store.GetSnapshot();
    REQUIRE(second);
    CHECK_FALSE(store.IsCurrent(first));
    CHECK(store.IsCurrent(second));
    Array<int32> path;
    REQUIRE(first->FindPath(0, 2, 10, path) == PlanetGroundPathResult::Success);
    CHECK(path.Count() == 5);
    REQUIRE(store.Invalidate());
    CHECK_FALSE(store.IsCurrent(second));
    CHECK_FALSE(store.IsCurrent(nullptr));
    CHECK_FALSE(store.GetSnapshot());
}

TEST_CASE("Planet ground navigation job validation")
{
    PlanetGroundNavigationStore store;
    PlanetGroundNavigationJobs jobs;
    Array<PlanetGroundPathRequest> requests;
    int32 invalidIndex = 99;
    CHECK(jobs.Submit(store, requests, 10, invalidIndex) == PlanetGroundBatchSubmitResult::InvalidCount);
    CHECK(invalidIndex == -1);
    requests.Resize(PlanetGroundNavigationJobs::MaxRequests + 1);
    CHECK(jobs.Submit(store, requests, 10, invalidIndex) == PlanetGroundBatchSubmitResult::InvalidCount);
    requests.Resize(2);
    requests[0].MaxExpanded = 5;
    requests[1].MaxExpanded = 6;
    CHECK(jobs.Submit(store, requests, 10, invalidIndex) == PlanetGroundBatchSubmitResult::InvalidBudget);
    CHECK(invalidIndex == 1);
    requests[1].MaxExpanded = 0;
    CHECK(jobs.Submit(store, requests, 20, invalidIndex) == PlanetGroundBatchSubmitResult::InvalidBudget);
    CHECK(invalidIndex == 1);
    requests[1].MaxExpanded = MAX_int32 / 4 + 1;
    CHECK(jobs.Submit(store, requests, MAX_int64, invalidIndex) == PlanetGroundBatchSubmitResult::InvalidBudget);
    CHECK(invalidIndex == 1);
    requests[1].MaxExpanded = 6;
    CHECK(jobs.Submit(store, requests, 0, invalidIndex) == PlanetGroundBatchSubmitResult::InvalidBudget);
    CHECK(invalidIndex == -1);
    CHECK(jobs.Submit(store, requests, 11, invalidIndex) == PlanetGroundBatchSubmitResult::SnapshotUnavailable);
    CHECK(jobs.Cancel() == PlanetGroundBatchCancelResult::NoBatch);
    Array<PlanetGroundPathResponse> responses;
    std::shared_ptr<const PlanetGroundNavigation> snapshot;
    CHECK(jobs.TryTake(store, responses, snapshot) == PlanetGroundBatchTakeResult::NoBatch);
}

TEST_CASE("Planet ground navigation jobs reject worker-thread control")
{
    if (JobSystem::GetThreadsCount() == 0)
        return;
    PlanetGroundNavigationStore store;
    PlanetGroundNavigationJobs jobs;
    Array<PlanetGroundNode> nodes;
    Array<PlanetGroundPathRequest> requests;
    Array<PlanetGroundPathResponse> responses;
    std::shared_ptr<const PlanetGroundNavigation> snapshot;
    PlanetGroundSnapshotResult validation = PlanetGroundSnapshotResult::InvalidNode;
    PlanetGroundPublishResult publish = PlanetGroundPublishResult::Success;
    PlanetGroundBatchSubmitResult submit = PlanetGroundBatchSubmitResult::Submitted;
    PlanetGroundBatchCancelResult cancel = PlanetGroundBatchCancelResult::Success;
    PlanetGroundBatchTakeResult take = PlanetGroundBatchTakeResult::Ready;
    PlanetGroundPathPointsResult world = PlanetGroundPathPointsResult::Success;
    PlanetGroundNearestResult nearest = PlanetGroundNearestResult::Success;
    bool invalidated = true;
    int32 invalidIndex = 99;
    int32 worldInvalidIndex = 99;
    Array<int32> path;
    Array<Vector3> points;
    points.Add(Vector3(9, 8, 7));
    int32 nearestIndex = 99;
    double nearestDistance = 99.0;
    int32 visited = 99;
    const Function<void(int32)> job = [&](int32)
    {
        publish = store.Publish(1, 1, nodes, validation, invalidIndex);
        invalidated = store.Invalidate();
        submit = jobs.Submit(store, requests, 1, invalidIndex);
        cancel = jobs.Cancel();
        take = jobs.TryTake(store, responses, snapshot);
        world = store.GetPathPoints(snapshot, path, 1, points, worldInvalidIndex);
        nearest = store.FindNearestNode(snapshot, Vector3::Zero, 1.0, 1, nearestIndex, nearestDistance, visited);
    };
    JobSystem::Dispatch(job);
    JobSystem::Wait();
    CHECK(publish == PlanetGroundPublishResult::WrongThread);
    CHECK(validation == PlanetGroundSnapshotResult::InvalidNode);
    CHECK_FALSE(invalidated);
    CHECK(submit == PlanetGroundBatchSubmitResult::WrongThread);
    CHECK(cancel == PlanetGroundBatchCancelResult::WrongThread);
    CHECK(take == PlanetGroundBatchTakeResult::WrongThread);
    CHECK(invalidIndex == -1);
    CHECK(world == PlanetGroundPathPointsResult::WrongThread);
    CHECK(worldInvalidIndex == 99);
    CHECK(nearest == PlanetGroundNearestResult::WrongThread);
    CHECK(nearestIndex == 99);
    CHECK(nearestDistance == 99.0);
    CHECK(visited == 99);
    REQUIRE(points.Count() == 1);
    CHECK(points[0] == Vector3(9, 8, 7));
}

TEST_CASE("Planet ground navigation jobs use immutable current snapshots")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundNavigationStore store;
    auto nodes = MakeGroundJobNodes();
    PlanetGroundSnapshotResult validation;
    int32 invalidIndex = -1;
    REQUIRE(store.Publish(3, 9, nodes, validation, invalidIndex) == PlanetGroundPublishResult::Success);
    PlanetGroundNavigationJobs jobs;
    Array<PlanetGroundPathRequest> requests;
    PlanetGroundPathRequest request;
    request.Id = 11;
    request.Start = 0;
    request.Goal = 2;
    request.MaxExpanded = 10;
    requests.Add(request);
    request.Id = 22;
    request.Start = 9;
    requests.Add(request);
    Array<PlanetGroundPathResponse> responses;
    std::shared_ptr<const PlanetGroundNavigation> snapshot;

    SECTION("world endpoints feed a path request on the same snapshot")
    {
        snapshot = store.GetSnapshot();
        REQUIRE(snapshot);
        int32 start = -1;
        int32 goal = -1;
        double distance = -1.0;
        int32 visited = 0;
        REQUIRE(store.FindNearestNode(snapshot, Vector3(0, 0, 100), 0.0, 9, start, distance, visited) == PlanetGroundNearestResult::Success);
        CHECK(start == 0);
        CHECK(distance == 0.0);
        REQUIRE(store.FindNearestNode(snapshot, Vector3(2, 0, 100), 0.0, 9, goal, distance, visited) == PlanetGroundNearestResult::Success);
        CHECK(goal == 2);
        requests.Resize(1);
        requests[0].Start = start;
        requests[0].Goal = goal;
        REQUIRE(store.IsCurrent(snapshot));
        REQUIRE(jobs.Submit(store, requests, 10, invalidIndex) == PlanetGroundBatchSubmitResult::Submitted);
        JobSystem::Wait();
        REQUIRE(jobs.TryTake(store, responses, snapshot) == PlanetGroundBatchTakeResult::Ready);
        REQUIRE(responses.Count() == 1);
        CHECK(responses[0].Result == PlanetGroundPathResult::Success);
        REQUIRE(responses[0].Path.Count() == 5);
        CHECK(responses[0].Path[0] == start);
        CHECK(responses[0].Path[4] == goal);
        REQUIRE(store.Invalidate());
        start = 99;
        distance = 99.0;
        visited = 99;
        CHECK(store.FindNearestNode(snapshot, Vector3::Zero, 1.0, 9, start, distance, visited) == PlanetGroundNearestResult::StaleSnapshot);
        CHECK(start == 99);
        CHECK(distance == 99.0);
        CHECK(visited == 0);
    }

    SECTION("returns ordered results and the exact snapshot")
    {
        REQUIRE(jobs.Submit(store, requests, 20, invalidIndex) == PlanetGroundBatchSubmitResult::Submitted);
        CHECK(jobs.Submit(store, requests, 20, invalidIndex) == PlanetGroundBatchSubmitResult::Busy);
        requests[0].Id = 999;
        requests[0].Goal = 0;
        JobSystem::Wait();
        REQUIRE(jobs.TryTake(store, responses, snapshot) == PlanetGroundBatchTakeResult::Ready);
        REQUIRE(snapshot);
        CHECK(store.IsCurrent(snapshot));
        REQUIRE(responses.Count() == 2);
        CHECK(responses[0].Id == 11);
        CHECK(responses[0].Result == PlanetGroundPathResult::Success);
        REQUIRE(responses[0].Path.Count() == 5);
        CHECK(responses[0].Path[0] == 0);
        CHECK(responses[0].Path[1] == 3);
        CHECK(responses[0].Path[2] == 4);
        CHECK(responses[0].Path[3] == 5);
        CHECK(responses[0].Path[4] == 2);
        Array<Vector3> points;
        REQUIRE(store.GetPathPoints(snapshot, responses[0].Path, 5, points, invalidIndex) == PlanetGroundPathPointsResult::Success);
        CHECK(invalidIndex == -1);
        REQUIRE(points.Count() == 5);
        CHECK(points[0] == Vector3(0, 0, 100));
        CHECK(points[2] == Vector3(1, 1, 100));
        CHECK(points[4] == Vector3(2, 0, 100));
        CHECK(responses[1].Id == 22);
        CHECK(responses[1].Result == PlanetGroundPathResult::InvalidEndpoint);
        CHECK(responses[1].Path.IsEmpty());
        REQUIRE(store.Invalidate());
        CHECK_FALSE(store.IsCurrent(snapshot));
        CHECK(store.GetPathPoints(snapshot, responses[0].Path, 5, points, invalidIndex) == PlanetGroundPathPointsResult::StaleSnapshot);
        CHECK(invalidIndex == -1);
        REQUIRE(points.Count() == 5);
        CHECK(points[2] == Vector3(1, 1, 100));
        CHECK(store.GetPathPoints(nullptr, responses[0].Path, 5, points, invalidIndex) == PlanetGroundPathPointsResult::StaleSnapshot);
        CHECK(points.Count() == 5);
        CHECK(jobs.TryTake(store, responses, snapshot) == PlanetGroundBatchTakeResult::NoBatch);
    }

    SECTION("new publication rejects stale batches and preserves outputs")
    {
        REQUIRE(jobs.Submit(store, requests, 20, invalidIndex) == PlanetGroundBatchSubmitResult::Submitted);
        snapshot = store.GetSnapshot();
        const auto oldSnapshot = snapshot;
        REQUIRE(store.Publish(3, 9, nodes, validation, invalidIndex) == PlanetGroundPublishResult::Success);
        JobSystem::Wait();
        responses.AddOne().Id = 99;
        CHECK(jobs.TryTake(store, responses, snapshot) == PlanetGroundBatchTakeResult::Stale);
        REQUIRE(responses.Count() == 1);
        CHECK(responses[0].Id == 99);
        CHECK(snapshot == oldSnapshot);
        CHECK(jobs.TryTake(store, responses, snapshot) == PlanetGroundBatchTakeResult::NoBatch);
    }

    SECTION("invalidation rejects a batch without publishing a replacement")
    {
        REQUIRE(jobs.Submit(store, requests, 20, invalidIndex) == PlanetGroundBatchSubmitResult::Submitted);
        REQUIRE(store.Invalidate());
        JobSystem::Wait();
        responses.AddOne().Id = 99;
        CHECK(jobs.TryTake(store, responses, snapshot) == PlanetGroundBatchTakeResult::Stale);
        REQUIRE(responses.Count() == 1);
        CHECK(responses[0].Id == 99);
        CHECK_FALSE(snapshot);
    }

    SECTION("explicit cancellation takes precedence over staleness")
    {
        REQUIRE(jobs.Submit(store, requests, 20, invalidIndex) == PlanetGroundBatchSubmitResult::Submitted);
        REQUIRE(store.Invalidate());
        REQUIRE(jobs.Cancel() == PlanetGroundBatchCancelResult::Success);
        JobSystem::Wait();
        responses.AddOne().Id = 99;
        CHECK(jobs.TryTake(store, responses, snapshot) == PlanetGroundBatchTakeResult::Cancelled);
        REQUIRE(responses.Count() == 1);
        CHECK(responses[0].Id == 99);
        CHECK_FALSE(snapshot);
        CHECK(jobs.Cancel() == PlanetGroundBatchCancelResult::NoBatch);
    }

    SECTION("retains correlation for thousands of requests")
    {
        requests.Clear();
        for (int32 i = 0; i < 2048; i++)
        {
            PlanetGroundPathRequest item;
            item.Id = (uint64)i + 100;
            item.Start = 0;
            item.Goal = 0;
            item.MaxExpanded = 1;
            requests.Add(item);
        }
        REQUIRE(jobs.Submit(store, requests, 2048, invalidIndex) == PlanetGroundBatchSubmitResult::Submitted);
        JobSystem::Wait();
        REQUIRE(jobs.TryTake(store, responses, snapshot) == PlanetGroundBatchTakeResult::Ready);
        REQUIRE(responses.Count() == 2048);
        for (int32 i = 0; i < responses.Count(); i++)
        {
            CHECK(responses[i].Id == (uint64)i + 100);
            CHECK(responses[i].Result == PlanetGroundPathResult::Success);
            REQUIRE(responses[i].Path.Count() == 1);
            CHECK(responses[i].Path[0] == 0);
        }
    }
}
