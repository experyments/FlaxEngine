// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Navigation/PlanetFlyingNavigation.h"
#include <ThirdParty/catch2/catch.hpp>

namespace
{
    PlanetFlyingCell FlyingCell(int32 x, int32 y, int32 z, PlanetFlyingCellState state = PlanetFlyingCellState::Clear)
    {
        PlanetFlyingCell cell;
        cell.Coordinate = Int3(x, y, z);
        cell.State = state;
        return cell;
    }
}

TEST_CASE("Planet flying navigation paths")
{
    PlanetFlyingNavigation navigation;
    Array<PlanetFlyingCell> cells;
    cells.Add(FlyingCell(0, 0, 0));
    cells.Add(FlyingCell(1, 0, 0, PlanetFlyingCellState::Blocked));
    cells.Add(FlyingCell(2, 0, 0));
    cells.Add(FlyingCell(0, 1, 0));
    cells.Add(FlyingCell(1, 1, 0));
    cells.Add(FlyingCell(2, 1, 0));
    int32 invalidIndex = -1;
    REQUIRE(navigation.Reset(cells, invalidIndex) == PlanetFlyingSnapshotResult::Success);
    Array<Int3> path;

    SECTION("takes the shortest available detour around blocked space")
    {
        REQUIRE(navigation.FindPath(Int3(0, 0, 0), Int3(2, 0, 0), 10, path) == PlanetFlyingPathResult::Success);
        REQUIRE(path.Count() == 5);
        CHECK(path[0] == Int3(0, 0, 0));
        CHECK(path[1] == Int3(0, 1, 0));
        CHECK(path[2] == Int3(1, 1, 0));
        CHECK(path[3] == Int3(2, 1, 0));
        CHECK(path[4] == Int3(2, 0, 0));
    }

    SECTION("distinguishes blocked and unavailable endpoints")
    {
        CHECK(navigation.FindPath(Int3(1, 0, 0), Int3(2, 0, 0), 10, path) == PlanetFlyingPathResult::StartBlocked);
        CHECK(navigation.FindPath(Int3(0, 0, 0), Int3(1, 0, 0), 10, path) == PlanetFlyingPathResult::GoalBlocked);
        CHECK(navigation.FindPath(Int3(9, 0, 0), Int3(2, 0, 0), 10, path) == PlanetFlyingPathResult::StartUnavailable);
        CHECK(navigation.FindPath(Int3(0, 0, 0), Int3(9, 0, 0), 10, path) == PlanetFlyingPathResult::GoalUnavailable);
    }

    SECTION("routes through a vertical three-dimensional corridor")
    {
        cells.Clear();
        cells.Add(FlyingCell(0, 0, 0));
        cells.Add(FlyingCell(0, 0, 1));
        cells.Add(FlyingCell(0, 1, 1));
        cells.Add(FlyingCell(1, 1, 1));
        REQUIRE(navigation.Reset(cells, invalidIndex) == PlanetFlyingSnapshotResult::Success);
        REQUIRE(navigation.FindPath(Int3(0, 0, 0), Int3(1, 1, 1), 3, path) == PlanetFlyingPathResult::Success);
        REQUIRE(path.Count() == 4);
        CHECK(path[0] == Int3(0, 0, 0));
        CHECK(path[1] == Int3(0, 0, 1));
        CHECK(path[2] == Int3(0, 1, 1));
        CHECK(path[3] == Int3(1, 1, 1));
    }

    SECTION("budgets bound expansions and do not overwrite previous paths")
    {
        path.Add(Int3(9, 9, 9));
        CHECK(navigation.FindPath(Int3(0, 0, 0), Int3(2, 0, 0), 0, path) == PlanetFlyingPathResult::InvalidBudget);
        CHECK(navigation.FindPath(Int3(0, 0, 0), Int3(2, 0, 0), 1, path) == PlanetFlyingPathResult::BudgetExceeded);
        REQUIRE(path.Count() == 1);
        CHECK(path[0] == Int3(9, 9, 9));
        REQUIRE(navigation.FindPath(Int3(0, 0, 0), Int3(0, 0, 0), 1, path) == PlanetFlyingPathResult::Success);
        REQUIRE(path.Count() == 1);
        CHECK(path[0] == Int3(0, 0, 0));
    }

    SECTION("cooperative cancellation does not overwrite the path")
    {
        std::atomic<bool> cancelled{ true };
        path.Add(Int3(9, 9, 9));
        CHECK(navigation.FindPath(Int3(0, 0, 0), Int3(2, 0, 0), 10, path, &cancelled) == PlanetFlyingPathResult::Cancelled);
        REQUIRE(path.Count() == 1);
        CHECK(path[0] == Int3(9, 9, 9));
        cancelled.store(false);
        REQUIRE(navigation.FindPath(Int3(0, 0, 0), Int3(2, 0, 0), 10, path, &cancelled) == PlanetFlyingPathResult::Success);
        REQUIRE(path.Count() == 5);
        CHECK(path[0] == Int3(0, 0, 0));
        CHECK(path[4] == Int3(2, 0, 0));
    }

    SECTION("reports missing space separately from an enclosed start")
    {
        cells.Clear();
        cells.Add(FlyingCell(0, 0, 0));
        cells.Add(FlyingCell(10, 0, 0));
        REQUIRE(navigation.Reset(cells, invalidIndex) == PlanetFlyingSnapshotResult::Success);
        CHECK(navigation.FindPath(Int3(0, 0, 0), Int3(10, 0, 0), 10, path) == PlanetFlyingPathResult::DataUnavailable);
        cells.Add(FlyingCell(-1, 0, 0, PlanetFlyingCellState::Blocked));
        cells.Add(FlyingCell(1, 0, 0, PlanetFlyingCellState::Blocked));
        cells.Add(FlyingCell(0, -1, 0, PlanetFlyingCellState::Blocked));
        cells.Add(FlyingCell(0, 1, 0, PlanetFlyingCellState::Blocked));
        cells.Add(FlyingCell(0, 0, -1, PlanetFlyingCellState::Blocked));
        cells.Add(FlyingCell(0, 0, 1, PlanetFlyingCellState::Blocked));
        REQUIRE(navigation.Reset(cells, invalidIndex) == PlanetFlyingSnapshotResult::Success);
        CHECK(navigation.FindPath(Int3(0, 0, 0), Int3(10, 0, 0), 10, path) == PlanetFlyingPathResult::NoPath);
    }

    SECTION("invalid replacement leaves the old snapshot intact")
    {
        cells.Add(FlyingCell(0, 0, 0));
        CHECK(navigation.Reset(cells, invalidIndex) == PlanetFlyingSnapshotResult::DuplicateCell);
        CHECK(invalidIndex == 6);
        REQUIRE(navigation.FindPath(Int3(0, 0, 0), Int3(2, 0, 0), 10, path) == PlanetFlyingPathResult::Success);
        cells.RemoveLast();
        cells[0].State = static_cast<PlanetFlyingCellState>(255);
        CHECK(navigation.Reset(cells, invalidIndex) == PlanetFlyingSnapshotResult::InvalidCell);
        CHECK(invalidIndex == 0);
        CHECK(navigation.FindPath(Int3(0, 0, 0), Int3(2, 0, 0), 10, path) == PlanetFlyingPathResult::Success);
    }

    SECTION("does not wrap grid coordinates")
    {
        cells.Clear();
        cells.Add(FlyingCell(MAX_int32, 0, 0));
        cells.Add(FlyingCell(MIN_int32, 0, 0));
        REQUIRE(navigation.Reset(cells, invalidIndex) == PlanetFlyingSnapshotResult::Success);
        CHECK(navigation.FindPath(Int3(MAX_int32, 0, 0), Int3(MIN_int32, 0, 0), 10, path) == PlanetFlyingPathResult::DataUnavailable);
    }
}
