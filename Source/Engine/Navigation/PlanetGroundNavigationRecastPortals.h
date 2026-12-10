// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigationRecastRoute.h"

enum class PlanetGroundPortalCertification : uint8
{
    Reject,
    Forward,
    Reverse,
    Bidirectional,
    Pending,
};

struct PlanetGroundPortalDiscoveryBudget
{
    Float3 NearestExtents = Float3::Zero;
    double PortalTolerance = 0.0;
    double SampleSpacing = 0.0;
    int32 MaxPatches = 0;
    int64 MaxNeighborChecks = 0;
    int64 MaxSamples = 0;
    int64 MaxProjections = 0;
    int32 MaxPortals = 0;
    int32 MaxPortalsPerPair = 1;
};

enum class PlanetGroundPortalDiscoveryResult : uint8
{
    Success,
    WrongThread,
    StaleSnapshot,
    InvalidInput,
    PatchUnavailable,
    WorkLimitExceeded,
    QueryFailed,
    Pending,
};

/// <summary>Discovers portal candidates in overlapping neighboring patch volumes.</summary>
/// <remarks>
/// Main thread only, at a scene synchronization point. Samples a bounded world-axis grid in the
/// intersection of each pair of voxel-volume AABBs whose scheduling coordinates differ by at most
/// one on each axis. AABB overlap and nearest-poly projection do not certify a seam. A shared nominal
/// point is proposed only when both projections lie within PortalTolerance. The required callback
/// must independently certify the directed seam and both directions between each nominal point and
/// every possible projection within that tolerance, for the current agent, physics geometry, gravity,
/// readiness and snapshot. Forward and Reverse refer to the proposed FromPatch-to-ToPatch direction;
/// return Bidirectional only if both seam directions are certified. Pending
/// aborts the operation. Invalid callback results are errors. Never approve from proximity alone.
///
/// Sampling is incomplete: narrow overlaps, different floors, non-neighboring scheduling keys and
/// disconnected regions can be missed. No portals is not proof of unreachability. MaxPortalsPerPair
/// limits accepted samples per patch pair; increasing it can help represent disconnected overlaps but
/// also increases routing cost. MaxPatches bounds indexing, MaxNeighborChecks bounds dictionary probes,
/// MaxSamples bounds grid points, MaxProjections bounds Detour nearest-poly calls, and MaxPortals bounds
/// output. A pair's full grid must fit the remaining sample budget even if certification could stop
/// earlier. Each projection creates an independent Detour query; run discovery once per snapshot, not
/// once per entity. The callback has its own cost and must not mutate the stream or scene. Budget exhaustion,
/// Pending, errors and staleness leave output unchanged. Bind output to this exact snapshot and agent;
/// do not use a route PortalTolerance greater than the certified tolerance. Reject portals and routes
/// whenever stream.IsCurrent fails. If certification depends on geometry or readiness outside patch
/// dependency bounds, track those dependencies separately and invalidate the stream before they change.
/// Report every other unobserved scene change to the stream as well.
/// </remarks>
FLAXENGINE_API PlanetGroundPortalDiscoveryResult DiscoverPlanetGroundRecastPortals(
    const PlanetGroundRecastStream& stream, const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot,
    uint64 generation, const PlanetGroundPortalDiscoveryBudget& budget,
    const Function<PlanetGroundPortalCertification(const PlanetGroundRecastPortal&, const Vector3&, const Vector3&, double)>& certify,
    Array<PlanetGroundRecastPortal>& portals);

/// <summary>Opt-in approximate connections between overlapping ground patches.</summary>
/// <remarks>
/// Uses the same bounded sampling and snapshot checks as DiscoverPlanetGroundRecastPortals, but
/// projects each sample onto the first patch and then projects that point onto the second. It accepts
/// bidirectional connections when the surface points are within maxProjectionSeparation of each other.
/// Endpoints are the projected surface points; PortalTolerance applies to later route reprojection.
/// This performs no physics clearance or support check: a thin wall, ledge, different floors or
/// disconnected collision can produce a false connection even when projections are close. Use a small
/// separation appropriate for the agent, validate movement against current physics, and replan when
/// blocked. Do not use this approximation where an unverified transition is unacceptable.
///
/// Discovery and route queries must use the same NearestExtents, and route PortalTolerance must cover
/// the route's endpoint reprojection error. Treat these portals as approximate, not physically certified;
/// discard them and their paths whenever the stream snapshot becomes stale. Sampling may miss links.
/// All other work limits, threading and output guarantees of discovery apply. Prefer the certified
/// callback-based variant when the application can prove transition safety.
/// </remarks>
FLAXENGINE_API PlanetGroundPortalDiscoveryResult DiscoverPlanetGroundRecastApproximatePortals(
    const PlanetGroundRecastStream& stream, const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot,
    uint64 generation, const PlanetGroundPortalDiscoveryBudget& budget, double maxProjectionSeparation,
    Array<PlanetGroundRecastPortal>& portals);
