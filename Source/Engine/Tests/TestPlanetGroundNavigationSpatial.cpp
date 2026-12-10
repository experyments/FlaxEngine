// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Navigation/PlanetGroundNavigation.h"
#include <ThirdParty/catch2/catch.hpp>
#include <cmath>
#include <limits>

namespace
{
    Array<PlanetGroundNode> MakeSpatialGroundNodes(int32 side)
    {
        Array<PlanetGroundNode> nodes;
        nodes.Resize(side * side);
        for (int32 i = 0; i < nodes.Count(); i++)
        {
            auto& node = nodes[i];
            node.Sample.Status = PlanetGroundSampleStatus::Candidate;
            node.Sample.Position = Vector3((i % side) * 3, (i / side) * 5, (i % 7) * 4);
            node.Sample.Normal = Vector3::UnitZ;
            node.Sample.Up = Vector3::UnitZ;
            node.State = i % 11 == 0 ? PlanetGroundTraversalState::Unknown :
                (i % 7 == 0 ? PlanetGroundTraversalState::Blocked : PlanetGroundTraversalState::Clear);
        }
        return nodes;
    }
}

TEST_CASE("Planet ground nearest lookup matches a full clear-node scan")
{
    auto nodes = MakeSpatialGroundNodes(11);
    PlanetGroundNavigation navigation;
    int32 invalidIndex = -1;
    REQUIRE(navigation.Reset(11, 121, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
    const double radii[] = { 0.0, 6.0, 25.0, 100.0 };
    for (int32 x = -1; x <= 6; x++)
    {
        for (int32 y = -1; y <= 8; y++)
        {
            const Vector3 position(x * 6, y * 7, (x + y + 3) * 3);
            for (double radius : radii)
            {
                int32 expected = -1;
                double expectedDistance = radius;
                int32 clearCount = 0;
                for (int32 i = 0; i < nodes.Count(); i++)
                {
                    if (nodes[i].State != PlanetGroundTraversalState::Clear)
                        continue;
                    clearCount++;
                    const auto& point = nodes[i].Sample.Position;
                    const double candidate = std::hypot((double)position.X - point.X,
                        (double)position.Y - point.Y, (double)position.Z - point.Z);
                    if (candidate <= expectedDistance &&
                        (expected < 0 || candidate < expectedDistance || i < expected))
                    {
                        expected = i;
                        expectedDistance = candidate;
                    }
                }
                int32 index = 999;
                double distance = -1.0;
                int32 visited = -1;
                const auto result = navigation.FindNearestNode(position, radius, 121, index, distance, visited);
                CHECK(visited >= 0);
                CHECK(visited <= clearCount);
                if (expected < 0)
                {
                    CHECK(result == PlanetGroundNearestResult::NotFound);
                    CHECK(index == 999);
                    CHECK(distance == -1.0);
                }
                else
                {
                    CHECK(result == PlanetGroundNearestResult::Success);
                    CHECK(index == expected);
                    CHECK(distance == Approx(expectedDistance));
                }
            }
        }
    }
}

TEST_CASE("Planet ground nearest lookup budgets, ties, and validation")
{
    auto nodes = MakeSpatialGroundNodes(3);
    for (auto& node : nodes)
    {
        node.State = PlanetGroundTraversalState::Clear;
        node.Sample.Position = Vector3::Zero;
    }
    PlanetGroundNavigation navigation;
    int32 invalidIndex = -1;
    REQUIRE(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
    int32 index = 77;
    double distance = 123.0;
    int32 visited = -1;

    CHECK(navigation.FindNearestNode(Vector3::Zero, 0.0, 1, index, distance, visited) == PlanetGroundNearestResult::BudgetExceeded);
    CHECK(visited == 1);
    CHECK(index == 77);
    CHECK(distance == 123.0);
    REQUIRE(navigation.FindNearestNode(Vector3::Zero, 0.0, 9, index, distance, visited) == PlanetGroundNearestResult::Success);
    CHECK(index == 0);
    CHECK(distance == 0.0);
    CHECK(visited == 9);
    index = 77;
    distance = 123.0;
    CHECK(navigation.FindNearestNode(Vector3(1, 0, 0), 0.5, 9, index, distance, visited) == PlanetGroundNearestResult::NotFound);
    CHECK(index == 77);
    CHECK(distance == 123.0);
    CHECK(navigation.FindNearestNode(Vector3::Zero, -1.0, 9, index, distance, visited) == PlanetGroundNearestResult::InvalidRadius);
    CHECK(visited == 0);
    CHECK(navigation.FindNearestNode(Vector3::Zero, std::numeric_limits<double>::infinity(), 9, index, distance, visited) == PlanetGroundNearestResult::InvalidRadius);
    CHECK(navigation.FindNearestNode(Vector3::Zero, 1.0, 0, index, distance, visited) == PlanetGroundNearestResult::InvalidBudget);
    CHECK(navigation.FindNearestNode(Vector3(std::numeric_limits<Real>::quiet_NaN(), 0, 0), 1.0, 9, index, distance, visited) == PlanetGroundNearestResult::InvalidPosition);
    CHECK(visited == 0);
    CHECK(index == 77);
    CHECK(distance == 123.0);

    for (auto& node : nodes)
        node.State = PlanetGroundTraversalState::Unknown;
    REQUIRE(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
    CHECK(navigation.FindNearestNode(Vector3::Zero, 1.0, 9, index, distance, visited) == PlanetGroundNearestResult::NotFound);
    CHECK(visited == 0);
    CHECK(index == 77);
    CHECK(distance == 123.0);
}

TEST_CASE("Planet ground nearest lookup prunes spatially separated nodes")
{
    auto nodes = MakeSpatialGroundNodes(3);
    for (int32 i = 0; i < nodes.Count(); i++)
    {
        nodes[i].State = PlanetGroundTraversalState::Clear;
        nodes[i].Sample.Position = Vector3(i, 0, 0);
    }
    PlanetGroundNavigation navigation;
    int32 invalidIndex = -1;
    REQUIRE(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
    int32 index = -1;
    double distance = -1.0;
    int32 visited = 0;
    REQUIRE(navigation.FindNearestNode(Vector3::Zero, 100.0, 5, index, distance, visited) == PlanetGroundNearestResult::Success);
    CHECK(index == 0);
    CHECK(distance == 0.0);
    CHECK(visited <= 5);
    nodes[0].State = PlanetGroundTraversalState::Blocked;
    REQUIRE(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
    REQUIRE(navigation.FindNearestNode(Vector3::Zero, 1.0, 9, index, distance, visited) == PlanetGroundNearestResult::Success);
    CHECK(index == 1);
    CHECK(distance == 1.0);
    nodes[1].Sample.Position.X = std::numeric_limits<Real>::quiet_NaN();
    CHECK(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::InvalidNode);
    REQUIRE(navigation.FindNearestNode(Vector3::Zero, 1.0, 9, index, distance, visited) == PlanetGroundNearestResult::Success);
    CHECK(index == 1);
    CHECK(distance == 1.0);
}

TEST_CASE("Planet ground nearest lookup handles large finite coordinates")
{
    auto nodes = MakeSpatialGroundNodes(1);
    nodes[0].State = PlanetGroundTraversalState::Clear;
    nodes[0].Sample.Position = Vector3(MAX_Real, MAX_Real, MAX_Real);
    PlanetGroundNavigation navigation;
    int32 invalidIndex = -1;
    REQUIRE(navigation.Reset(1, 1, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
    int32 index = 77;
    double distance = 123.0;
    int32 visited = 0;
    REQUIRE(navigation.FindNearestNode(nodes[0].Sample.Position, 0.0, 1, index, distance, visited) == PlanetGroundNearestResult::Success);
    CHECK(index == 0);
    CHECK(distance == 0.0);
    index = 77;
    distance = 123.0;
    CHECK(navigation.FindNearestNode(Vector3(-MAX_Real, -MAX_Real, -MAX_Real), (double)MAX_Real, 1,
        index, distance, visited) == PlanetGroundNearestResult::NotFound);
    CHECK(index == 77);
    CHECK(distance == 123.0);
    CHECK(visited == 1);
}
