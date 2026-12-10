// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigationRecastStream.h"
#include <atomic>

/// <summary>A transition between two different patch surfaces.</summary>
/// <remarks>Normally caller-certified; the explicitly approximate discovery API can also produce unverified transitions.</remarks>
struct PlanetGroundRecastPortal
{
    Int3 FromPatch = Int3(0, 0, 0);
    Int3 ToPatch = Int3(0, 0, 0);
    Vector3 From = Vector3::Zero;
    Vector3 To = Vector3::Zero;
    bool Bidirectional = false;
};

struct PlanetGroundRecastRouteBudget
{
    Float3 NearestExtents = Float3::Zero;
    /// <summary>Maximum accepted distance between a portal endpoint and its route projection.</summary>
    double PortalTolerance = 0.0;
    int32 MaxPortals = 0;
    int32 MaxExpandedStates = 0;
    int32 MaxLocalQueries = 0;
    int32 MaxSearchNodes = 0;
    int32 MaxPolygons = 0;
    int32 MaxPointsPerSegment = 0;
    int32 MaxRetainedPoints = 0;
    int32 MaxOutputPoints = 0;
};

enum class PlanetGroundRecastRouteResult : uint8
{
    Success,
    InvalidInput,
    InvalidPortal,
    PatchUnavailable,
    NoKnownPath,
    BudgetExceeded,
    QueryFailed,
    Cancelled,
};

/// <summary>Checks the per-route limits required by FindPlanetGroundRecastRoute.</summary>
FLAXENGINE_API bool IsPlanetGroundRecastRouteBudgetValid(const PlanetGroundRecastRouteBudget& budget);

/// <summary>Finds a route across immutable Recast patches using supplied transitions.</summary>
/// <remarks>
/// In the certified mode each directed portal must be certified for the agent, current geometry, local gravity,
/// streaming readiness, and this snapshot. Bidirectional means both directions were certified. The
/// certification must cover both directions between each nominal endpoint and every possible projected
/// endpoint within PortalTolerance, as well as the directed transition from From to To. A portal is not
/// inferred from overlap or proximity by this function: overlapping voxelized meshes may be on
/// different floors or disconnected. Alternatively, callers may explicitly opt into approximate
/// portals from DiscoverPlanetGroundRecastApproximatePortals and validate movement against physics;
/// those routes are not physically certified. The caller must invalidate portals with the snapshot
/// and check stream.IsCurrent before accepting or following a route.
///
/// This performs bounded Dijkstra search over start, goal and portal endpoints. Within a patch it calls
/// FindPath for candidate pairs and checks portal projection tolerance; transitions use the supplied
/// endpoints. Exhausted search, query, corridor, or waypoint budgets return BudgetExceeded, not NoKnownPath.
/// NoKnownPath does not prove physical unreachability when patches or portals are missing. Points are
/// world-space waypoint sequences including seam endpoints; start/goal projection, steering and all
/// Recast approximations still require caller validation. Output is unchanged on failure.
///
/// The snapshot, portals and output must not be mutated concurrently. The query may run on a worker;
/// it allocates independent Detour queries and searches local paths on demand. Portal endpoints are
/// indexed per patch and the next state is selected using a heap. Cost still grows with portal states
/// and local path queries, so reuse routes or shared-goal results for high entity counts and
/// bound concurrent work. Cancellation is cooperative between state expansions and local queries; it
/// cannot interrupt a Detour query already in progress. The cancellation flag must outlive the call.
/// This does not discover or certify portals or observe scene changes. DiscoverPlanetGroundRecastPortals
/// proposes bounded candidates for independent certification; PlanetGroundRecastRouteJobs can schedule
/// bounded batches of these queries.
/// </remarks>
FLAXENGINE_API PlanetGroundRecastRouteResult FindPlanetGroundRecastRoute(
    const PlanetGroundRecastStreamSnapshot& snapshot, const Array<PlanetGroundRecastPortal>& portals,
    const Int3& startPatch, const Vector3& start, const Int3& goalPatch, const Vector3& goal,
    const PlanetGroundRecastRouteBudget& budget, Array<Vector3>& points,
    const std::atomic<bool>* cancelled = nullptr);
