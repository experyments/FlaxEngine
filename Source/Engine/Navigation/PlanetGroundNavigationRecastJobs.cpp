// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationRecastJobs.h"
#include "Engine/Threading/JobSystem.h"
#include "Engine/Threading/Threading.h"

struct PlanetGroundRecastBuildJobs::State
{
    uint64 Generation = 0;
    Array<PlanetGroundRecastBuildRequest> Requests;
    Array<PlanetGroundRecastBuildResponse> Responses;
    std::atomic<int32> Remaining{ 0 };
    std::atomic<bool> Cancelled{ false };
    bool UserCancelled = false;
    bool Stale = false;
};

PlanetGroundRecastBuildJobs::~PlanetGroundRecastBuildJobs()
{
    if (_state)
        _state->Cancelled.store(true, std::memory_order_relaxed);
}

PlanetGroundRecastBatchSubmitResult PlanetGroundRecastBuildJobs::Submit(
    const Array<PlanetGroundRecastBuildRequest>& requests, uint64 generation,
    const PlanetGroundRecastBatchBudget& budget, int32& invalidIndex)
{
    invalidIndex = -1;
    if (!IsInMainThread())
        return PlanetGroundRecastBatchSubmitResult::WrongThread;
    if (_state)
        return PlanetGroundRecastBatchSubmitResult::Busy;
    if (requests.Count() <= 0 || requests.Count() > MaxRequests)
        return PlanetGroundRecastBatchSubmitResult::InvalidCount;
    if (budget.MaxVertices <= 0 || budget.MaxIndices <= 0 || budget.MaxCells <= 0 || budget.MaxRasterWork <= 0)
        return PlanetGroundRecastBatchSubmitResult::InvalidBudget;

    int64 vertices = budget.MaxVertices;
    int64 indices = budget.MaxIndices;
    int64 cells = budget.MaxCells;
    int64 rasterWork = budget.MaxRasterWork;
    for (int32 i = 0; i < requests.Count(); i++)
    {
        const auto& request = requests[i];
        const auto& settings = request.Settings;
        const int64 vertexCount = request.Geometry.Vertices.Count();
        const int64 indexCount = request.Geometry.Indices.Count();
        if (settings.MaxVertices <= 0 || settings.MaxTriangles <= 0 || settings.MaxCells <= 0 ||
            settings.MaxRasterWork <= 0 || settings.MaxRasterWork > 0xffffff ||
            vertexCount > settings.MaxVertices || indexCount > (int64)settings.MaxTriangles * 3 ||
            vertexCount > vertices || indexCount > indices || settings.MaxCells > cells || settings.MaxRasterWork > rasterWork)
        {
            invalidIndex = i;
            return PlanetGroundRecastBatchSubmitResult::InvalidBudget;
        }
        vertices -= vertexCount;
        indices -= indexCount;
        cells -= settings.MaxCells;
        rasterWork -= settings.MaxRasterWork;
    }

    auto state = std::make_shared<State>();
    state->Generation = generation;
    state->Requests = requests;
    state->Responses.Resize(requests.Count());
    state->Remaining.store(requests.Count(), std::memory_order_relaxed);
    _state = state;
    const Function<void(int32)> job = [state](int32 index)
    {
        const auto& request = state->Requests[index];
        auto& response = state->Responses[index];
        response.Coordinate = request.Coordinate;
        response.Id = request.Id;
        response.Result = response.Patch.Build(request.Geometry, request.Frame, request.Settings, &state->Cancelled);
        state->Remaining.fetch_sub(1, std::memory_order_acq_rel);
    };
    JobSystem::Dispatch(job, requests.Count());
    return PlanetGroundRecastBatchSubmitResult::Submitted;
}

PlanetGroundRecastBatchCancelResult PlanetGroundRecastBuildJobs::Cancel()
{
    if (!IsInMainThread())
        return PlanetGroundRecastBatchCancelResult::WrongThread;
    if (!_state)
        return PlanetGroundRecastBatchCancelResult::NoBatch;
    _state->UserCancelled = true;
    _state->Cancelled.store(true, std::memory_order_relaxed);
    return PlanetGroundRecastBatchCancelResult::Success;
}

PlanetGroundRecastBatchTakeResult PlanetGroundRecastBuildJobs::TryTake(uint64 currentGeneration,
    Array<PlanetGroundRecastBuildResponse>& responses)
{
    if (!IsInMainThread())
        return PlanetGroundRecastBatchTakeResult::WrongThread;
    if (!_state)
        return PlanetGroundRecastBatchTakeResult::NoBatch;
    if (!_state->UserCancelled && currentGeneration != _state->Generation)
    {
        _state->Stale = true;
        _state->Cancelled.store(true, std::memory_order_relaxed);
    }
    if (_state->Remaining.load(std::memory_order_acquire) != 0)
        return PlanetGroundRecastBatchTakeResult::Pending;
    if (_state->UserCancelled)
    {
        _state.reset();
        return PlanetGroundRecastBatchTakeResult::Cancelled;
    }
    if (_state->Stale)
    {
        _state.reset();
        return PlanetGroundRecastBatchTakeResult::Stale;
    }
    responses.Swap(_state->Responses);
    _state.reset();
    return PlanetGroundRecastBatchTakeResult::Ready;
}
