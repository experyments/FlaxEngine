// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigationEntities.h"
#include "PlanetGroundNavigationLocal.h"

/// <summary>World-space destination and replanning settings for a ground navigation agent.</summary>
struct PlanetGroundNavigationGoal
{
    Vector3 Position = Vector3::Zero;
    /// <summary>Maximum endpoint projection distance for automatic patch selection.</summary>
    double MaxEndpointProjectionDistance = 0.0;
    /// <summary>Requeue when the goal moves more than this distance from the last requested goal.</summary>
    double RepathDistance = 0.0;
    /// <summary>Request a new route on the next update; cleared only after successful queueing.</summary>
    bool Replan = false;
    bool Enabled = false;
};

enum class PlanetGroundGoalSetResult : uint8
{
    Updated,
    WrongThread,
    InvalidEntity,
    MissingGoal,
    InvalidTarget,
    PositionUnavailable,
    InvalidPosition,
};

enum class PlanetGroundGoalUpdateResult : uint8
{
    Queued,
    Waiting,
    Ready,
    PathFailed,
    InvalidPath,
    Disabled,
    WrongThread,
    InvalidEntity,
    MissingGoal,
    MissingAgent,
    InvalidInput,
    InvalidAgentState,
    StreamMismatch,
    RequestFailed,
};

struct PlanetGroundGoalUpdateReport
{
    PlanetGroundGoalUpdateResult Result = PlanetGroundGoalUpdateResult::InvalidInput;
    /// <summary>Valid only when RequestAttempted is true.</summary>
    PlanetGroundEntityRequestResult Request = PlanetGroundEntityRequestResult::InvalidInput;
    bool RequestAttempted = false;
};

/// <summary>Sets and enables an entity's world-space goal without queueing a path.</summary>
/// <remarks>Main thread only. Errors leave the component unchanged.</remarks>
template<typename Registry>
PlanetGroundGoalSetResult SetPlanetGroundNavigationGoal(Registry& registry, typename Registry::entity_type entity,
    const Vector3& position)
{
    using Result = PlanetGroundGoalSetResult;
    if (!IsInMainThread())
        return Result::WrongThread;
    if (!registry.valid(entity))
        return Result::InvalidEntity;
    auto* goal = registry.template try_get<PlanetGroundNavigationGoal>(entity);
    if (!goal)
        return Result::MissingGoal;
    if (position.IsNanOrInfinity())
        return Result::InvalidPosition;
    goal->Position = position;
    goal->Enabled = true;
    return Result::Updated;
}

/// <summary>Sets a goal from another entity's current world-space position.</summary>
/// <remarks>
/// getPosition has signature bool(target, Vector3&amp;) and must not mutate the registry. Call this each
/// time the target position should be sampled; no target reference is retained. Errors leave the old
/// goal unchanged: the game must explicitly disable and cancel it if the target is no longer valid.
/// </remarks>
template<typename Registry, typename GetPosition>
PlanetGroundGoalSetResult SetPlanetGroundNavigationGoalFromTarget(Registry& registry,
    typename Registry::entity_type entity, typename Registry::entity_type target, GetPosition&& getPosition)
{
    using Result = PlanetGroundGoalSetResult;
    if (!IsInMainThread())
        return Result::WrongThread;
    if (!registry.valid(entity))
        return Result::InvalidEntity;
    if (!registry.template try_get<PlanetGroundNavigationGoal>(entity))
        return Result::MissingGoal;
    if (!registry.valid(target))
        return Result::InvalidTarget;
    Vector3 position = Vector3::Zero;
    if (!getPosition(target, position))
        return Result::PositionUnavailable;
    return SetPlanetGroundNavigationGoal(registry, entity, position);
}

namespace PlanetGroundNavigationGoalsInternal
{
    template<typename Registry, typename IsCurrent>
    PlanetGroundGoalUpdateReport Update(PlanetGroundNavigationEntityJobs<Registry>& jobs,
        typename Registry::entity_type entity, const Vector3& position, IsCurrent&& isCurrent)
    {
        using Result = PlanetGroundGoalUpdateResult;
        PlanetGroundGoalUpdateReport report;
        if (!IsInMainThread())
        {
            report.Result = Result::WrongThread;
            return report;
        }
        auto& registry = jobs.GetRegistry();
        if (!registry.valid(entity))
        {
            report.Result = Result::InvalidEntity;
            return report;
        }
        auto* goal = registry.template try_get<PlanetGroundNavigationGoal>(entity);
        if (!goal)
        {
            report.Result = Result::MissingGoal;
            return report;
        }
        const auto* agent = registry.template try_get<PlanetGroundNavigationAgent>(entity);
        if (!agent)
        {
            report.Result = Result::MissingAgent;
            return report;
        }
        if (!goal->Enabled)
        {
            report.Result = Result::Disabled;
            if (agent->State != PlanetGroundEntityPathState::Idle)
            {
                report.RequestAttempted = true;
                report.Request = jobs.Cancel(entity);
                if (report.Request != PlanetGroundEntityRequestResult::Cancelled)
                    report.Result = Result::RequestFailed;
            }
            return report;
        }
        if (position.IsNanOrInfinity() || goal->Position.IsNanOrInfinity() ||
            !std::isfinite(goal->MaxEndpointProjectionDistance) || goal->MaxEndpointProjectionDistance < 0.0 ||
            !std::isfinite(goal->RepathDistance) || goal->RepathDistance < 0.0)
        {
            report.Result = Result::InvalidInput;
            return report;
        }
        if (agent->State != PlanetGroundEntityPathState::Idle && agent->State != PlanetGroundEntityPathState::Pending &&
            agent->State != PlanetGroundEntityPathState::Running && agent->State != PlanetGroundEntityPathState::Completed)
        {
            report.Result = Result::InvalidAgentState;
            return report;
        }
        bool queue = goal->Replan || agent->State == PlanetGroundEntityPathState::Idle;
        if (!queue)
        {
            const double x = (double)goal->Position.X - (double)agent->Request.Goal.X;
            const double y = (double)goal->Position.Y - (double)agent->Request.Goal.Y;
            const double z = (double)goal->Position.Z - (double)agent->Request.Goal.Z;
            const double distance = std::hypot(std::hypot(x, y), z);
            queue = !std::isfinite(distance) || distance > goal->RepathDistance ||
                goal->MaxEndpointProjectionDistance != agent->Request.MaxEndpointProjectionDistance ||
                !agent->Request.SelectPatchesFromPosition ||
                (agent->State == PlanetGroundEntityPathState::Completed && !isCurrent(agent->Snapshot));
        }
        if (queue)
        {
            report.RequestAttempted = true;
            report.Request = jobs.Queue(entity, position, goal->Position, goal->MaxEndpointProjectionDistance);
            report.Result = report.Request == PlanetGroundEntityRequestResult::Queued ? Result::Queued : Result::RequestFailed;
            if (report.Result == Result::Queued)
                goal->Replan = false;
        }
        else if (agent->State != PlanetGroundEntityPathState::Completed)
            report.Result = Result::Waiting;
        else if (agent->Result != PlanetGroundRecastRouteResult::Success)
            report.Result = Result::PathFailed;
        else
        {
            report.Result = agent->Points.IsEmpty() ? Result::InvalidPath : Result::Ready;
            for (const auto& point : agent->Points)
            {
                if (point.IsNanOrInfinity())
                {
                    report.Result = Result::InvalidPath;
                    break;
                }
            }
        }
        return report;
    }
}

/// <summary>Queues or refreshes one entity's goal using a player-local coordinator.</summary>
/// <remarks>
/// Main thread only, outside scene mutation and simulation. The goal and agent must be in the bridge's
/// registry and the coordinator must own its stream. Call after sampling the goal, before jobs.Tick.
/// The request is replaced when the destination moves beyond RepathDistance from the last requested
/// goal, projection distance changes, a completed snapshot becomes stale, or Replan is set. Pending
/// and running requests are left alone otherwise; their original start position is retained, including
/// after a stale batch is requeued. Set Replan to refresh it if the agent has moved. A disabled goal
/// cancels its request; removing the component does not. PathFailed is not retried automatically on a
/// current snapshot: choose a retry policy in game code. Poll outstanding batches even when cancelling
/// or replacing a request. Queue failures are reported in Request, and a successful queue does not
/// mean a path is available yet. The caller must
/// stop on failed target sampling or update errors and respect all bridge and readiness contracts.
/// </remarks>
template<typename Registry>
PlanetGroundGoalUpdateReport UpdatePlanetGroundNavigationGoal(PlanetGroundNavigationEntityJobs<Registry>& jobs,
    typename Registry::entity_type entity, const Vector3& position, PlanetGroundNavigationLocal& navigation, uint64 generation)
{
    if (!IsInMainThread())
    {
        PlanetGroundGoalUpdateReport report;
        report.Result = PlanetGroundGoalUpdateResult::WrongThread;
        return report;
    }
    if (&jobs.GetStream() != &navigation.GetStream())
    {
        PlanetGroundGoalUpdateReport report;
        report.Result = PlanetGroundGoalUpdateResult::StreamMismatch;
        return report;
    }
    return PlanetGroundNavigationGoalsInternal::Update(jobs, entity, position,
        [&](const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot)
        {
            return navigation.IsCurrent(snapshot, generation);
        });
}

/// <summary>Variant for callers managing the bridge's stream directly.</summary>
template<typename Registry>
PlanetGroundGoalUpdateReport UpdatePlanetGroundNavigationGoal(PlanetGroundNavigationEntityJobs<Registry>& jobs,
    typename Registry::entity_type entity, const Vector3& position, uint64 generation)
{
    return PlanetGroundNavigationGoalsInternal::Update(jobs, entity, position,
        [&](const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot)
        {
            return jobs.GetStream().IsCurrent(snapshot, generation);
        });
}
