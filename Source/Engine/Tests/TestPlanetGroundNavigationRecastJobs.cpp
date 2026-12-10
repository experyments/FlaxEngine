// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Navigation/PlanetGroundNavigationRecastJobs.h"
#include "Engine/Threading/JobSystem.h"
#include <ThirdParty/catch2/catch.hpp>

#if COMPILE_WITH_NAV_MESH_BUILDER

namespace
{
    PlanetGroundRecastBuildRequest MakeRecastBuildRequest(uint64 id, const Int3& coordinate)
    {
        PlanetGroundRecastBuildRequest request;
        request.Id = id;
        request.Coordinate = coordinate;
        request.Frame.Up = Vector3::UnitY;
        request.Frame.Right = Vector3::UnitX;
        request.Frame.Forward = -Vector3::UnitZ;
        request.Settings.Minimum = Float3(-10, -2, -10);
        request.Settings.Width = 40;
        request.Settings.Depth = 40;
        request.Settings.HeightVoxels = 40;
        request.Settings.CellSize = 0.5f;
        request.Settings.CellHeight = 0.2f;
        request.Settings.AgentRadius = 0.3f;
        request.Settings.AgentHeight = 1.5f;
        request.Settings.MaxClimb = 0.4f;
        request.Settings.MaxSlopeDegrees = 45.0f;
        request.Settings.MaxCells = 2000;
        request.Settings.MaxVertices = 4;
        request.Settings.MaxTriangles = 2;
        request.Settings.MaxRasterWork = 100000;
        request.Geometry.Vertices.Add(Float3(-10, 0, -10));
        request.Geometry.Vertices.Add(Float3(-10, 0, 10));
        request.Geometry.Vertices.Add(Float3(10, 0, 10));
        request.Geometry.Vertices.Add(Float3(10, 0, -10));
        const int32 indices[] = { 0, 1, 2, 0, 2, 3 };
        for (int32 index : indices)
            request.Geometry.Indices.Add(index);
        return request;
    }

    PlanetGroundRecastBatchBudget RecastBuildBudget()
    {
        PlanetGroundRecastBatchBudget budget;
        budget.MaxVertices = 8;
        budget.MaxIndices = 12;
        budget.MaxCells = 4000;
        budget.MaxRasterWork = 200000;
        return budget;
    }
}

TEST_CASE("Planet Recast worker builds enforce aggregate budgets before dispatch")
{
    PlanetGroundRecastBuildJobs jobs;
    Array<PlanetGroundRecastBuildRequest> requests;
    int32 invalidIndex = 99;
    CHECK(jobs.Submit(requests, 1, RecastBuildBudget(), invalidIndex) == PlanetGroundRecastBatchSubmitResult::InvalidCount);
    CHECK(invalidIndex == -1);
    requests.Add(MakeRecastBuildRequest(1, Int3(0, 0, 0)));
    requests.Add(MakeRecastBuildRequest(2, Int3(1, 0, 0)));
    auto budget = RecastBuildBudget();
    budget.MaxVertices = 7;
    CHECK(jobs.Submit(requests, 1, budget, invalidIndex) == PlanetGroundRecastBatchSubmitResult::InvalidBudget);
    CHECK(invalidIndex == 1);
    budget = RecastBuildBudget();
    budget.MaxIndices = 11;
    CHECK(jobs.Submit(requests, 1, budget, invalidIndex) == PlanetGroundRecastBatchSubmitResult::InvalidBudget);
    CHECK(invalidIndex == 1);
    budget = RecastBuildBudget();
    budget.MaxCells = 3999;
    CHECK(jobs.Submit(requests, 1, budget, invalidIndex) == PlanetGroundRecastBatchSubmitResult::InvalidBudget);
    CHECK(invalidIndex == 1);
    budget = RecastBuildBudget();
    budget.MaxRasterWork = 199999;
    CHECK(jobs.Submit(requests, 1, budget, invalidIndex) == PlanetGroundRecastBatchSubmitResult::InvalidBudget);
    CHECK(invalidIndex == 1);
    requests[0].Settings.MaxVertices = 3;
    CHECK(jobs.Submit(requests, 1, RecastBuildBudget(), invalidIndex) == PlanetGroundRecastBatchSubmitResult::InvalidBudget);
    CHECK(invalidIndex == 0);
    CHECK(jobs.Cancel() == PlanetGroundRecastBatchCancelResult::NoBatch);
}

TEST_CASE("Planet Recast worker builds retain copied inputs and report each result")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundRecastBuildJobs jobs;
    Array<PlanetGroundRecastBuildRequest> requests;
    requests.Add(MakeRecastBuildRequest(11, Int3(2, 3, 4)));
    requests.Add(MakeRecastBuildRequest(22, Int3(-1, 0, 1)));
    requests[1].Geometry.Indices[0] = 100;
    int32 invalidIndex = -1;
    REQUIRE(jobs.Submit(requests, 42, RecastBuildBudget(), invalidIndex) == PlanetGroundRecastBatchSubmitResult::Submitted);
    CHECK(jobs.Submit(requests, 42, RecastBuildBudget(), invalidIndex) == PlanetGroundRecastBatchSubmitResult::Busy);
    requests[0].Geometry.Indices[0] = 100;
    JobSystem::Wait();
    Array<PlanetGroundRecastBuildResponse> responses;
    REQUIRE(jobs.TryTake(42, responses) == PlanetGroundRecastBatchTakeResult::Ready);
    REQUIRE(responses.Count() == 2);
    CHECK(responses[0].Id == 11);
    CHECK(responses[0].Coordinate == Int3(2, 3, 4));
    CHECK(responses[0].Result == PlanetGroundRecastBuildResult::Success);
    CHECK(responses[1].Id == 22);
    CHECK(responses[1].Coordinate == Int3(-1, 0, 1));
    CHECK(responses[1].Result == PlanetGroundRecastBuildResult::InvalidGeometry);
    Array<Vector3> points;
    CHECK(responses[0].Patch.FindPath(Vector3(-4, 0.5f, 0), Vector3(4, 0.5f, 0),
        Float3(1, 1, 1), 128, 128, 128, points) == PlanetGroundRecastPathResult::Success);
    CHECK(jobs.TryTake(42, responses) == PlanetGroundRecastBatchTakeResult::NoBatch);
}

TEST_CASE("Planet Recast worker batches discard stale and cancelled builds")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundRecastBuildJobs jobs;
    Array<PlanetGroundRecastBuildRequest> requests;
    requests.Add(MakeRecastBuildRequest(11, Int3(0, 0, 0)));
    int32 invalidIndex = -1;
    Array<PlanetGroundRecastBuildResponse> responses;
    responses.AddOne().Id = 99;
    REQUIRE(jobs.Submit(requests, 10, RecastBuildBudget(), invalidIndex) == PlanetGroundRecastBatchSubmitResult::Submitted);
    JobSystem::Wait();
    CHECK(jobs.TryTake(11, responses) == PlanetGroundRecastBatchTakeResult::Stale);
    REQUIRE(responses.Count() == 1);
    CHECK(responses[0].Id == 99);

    REQUIRE(jobs.Submit(requests, 12, RecastBuildBudget(), invalidIndex) == PlanetGroundRecastBatchSubmitResult::Submitted);
    REQUIRE(jobs.Cancel() == PlanetGroundRecastBatchCancelResult::Success);
    JobSystem::Wait();
    CHECK(jobs.TryTake(13, responses) == PlanetGroundRecastBatchTakeResult::Cancelled);
    REQUIRE(responses.Count() == 1);
    CHECK(responses[0].Id == 99);
}

#endif
