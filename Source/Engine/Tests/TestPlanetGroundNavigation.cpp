// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Navigation/PlanetGroundNavigation.h"
#include <ThirdParty/catch2/catch.hpp>
#include <limits>

namespace
{
    Array<PlanetGroundNode> MakeGroundGraph()
    {
        Array<PlanetGroundNode> nodes;
        nodes.Resize(9);
        for (int32 i = 0; i < nodes.Count(); i++)
        {
            auto& node = nodes[i];
            node.Sample.Status = PlanetGroundSampleStatus::Candidate;
            node.Sample.Position = Vector3(i % 3, i / 3, 100);
            node.Sample.Normal = Vector3::UnitZ;
            node.Sample.Up = Vector3::UnitZ;
            node.State = PlanetGroundTraversalState::Clear;
            if (i % 3 != 2)
                node.Right = PlanetGroundTraversalState::Blocked;
            if (i / 3 != 2)
                node.Forward = PlanetGroundTraversalState::Blocked;
        }
        nodes[1].State = PlanetGroundTraversalState::Blocked;
        nodes[0].Forward = PlanetGroundTraversalState::Clear;
        nodes[3].Right = PlanetGroundTraversalState::Clear;
        nodes[4].Right = PlanetGroundTraversalState::Clear;
        nodes[2].Forward = PlanetGroundTraversalState::Clear;
        return nodes;
    }
}

TEST_CASE("Planet ground navigation certified patch paths")
{
    auto nodes = MakeGroundGraph();
    PlanetGroundNavigation navigation;
    int32 invalidIndex = -1;
    REQUIRE(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
    CHECK(invalidIndex == -1);
    Array<int32> path;

    SECTION("takes a shortest certified detour in both directions")
    {
        REQUIRE(navigation.FindPath(0, 2, 10, path) == PlanetGroundPathResult::Success);
        REQUIRE(path.Count() == 5);
        CHECK(path[0] == 0);
        CHECK(path[1] == 3);
        CHECK(path[2] == 4);
        CHECK(path[3] == 5);
        CHECK(path[4] == 2);
        Vector3 point;
        REQUIRE(navigation.TryGetPoint(path[2], point));
        CHECK(point == Vector3(1, 1, 100));
        REQUIRE(navigation.FindPath(2, 0, 10, path) == PlanetGroundPathResult::Success);
        REQUIRE(path.Count() == 5);
        CHECK(path[0] == 2);
        CHECK(path[1] == 5);
        CHECK(path[2] == 4);
        CHECK(path[3] == 3);
        CHECK(path[4] == 0);
    }

    SECTION("unknown connections are not traversed or confused with blocked connections")
    {
        nodes[4].Right = PlanetGroundTraversalState::Unknown;
        REQUIRE(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
        path.Add(99);
        CHECK(navigation.FindPath(0, 2, 10, path) == PlanetGroundPathResult::DataUnavailable);
        REQUIRE(path.Count() == 1);
        CHECK(path[0] == 99);
        nodes[4].Right = PlanetGroundTraversalState::Blocked;
        REQUIRE(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
        CHECK(navigation.FindPath(0, 2, 10, path) == PlanetGroundPathResult::NoPath);
        REQUIRE(path.Count() == 1);
        CHECK(path[0] == 99);
    }

    SECTION("converts certified paths in either direction to surface points")
    {
        Array<Vector3> points;
        REQUIRE(navigation.FindPath(0, 2, 10, path) == PlanetGroundPathResult::Success);
        REQUIRE(navigation.GetPathPoints(path, 5, points, invalidIndex) == PlanetGroundPathPointsResult::Success);
        CHECK(invalidIndex == -1);
        REQUIRE(points.Count() == 5);
        CHECK(points[0] == Vector3(0, 0, 100));
        CHECK(points[1] == Vector3(0, 1, 100));
        CHECK(points[2] == Vector3(1, 1, 100));
        CHECK(points[3] == Vector3(2, 1, 100));
        CHECK(points[4] == Vector3(2, 0, 100));
        path.Reverse();
        REQUIRE(navigation.GetPathPoints(path, 5, points, invalidIndex) == PlanetGroundPathPointsResult::Success);
        CHECK(points[0] == Vector3(2, 0, 100));
        CHECK(points[4] == Vector3(0, 0, 100));
        path.Clear();
        path.Add(0);
        REQUIRE(navigation.GetPathPoints(path, 1, points, invalidIndex) == PlanetGroundPathPointsResult::Success);
        REQUIRE(points.Count() == 1);
        CHECK(points[0] == Vector3(0, 0, 100));
        path.Clear();
        path.Add(3);
        path.Add(4);
        path.Add(3);
        REQUIRE(navigation.GetPathPoints(path, 3, points, invalidIndex) == PlanetGroundPathPointsResult::Success);
        REQUIRE(points.Count() == 3);
        CHECK(points[0] == points[2]);
    }

    SECTION("rejects invalid waypoint sequences without replacing the output")
    {
        Array<Vector3> points;
        points.Add(Vector3(9, 8, 7));
        CHECK(navigation.GetPathPoints(path, 0, points, invalidIndex) == PlanetGroundPathPointsResult::InvalidBudget);
        CHECK(invalidIndex == -1);
        CHECK(navigation.GetPathPoints(path, 1, points, invalidIndex) == PlanetGroundPathPointsResult::EmptyPath);
        CHECK(invalidIndex == -1);
        path.Add(-1);
        CHECK(navigation.GetPathPoints(path, 1, points, invalidIndex) == PlanetGroundPathPointsResult::InvalidNode);
        CHECK(invalidIndex == 0);
        path.Clear();
        path.Add(0);
        path.Add(3);
        CHECK(navigation.GetPathPoints(path, 1, points, invalidIndex) == PlanetGroundPathPointsResult::WorkLimitExceeded);
        CHECK(invalidIndex == -1);
        path[1] = -1;
        CHECK(navigation.GetPathPoints(path, 2, points, invalidIndex) == PlanetGroundPathPointsResult::InvalidNode);
        CHECK(invalidIndex == 1);
        path[1] = 9;
        CHECK(navigation.GetPathPoints(path, 2, points, invalidIndex) == PlanetGroundPathPointsResult::InvalidNode);
        CHECK(invalidIndex == 1);
        path[1] = 1;
        CHECK(navigation.GetPathPoints(path, 2, points, invalidIndex) == PlanetGroundPathPointsResult::InvalidNode);
        CHECK(invalidIndex == 1);
        path[1] = 4;
        CHECK(navigation.GetPathPoints(path, 2, points, invalidIndex) == PlanetGroundPathPointsResult::InvalidConnection);
        CHECK(invalidIndex == 1);
        path[1] = 0;
        CHECK(navigation.GetPathPoints(path, 2, points, invalidIndex) == PlanetGroundPathPointsResult::InvalidConnection);
        CHECK(invalidIndex == 1);
        path[0] = 2;
        path[1] = 3;
        CHECK(navigation.GetPathPoints(path, 2, points, invalidIndex) == PlanetGroundPathPointsResult::InvalidConnection);
        CHECK(invalidIndex == 1);
        path[0] = 3;
        path[1] = 6;
        CHECK(navigation.GetPathPoints(path, 2, points, invalidIndex) == PlanetGroundPathPointsResult::InvalidConnection);
        CHECK(invalidIndex == 1);
        nodes[3].Right = PlanetGroundTraversalState::Unknown;
        REQUIRE(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
        path[1] = 4;
        CHECK(navigation.GetPathPoints(path, 2, points, invalidIndex) == PlanetGroundPathPointsResult::InvalidConnection);
        CHECK(invalidIndex == 1);
        nodes[6].State = PlanetGroundTraversalState::Unknown;
        nodes[6].Sample.Status = PlanetGroundSampleStatus::PendingGeometry;
        REQUIRE(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
        path[0] = 6;
        path[1] = 3;
        CHECK(navigation.GetPathPoints(path, 2, points, invalidIndex) == PlanetGroundPathPointsResult::InvalidNode);
        CHECK(invalidIndex == 0);
        REQUIRE(points.Count() == 1);
        CHECK(points[0] == Vector3(9, 8, 7));
    }

    SECTION("unknown nodes and endpoint states are explicit")
    {
        nodes[4].State = PlanetGroundTraversalState::Unknown;
        nodes[4].Sample.Status = PlanetGroundSampleStatus::PendingGeometry;
        nodes[3].Right = PlanetGroundTraversalState::Unknown;
        nodes[4].Right = PlanetGroundTraversalState::Unknown;
        REQUIRE(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
        CHECK(navigation.FindPath(0, 2, 10, path) == PlanetGroundPathResult::DataUnavailable);
        CHECK(navigation.FindPath(4, 2, 10, path) == PlanetGroundPathResult::StartUnavailable);
        CHECK(navigation.FindPath(0, 4, 10, path) == PlanetGroundPathResult::GoalUnavailable);
        CHECK(navigation.FindPath(1, 2, 10, path) == PlanetGroundPathResult::StartBlocked);
        CHECK(navigation.FindPath(0, 1, 10, path) == PlanetGroundPathResult::GoalBlocked);
        CHECK(navigation.FindPath(-1, 2, 10, path) == PlanetGroundPathResult::InvalidEndpoint);
        CHECK(navigation.FindPath(0, 9, 10, path) == PlanetGroundPathResult::InvalidEndpoint);
        Vector3 point(9, 8, 7);
        CHECK_FALSE(navigation.TryGetPoint(4, point));
        CHECK_FALSE(navigation.TryGetPoint(1, point));
        CHECK_FALSE(navigation.TryGetPoint(9, point));
        CHECK(point == Vector3(9, 8, 7));
    }

    SECTION("bounds work and supports cooperative cancellation")
    {
        path.Add(99);
        CHECK(navigation.FindPath(0, 2, 0, path) == PlanetGroundPathResult::InvalidBudget);
        CHECK(navigation.FindPath(0, 2, MAX_int32 / 4 + 1, path) == PlanetGroundPathResult::InvalidBudget);
        CHECK(navigation.FindPath(0, 2, 1, path) == PlanetGroundPathResult::BudgetExceeded);
        std::atomic<bool> cancelled{ true };
        CHECK(navigation.FindPath(0, 2, 10, path, &cancelled) == PlanetGroundPathResult::Cancelled);
        REQUIRE(path.Count() == 1);
        CHECK(path[0] == 99);
        cancelled.store(false);
        REQUIRE(navigation.FindPath(0, 0, 1, path, &cancelled) == PlanetGroundPathResult::Success);
        REQUIRE(path.Count() == 1);
        CHECK(path[0] == 0);
    }

    SECTION("invalid replacements preserve the previous graph")
    {
        nodes[0].Sample.Status = PlanetGroundSampleStatus::NoHit;
        CHECK(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::InvalidNode);
        CHECK(invalidIndex == 0);
        nodes = MakeGroundGraph();
        nodes[0].Sample.Position.X = std::numeric_limits<Real>::quiet_NaN();
        CHECK(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::InvalidNode);
        CHECK(invalidIndex == 0);
        nodes = MakeGroundGraph();
        nodes[2].Right = PlanetGroundTraversalState::Clear;
        CHECK(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::InvalidConnection);
        CHECK(invalidIndex == 2);
        nodes = MakeGroundGraph();
        nodes[0].Right = PlanetGroundTraversalState::Clear;
        CHECK(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::InvalidConnection);
        CHECK(invalidIndex == 0);
        CHECK(navigation.Reset(2, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::InvalidConfiguration);
        CHECK(invalidIndex == -1);
        CHECK(navigation.Reset(3, 8, nodes, invalidIndex) == PlanetGroundSnapshotResult::WorkLimitExceeded);
        CHECK(invalidIndex == -1);
        nodes.RemoveLast();
        CHECK(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::InvalidConfiguration);
        REQUIRE(navigation.FindPath(0, 2, 10, path) == PlanetGroundPathResult::Success);
        CHECK(path.Count() == 5);
    }

    SECTION("copies the source so later input changes do not mutate a snapshot")
    {
        nodes[0].Sample.Position = Vector3(9, 9, 9);
        nodes[0].Forward = PlanetGroundTraversalState::Blocked;
        Vector3 point;
        REQUIRE(navigation.TryGetPoint(0, point));
        CHECK(point == Vector3(0, 0, 100));
        CHECK(navigation.FindPath(0, 2, 10, path) == PlanetGroundPathResult::Success);
    }
}

TEST_CASE("Planet ground navigation does not promote samples into traversable nodes")
{
    Array<PlanetGroundNode> nodes;
    nodes.Resize(1);
    PlanetGroundNavigation navigation;
    int32 invalidIndex = -1;
    REQUIRE(navigation.Reset(1, 1, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
    Array<int32> path;
    CHECK(navigation.FindPath(0, 0, 1, path) == PlanetGroundPathResult::StartUnavailable);
    nodes[0].Sample.Status = PlanetGroundSampleStatus::Candidate;
    nodes[0].Sample.Normal = Vector3::UnitY;
    nodes[0].Sample.Up = Vector3::UnitY;
    REQUIRE(navigation.Reset(1, 1, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
    CHECK(navigation.FindPath(0, 0, 1, path) == PlanetGroundPathResult::StartUnavailable);
    nodes[0].State = PlanetGroundTraversalState::Clear;
    REQUIRE(navigation.Reset(1, 1, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
    REQUIRE(navigation.FindPath(0, 0, 1, path) == PlanetGroundPathResult::Success);
    REQUIRE(path.Count() == 1);
    CHECK(path[0] == 0);
}
