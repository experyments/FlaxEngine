// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigationEntities.h"

class PlanetGroundNavigationLocal;

enum class PlanetGroundPathFollowResult : uint8
{
    Moving,
    Arrived,
    NoSuccessfulPath,
    StalePath,
    InvalidInput,
    InvalidPath,
    WrongThread,
};

/// <summary>Per-entity progress along a completed PlanetGroundNavigationAgent route.</summary>
struct PlanetGroundPathFollower
{
    int32 NextPoint = 0;
    uint64 RequestId = 0;
    std::shared_ptr<const PlanetGroundRecastStreamSnapshot> Snapshot;
};

/// <summary>Computes a world-space desired velocity along a completed local-navigation route.</summary>
/// <remarks>
/// Main thread only, outside scene mutation and physics simulation. Call after applying route jobs;
/// the game owns the registry and supplies the entity's current world position and elapsed seconds.
/// On every result other than Moving, desiredVelocity is zero. Progress automatically resets for a
/// new request or snapshot. A stale or unsuccessful path clears progress; requeue it in game code.
///
/// Waypoints within the nonnegative world-space tolerance are skipped, including the final point.
/// Set a small tolerance appropriate to the agent: skipping points can cut corners. Speed is finite
/// and nonnegative (zero pauses movement); deltaSeconds must be finite and positive. The velocity is capped so an unobstructed
/// step cannot overshoot the next waypoint. Arrival is measured in 3D, not along the planet surface.
/// Arrival remains complete until a new request or snapshot; request a new route if displaced afterwards.
/// Treat a completed agent's points as immutable for the life of its request.
/// This does not move the entity, avoid obstacles, validate physics, project onto terrain, or replan.
/// Apply avoidance and collision-aware movement after this call and recheck path freshness before use.
/// </remarks>
FLAXENGINE_API PlanetGroundPathFollowResult MoveAlongPlanetGroundPath(const PlanetGroundNavigationAgent& agent,
    PlanetGroundPathFollower& follower, const PlanetGroundNavigationLocal& navigation, uint64 generation,
    Vector3 position, double speed, double deltaSeconds, double waypointTolerance, Vector3& desiredVelocity);

/// <summary>Variant for callers managing a lower-level stream directly.</summary>
/// <remarks>Also obey the stream's scene, transform, readiness, and invalidation contracts.</remarks>
FLAXENGINE_API PlanetGroundPathFollowResult MoveAlongPlanetGroundPath(const PlanetGroundNavigationAgent& agent,
    PlanetGroundPathFollower& follower, const PlanetGroundRecastStream& stream, uint64 generation,
    Vector3 position, double speed, double deltaSeconds, double waypointTolerance, Vector3& desiredVelocity);
