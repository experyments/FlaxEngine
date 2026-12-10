// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Navigation/PlanetFlyingNavigationJobs.h"
#include "Engine/Navigation/PlanetFlyingNavigationStream.h"
#include "Engine/Physics/Physics.h"
#include "Engine/Physics/PhysicsScene.h"
#include "Engine/Threading/JobSystem.h"
#include <ThirdParty/catch2/catch.hpp>

TEST_CASE("Planet flying navigation job validation")
{
    PlanetFlyingNavigationStream stream;
    PlanetFlyingNavigationJobs jobs;
    Array<PlanetFlyingPathRequest> requests;
    int32 invalidIndex = 99;
    CHECK(jobs.Submit(stream, requests, 10, invalidIndex) == PlanetFlyingBatchSubmitResult::InvalidCount);
    CHECK(invalidIndex == -1);
    requests.Resize(PlanetFlyingNavigationJobs::MaxRequests + 1);
    CHECK(jobs.Submit(stream, requests, 10, invalidIndex) == PlanetFlyingBatchSubmitResult::InvalidCount);
    requests.Resize(2);
    requests[0].MaxExpanded = 5;
    requests[1].MaxExpanded = 6;
    CHECK(jobs.Submit(stream, requests, 10, invalidIndex) == PlanetFlyingBatchSubmitResult::InvalidBudget);
    CHECK(invalidIndex == 1);
    requests[1].MaxExpanded = 0;
    CHECK(jobs.Submit(stream, requests, 20, invalidIndex) == PlanetFlyingBatchSubmitResult::InvalidBudget);
    CHECK(invalidIndex == 1);
    requests[1].MaxExpanded = MAX_int32 / 6 + 1;
    CHECK(jobs.Submit(stream, requests, MAX_int64, invalidIndex) == PlanetFlyingBatchSubmitResult::InvalidBudget);
    CHECK(invalidIndex == 1);
    requests[1].MaxExpanded = 6;
    CHECK(jobs.Submit(stream, requests, 0, invalidIndex) == PlanetFlyingBatchSubmitResult::InvalidBudget);
    CHECK(invalidIndex == -1);
    CHECK(jobs.Submit(stream, requests, 11, invalidIndex) == PlanetFlyingBatchSubmitResult::SnapshotUnavailable);
    CHECK(invalidIndex == -1);
    CHECK(jobs.Cancel() == PlanetFlyingBatchCancelResult::NoBatch);
    Array<PlanetFlyingPathResponse> responses;
    std::shared_ptr<const PlanetFlyingNavigation> snapshot;
    CHECK(jobs.TryTake(stream, responses, snapshot) == PlanetFlyingBatchTakeResult::NoBatch);
}

TEST_CASE("Planet flying navigation jobs reject worker-thread control")
{
    if (JobSystem::GetThreadsCount() == 0)
        return;
    PlanetFlyingNavigationStream stream;
    PlanetFlyingNavigationJobs jobs;
    Array<PlanetFlyingPathRequest> requests;
    Array<PlanetFlyingPathResponse> responses;
    std::shared_ptr<const PlanetFlyingNavigation> snapshot;
    PlanetFlyingBatchSubmitResult submit = PlanetFlyingBatchSubmitResult::Submitted;
    PlanetFlyingBatchCancelResult cancel = PlanetFlyingBatchCancelResult::Success;
    PlanetFlyingBatchTakeResult take = PlanetFlyingBatchTakeResult::Ready;
    PlanetFlyingWorldResult worldCell = PlanetFlyingWorldResult::Success;
    PlanetFlyingWorldResult worldPath = PlanetFlyingWorldResult::Success;
    Int3 coordinate(99, 99, 99);
    Array<Int3> cells;
    Array<Vector3> centers;
    int32 pathInvalidIndex = 99;
    int32 invalidIndex = 99;
    const Function<void(int32)> job = [&](int32)
    {
        submit = jobs.Submit(stream, requests, 1, invalidIndex);
        cancel = jobs.Cancel();
        take = jobs.TryTake(stream, responses, snapshot);
        worldCell = stream.GetCellAtPosition(Vector3::Zero, coordinate);
        worldPath = stream.GetPathCenters(snapshot, cells, centers, pathInvalidIndex);
    };
    JobSystem::Dispatch(job);
    JobSystem::Wait();
    CHECK(submit == PlanetFlyingBatchSubmitResult::WrongThread);
    CHECK(cancel == PlanetFlyingBatchCancelResult::WrongThread);
    CHECK(take == PlanetFlyingBatchTakeResult::WrongThread);
    CHECK(invalidIndex == -1);
    CHECK(worldCell == PlanetFlyingWorldResult::WrongThread);
    CHECK(worldPath == PlanetFlyingWorldResult::WrongThread);
    CHECK(coordinate == Int3(99, 99, 99));
    CHECK(pathInvalidIndex == 99);
}

TEST_CASE("Planet flying navigation jobs use current immutable snapshots")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("FlyingNavigationJobsTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    SCOPE_EXIT { JobSystem::Wait(); };
    scene->SetAutoSimulation(false);
    if (!scene->SupportsSceneQueries())
        return;
    PlanetFlyingNavigationStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 1.0, 0.0, MAX_uint32));
    PlanetNavigationInvokerSnapshot invoker;
    invoker.Position = Vector3(0.5f, 0.5f, 0.5f);
    invoker.Settings.GenerationRadius = 0.5;
    invoker.Settings.RemovalRadius = 5.0;
    invoker.Settings.Ground = false;
    invoker.Settings.Flying = true;
    Array<PlanetNavigationInvokerSnapshot> invokers;
    invokers.Add(invoker);
    const Function<bool(const BoundingBox&, double)> ready = [](const BoundingBox&, double) { return true; };
    const auto update = stream.Update(scene, invokers, 100, 7, ready);
    REQUIRE(update.Result == PlanetFlyingStreamResult::Success);
    REQUIRE(update.ReadyCells == 7);

    Array<PlanetFlyingPathRequest> requests;
    PlanetFlyingPathRequest request;
    request.Id = 11;
    request.Start = Int3(-1, 0, 0);
    request.Goal = Int3(1, 0, 0);
    request.MaxExpanded = 10;
    requests.Add(request);
    request.Id = 22;
    request.Start = Int3(10, 0, 0);
    requests.Add(request);
    PlanetFlyingNavigationJobs jobs;
    Array<PlanetFlyingPathResponse> responses;
    std::shared_ptr<const PlanetFlyingNavigation> snapshot;
    int32 invalidIndex = -1;

    SECTION("returns ordered results and the exact snapshot")
    {
        REQUIRE(jobs.Submit(stream, requests, 20, invalidIndex) == PlanetFlyingBatchSubmitResult::Submitted);
        CHECK(jobs.Submit(stream, requests, 20, invalidIndex) == PlanetFlyingBatchSubmitResult::Busy);
        JobSystem::Wait();
        REQUIRE(jobs.TryTake(stream, responses, snapshot) == PlanetFlyingBatchTakeResult::Ready);
        REQUIRE(snapshot);
        CHECK(stream.IsCurrent(snapshot));
        REQUIRE(responses.Count() == 2);
        CHECK(responses[0].Id == 11);
        CHECK(responses[0].Result == PlanetFlyingPathResult::Success);
        REQUIRE(responses[0].Path.Count() == 3);
        CHECK(responses[0].Path[0] == Int3(-1, 0, 0));
        CHECK(responses[0].Path[1] == Int3(0, 0, 0));
        CHECK(responses[0].Path[2] == Int3(1, 0, 0));
        CHECK(responses[1].Id == 22);
        CHECK(responses[1].Result == PlanetFlyingPathResult::StartUnavailable);
        CHECK(responses[1].Path.IsEmpty());
        REQUIRE(stream.InvalidateAll());
        CHECK_FALSE(stream.IsCurrent(snapshot));
        CHECK(jobs.TryTake(stream, responses, snapshot) == PlanetFlyingBatchTakeResult::NoBatch);
    }

    SECTION("world endpoints and waypoints use the submitted stream grid")
    {
        const Vector3 start(-0.25f, 0.5f, 0.5f);
        const Vector3 goal(1.25f, 0.5f, 0.5f);
        requests.Resize(1);
        REQUIRE(stream.GetCellAtPosition(start, requests[0].Start) == PlanetFlyingWorldResult::Success);
        REQUIRE(stream.GetCellAtPosition(goal, requests[0].Goal) == PlanetFlyingWorldResult::Success);
        CHECK(requests[0].Start == Int3(-1, 0, 0));
        CHECK(requests[0].Goal == Int3(1, 0, 0));
        REQUIRE(jobs.Submit(stream, requests, 10, invalidIndex) == PlanetFlyingBatchSubmitResult::Submitted);
        JobSystem::Wait();
        REQUIRE(jobs.TryTake(stream, responses, snapshot) == PlanetFlyingBatchTakeResult::Ready);
        REQUIRE(responses.Count() == 1);
        REQUIRE(responses[0].Result == PlanetFlyingPathResult::Success);
        Array<Vector3> centers;
        REQUIRE(stream.GetPathCenters(snapshot, responses[0].Path, centers, invalidIndex) == PlanetFlyingWorldResult::Success);
        CHECK(invalidIndex == -1);
        REQUIRE(centers.Count() == 3);
        CHECK(centers[0] == Vector3(-0.5f, 0.5f, 0.5f));
        CHECK(centers[1] == Vector3(0.5f, 0.5f, 0.5f));
        CHECK(centers[2] == Vector3(1.5f, 0.5f, 0.5f));
        Array<Int3> empty;
        CHECK(stream.GetPathCenters(snapshot, empty, centers, invalidIndex) == PlanetFlyingWorldResult::EmptyPath);
        CHECK(centers.Count() == 3);
        REQUIRE(stream.InvalidateAll());
        CHECK(stream.GetPathCenters(snapshot, responses[0].Path, centers, invalidIndex) == PlanetFlyingWorldResult::StaleSnapshot);
        CHECK(centers.Count() == 3);
        CHECK(centers[1] == Vector3(0.5f, 0.5f, 0.5f));
    }

    SECTION("unrepresentable waypoint conversion preserves previous output")
    {
        REQUIRE(stream.Reset(Vector3::Zero, 1e307, 0.0, MAX_uint32));
        invokers.Clear();
        REQUIRE(stream.Update(scene, invokers, 100, 0, ready).Result == PlanetFlyingStreamResult::Success);
        snapshot = stream.GetSnapshot();
        REQUIRE(snapshot);
        Array<Int3> cells;
        cells.Add(Int3(MAX_int32, 0, 0));
        Array<Vector3> centers;
        centers.Add(Vector3(9, 8, 7));
        CHECK(stream.GetPathCenters(snapshot, cells, centers, invalidIndex) == PlanetFlyingWorldResult::InvalidCell);
        CHECK(invalidIndex == 0);
        REQUIRE(centers.Count() == 1);
        CHECK(centers[0] == Vector3(9, 8, 7));
    }

    SECTION("retains correlation for thousands of requests")
    {
        requests.Clear();
        for (int32 i = 0; i < 2048; i++)
        {
            PlanetFlyingPathRequest item;
            item.Id = (uint64)i + 100;
            item.Start = Int3(0, 0, 0);
            item.Goal = item.Start;
            item.MaxExpanded = 1;
            requests.Add(item);
        }
        REQUIRE(jobs.Submit(stream, requests, 2048, invalidIndex) == PlanetFlyingBatchSubmitResult::Submitted);
        JobSystem::Wait();
        REQUIRE(jobs.TryTake(stream, responses, snapshot) == PlanetFlyingBatchTakeResult::Ready);
        REQUIRE(responses.Count() == 2048);
        for (int32 i = 0; i < responses.Count(); i++)
        {
            CHECK(responses[i].Id == (uint64)i + 100);
            CHECK(responses[i].Result == PlanetFlyingPathResult::Success);
            REQUIRE(responses[i].Path.Count() == 1);
            CHECK(responses[i].Path[0] == Int3(0, 0, 0));
        }
    }

    SECTION("rejects stale batches without modifying outputs")
    {
        REQUIRE(jobs.Submit(stream, requests, 20, invalidIndex) == PlanetFlyingBatchSubmitResult::Submitted);
        snapshot = stream.GetSnapshot();
        REQUIRE(snapshot);
        REQUIRE(stream.InvalidateAll());
        JobSystem::Wait();
        responses.AddOne().Id = 99;
        auto oldSnapshot = snapshot;
        CHECK(jobs.TryTake(stream, responses, snapshot) == PlanetFlyingBatchTakeResult::Stale);
        REQUIRE(responses.Count() == 1);
        CHECK(responses[0].Id == 99);
        CHECK(snapshot == oldSnapshot);
        CHECK(jobs.TryTake(stream, responses, snapshot) == PlanetFlyingBatchTakeResult::NoBatch);
    }

    SECTION("cancellation wins over a completed result")
    {
        REQUIRE(jobs.Submit(stream, requests, 20, invalidIndex) == PlanetFlyingBatchSubmitResult::Submitted);
        JobSystem::Wait();
        REQUIRE(jobs.Cancel() == PlanetFlyingBatchCancelResult::Success);
        responses.AddOne().Id = 99;
        CHECK(jobs.TryTake(stream, responses, snapshot) == PlanetFlyingBatchTakeResult::Cancelled);
        REQUIRE(responses.Count() == 1);
        CHECK(responses[0].Id == 99);
        CHECK_FALSE(snapshot);
        CHECK(jobs.Cancel() == PlanetFlyingBatchCancelResult::NoBatch);
        REQUIRE(jobs.Submit(stream, requests, 20, invalidIndex) == PlanetFlyingBatchSubmitResult::Submitted);
        JobSystem::Wait();
        CHECK(jobs.TryTake(stream, responses, snapshot) == PlanetFlyingBatchTakeResult::Ready);
    }
}
