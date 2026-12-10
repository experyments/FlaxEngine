// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigationBuilder.h"
#include <atomic>

class PlanetGroundFlowField;

/// <summary>Whether a ground node or connection has been independently validated for an agent.</summary>
enum class PlanetGroundTraversalState : uint8
{
    Unknown,
    Blocked,
    Clear,
};

/// <summary>One row-major sample and its connections to the next column and next row.</summary>
struct PlanetGroundNode
{
    PlanetGroundSample Sample;
    PlanetGroundTraversalState State = PlanetGroundTraversalState::Unknown;
    PlanetGroundTraversalState Right = PlanetGroundTraversalState::Unknown;
    PlanetGroundTraversalState Forward = PlanetGroundTraversalState::Unknown;
};

enum class PlanetGroundSnapshotResult : uint8
{
    Success,
    InvalidConfiguration,
    WorkLimitExceeded,
    InvalidNode,
    InvalidConnection,
};

enum class PlanetGroundNearestResult : uint8
{
    Success,
    WrongThread,
    StaleSnapshot,
    InvalidPosition,
    InvalidRadius,
    InvalidBudget,
    NotFound,
    BudgetExceeded,
};

enum class PlanetGroundPathResult : uint8
{
    Success,
    InvalidBudget,
    InvalidEndpoint,
    StartUnavailable,
    GoalUnavailable,
    StartBlocked,
    GoalBlocked,
    DataUnavailable,
    NoPath,
    BudgetExceeded,
    Cancelled,
};

enum class PlanetGroundPathPointsResult : uint8
{
    Success,
    WrongThread,
    StaleSnapshot,
    InvalidBudget,
    WorkLimitExceeded,
    EmptyPath,
    InvalidNode,
    InvalidConnection,
};

/// <summary>A single sampled patch with explicitly certified, four-connected ground paths.</summary>
/// <remarks>
/// A Candidate sample is not automatically clear. Before setting a node Clear, the caller must
/// certify support, footprint, height, headroom, slope and all relevant geometry for the agent.
/// CheckPlanetGroundClearance supplies only part of that certification and never sets node state.
/// Before setting a connection Clear, the caller must certify safe traversal between the two sample
/// positions in both directions, including body clearance, support, steps, ledges and geometry
/// readiness along the entire movement. CheckPlanetGroundLinkClearance supplies only part of that
/// certification for a fixed-orientation straight movement. Set unsafe data Blocked and incomplete
/// data Unknown. A Clear link requires both endpoint nodes Clear. Sampling, certification, steering, moving obstacles,
/// entity lifetimes and invalidation are the caller's responsibility. The same snapshot must not be
/// reused for agents with incompatible dimensions or movement rules. Start/end positions and shortcuts
/// outside the certified links require separate validation. One-way links are not supported.
///
/// This graph covers one patch only; it neither stitches patches nor searches around the whole planet.
/// The caller must discard paths and snapshots when geometry, readiness, configuration or the planet
/// changes. Reset and destruction must not overlap queries. Once constructed, concurrent const calls
/// are safe if the caller keeps the snapshot alive and uses separate outputs. This class does not
/// schedule workers or automatically detect stale snapshots.
/// </remarks>
class FLAXENGINE_API PlanetGroundNavigation
{
public:
    /// <summary>Replaces the graph with a bounded row-major square patch.</summary>
    /// <remarks>
    /// sideCount is positive and odd, matches the original probe layout, and sideCount squared must
    /// equal nodes.Count() and not exceed maxNodes. Right/Forward on the last column/row must be
    /// Unknown. Only Candidate samples may be Clear. Clear links must have two Clear endpoints.
    /// On failure the previous graph is unchanged; invalidIndex identifies an invalid node or the
    /// node owning an invalid connection, or is -1 for global failures. Builds a balanced spatial
    /// index of clear nodes synchronously; index construction and memory scale with node count.
    /// </remarks>
    PlanetGroundSnapshotResult Reset(int32 sideCount, int32 maxNodes, const Array<PlanetGroundNode>& nodes, int32& invalidIndex);

    /// <summary>Gets the world-space contact point of a clear node.</summary>
    /// <returns>False for an out-of-range, blocked, or unknown node; point is unchanged.</returns>
    bool TryGetPoint(int32 index, Vector3& point) const;

    /// <summary>Finds the nearest clear node's surface contact to a world-space position.</summary>
    /// <remarks>
    /// maxDistance is finite and nonnegative; maxVisited is positive and bounds the number of indexed
    /// nodes examined. Euclidean distances are computed in double precision. Ties in computed distance
    /// select the lowest row-major index. Only clear nodes in this patch are indexed; unknown and
    /// blocked nodes are excluded, so NotFound does not prove that no ground exists or will be streamed.
    /// BudgetExceeded means the nearest result could not be proven within the budget, even if a
    /// candidate was encountered. index and distance change only on Success; visitedNodes is set to
    /// the number examined, including on failure. Safe for concurrent reads of a retained snapshot.
    ///
    /// This selects a point by distance, not reachability, floor, line of sight or support. The caller
    /// must validate movement from the original position to the point, choose the correct patch and
    /// floor, and verify snapshot freshness. Query results can otherwise cross walls or select another
    /// level. Lookup has bounded examined-node work but may need the entire index in the worst case.
    /// </remarks>
    PlanetGroundNearestResult FindNearestNode(const Vector3& position, double maxDistance, int32 maxVisited,
        int32& index, double& distance, int32& visitedNodes) const;

    /// <summary>Validates a node path and converts it to world-space contact points.</summary>
    /// <remarks>
    /// maxPoints must be positive and bounds the input count. Every node must be clear and each
    /// consecutive pair must be adjacent with a clear, bidirectionally certified link. Paths may
    /// revisit nodes, but consecutive duplicates are not links. This checks a sequence, not whether
    /// it is shortest or was produced by FindPath. On failure points is unchanged and invalidIndex
    /// is -1 except for an invalid node or link, where it identifies the failing path element; a
    /// bad link is attributed to its destination element. May be called on a worker under the same
    /// snapshot lifetime rules as FindPath. This method cannot check whether a snapshot is stale;
    /// use the publishing store's GetPathPoints to perform that check on the main thread.
    ///
    /// Points are surface contacts, not body centers, and do not certify a path from an arbitrary
    /// start position to the first point, from the last point to a destination, or along shortcuts.
    /// The caller must handle those movements, agent orientation and steering separately.
    /// </remarks>
    PlanetGroundPathPointsResult GetPathPoints(const Array<int32>& path, int32 maxPoints,
        Array<Vector3>& points, int32& invalidIndex) const;

    /// <summary>Finds a shortest path by link count through known clear nodes and links.</summary>
    /// <remarks>
    /// Endpoints and returned values are row-major node indices. maxExpanded is positive and at most
    /// MAX_int32 / 4. A missing endpoint or explored unknown data is reported separately from blocked
    /// endpoints and NoPath. NoPath is only within this patch; unknown data may hide shorter paths.
    /// Output is unchanged unless Success is returned. The optional cancellation flag must remain
    /// alive throughout the query. Memory scales with explored nodes. No physics queries are made.
    /// </remarks>
    PlanetGroundPathResult FindPath(int32 start, int32 goal, int32 maxExpanded, Array<int32>& path,
        const std::atomic<bool>* cancelled = nullptr) const;

private:
    friend class PlanetGroundFlowField;

    bool TryGetNeighbor(int32 current, int32 direction, int32& neighbor, PlanetGroundTraversalState& connection) const;

    int32 _sideCount = 0;
    Array<PlanetGroundNode> _nodes;
    Array<int32> _spatialIndices;
};
