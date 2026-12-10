// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigationRecastRouteJobs.h"
#include "Engine/Threading/Threading.h"
#include <cmath>

enum class PlanetGroundEntityRequestResult : uint8
{
    Queued,
    Cancelled,
    WrongThread,
    InvalidEntity,
    MissingAgent,
    InvalidInput,
    IdentifierExhausted,
};

enum class PlanetGroundEntityPathState : uint8
{
    Idle,
    Pending,
    Running,
    Completed,
};

/// <summary>Results of polling and optionally submitting an entity route batch.</summary>
struct PlanetGroundEntityTickReport
{
    PlanetGroundRecastRouteTakeResult Take = PlanetGroundRecastRouteTakeResult::NoBatch;
    bool SubmitAttempted = false;
    PlanetGroundRecastRouteSubmitResult Submit = PlanetGroundRecastRouteSubmitResult::InvalidCount;
};

/// <summary>Ground route request and result for an entity in a game-owned EnTT registry.</summary>
/// <remarks>
/// To request a route, set Request and State to Pending. Request.Id must be unique for every request
/// associated with this entity, including after removing and re-adding this component. Never reuse an
/// ID while an older result may exist. To replace or cancel a running request, change its ID before
/// changing State or removing the component. Start and Goal are world-space positions; select patch
/// keys explicitly or opt into the bounded automatic selection described by PlanetGroundRecastRouteJobs.
///
/// Completed includes unsuccessful routes: inspect Result before using Points. Snapshot identifies
/// the exact navigation data used for the result. Check stream.IsCurrent(Snapshot, generation) before
/// accepting and following a route, and discard it after any relevant change. The caller owns movement,
/// entity lifetime, request IDs, retry policy and collision validation. Do not copy a running component
/// to another entity with the same request ID.
/// </remarks>
struct PlanetGroundNavigationAgent
{
    PlanetGroundRecastRouteRequest Request;
    PlanetGroundEntityPathState State = PlanetGroundEntityPathState::Idle;
    PlanetGroundRecastRouteResult Result = PlanetGroundRecastRouteResult::InvalidInput;
    Array<Vector3> Points;
    std::shared_ptr<const PlanetGroundRecastStreamSnapshot> Snapshot;
};

/// <summary>Submits and applies ground routes for engine-defined components in an EnTT registry.</summary>
/// <remarks>
/// Main thread only. The registry and stream must outlive this object and all calls. Neither may be
/// mutated concurrently. The game may destroy entities, remove components, or replace requests between
/// Submit and TryTake; entity generation, component state and request ID are checked before applying a
/// response. The registry itself is never accessed by workers. At most one batch may be outstanding.
///
/// Submit gathers up to maxRequests Pending components in unspecified registry order. It changes them to Running
/// only after successful submission. TryTake changes matching Running components to Completed on
/// Ready, including individual failures; Stale and Cancelled requeue matching components as Pending.
/// Pending, NoBatch and WrongThread leave components unchanged. The caller must poll after Cancel;
/// destroying this object cancels workers but cannot restore Running components. Before destruction,
/// cancel and poll until the batch is consumed, or explicitly reset those components in game code.
///
/// This does not collect invokers, update the stream, discover or certify portals, establish geometry
/// readiness, or detect all scene changes. The caller must satisfy those systems' contracts, and must
/// supply a current snapshot and portals for the same agent settings and generation. Retain the same
/// registry and stream until all job workers finish before engine shutdown.
/// </remarks>
template<typename Registry>
class PlanetGroundNavigationEntityJobs
{
public:
    PlanetGroundNavigationEntityJobs(Registry& registry, PlanetGroundRecastStream& stream)
        : _registry(registry)
        , _stream(stream)
    {
    }

    PlanetGroundNavigationEntityJobs(const PlanetGroundNavigationEntityJobs&) = delete;
    PlanetGroundNavigationEntityJobs& operator=(const PlanetGroundNavigationEntityJobs&) = delete;

    /// <summary>Returns the registry associated with this bridge; it must outlive the bridge.</summary>
    Registry& GetRegistry() const { return _registry; }
    /// <summary>Returns the stream associated with this bridge; it must outlive the bridge.</summary>
    PlanetGroundRecastStream& GetStream() const { return _stream; }

    /// <summary>Queues a world-space route, replacing any previous request for the entity.</summary>
    /// <remarks>
    /// The bridge assigns the request ID. The projection distance must be finite and nonnegative.
    /// Automatic endpoint selection searches the scheduling cell and its neighbors; it may select
    /// the wrong floor. A successful queue clears the old path and snapshot. Do not mix bridge-assigned
    /// IDs with manually assigned IDs while a batch can be in flight.
    /// </remarks>
    PlanetGroundEntityRequestResult Queue(typename Registry::entity_type entity, const Vector3& start,
        const Vector3& goal, double maxEndpointProjectionDistance)
    {
        using Result = PlanetGroundEntityRequestResult;
        if (!IsInMainThread())
            return Result::WrongThread;
        if (!_registry.valid(entity))
            return Result::InvalidEntity;
        auto* agent = _registry.template try_get<PlanetGroundNavigationAgent>(entity);
        if (!agent)
            return Result::MissingAgent;
        if (start.IsNanOrInfinity() || goal.IsNanOrInfinity() || !std::isfinite(maxEndpointProjectionDistance) ||
            maxEndpointProjectionDistance < 0.0)
            return Result::InvalidInput;
        if (_nextRequestId == MAX_uint64)
            return Result::IdentifierExhausted;
        PlanetGroundRecastRouteRequest request;
        request.Id = ++_nextRequestId;
        request.Start = start;
        request.Goal = goal;
        request.SelectPatchesFromPosition = true;
        request.MaxEndpointProjectionDistance = maxEndpointProjectionDistance;
        agent->Request = request;
        agent->State = PlanetGroundEntityPathState::Pending;
        agent->Result = PlanetGroundRecastRouteResult::InvalidInput;
        agent->Points.Clear();
        agent->Snapshot.reset();
        return Result::Queued;
    }

    /// <summary>Cancels an entity's request and discards its path without cancelling other entities.</summary>
    PlanetGroundEntityRequestResult Cancel(typename Registry::entity_type entity)
    {
        using Result = PlanetGroundEntityRequestResult;
        if (!IsInMainThread())
            return Result::WrongThread;
        if (!_registry.valid(entity))
            return Result::InvalidEntity;
        auto* agent = _registry.template try_get<PlanetGroundNavigationAgent>(entity);
        if (!agent)
            return Result::MissingAgent;
        agent->State = PlanetGroundEntityPathState::Idle;
        agent->Result = PlanetGroundRecastRouteResult::InvalidInput;
        agent->Points.Clear();
        agent->Snapshot.reset();
        return Result::Cancelled;
    }

    PlanetGroundRecastRouteSubmitResult Submit(
        const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot, uint64 generation,
        const Array<PlanetGroundRecastPortal>& portals, const PlanetGroundRecastRouteBudget& budget,
        const PlanetGroundRecastRouteBatchLimits& limits, int32 maxRequests)
    {
        using Result = PlanetGroundRecastRouteSubmitResult;
        if (!IsInMainThread())
            return Result::WrongThread;
        if (!_bindings.IsEmpty())
            return Result::Busy;
        if (maxRequests <= 0 || maxRequests > PlanetGroundRecastRouteJobs::MaxRequests)
            return Result::InvalidCount;

        Array<PlanetGroundRecastRouteRequest> requests;
        Array<Binding> bindings;
        auto view = _registry.template view<PlanetGroundNavigationAgent>();
        for (const auto entity : view)
        {
            const auto& agent = view.template get<PlanetGroundNavigationAgent>(entity);
            if (agent.State != PlanetGroundEntityPathState::Pending)
                continue;
            requests.Add(agent.Request);
            auto& binding = bindings.AddOne();
            binding.Entity = entity;
            binding.RequestId = agent.Request.Id;
            if (requests.Count() == maxRequests)
                break;
        }

        const auto result = _jobs.Submit(_stream, snapshot, generation, portals, requests, budget, limits);
        if (result != Result::Submitted)
            return result;
        _bindings.Swap(bindings);
        for (const auto& binding : _bindings)
        {
            auto& agent = _registry.template get<PlanetGroundNavigationAgent>(binding.Entity);
            agent.State = PlanetGroundEntityPathState::Running;
            agent.Points.Clear();
            agent.Snapshot.reset();
        }
        return result;
    }

    PlanetGroundRecastRouteCancelResult Cancel()
    {
        return _jobs.Cancel();
    }

    /// <summary>Polls the previous batch and submits pending agents if a batch slot is free.</summary>
    /// <remarks>
    /// SubmitAttempted is false if there are no pending agents or the previous batch is still running.
    /// Inspect Take and, when attempted, Submit. Use a snapshot and portals from the same stream and
    /// generation; this method does not build navigation or certify portal safety.
    /// </remarks>
    PlanetGroundEntityTickReport Tick(const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot,
        uint64 generation, const Array<PlanetGroundRecastPortal>& portals, const PlanetGroundRecastRouteBudget& budget,
        const PlanetGroundRecastRouteBatchLimits& limits, int32 maxRequests)
    {
        PlanetGroundEntityTickReport report;
        report.Take = TryTake(generation);
        if (report.Take == PlanetGroundRecastRouteTakeResult::WrongThread ||
            report.Take == PlanetGroundRecastRouteTakeResult::Pending)
            return report;
        auto view = _registry.template view<PlanetGroundNavigationAgent>();
        for (const auto entity : view)
        {
            if (view.template get<PlanetGroundNavigationAgent>(entity).State == PlanetGroundEntityPathState::Pending)
            {
                report.SubmitAttempted = true;
                report.Submit = Submit(snapshot, generation, portals, budget, limits, maxRequests);
                break;
            }
        }
        return report;
    }

    PlanetGroundRecastRouteTakeResult TryTake(uint64 generation)
    {
        using Result = PlanetGroundRecastRouteTakeResult;
        if (!IsInMainThread())
            return Result::WrongThread;
        Array<PlanetGroundRecastRouteResponse> responses;
        std::shared_ptr<const PlanetGroundRecastStreamSnapshot> snapshot;
        const auto result = _jobs.TryTake(_stream, generation, responses, snapshot);
        if (result != Result::Ready && result != Result::Stale && result != Result::Cancelled)
            return result;
        for (int32 i = 0; i < _bindings.Count(); i++)
        {
            const auto& binding = _bindings[i];
            if (!_registry.valid(binding.Entity))
                continue;
            auto* agent = _registry.template try_get<PlanetGroundNavigationAgent>(binding.Entity);
            if (!agent || agent->State != PlanetGroundEntityPathState::Running || agent->Request.Id != binding.RequestId)
                continue;
            if (result == Result::Ready)
            {
                agent->Result = responses[i].Result;
                agent->Points.Swap(responses[i].Points);
                agent->Snapshot = snapshot;
                agent->State = PlanetGroundEntityPathState::Completed;
            }
            else
            {
                agent->State = PlanetGroundEntityPathState::Pending;
            }
        }
        _bindings.Clear();
        return result;
    }

private:
    struct Binding
    {
        typename Registry::entity_type Entity;
        uint64 RequestId = 0;
    };

    Registry& _registry;
    PlanetGroundRecastStream& _stream;
    PlanetGroundRecastRouteJobs _jobs;
    Array<Binding> _bindings;
    uint64 _nextRequestId = 0;
};
