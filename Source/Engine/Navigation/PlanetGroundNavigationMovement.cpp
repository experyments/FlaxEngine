// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationMovement.h"
#include "PlanetGroundNavigationLocal.h"
#include "Engine/Threading/Threading.h"
#include <cmath>

namespace
{
    PlanetGroundPathFollowResult FollowPath(const PlanetGroundNavigationAgent& agent,
        PlanetGroundPathFollower& follower, bool current, Vector3 position, double speed,
        double deltaSeconds, double waypointTolerance, Vector3& desiredVelocity)
    {
        using Result = PlanetGroundPathFollowResult;
        desiredVelocity = Vector3::Zero;
        if (!IsInMainThread())
            return Result::WrongThread;
        if (position.IsNanOrInfinity() || !std::isfinite(speed) || speed < 0.0 || speed > (double)MAX_Real ||
            !std::isfinite(deltaSeconds) || deltaSeconds <= 0.0 ||
            !std::isfinite(waypointTolerance) || waypointTolerance < 0.0)
            return Result::InvalidInput;
        if (agent.State != PlanetGroundEntityPathState::Completed || agent.Result != PlanetGroundRecastRouteResult::Success)
        {
            follower = PlanetGroundPathFollower();
            return Result::NoSuccessfulPath;
        }
        if (!current)
        {
            follower = PlanetGroundPathFollower();
            return Result::StalePath;
        }
        if (agent.Points.IsEmpty())
            return Result::InvalidPath;
        for (const auto& point : agent.Points)
            if (point.IsNanOrInfinity())
                return Result::InvalidPath;

        if (follower.Snapshot != agent.Snapshot || follower.RequestId != agent.Request.Id)
        {
            follower.NextPoint = 0;
            follower.RequestId = agent.Request.Id;
            follower.Snapshot = agent.Snapshot;
        }
        if (follower.NextPoint < 0 || follower.NextPoint > agent.Points.Count())
            return Result::InvalidPath;

        while (follower.NextPoint < agent.Points.Count())
        {
            const auto& point = agent.Points[follower.NextPoint];
            const double x = (double)point.X - (double)position.X;
            const double y = (double)point.Y - (double)position.Y;
            const double z = (double)point.Z - (double)position.Z;
            const double distance = std::hypot(std::hypot(x, y), z);
            if (!std::isfinite(distance))
                return Result::InvalidPath;
            if (distance <= waypointTolerance)
            {
                follower.NextPoint++;
                continue;
            }
            const double velocity = Math::Min(speed, distance / deltaSeconds);
            desiredVelocity = Vector3((Real)(x / distance * velocity), (Real)(y / distance * velocity),
                (Real)(z / distance * velocity));
            return Result::Moving;
        }
        return Result::Arrived;
    }
}

PlanetGroundPathFollowResult MoveAlongPlanetGroundPath(const PlanetGroundNavigationAgent& agent,
    PlanetGroundPathFollower& follower, const PlanetGroundNavigationLocal& navigation, uint64 generation,
    Vector3 position, double speed, double deltaSeconds, double waypointTolerance, Vector3& desiredVelocity)
{
    return FollowPath(agent, follower, IsInMainThread() && navigation.IsCurrent(agent.Snapshot, generation), position, speed,
        deltaSeconds, waypointTolerance, desiredVelocity);
}

PlanetGroundPathFollowResult MoveAlongPlanetGroundPath(const PlanetGroundNavigationAgent& agent,
    PlanetGroundPathFollower& follower, const PlanetGroundRecastStream& stream, uint64 generation,
    Vector3 position, double speed, double deltaSeconds, double waypointTolerance, Vector3& desiredVelocity)
{
    return FollowPath(agent, follower, IsInMainThread() && stream.IsCurrent(agent.Snapshot, generation), position, speed,
        deltaSeconds, waypointTolerance, desiredVelocity);
}
