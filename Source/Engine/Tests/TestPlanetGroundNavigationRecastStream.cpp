// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Level/Actors/EmptyActor.h"
#include "Engine/Level/Actors/QuadSphere.h"
#include "Engine/Navigation/PlanetGroundNavigationColliderObserver.h"
#include "Engine/Navigation/PlanetGroundNavigationEntities.h"
#include "Engine/Navigation/PlanetGroundNavigationGoals.h"
#include "Engine/Navigation/PlanetGroundNavigationLifecycle.h"
#include "Engine/Navigation/PlanetGroundNavigationLocal.h"
#include "Engine/Navigation/PlanetGroundNavigationMovement.h"
#include "Engine/Navigation/PlanetGroundNavigationRecastPortals.h"
#include "Engine/Navigation/PlanetGroundNavigationRecastRouteJobs.h"
#include "Engine/Navigation/PlanetGroundNavigationRecastStream.h"
#include "Engine/Physics/Colliders/BoxCollider.h"
#include "Engine/Physics/Physics.h"
#include "Engine/Physics/PhysicsScene.h"
#include "Engine/Threading/JobSystem.h"
#include <ThirdParty/catch2/catch.hpp>
#include <limits>
#include <thread>

#if COMPILE_WITH_NAV_MESH_BUILDER

namespace
{
    PlanetGroundRecastBatchBudget StreamBudget()
    {
        PlanetGroundRecastBatchBudget budget;
        budget.MaxVertices = 4;
        budget.MaxIndices = 6;
        budget.MaxCells = 2000;
        budget.MaxRasterWork = 100000;
        return budget;
    }

    PlanetGroundRecastPrepareResult PrepareStreamPatch(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest& request)
    {
        request.Frame.Up = Vector3::UnitY;
        request.Frame.Right = Vector3::UnitX;
        request.Frame.Forward = -Vector3::UnitZ;
        auto& settings = request.Settings;
        settings.Minimum = Float3(-10, -2, -10);
        settings.Width = 40;
        settings.Depth = 40;
        settings.HeightVoxels = 40;
        settings.CellSize = 0.5f;
        settings.CellHeight = 0.2f;
        settings.AgentRadius = 0.3f;
        settings.AgentHeight = 1.5f;
        settings.MaxClimb = 0.4f;
        settings.MaxSlopeDegrees = 45.0f;
        settings.MaxCells = 2000;
        settings.MaxVertices = 4;
        settings.MaxTriangles = 2;
        settings.MaxRasterWork = 100000;
        request.Geometry.Vertices.Add(Float3(-10, 0, -10));
        request.Geometry.Vertices.Add(Float3(-10, 0, 10));
        request.Geometry.Vertices.Add(Float3(10, 0, 10));
        request.Geometry.Vertices.Add(Float3(10, 0, -10));
        const int32 indices[] = { 0, 1, 2, 0, 2, 3 };
        for (int32 index : indices)
            request.Geometry.Indices.Add(index);
        return PlanetGroundRecastPrepareResult::Ready;
    }

    Array<PlanetNavigationInvokerSnapshot> StreamInvokers()
    {
        Array<PlanetNavigationInvokerSnapshot> invokers;
        auto& invoker = invokers.AddOne();
        invoker.Position = Vector3(50, 50, 50);
        invoker.Settings.GenerationRadius = 1;
        invoker.Settings.RemovalRadius = 2;
        return invokers;
    }

    PlanetGroundRecastRouteBudget StreamRouteBudget()
    {
        PlanetGroundRecastRouteBudget budget;
        budget.NearestExtents = Float3(1, 1, 1);
        budget.PortalTolerance = 0.5;
        budget.MaxPortals = 1;
        budget.MaxExpandedStates = 8;
        budget.MaxLocalQueries = 16;
        budget.MaxSearchNodes = 128;
        budget.MaxPolygons = 128;
        budget.MaxPointsPerSegment = 128;
        budget.MaxRetainedPoints = 256;
        budget.MaxOutputPoints = 256;
        return budget;
    }

    PlanetGroundRecastRouteBatchLimits StreamRouteLimits()
    {
        PlanetGroundRecastRouteBatchLimits limits;
        limits.MaxWorkers = 2;
        limits.MaxSnapshotPatchVisits = 2;
        limits.MaxPortalStates = 8;
        limits.MaxStateVisits = 136;
        limits.MaxLocalQueries = 32;
        limits.MaxSearchNodeVisits = 4096;
        limits.MaxBufferElements = 2339;
        return limits;
    }

    struct GroundEntityTestRegistry
    {
        using entity_type = int32;
        Array<entity_type> Entities;
        Array<PlanetGroundNavigationAgent> Agents;
        Array<PlanetGroundNavigationGoal> Goals;
        Array<int32> Alive;
        Array<int32> HasAgent;
        Array<int32> HasGoal;

        struct View
        {
            GroundEntityTestRegistry& Registry;
            const entity_type* begin() const { return Registry.Entities.begin(); }
            const entity_type* end() const { return Registry.Entities.end(); }
            template<typename T>
            T& get(entity_type entity) const { return Registry.Agents[entity]; }
        };

        template<typename T>
        View view() { return { *this }; }
        template<typename T>
        T& get(entity_type entity) { return Agents[entity]; }
        template<typename T>
        T* try_get(entity_type entity);
        bool valid(entity_type entity) const { return Alive[entity] != 0; }
    };

    template<>
    PlanetGroundNavigationAgent* GroundEntityTestRegistry::try_get<PlanetGroundNavigationAgent>(entity_type entity)
    {
        return HasAgent[entity] ? &Agents[entity] : nullptr;
    }

    template<>
    PlanetGroundNavigationGoal* GroundEntityTestRegistry::try_get<PlanetGroundNavigationGoal>(entity_type entity)
    {
        return HasGoal[entity] ? &Goals[entity] : nullptr;
    }
}

TEST_CASE("Planet ground entity jobs correlate and invalidate requests")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    auto invokers = StreamInvokers();
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare = PrepareStreamPatch;
    REQUIRE(stream.Update(invokers, 7, 100, 100, 1, StreamBudget(), prepare).Result == PlanetGroundRecastStreamResult::Success);
    JobSystem::Wait();
    REQUIRE(stream.Update(invokers, 7, 100, 100, 0, StreamBudget(), prepare).ReadyPatches == 1);
    auto snapshot = stream.GetSnapshot(7);
    REQUIRE(snapshot);
    GroundEntityTestRegistry registry;
    for (int32 i = 0; i < 2; i++)
    {
        registry.Entities.Add(i);
        registry.Agents.AddOne();
        registry.Alive.Add(1);
        registry.HasAgent.Add(1);
        auto& agent = registry.Agents[i];
        agent.State = PlanetGroundEntityPathState::Pending;
        agent.Request.Id = i + 1;
        agent.Request.Start = Vector3(-4, 0.5f, 0);
        agent.Request.Goal = Vector3(4, 0.5f, 0);
    }
    PlanetGroundNavigationEntityJobs<GroundEntityTestRegistry> jobs(registry, stream);
    Array<PlanetGroundRecastPortal> portals;
    auto limits = StreamRouteLimits();
    limits.MaxBufferElements = 10000;
    limits.MaxLocalQueries = 128;
    limits.MaxSearchNodeVisits = 8192;
    CHECK(jobs.Submit(snapshot, 7, portals, StreamRouteBudget(), limits, 0) == PlanetGroundRecastRouteSubmitResult::InvalidCount);
    CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Pending);
    REQUIRE(jobs.Submit(snapshot, 7, portals, StreamRouteBudget(), limits, 2) == PlanetGroundRecastRouteSubmitResult::Submitted);
    CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Running);
    CHECK(jobs.Submit(snapshot, 7, portals, StreamRouteBudget(), limits, 2) == PlanetGroundRecastRouteSubmitResult::Busy);

    SECTION("applies current paths and ignores replaced requests")
    {
        registry.Agents[1].Request.Id = 3;
        registry.Agents[1].State = PlanetGroundEntityPathState::Pending;
        JobSystem::Wait();
        REQUIRE(jobs.TryTake(7) == PlanetGroundRecastRouteTakeResult::Ready);
        CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Completed);
        CHECK(registry.Agents[0].Result == PlanetGroundRecastRouteResult::Success);
        CHECK(registry.Agents[0].Points.HasItems());
        CHECK(registry.Agents[0].Snapshot == snapshot);
        CHECK(registry.Agents[1].State == PlanetGroundEntityPathState::Pending);
        CHECK(registry.Agents[1].Points.IsEmpty());
        registry.Agents[1].Request.GoalPatch = Int3(10, 0, 0);
        REQUIRE(jobs.Submit(snapshot, 7, portals, StreamRouteBudget(), limits, 1) == PlanetGroundRecastRouteSubmitResult::Submitted);
        JobSystem::Wait();
        REQUIRE(jobs.TryTake(7) == PlanetGroundRecastRouteTakeResult::Ready);
        CHECK(registry.Agents[1].State == PlanetGroundEntityPathState::Completed);
        CHECK(registry.Agents[1].Result == PlanetGroundRecastRouteResult::PatchUnavailable);
        CHECK(registry.Agents[1].Points.IsEmpty());
    }

    SECTION("queue reports missing entities and components without changing requests")
    {
        registry.Alive[0] = 0;
        registry.HasAgent[1] = 0;
        CHECK(jobs.Queue(0, Vector3::Zero, Vector3::Zero, 1.0) == PlanetGroundEntityRequestResult::InvalidEntity);
        CHECK(jobs.Queue(1, Vector3::Zero, Vector3::Zero, 1.0) == PlanetGroundEntityRequestResult::MissingAgent);
        CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Running);
        CHECK(registry.Agents[1].State == PlanetGroundEntityPathState::Running);
        JobSystem::Wait();
        CHECK(jobs.TryTake(7) == PlanetGroundRecastRouteTakeResult::Ready);
    }

    SECTION("tick consumes a batch and submits a newly queued request")
    {
        REQUIRE(jobs.Queue(1, Vector3(-4, 0.5f, 0), Vector3(4, 0.5f, 0), 2.0) == PlanetGroundEntityRequestResult::Queued);
        JobSystem::Wait();
        const auto tick = jobs.Tick(snapshot, 7, portals, StreamRouteBudget(), limits, 1);
        CHECK(tick.Take == PlanetGroundRecastRouteTakeResult::Ready);
        REQUIRE(tick.SubmitAttempted);
        REQUIRE(tick.Submit == PlanetGroundRecastRouteSubmitResult::Submitted);
        CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Completed);
        CHECK(registry.Agents[1].State == PlanetGroundEntityPathState::Running);
        JobSystem::Wait();
        const auto finalTick = jobs.Tick(snapshot, 7, portals, StreamRouteBudget(), limits, 1);
        CHECK(finalTick.Take == PlanetGroundRecastRouteTakeResult::Ready);
        CHECK_FALSE(finalTick.SubmitAttempted);
        CHECK(registry.Agents[1].State == PlanetGroundEntityPathState::Completed);
        CHECK(registry.Agents[1].Result == PlanetGroundRecastRouteResult::Success);
    }

    SECTION("requeues current requests when their snapshot is invalidated")
    {
        REQUIRE(stream.InvalidateAll());
        JobSystem::Wait();
        REQUIRE(jobs.TryTake(7) == PlanetGroundRecastRouteTakeResult::Stale);
        CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Pending);
        CHECK(registry.Agents[1].State == PlanetGroundEntityPathState::Pending);
        CHECK_FALSE(registry.Agents[0].Snapshot);
    }

    SECTION("ignores removed entities and components")
    {
        registry.Alive[0] = 0;
        registry.HasAgent[1] = 0;
        JobSystem::Wait();
        REQUIRE(jobs.TryTake(7) == PlanetGroundRecastRouteTakeResult::Ready);
        CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Running);
        CHECK(registry.Agents[1].State == PlanetGroundEntityPathState::Running);
    }

    SECTION("queue replaces a running request and entity cancellation rejects its old result")
    {
        CHECK(jobs.Queue(0, Vector3(1, 2, 3), Vector3(4, 5, 6), -1.0) == PlanetGroundEntityRequestResult::InvalidInput);
        CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Running);
        REQUIRE(jobs.Queue(0, Vector3(1, 2, 3), Vector3(4, 5, 6), 10.0) == PlanetGroundEntityRequestResult::Queued);
        CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Pending);
        CHECK(registry.Agents[0].Request.SelectPatchesFromPosition);
        CHECK(registry.Agents[0].Request.Goal == Vector3(4, 5, 6));
        REQUIRE(jobs.Cancel(1) == PlanetGroundEntityRequestResult::Cancelled);
        JobSystem::Wait();
        REQUIRE(jobs.TryTake(7) == PlanetGroundRecastRouteTakeResult::Ready);
        CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Pending);
        CHECK(registry.Agents[1].State == PlanetGroundEntityPathState::Idle);
        CHECK(registry.Agents[1].Points.IsEmpty());
    }

    SECTION("requeues matching requests after cancellation")
    {
        REQUIRE(jobs.Cancel() == PlanetGroundRecastRouteCancelResult::Success);
        JobSystem::Wait();
        REQUIRE(jobs.TryTake(7) == PlanetGroundRecastRouteTakeResult::Cancelled);
        CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Pending);
        CHECK(registry.Agents[1].State == PlanetGroundEntityPathState::Pending);
        REQUIRE(jobs.Submit(snapshot, 7, portals, StreamRouteBudget(), limits, 1) == PlanetGroundRecastRouteSubmitResult::Submitted);
        CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Running);
        CHECK(registry.Agents[1].State == PlanetGroundEntityPathState::Pending);
        JobSystem::Wait();
        REQUIRE(jobs.TryTake(7) == PlanetGroundRecastRouteTakeResult::Ready);
        CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Completed);
        CHECK(registry.Agents[1].State == PlanetGroundEntityPathState::Pending);
    }
}

TEST_CASE("Planet ground goals track targets without replacing every request")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    auto invokers = StreamInvokers();
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare = PrepareStreamPatch;
    REQUIRE(stream.Update(invokers, 7, 100, 100, 1, StreamBudget(), prepare).Result == PlanetGroundRecastStreamResult::Success);
    JobSystem::Wait();
    REQUIRE(stream.Update(invokers, 7, 100, 100, 0, StreamBudget(), prepare).ReadyPatches == 1);
    const auto snapshot = stream.GetSnapshot(7);
    REQUIRE(snapshot);
    GroundEntityTestRegistry registry;
    for (int32 i = 0; i < 2; i++)
    {
        registry.Entities.Add(i);
        registry.Agents.AddOne();
        registry.Goals.AddOne();
        registry.Alive.Add(1);
        registry.HasAgent.Add(i == 0 ? 1 : 0);
        registry.HasGoal.Add(i == 0 ? 1 : 0);
    }
    auto& goal = registry.Goals[0];
    goal.MaxEndpointProjectionDistance = 2;
    goal.RepathDistance = 2;
    PlanetGroundNavigationEntityJobs<GroundEntityTestRegistry> jobs(registry, stream);
    PlanetGroundNavigationLocal otherNavigation;
    const Vector3 start(-4, 0.5f, 0);
    Vector3 target(4, 0.5f, 0);
    int32 reads = 0;
    const auto getPosition = [&](int32 entity, Vector3& position)
    {
        reads++;
        if (entity != 1)
            return false;
        position = target;
        return true;
    };
    using SetResult = PlanetGroundGoalSetResult;
    using Result = PlanetGroundGoalUpdateResult;
    CHECK(UpdatePlanetGroundNavigationGoal(jobs, 0, start, otherNavigation, 7).Result == Result::StreamMismatch);
    CHECK(SetPlanetGroundNavigationGoalFromTarget(registry, 0, 1, getPosition) == SetResult::Updated);
    CHECK(goal.Position == target);
    auto report = UpdatePlanetGroundNavigationGoal(jobs, 0, start, 7);
    REQUIRE(report.Result == Result::Queued);
    CHECK(report.RequestAttempted);
    CHECK(report.Request == PlanetGroundEntityRequestResult::Queued);
    CHECK(registry.Agents[0].Request.Start == start);
    const uint64 originalId = registry.Agents[0].Request.Id;
    target.X = 5;
    REQUIRE(SetPlanetGroundNavigationGoalFromTarget(registry, 0, 1, getPosition) == SetResult::Updated);
    CHECK(UpdatePlanetGroundNavigationGoal(jobs, 0, start, 7).Result == Result::Waiting);
    CHECK(registry.Agents[0].Request.Id == originalId);
    target.X = 6;
    REQUIRE(SetPlanetGroundNavigationGoalFromTarget(registry, 0, 1, getPosition) == SetResult::Updated);
    CHECK(UpdatePlanetGroundNavigationGoal(jobs, 0, start, 7).Result == Result::Waiting);
    CHECK(registry.Agents[0].Request.Id == originalId);

    Array<PlanetGroundRecastPortal> portals;
    auto limits = StreamRouteLimits();
    limits.MaxBufferElements = 10000;
    limits.MaxLocalQueries = 128;
    limits.MaxSearchNodeVisits = 8192;
    REQUIRE(jobs.Submit(snapshot, 7, portals, StreamRouteBudget(), limits, 1) == PlanetGroundRecastRouteSubmitResult::Submitted);
    target.X = 7;
    REQUIRE(SetPlanetGroundNavigationGoalFromTarget(registry, 0, 1, getPosition) == SetResult::Updated);
    REQUIRE(UpdatePlanetGroundNavigationGoal(jobs, 0, start, 7).Result == Result::Queued);
    CHECK(registry.Agents[0].Request.Id != originalId);
    CHECK(registry.Agents[0].Request.Goal == target);
    JobSystem::Wait();
    REQUIRE(jobs.TryTake(7) == PlanetGroundRecastRouteTakeResult::Ready);
    CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Pending);
    REQUIRE(jobs.Submit(snapshot, 7, portals, StreamRouteBudget(), limits, 1) == PlanetGroundRecastRouteSubmitResult::Submitted);
    JobSystem::Wait();
    REQUIRE(jobs.TryTake(7) == PlanetGroundRecastRouteTakeResult::Ready);
    REQUIRE(registry.Agents[0].Result == PlanetGroundRecastRouteResult::Success);
    REQUIRE(registry.Agents[0].Points.HasItems());
    CHECK(UpdatePlanetGroundNavigationGoal(jobs, 0, start, 7).Result == Result::Ready);
    const Vector3 firstPoint = registry.Agents[0].Points[0];
    registry.Agents[0].Points[0].X = (Real)std::numeric_limits<double>::quiet_NaN();
    CHECK(UpdatePlanetGroundNavigationGoal(jobs, 0, start, 7).Result == Result::InvalidPath);
    registry.Agents[0].Points[0] = firstPoint;
    const uint64 completedId = registry.Agents[0].Request.Id;
    REQUIRE(UpdatePlanetGroundNavigationGoal(jobs, 0, start, 8).Result == Result::Queued);
    CHECK(registry.Agents[0].Request.Id != completedId);
    REQUIRE(stream.Update(invokers, 8, 100, 100, 1, StreamBudget(), prepare).Result == PlanetGroundRecastStreamResult::Success);
    JobSystem::Wait();
    REQUIRE(stream.Update(invokers, 8, 100, 100, 0, StreamBudget(), prepare).ReadyPatches == 1);
    snapshot = stream.GetSnapshot(8);
    REQUIRE(snapshot);
    REQUIRE(jobs.Submit(snapshot, 8, portals, StreamRouteBudget(), limits, 1) == PlanetGroundRecastRouteSubmitResult::Submitted);
    JobSystem::Wait();
    REQUIRE(jobs.TryTake(8) == PlanetGroundRecastRouteTakeResult::Ready);
    REQUIRE(registry.Agents[0].Result == PlanetGroundRecastRouteResult::Success);
    goal.MaxEndpointProjectionDistance = 3;
    CHECK(UpdatePlanetGroundNavigationGoal(jobs, 0, start, 8).Result == Result::Queued);
    CHECK(registry.Agents[0].Request.MaxEndpointProjectionDistance == 3);
    REQUIRE(jobs.Submit(snapshot, 8, portals, StreamRouteBudget(), limits, 1) == PlanetGroundRecastRouteSubmitResult::Submitted);
    JobSystem::Wait();
    REQUIRE(jobs.TryTake(8) == PlanetGroundRecastRouteTakeResult::Ready);
    REQUIRE(registry.Agents[0].Result == PlanetGroundRecastRouteResult::Success);

    registry.Agents[0].Result = PlanetGroundRecastRouteResult::NoKnownPath;
    CHECK(UpdatePlanetGroundNavigationGoal(jobs, 0, start, 8).Result == Result::PathFailed);
    goal.Replan = true;
    goal.MaxEndpointProjectionDistance = -1;
    CHECK(UpdatePlanetGroundNavigationGoal(jobs, 0, start, 8).Result == Result::InvalidInput);
    CHECK(goal.Replan);
    goal.MaxEndpointProjectionDistance = 3;
    const Vector3 newStart(-3, 0.5f, 0);
    CHECK(UpdatePlanetGroundNavigationGoal(jobs, 0, newStart, 8).Result == Result::Queued);
    CHECK_FALSE(goal.Replan);
    CHECK(registry.Agents[0].Request.Start == newStart);

    registry.Alive[1] = 0;
    const int32 previousReads = reads;
    CHECK(SetPlanetGroundNavigationGoalFromTarget(registry, 0, 1, getPosition) == SetResult::InvalidTarget);
    CHECK(reads == previousReads);
    CHECK(goal.Position == target);
    registry.Alive[1] = 1;
    const auto unavailable = [](int32, Vector3&) { return false; };
    CHECK(SetPlanetGroundNavigationGoalFromTarget(registry, 0, 1, unavailable) == SetResult::PositionUnavailable);
    CHECK(goal.Position == target);
    Vector3 invalidPosition = target;
    invalidPosition.X = (Real)std::numeric_limits<double>::quiet_NaN();
    CHECK(SetPlanetGroundNavigationGoal(registry, 0, invalidPosition) == SetResult::InvalidPosition);
    CHECK(goal.Position == target);
    goal.Enabled = false;
    report = UpdatePlanetGroundNavigationGoal(jobs, 0, newStart, 8);
    CHECK(report.Result == Result::Disabled);
    CHECK(report.RequestAttempted);
    CHECK(report.Request == PlanetGroundEntityRequestResult::Cancelled);
    CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Idle);
    CHECK_FALSE(UpdatePlanetGroundNavigationGoal(jobs, 0, newStart, 8).RequestAttempted);
    CHECK(SetPlanetGroundNavigationGoal(registry, 0, target) == SetResult::Updated);
    CHECK(UpdatePlanetGroundNavigationGoal(jobs, 0, newStart, 8).Result == Result::Queued);
    REQUIRE(jobs.Submit(snapshot, 8, portals, StreamRouteBudget(), limits, 1) == PlanetGroundRecastRouteSubmitResult::Submitted);
    goal.Enabled = false;
    CHECK(UpdatePlanetGroundNavigationGoal(jobs, 0, newStart, 8).Result == Result::Disabled);
    JobSystem::Wait();
    REQUIRE(jobs.TryTake(8) == PlanetGroundRecastRouteTakeResult::Ready);
    CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Idle);
    registry.HasGoal[0] = 0;
    CHECK(UpdatePlanetGroundNavigationGoal(jobs, 0, newStart, 8).Result == Result::MissingGoal);
    registry.HasGoal[0] = 1;
    registry.HasAgent[0] = 0;
    CHECK(UpdatePlanetGroundNavigationGoal(jobs, 0, newStart, 8).Result == Result::MissingAgent);
}

TEST_CASE("Planet ground path following steers, stops and rejects stale paths")
{
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    auto invokers = StreamInvokers();
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare = PrepareStreamPatch;
    REQUIRE(stream.Update(invokers, 7, 100, 100, 0, StreamBudget(), prepare).Result == PlanetGroundRecastStreamResult::Success);
    auto snapshot = stream.GetSnapshot(7);
    REQUIRE(snapshot);
    PlanetGroundNavigationAgent agent;
    agent.State = PlanetGroundEntityPathState::Completed;
    agent.Result = PlanetGroundRecastRouteResult::Success;
    agent.Request.Id = 1;
    agent.Snapshot = snapshot;
    agent.Points.Add(Vector3::Zero);
    agent.Points.Add(Vector3(10, 0, 0));
    agent.Points.Add(Vector3(10, 5, 0));
    PlanetGroundPathFollower follower;
    Vector3 velocity(42);
    using Result = PlanetGroundPathFollowResult;

    CHECK(MoveAlongPlanetGroundPath(agent, follower, stream, 7, Vector3::Zero, 4, 1, 0, velocity) == Result::Moving);
    CHECK(follower.NextPoint == 1);
    CHECK(velocity == Vector3(4, 0, 0));
    CHECK(MoveAlongPlanetGroundPath(agent, follower, stream, 7, Vector3(9, 0, 0), 4, 1, 0, velocity) == Result::Moving);
    CHECK(velocity == Vector3(1, 0, 0));
    CHECK(MoveAlongPlanetGroundPath(agent, follower, stream, 7, Vector3(10, 0, 0), 4, 1, 0, velocity) == Result::Moving);
    CHECK(follower.NextPoint == 2);
    CHECK(velocity == Vector3(0, 4, 0));
    CHECK(MoveAlongPlanetGroundPath(agent, follower, stream, 7, Vector3(10, 5, 0), 4, 1, 0, velocity) == Result::Arrived);
    CHECK(velocity == Vector3::Zero);
    CHECK(follower.NextPoint == 3);

    agent.Request.Id = 2;
    CHECK(MoveAlongPlanetGroundPath(agent, follower, stream, 7, Vector3::Zero, 4, 1, 0, velocity) == Result::Moving);
    CHECK(follower.NextPoint == 1);
    CHECK(velocity == Vector3(4, 0, 0));
    CHECK(MoveAlongPlanetGroundPath(agent, follower, stream, 7, Vector3::Zero, 0, 1, 0, velocity) == Result::Moving);
    CHECK(velocity == Vector3::Zero);
    CHECK(MoveAlongPlanetGroundPath(agent, follower, stream, 7, Vector3(9.5f, 0, 0), 4, 1, 0.5, velocity) == Result::Moving);
    CHECK(follower.NextPoint == 2);
    CHECK(velocity.Y > 0);
    agent.Request.Id = 3;
    REQUIRE(MoveAlongPlanetGroundPath(agent, follower, stream, 7, Vector3::Zero, 4, 1, 0, velocity) == Result::Moving);
    CHECK(follower.NextPoint == 1);
    CHECK(MoveAlongPlanetGroundPath(agent, follower, stream, 7, Vector3::Zero, 4, 0, 0, velocity) == Result::InvalidInput);
    CHECK(velocity == Vector3::Zero);
    CHECK(follower.NextPoint == 1);
    agent.Points[2].X = (Real)std::numeric_limits<double>::quiet_NaN();
    CHECK(MoveAlongPlanetGroundPath(agent, follower, stream, 7, Vector3::Zero, 4, 1, 0, velocity) == Result::InvalidPath);
    CHECK(velocity == Vector3::Zero);
    agent.Points[2].X = 10;
    CHECK(MoveAlongPlanetGroundPath(agent, follower, stream, 8, Vector3::Zero, 4, 1, 0, velocity) == Result::StalePath);
    CHECK(velocity == Vector3::Zero);
    CHECK_FALSE(follower.Snapshot);
    REQUIRE(stream.InvalidateAll());
    CHECK(MoveAlongPlanetGroundPath(agent, follower, stream, 7, Vector3::Zero, 4, 1, 0, velocity) == Result::StalePath);
    CHECK(velocity == Vector3::Zero);
    agent.Result = PlanetGroundRecastRouteResult::NoKnownPath;
    CHECK(MoveAlongPlanetGroundPath(agent, follower, stream, 7, Vector3::Zero, 4, 1, 0, velocity) == Result::NoSuccessfulPath);
    CHECK(velocity == Vector3::Zero);
}

TEST_CASE("Player-local ground navigation waits for unloaded terrain")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("PlanetGroundLocalNavigationTests"));
    REQUIRE(scene);
    auto* planet = New<QuadSphereActor>();
    REQUIRE(planet);
    SCOPE_EXIT
    {
        JobSystem::Wait();
        planet->DeleteObject();
        Physics::DeleteScene(scene);
    };
    scene->SetAutoSimulation(false);
    if (!scene->SupportsSceneQueries())
        return;
    planet->SetPhysicsScene(scene);
    PlanetGroundNavigationLocal navigation;
    PlanetGroundNavigationLocalSettings settings;
    settings.GridCellSize = 100;
    settings.GenerationRadius = 1;
    settings.RemovalRadius = 2;
    settings.ProbeHalfHeight = 10;
    settings.GroundLayerMask = 1;
    settings.GeometryLayerMask = 1;
    settings.MaxShapeHits = 10;
    settings.MaxPlanningWork = 100;
    settings.MaxRegionChecks = 100;
    settings.MaxStarts = 1;
    settings.MaxHierarchyVisits = 16;
    settings.BuildBudget = StreamBudget();
    settings.RequirePrefabReadiness = false;
    bool geometryReady = false;
    int32 readinessChecks = 0;
    BoundingBox readinessBounds;
    settings.IsGeometryReady = [&](const BoundingBox& bounds)
    {
        readinessChecks++;
        readinessBounds = bounds;
        return geometryReady;
    };
    CHECK_FALSE(planet->NavigationGeometryChanging.IsBinded());
    REQUIRE(navigation.Start(*scene, *planet, settings));
    CHECK(planet->NavigationGeometryChanging.IsBinded());
    planet->GenerateCollision = false;
    CHECK(navigation.Update(Vector3(50, 50, 50), 1).Result == PlanetGroundNavigationLocalResult::CollisionDisabled);
    planet->GenerateCollision = true;
    const auto report = navigation.Update(Vector3(50, 50, 50), 1);
    REQUIRE(report.Result == PlanetGroundNavigationLocalResult::Success);
    CHECK(report.Stream.PendingCells == 1);
    CHECK(report.Stream.ReadyPatches == 0);
    CHECK(readinessChecks == 1);
    CHECK(readinessBounds.Minimum.X < 50);
    CHECK(readinessBounds.Maximum.X > 50);
    auto snapshot = navigation.GetSnapshot(1);
    REQUIRE(snapshot);
    CHECK(snapshot->Patches.IsEmpty());
    REQUIRE(navigation.GetPortals(1));
    CHECK(navigation.GetPortals(1)->IsEmpty());
    REQUIRE(navigation.InvalidateAll());
    geometryReady = true;
    CHECK_FALSE(navigation.IsCurrent(snapshot, 1));
    const auto terrainPending = navigation.Update(Vector3(50, 50, 50), 1);
    REQUIRE(terrainPending.Result == PlanetGroundNavigationLocalResult::Success);
    CHECK(terrainPending.Stream.PendingCells == 1);
    CHECK(terrainPending.Stream.ReadyPatches == 0);
    CHECK(readinessChecks == 2);
    snapshot = navigation.GetSnapshot(1);
    REQUIRE(snapshot);
    PlanetGroundNavigationAgent pathAgent;
    pathAgent.State = PlanetGroundEntityPathState::Completed;
    pathAgent.Result = PlanetGroundRecastRouteResult::Success;
    pathAgent.Snapshot = snapshot;
    pathAgent.Points.Add(Vector3(1, 0, 0));
    PlanetGroundPathFollower follower;
    Vector3 velocity;
    CHECK(MoveAlongPlanetGroundPath(pathAgent, follower, navigation, 1, Vector3::Zero, 1, 1, 0, velocity) == PlanetGroundPathFollowResult::Moving);
    GroundEntityTestRegistry registry;
    registry.Entities.Add(0);
    registry.Agents.AddOne().State = PlanetGroundEntityPathState::Pending;
    registry.Alive.Add(1);
    registry.HasAgent.Add(1);
    PlanetGroundNavigationEntityJobs<GroundEntityTestRegistry> jobs(registry, navigation.GetStream());
    const Array<PlanetGroundRecastPortal> portals;
    REQUIRE(jobs.Submit(snapshot, 1, portals, StreamRouteBudget(), StreamRouteLimits(), 1) == PlanetGroundRecastRouteSubmitResult::Submitted);
    JobSystem::Wait();
    planet->NavigationGeometryChanging();
    CHECK_FALSE(navigation.IsCurrent(snapshot, 1));
    CHECK(MoveAlongPlanetGroundPath(pathAgent, follower, navigation, 1, Vector3::Zero, 1, 1, 0, velocity) == PlanetGroundPathFollowResult::StalePath);
    CHECK(velocity == Vector3::Zero);
    CHECK_FALSE(navigation.GetSnapshot(1));
    CHECK_FALSE(navigation.GetStream().IsCurrent(snapshot, 1));
    CHECK(jobs.TryTake(1) == PlanetGroundRecastRouteTakeResult::Stale);
    CHECK(registry.Agents[0].State == PlanetGroundEntityPathState::Pending);
    REQUIRE(navigation.Update(Vector3(50, 50, 50), 1).Result == PlanetGroundNavigationLocalResult::Success);
    snapshot = navigation.GetSnapshot(1);
    REQUIRE(snapshot);
    planet->SetPosition(Vector3(1, 0, 0));
    CHECK_FALSE(navigation.IsCurrent(snapshot, 1));
    REQUIRE(navigation.Update(Vector3(50, 50, 50), 1).Result == PlanetGroundNavigationLocalResult::Success);
    CHECK_FALSE(navigation.IsCurrent(snapshot, 1));
    REQUIRE(navigation.InvalidateAll());
    CHECK_FALSE(navigation.GetSnapshot(1));
    navigation.Stop();
    CHECK_FALSE(planet->NavigationGeometryChanging.IsBinded());
    settings.IsGeometryReady.Unbind();
    const int32 checksBeforeRestart = readinessChecks;
    REQUIRE(navigation.Start(*scene, *planet, settings));
    const auto installedOnly = navigation.Update(Vector3(50, 50, 50), 2);
    CHECK(installedOnly.Result == PlanetGroundNavigationLocalResult::Success);
    CHECK(installedOnly.Stream.PendingCells == 1);
    CHECK(readinessChecks == checksBeforeRestart);
    navigation.Stop();
    settings.RequirePrefabReadiness = true;
    settings.MaxPrefabReadinessWork = 0;
    CHECK_FALSE(navigation.Start(*scene, *planet, settings));
    settings.MaxPrefabReadinessWork = 100;
    REQUIRE(navigation.Start(*scene, *planet, settings));
    const auto prefabsUnavailable = navigation.Update(Vector3(50, 50, 50), 3);
    CHECK(prefabsUnavailable.Result == PlanetGroundNavigationLocalResult::PrefabUnavailable);
    CHECK(prefabsUnavailable.CheckedPrefabs);
    CHECK(prefabsUnavailable.Prefabs == QuadSpherePrefabNavigationStatus::Unavailable);
    CHECK(prefabsUnavailable.PrefabActor == Guid::Empty);
    CHECK_FALSE(navigation.GetSnapshot(3));
    Vector3 prefabTarget = Vector3::Zero;
    bool usesPrefabTarget = false;
    Guid failedPrefabActor = planet->GetID();
    CHECK(planet->CheckPrefabNavigationReadiness(settings.GeometryLayerMask, settings.MaxPrefabReadinessWork,
        prefabTarget, usesPrefabTarget, failedPrefabActor) == QuadSpherePrefabNavigationStatus::Unavailable);
    CHECK(failedPrefabActor == Guid::Empty);
    navigation.Stop();
}

TEST_CASE("Planet Recast route jobs bound work and reject stale batches")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    auto invokers = StreamInvokers();
    invokers[0].Position = Vector3(100, 50, 50);
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare = PrepareStreamPatch;
    auto buildBudget = StreamBudget();
    buildBudget.MaxVertices *= 2;
    buildBudget.MaxIndices *= 2;
    buildBudget.MaxCells *= 2;
    buildBudget.MaxRasterWork *= 2;
    auto report = stream.Update(invokers, 7, 100, 100, 2, buildBudget, prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    REQUIRE(report.BatchInFlight);
    JobSystem::Wait();
    report = stream.Update(invokers, 7, 100, 100, 0, buildBudget, prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    REQUIRE(report.ReadyPatches == 2);
    const auto snapshot = stream.GetSnapshot(7);
    REQUIRE(snapshot);
    Array<PlanetGroundRecastPortal> portals;
    auto& portal = portals.AddOne();
    portal.FromPatch = Int3(0, 0, 0);
    portal.ToPatch = Int3(1, 0, 0);
    portal.From = Vector3(0, 0.2f, 0);
    portal.To = Vector3(0, 0.2f, 0);
    Array<PlanetGroundRecastRouteRequest> requests;
    auto& forward = requests.AddOne();
    forward.Id = 11;
    forward.StartPatch = portal.FromPatch;
    forward.GoalPatch = portal.ToPatch;
    forward.Start = Vector3(-4, 0.5f, 0);
    forward.Goal = Vector3(4, 0.5f, 0);
    auto& backward = requests.AddOne();
    backward.Id = 12;
    backward.StartPatch = portal.ToPatch;
    backward.GoalPatch = portal.FromPatch;
    backward.Start = Vector3(4, 0.5f, 0);
    backward.Goal = Vector3(-4, 0.5f, 0);
    PlanetGroundRecastRouteJobs jobs;
    const auto budget = StreamRouteBudget();
    Array<Vector3> expected;
    REQUIRE(FindPlanetGroundRecastRoute(*snapshot, portals, requests[0].StartPatch, requests[0].Start,
        requests[0].GoalPatch, requests[0].Goal, budget, expected) == PlanetGroundRecastRouteResult::Success);
    auto limits = StreamRouteLimits();
    limits.MaxSnapshotPatchVisits--;
    CHECK(jobs.Submit(stream, snapshot, 7, portals, requests, budget, limits) == PlanetGroundRecastRouteSubmitResult::WorkLimitExceeded);
    limits = StreamRouteLimits();
    limits.MaxPortalStates--;
    CHECK(jobs.Submit(stream, snapshot, 7, portals, requests, budget, limits) == PlanetGroundRecastRouteSubmitResult::WorkLimitExceeded);
    limits = StreamRouteLimits();
    limits.MaxStateVisits--;
    CHECK(jobs.Submit(stream, snapshot, 7, portals, requests, budget, limits) == PlanetGroundRecastRouteSubmitResult::WorkLimitExceeded);
    limits = StreamRouteLimits();
    limits.MaxLocalQueries--;
    CHECK(jobs.Submit(stream, snapshot, 7, portals, requests, budget, limits) == PlanetGroundRecastRouteSubmitResult::WorkLimitExceeded);
    limits = StreamRouteLimits();
    limits.MaxSearchNodeVisits--;
    CHECK(jobs.Submit(stream, snapshot, 7, portals, requests, budget, limits) == PlanetGroundRecastRouteSubmitResult::WorkLimitExceeded);
    limits = StreamRouteLimits();
    limits.MaxBufferElements--;
    CHECK(jobs.Submit(stream, snapshot, 7, portals, requests, budget, limits) == PlanetGroundRecastRouteSubmitResult::WorkLimitExceeded);
    limits = StreamRouteLimits();
    auto excessive = budget;
    excessive.MaxExpandedStates = MAX_int32;
    CHECK(jobs.Submit(stream, snapshot, 7, portals, requests, excessive, limits) == PlanetGroundRecastRouteSubmitResult::WorkLimitExceeded);
    CHECK(jobs.Submit(stream, snapshot, 8, portals, requests, budget, limits) == PlanetGroundRecastRouteSubmitResult::StaleSnapshot);
    REQUIRE(jobs.Submit(stream, snapshot, 7, portals, requests, budget, limits) == PlanetGroundRecastRouteSubmitResult::Submitted);
    CHECK(jobs.Submit(stream, snapshot, 7, portals, requests, budget, limits) == PlanetGroundRecastRouteSubmitResult::Busy);
    portal.Bidirectional = true;
    requests[0].Id = 100;
    JobSystem::Wait();
    Array<PlanetGroundRecastRouteResponse> responses;
    std::shared_ptr<const PlanetGroundRecastStreamSnapshot> used;
    REQUIRE(jobs.TryTake(stream, 7, responses, used) == PlanetGroundRecastRouteTakeResult::Ready);
    CHECK(used == snapshot);
    REQUIRE(responses.Count() == 2);
    CHECK(responses[0].Id == 11);
    CHECK(responses[0].Result == PlanetGroundRecastRouteResult::Success);
    REQUIRE(responses[0].Points.Count() == expected.Count());
    for (int32 i = 0; i < expected.Count(); i++)
        CHECK(responses[0].Points[i] == expected[i]);
    CHECK(responses[1].Id == 12);
    CHECK(responses[1].Result == PlanetGroundRecastRouteResult::NoKnownPath);
    CHECK(responses[1].Points.IsEmpty());

    CHECK(snapshot->GridOrigin == Vector3::Zero);
    CHECK(snapshot->CellSize == 100.0);
    Array<PlanetGroundRecastRouteRequest> automatic = requests;
    automatic[0].SelectPatchesFromPosition = true;
    automatic[0].MaxEndpointProjectionDistance = 1.0;
    automatic[0].StartPatch = Int3(50, 50, 50);
    automatic[0].GoalPatch = Int3(50, 50, 50);
    automatic[1].SelectPatchesFromPosition = true;
    automatic[1].MaxEndpointProjectionDistance = 1.0;
    automatic[1].Start = Vector3(10000, 0.5f, 0);
    auto automaticLimits = StreamRouteLimits();
    automaticLimits.MaxLocalQueries += 108;
    automaticLimits.MaxSearchNodeVisits += 432;
    automaticLimits.MaxLocalQueries--;
    CHECK(jobs.Submit(stream, snapshot, 7, portals, automatic, budget, automaticLimits) == PlanetGroundRecastRouteSubmitResult::WorkLimitExceeded);
    automaticLimits.MaxLocalQueries++;
    automaticLimits.MaxSearchNodeVisits--;
    CHECK(jobs.Submit(stream, snapshot, 7, portals, automatic, budget, automaticLimits) == PlanetGroundRecastRouteSubmitResult::WorkLimitExceeded);
    automaticLimits.MaxSearchNodeVisits++;
    REQUIRE(jobs.Submit(stream, snapshot, 7, portals, automatic, budget, automaticLimits) == PlanetGroundRecastRouteSubmitResult::Submitted);
    JobSystem::Wait();
    REQUIRE(jobs.TryTake(stream, 7, responses, used) == PlanetGroundRecastRouteTakeResult::Ready);
    REQUIRE(responses.Count() == 2);
    CHECK(responses[0].Result == PlanetGroundRecastRouteResult::Success);
    CHECK_FALSE(responses[0].Points.IsEmpty());
    CHECK(responses[1].Result == PlanetGroundRecastRouteResult::PatchUnavailable);
    CHECK(responses[1].Points.IsEmpty());

    automatic[0].MaxEndpointProjectionDistance = 0.0;
    automatic[1].MaxEndpointProjectionDistance = -1.0;
    REQUIRE(jobs.Submit(stream, snapshot, 7, portals, automatic, budget, automaticLimits) == PlanetGroundRecastRouteSubmitResult::Submitted);
    JobSystem::Wait();
    REQUIRE(jobs.TryTake(stream, 7, responses, used) == PlanetGroundRecastRouteTakeResult::Ready);
    REQUIRE(responses.Count() == 2);
    CHECK(responses[0].Result == PlanetGroundRecastRouteResult::PatchUnavailable);
    CHECK(responses[1].Result == PlanetGroundRecastRouteResult::InvalidInput);

    portal.ToPatch = Int3(2, 0, 0);
    requests[0].Id = 11;
    requests[1].StartPatch = Int3(3, 0, 0);
    REQUIRE(jobs.Submit(stream, snapshot, 7, portals, requests, budget, limits) == PlanetGroundRecastRouteSubmitResult::Submitted);
    JobSystem::Wait();
    REQUIRE(jobs.TryTake(stream, 7, responses, used) == PlanetGroundRecastRouteTakeResult::Ready);
    REQUIRE(responses.Count() == 2);
    CHECK(responses[0].Result == PlanetGroundRecastRouteResult::InvalidPortal);
    CHECK(responses[1].Result == PlanetGroundRecastRouteResult::PatchUnavailable);

    portal.ToPatch = Int3(1, 0, 0);
    portal.Bidirectional = false;
    requests[1].StartPatch = portal.ToPatch;
    REQUIRE(jobs.Submit(stream, snapshot, 7, portals, requests, budget, limits) == PlanetGroundRecastRouteSubmitResult::Submitted);
    REQUIRE(stream.InvalidateAll());
    JobSystem::Wait();
    CHECK(jobs.TryTake(stream, 7, responses, used) == PlanetGroundRecastRouteTakeResult::Stale);
    CHECK(used == snapshot);
    REQUIRE(responses.Count() == 2);
    CHECK(responses[0].Id == 11);
    CHECK(jobs.Submit(stream, snapshot, 7, portals, requests, budget, limits) == PlanetGroundRecastRouteSubmitResult::StaleSnapshot);
}

TEST_CASE("Planet Recast stream rejects snapshots after an unbounded notification")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    const auto invokers = StreamInvokers();
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare = PrepareStreamPatch;
    REQUIRE(stream.Update(invokers, 1, 100, 100, 1, StreamBudget(), prepare).Result == PlanetGroundRecastStreamResult::Success);
    JobSystem::Wait();
    auto report = stream.Update(invokers, 1, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    REQUIRE(report.ReadyPatches == 1);
    auto snapshot = stream.GetSnapshot(1);
    REQUIRE(snapshot);
    std::thread notifier([&stream] { stream.NotifyUnboundedChange(); });
    notifier.join();
    CHECK_FALSE(stream.GetSnapshot(1));
    CHECK_FALSE(stream.IsCurrent(snapshot, 1));
    report = stream.Update(invokers, 1, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    CHECK(report.ReadyPatches == 0);
    CHECK(report.PendingCells == 1);
    CHECK_FALSE(stream.IsCurrent(snapshot, 1));
    REQUIRE(stream.GetSnapshot(1));
}

TEST_CASE("Planet Recast portal discovery requires certification and current snapshot")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    auto invokers = StreamInvokers();
    invokers[0].Position = Vector3(100, 50, 50);
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare = PrepareStreamPatch;
    auto buildBudget = StreamBudget();
    buildBudget.MaxVertices *= 2;
    buildBudget.MaxIndices *= 2;
    buildBudget.MaxCells *= 2;
    buildBudget.MaxRasterWork *= 2;
    REQUIRE(stream.Update(invokers, 7, 100, 100, 2, buildBudget, prepare).Result == PlanetGroundRecastStreamResult::Success);
    JobSystem::Wait();
    auto report = stream.Update(invokers, 7, 100, 100, 0, buildBudget, prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    REQUIRE(report.ReadyPatches == 2);
    const auto snapshot = stream.GetSnapshot(7);
    REQUIRE(snapshot);
    PlanetGroundPortalDiscoveryBudget budget;
    budget.NearestExtents = Float3(2, 2, 2);
    budget.PortalTolerance = 1.0;
    budget.SampleSpacing = 4.0;
    budget.MaxPatches = 2;
    budget.MaxNeighborChecks = 52;
    budget.MaxSamples = 1000;
    budget.MaxProjections = 2000;
    budget.MaxPortals = 1;
    int32 certifications = 0;
    const Function<PlanetGroundPortalCertification(const PlanetGroundRecastPortal&, const Vector3&, const Vector3&, double)> certify =
        [&certifications](const PlanetGroundRecastPortal&, const Vector3&, const Vector3&, double)
        {
            certifications++;
            return PlanetGroundPortalCertification::Bidirectional;
        };
    Array<PlanetGroundRecastPortal> portals;
    REQUIRE(DiscoverPlanetGroundRecastPortals(stream, snapshot, 7, budget, certify, portals) == PlanetGroundPortalDiscoveryResult::Success);
    REQUIRE(portals.Count() == 1);
    CHECK(certifications == 1);
    CHECK(portals[0].From == portals[0].To);
    CHECK(portals[0].Bidirectional);
    Array<Vector3> points;
    auto routeBudget = StreamRouteBudget();
    routeBudget.PortalTolerance = budget.PortalTolerance;
    REQUIRE(FindPlanetGroundRecastRoute(*snapshot, portals, portals[0].FromPatch, portals[0].From,
        portals[0].ToPatch, portals[0].To, routeBudget, points) == PlanetGroundRecastRouteResult::Success);
    Array<PlanetGroundRecastPortal> approximate;
    auto approximateBudget = budget;
    approximateBudget.PortalTolerance = 0.01;
    REQUIRE(DiscoverPlanetGroundRecastApproximatePortals(stream, snapshot, 7, approximateBudget, 0.1, approximate) == PlanetGroundPortalDiscoveryResult::Success);
    REQUIRE(approximate.Count() == 1);
    CHECK(approximate[0].Bidirectional);
    CHECK((approximate[0].From - approximate[0].To).Length() <= 0.1);
    routeBudget.NearestExtents = budget.NearestExtents;
    routeBudget.PortalTolerance = approximateBudget.PortalTolerance;
    REQUIRE(FindPlanetGroundRecastRoute(*snapshot, approximate, approximate[0].FromPatch, approximate[0].From,
        approximate[0].ToPatch, approximate[0].To, routeBudget, points) == PlanetGroundRecastRouteResult::Success);
    CHECK(DiscoverPlanetGroundRecastApproximatePortals(stream, snapshot, 7, budget, -1.0, approximate) == PlanetGroundPortalDiscoveryResult::InvalidInput);
    REQUIRE(approximate.Count() == 1);
    const Function<PlanetGroundPortalCertification(const PlanetGroundRecastPortal&, const Vector3&, const Vector3&, double)> pending =
        [](const PlanetGroundRecastPortal&, const Vector3&, const Vector3&, double)
        {
            return PlanetGroundPortalCertification::Pending;
        };
    CHECK(DiscoverPlanetGroundRecastPortals(stream, snapshot, 7, budget, pending, portals) == PlanetGroundPortalDiscoveryResult::Pending);
    REQUIRE(portals.Count() == 1);
    CHECK(portals[0].Bidirectional);
    budget.MaxNeighborChecks = 1;
    CHECK(DiscoverPlanetGroundRecastPortals(stream, snapshot, 7, budget, certify, portals) == PlanetGroundPortalDiscoveryResult::WorkLimitExceeded);
    CHECK(portals.Count() == 1);
    stream.NotifyUnboundedChange();
    CHECK(DiscoverPlanetGroundRecastPortals(stream, snapshot, 7, budget, certify, portals) == PlanetGroundPortalDiscoveryResult::StaleSnapshot);
    CHECK(DiscoverPlanetGroundRecastApproximatePortals(stream, snapshot, 7, budget, 0.1, approximate) == PlanetGroundPortalDiscoveryResult::StaleSnapshot);
    CHECK(portals.Count() == 1);
    CHECK(approximate.Count() == 1);
}

TEST_CASE("Planet collider observer gates simulation and invalidates origin shifts")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("PlanetGroundObserverSimulationTests"));
    REQUIRE(scene);
    SCOPE_EXIT
    {
        if (scene->IsDuringSimulation())
            scene->CollectResults();
        Physics::DeleteScene(scene);
        JobSystem::Wait();
    };
    scene->SetAutoSimulation(false);
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    PlanetGroundNavigationColliderObserver observer;
    REQUIRE(observer.Start(stream, *scene, 1u));
    const auto invokers = StreamInvokers();
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare = PrepareStreamPatch;
    REQUIRE(stream.Update(invokers, 1, 100, 100, 1, StreamBudget(), prepare).Result == PlanetGroundRecastStreamResult::Success);
    JobSystem::Wait();
    auto report = stream.Update(invokers, 1, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    REQUIRE(report.ReadyPatches == 1);
    auto snapshot = stream.GetSnapshot(1);
    REQUIRE(snapshot);
    scene->Simulate(0.01f);
    CHECK_FALSE(stream.GetSnapshot(1));
    CHECK_FALSE(stream.IsCurrent(snapshot, 1));
    CHECK(stream.Update(invokers, 1, 100, 100, 0, StreamBudget(), prepare).Result == PlanetGroundRecastStreamResult::SceneBusy);
    scene->CollectResults();
    CHECK(stream.IsCurrent(snapshot, 1));
    scene->SetOrigin(Vector3(100, 0, 0));
    CHECK_FALSE(stream.IsCurrent(snapshot, 1));
    report = stream.Update(invokers, 1, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    CHECK(report.ReadyPatches == 0);
    CHECK(report.PendingCells == 1);
}

TEST_CASE("Planet Recast route jobs give explicit cancellation precedence")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    auto invokers = StreamInvokers();
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare = PrepareStreamPatch;
    REQUIRE(stream.Update(invokers, 1, 100, 100, 1, StreamBudget(), prepare).Result == PlanetGroundRecastStreamResult::Success);
    JobSystem::Wait();
    REQUIRE(stream.Update(invokers, 1, 100, 100, 0, StreamBudget(), prepare).ReadyPatches == 1);
    const auto snapshot = stream.GetSnapshot(1);
    REQUIRE(snapshot);
    Array<PlanetGroundRecastPortal> portals;
    Array<PlanetGroundRecastRouteRequest> requests;
    requests.AddOne().Id = 99;
    PlanetGroundRecastRouteJobs jobs;
    REQUIRE(jobs.Submit(stream, snapshot, 1, portals, requests, StreamRouteBudget(), StreamRouteLimits()) == PlanetGroundRecastRouteSubmitResult::Submitted);
    REQUIRE(jobs.Cancel() == PlanetGroundRecastRouteCancelResult::Success);
    REQUIRE(stream.InvalidateAll());
    JobSystem::Wait();
    Array<PlanetGroundRecastRouteResponse> responses;
    responses.AddOne().Id = 77;
    auto used = snapshot;
    CHECK(jobs.TryTake(stream, 1, responses, used) == PlanetGroundRecastRouteTakeResult::Cancelled);
    REQUIRE(responses.Count() == 1);
    CHECK(responses[0].Id == 77);
    CHECK(used == snapshot);
    CHECK(jobs.TryTake(stream, 1, responses, used) == PlanetGroundRecastRouteTakeResult::NoBatch);
}

TEST_CASE("Planet ground lifecycle invalidates collider hierarchies and in-flight work")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    auto root = New<EmptyActor>();
    auto parent = New<EmptyActor>();
    auto collider = New<BoxCollider>();
    REQUIRE(root);
    REQUIRE(parent);
    REQUIRE(collider);
    SCOPE_EXIT
    {
        collider->SetParent(nullptr);
        root->SetParent(nullptr);
        collider->DeleteObject();
        root->DeleteObject();
        parent->DeleteObject();
    };
    collider->SetParent(root);
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    PlanetGroundNavigationLifecycle lifecycle;
    REQUIRE_FALSE(lifecycle.Start(stream, 0));
    REQUIRE(lifecycle.Start(stream, 16));
    auto invokers = StreamInvokers();
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare = PrepareStreamPatch;
    auto report = stream.Update(invokers, 10, 100, 100, 1, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    REQUIRE(report.BatchInFlight);
    auto old = stream.GetSnapshot(10);
    REQUIRE(old);
    root->SetParent(parent);
    CHECK_FALSE(stream.IsCurrent(old, 10));
    CHECK_FALSE(stream.GetSnapshot(10));
    JobSystem::Wait();
    report = stream.Update(invokers, 10, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    CHECK(report.ReadyPatches == 0);
    CHECK(report.PendingCells == 1);
    auto after = stream.GetSnapshot(10);
    REQUIRE(after);
    collider->SetIsActive(false);
    CHECK_FALSE(stream.IsCurrent(after, 10));
    REQUIRE(stream.Update(invokers, 10, 100, 100, 0, StreamBudget(), prepare).Result == PlanetGroundRecastStreamResult::Success);
    after = stream.GetSnapshot(10);
    REQUIRE(after);
    lifecycle.Stop();
    CHECK_FALSE(stream.IsCurrent(after, 10));
    report = stream.Update(invokers, 10, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    after = stream.GetSnapshot(10);
    REQUIRE(after);
    root->SetParent(nullptr);
    CHECK(stream.IsCurrent(after, 10));
}

TEST_CASE("Planet ground lifecycle bounds hierarchy scans conservatively")
{
    auto root = New<EmptyActor>();
    auto child = New<EmptyActor>();
    auto parent = New<EmptyActor>();
    REQUIRE(root);
    REQUIRE(child);
    REQUIRE(parent);
    SCOPE_EXIT
    {
        child->SetParent(nullptr);
        root->SetParent(nullptr);
        child->DeleteObject();
        root->DeleteObject();
        parent->DeleteObject();
    };
    child->SetParent(root);
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    PlanetGroundNavigationLifecycle lifecycle;
    REQUIRE(lifecycle.Start(stream, 2));
    auto invokers = StreamInvokers();
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare = PrepareStreamPatch;
    REQUIRE(stream.Update(invokers, 1, 100, 100, 0, StreamBudget(), prepare).Result == PlanetGroundRecastStreamResult::Success);
    auto current = stream.GetSnapshot(1);
    REQUIRE(current);
    root->SetParent(parent);
    CHECK(stream.IsCurrent(current, 1));
    REQUIRE(lifecycle.Start(stream, 1));
    REQUIRE(stream.Update(invokers, 1, 100, 100, 0, StreamBudget(), prepare).Result == PlanetGroundRecastStreamResult::Success);
    current = stream.GetSnapshot(1);
    REQUIRE(current);
    root->SetParent(nullptr);
    CHECK_FALSE(stream.IsCurrent(current, 1));
}

TEST_CASE("Planet Recast stream plans invokers and publishes worker patches")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    auto invokers = StreamInvokers();
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare = PrepareStreamPatch;
    auto report = stream.Update(invokers, 10, 100, 100, 1, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    CHECK(report.TrackedCells == 1);
    CHECK(report.PendingCells == 1);
    CHECK(report.BatchInFlight);
    const auto pending = stream.GetSnapshot(10);
    REQUIRE(pending);
    CHECK(pending->Patches.IsEmpty());
    JobSystem::Wait();
    report = stream.Update(invokers, 10, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    CHECK(report.ReadyPatches == 1);
    CHECK(report.PendingCells == 0);
    CHECK_FALSE(report.BatchInFlight);
    const auto ready = stream.GetSnapshot(10);
    REQUIRE(ready);
    REQUIRE(ready->Patches.Count() == 1);
    CHECK(ready->Patches[0].Coordinate == Int3(0, 0, 0));
    CHECK_FALSE(stream.IsCurrent(pending, 10));
    CHECK(stream.IsCurrent(ready, 10));
    Array<Vector3> points;
    CHECK(ready->Patches[0].Patch.FindPath(Vector3(-4, 0.5f, 0), Vector3(4, 0.5f, 0),
        Float3(1, 1, 1), 128, 128, 128, points) == PlanetGroundRecastPathResult::Success);

    invokers.Clear();
    report = stream.Update(invokers, 10, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    CHECK(report.TrackedCells == 0);
    CHECK_FALSE(stream.IsCurrent(ready, 10));
    REQUIRE(stream.GetSnapshot(10));
    CHECK(stream.GetSnapshot(10)->Patches.IsEmpty());
}

TEST_CASE("Planet Recast stream invalidates old generation and cancels in-flight work")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    auto invokers = StreamInvokers();
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare = PrepareStreamPatch;
    REQUIRE(stream.Update(invokers, 10, 100, 100, 1, StreamBudget(), prepare).Result == PlanetGroundRecastStreamResult::Success);
    const auto old = stream.GetSnapshot(10);
    REQUIRE(old);
    CHECK_FALSE(stream.IsCurrent(old, 11));
    CHECK_FALSE(stream.GetSnapshot(11));
    JobSystem::Wait();
    const auto report = stream.Update(invokers, 11, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    CHECK(report.ReadyPatches == 0);
    CHECK(report.PendingCells == 1);
    CHECK_FALSE(stream.IsCurrent(old, 11));
    REQUIRE(stream.GetSnapshot(11));
    CHECK(stream.GetSnapshot(11)->Patches.IsEmpty());
}

TEST_CASE("Planet Recast stream distinguishes pending preparation and explicit failure")
{
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    auto invokers = StreamInvokers();
    int32 calls = 0;
    bool fail = false;
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare =
        [&](const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)
    {
        calls++;
        return fail ? PlanetGroundRecastPrepareResult::Failed : PlanetGroundRecastPrepareResult::Pending;
    };
    auto report = stream.Update(invokers, 1, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    CHECK(calls == 0);
    report = stream.Update(invokers, 1, 100, 100, 1, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    CHECK(calls == 1);
    CHECK(report.PendingCells == 1);
    CHECK_FALSE(report.BatchInFlight);
    fail = true;
    report = stream.Update(invokers, 1, 100, 100, 1, StreamBudget(), prepare);
    CHECK(report.Result == PlanetGroundRecastStreamResult::PrepareFailed);
    CHECK(report.Coordinate == Int3(0, 0, 0));
    CHECK_FALSE(report.BatchInFlight);
}

TEST_CASE("Planet Recast stream bounds and rotates pending preparation attempts")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    auto invokers = StreamInvokers();
    invokers[0].Position = Vector3(100, 50, 50);
    int32 calls = 0;
    Int3 pendingCoordinate;
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare =
        [&](const PlanetGroundPatchPlan& plan, PlanetGroundRecastBuildRequest& request)
    {
        calls++;
        if (calls == 1)
            pendingCoordinate = plan.Coordinate;
        if (plan.Coordinate == pendingCoordinate)
            return PlanetGroundRecastPrepareResult::Pending;
        return PrepareStreamPatch(plan, request);
    };
    auto report = stream.Update(invokers, 1, 100, 100, 1, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    CHECK(report.TrackedCells == 2);
    CHECK(calls == 1);
    CHECK_FALSE(report.BatchInFlight);
    report = stream.Update(invokers, 1, 100, 100, 1, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    CHECK(calls == 2);
    CHECK(report.BatchInFlight);
    JobSystem::Wait();
    report = stream.Update(invokers, 1, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    CHECK(report.ReadyPatches == 1);
    CHECK(report.PendingCells == 1);
}

TEST_CASE("Planet Recast stream locally invalidates built and in-flight cells")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    auto invokers = StreamInvokers();
    invokers[0].Position = Vector3(100, 50, 50);
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare =
        [](const PlanetGroundPatchPlan& plan, PlanetGroundRecastBuildRequest& request)
    {
        const auto result = PrepareStreamPatch(plan, request);
        request.DependencyBounds = plan.Bounds;
        return result;
    };
    auto report = stream.Update(invokers, 7, 100, 100, 1, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    REQUIRE(report.BatchInFlight);
    JobSystem::Wait();
    report = stream.Update(invokers, 7, 100, 100, 1, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    REQUIRE(report.ReadyPatches == 1);
    REQUIRE(report.BatchInFlight);
    auto first = stream.GetSnapshot(7);
    REQUIRE(first);
    const Int3 built = first->Patches[0].Coordinate;
    const int32 buildingX = built.X == 0 ? 1 : 0;
    int32 invalidated = -1;
    const BoundingBox buildingBounds(Vector3(buildingX * 100 + 10, 10, 10), Vector3(buildingX * 100 + 20, 20, 20));
    REQUIRE(stream.InvalidateBounds(buildingBounds, invalidated) == PlanetGroundRecastStreamInvalidationResult::Success);
    CHECK(invalidated == 1);
    CHECK(stream.IsCurrent(first, 7));
    JobSystem::Wait();
    report = stream.Update(invokers, 7, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    CHECK(report.ReadyPatches == 1);
    CHECK(report.PendingCells == 1);

    report = stream.Update(invokers, 7, 100, 100, 1, StreamBudget(), prepare);
    REQUIRE(report.BatchInFlight);
    JobSystem::Wait();
    report = stream.Update(invokers, 7, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.ReadyPatches == 2);
    auto both = stream.GetSnapshot(7);
    REQUIRE(both);
    const BoundingBox builtBounds(Vector3(built.X * 100 + 10, 10, 10), Vector3(built.X * 100 + 20, 20, 20));
    REQUIRE(stream.InvalidateBounds(builtBounds, invalidated) == PlanetGroundRecastStreamInvalidationResult::Success);
    CHECK(invalidated == 1);
    CHECK_FALSE(stream.IsCurrent(both, 7));
    CHECK_FALSE(stream.GetSnapshot(7));
    report = stream.Update(invokers, 7, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    CHECK(report.ReadyPatches == 1);
    CHECK(report.PendingCells == 1);
    REQUIRE(stream.GetSnapshot(7));
    CHECK(stream.GetSnapshot(7)->Patches[0].Coordinate.X == buildingX);

    invalidated = 55;
    CHECK(stream.InvalidateBounds(BoundingBox(Vector3::One, Vector3::Zero), invalidated) == PlanetGroundRecastStreamInvalidationResult::InvalidBounds);
    CHECK(invalidated == 55);
    CHECK_FALSE(stream.GetSnapshot(7));
}

TEST_CASE("Planet Recast stream invalidates unknown dependencies for any reported change")
{
    SCOPE_EXIT { JobSystem::Wait(); };
    PlanetGroundRecastStream stream;
    REQUIRE(stream.Reset(Vector3::Zero, 100));
    auto invokers = StreamInvokers();
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare = PrepareStreamPatch;
    REQUIRE(stream.Update(invokers, 3, 100, 100, 1, StreamBudget(), prepare).BatchInFlight);
    JobSystem::Wait();
    const auto report = stream.Update(invokers, 3, 100, 100, 0, StreamBudget(), prepare);
    REQUIRE(report.Result == PlanetGroundRecastStreamResult::Success);
    REQUIRE(report.ReadyPatches == 1);
    const auto old = stream.GetSnapshot(3);
    REQUIRE(old);
    int32 invalidated = 0;
    REQUIRE(stream.InvalidateBounds(BoundingBox(Vector3(10000), Vector3(10001)), invalidated) == PlanetGroundRecastStreamInvalidationResult::Success);
    CHECK(invalidated == 1);
    CHECK_FALSE(stream.IsCurrent(old, 3));
    CHECK_FALSE(stream.GetSnapshot(3));
}

#endif
