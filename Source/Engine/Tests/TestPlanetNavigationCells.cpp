// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Navigation/PlanetNavigationRegions.h"
#include <ThirdParty/catch2/catch.hpp>
#include <cmath>
#include <limits>

namespace
{
    PlanetNavigationInvokerSnapshot CellTestInvoker()
    {
        PlanetNavigationInvokerSnapshot invoker;
        invoker.Position = Vector3(0.5f, 0.5f, 0.5f);
        invoker.Settings.GenerationRadius = 0.5;
        invoker.Settings.RemovalRadius = 2.0;
        invoker.Settings.Flying = true;
        return invoker;
    }

    PlanetNavigationCellKey CellKey(int32 x, int32 y, int32 z, PlanetNavigationRegionType type)
    {
        PlanetNavigationCellKey key;
        key.Coordinate = Int3(x, y, z);
        key.Type = type;
        return key;
    }
}

TEST_CASE("Planet navigation world and cell conversions")
{
    const Vector3 origin(10, -20, 30);
    const double cellSize = 2.0;
    Int3 coordinate(99, 99, 99);
    Vector3 center(99, 99, 99);

    SECTION("uses half-open bounds for positive and negative coordinates")
    {
        REQUIRE(TryGetPlanetNavigationCellAtPosition(origin, cellSize, Vector3(10, -20, 30), coordinate));
        CHECK(coordinate == Int3(0, 0, 0));
        REQUIRE(TryGetPlanetNavigationCellAtPosition(origin, cellSize, Vector3(12, -22, 28), coordinate));
        CHECK(coordinate == Int3(1, -1, -1));
        const Real below = std::nextafter((Real)10, -std::numeric_limits<Real>::infinity());
        REQUIRE(TryGetPlanetNavigationCellAtPosition(origin, cellSize, Vector3(below, -20, 30), coordinate));
        CHECK(coordinate == Int3(-1, 0, 0));
        REQUIRE(TryGetPlanetNavigationCellCenter(origin, cellSize, Int3(-1, 2, -3), center));
        CHECK(center == Vector3(9, -15, 25));
        REQUIRE(TryGetPlanetNavigationCellAtPosition(origin, cellSize, center, coordinate));
        CHECK(coordinate == Int3(-1, 2, -3));
    }

    SECTION("uses the represented shared face when decimal arithmetic rounds")
    {
        const Vector3 decimalOrigin((Real)0.3, (Real)-0.3, (Real)0.7);
        const Int3 key(7, -4, 2);
        BoundingBox bounds;
        REQUIRE(TryGetPlanetNavigationCellBounds(decimalOrigin, 0.1, key, bounds));
        Vector3 point;
        REQUIRE(TryGetPlanetNavigationCellCenter(decimalOrigin, 0.1, key, point));
        point.X = bounds.Maximum.X;
        REQUIRE(TryGetPlanetNavigationCellAtPosition(decimalOrigin, 0.1, point, coordinate));
        CHECK(coordinate == Int3(8, -4, 2));
        point.X = std::nextafter(bounds.Maximum.X, -std::numeric_limits<Real>::infinity());
        REQUIRE(TryGetPlanetNavigationCellAtPosition(decimalOrigin, 0.1, point, coordinate));
        CHECK(coordinate == key);
    }

    SECTION("rejects invalid and unrepresentable inputs without changing output")
    {
        CHECK_FALSE(TryGetPlanetNavigationCellAtPosition(origin, 0.0, Vector3::Zero, coordinate));
        CHECK_FALSE(TryGetPlanetNavigationCellAtPosition(origin, cellSize,
            Vector3(std::numeric_limits<Real>::quiet_NaN(), 0, 0), coordinate));
        CHECK_FALSE(TryGetPlanetNavigationCellAtPosition(Vector3::Zero, 1.0, Vector3((Real)1e20, 0, 0), coordinate));
        CHECK_FALSE(TryGetPlanetNavigationCellAtPosition(Vector3((Real)1e20, 0, 0), 1.0, Vector3((Real)1e20, 0, 0), coordinate));
        CHECK(coordinate == Int3(99, 99, 99));
        CHECK_FALSE(TryGetPlanetNavigationCellCenter(origin, -1.0, Int3(0, 0, 0), center));
        CHECK_FALSE(TryGetPlanetNavigationCellCenter(Vector3((Real)1e20, 0, 0), 1.0, Int3(0, 0, 0), center));
        CHECK(center == Vector3(99, 99, 99));
    }
}

TEST_CASE("Planet navigation cell candidates")
{
    Array<PlanetNavigationInvokerSnapshot> invokers;
    invokers.Add(CellTestInvoker());
    Array<PlanetNavigationCellKey> existing;
    Array<PlanetNavigationCell> cells;
    int32 invalidIndex = -1;

    SECTION("deduplicates overlapping spheres and includes touching cells per mode")
    {
        invokers.Add(CellTestInvoker());
        REQUIRE(CollectPlanetNavigationCells(Vector3::Zero, 1.0, 128, invokers, existing, cells, invalidIndex) == PlanetNavigationCellResult::Success);
        REQUIRE(cells.Count() == 14);
        int32 groundCount = 0;
        int32 flyingCount = 0;
        for (const auto& cell : cells)
        {
            CHECK_FALSE(cell.Region.Existing);
            CHECK(cell.Region.Type == cell.Key.Type);
            const Int3 c = cell.Key.Coordinate;
            CHECK((c == Int3(0, 0, 0) || c == Int3(-1, 0, 0) || c == Int3(1, 0, 0) ||
                c == Int3(0, -1, 0) || c == Int3(0, 1, 0) || c == Int3(0, 0, -1) || c == Int3(0, 0, 1)));
            groundCount += cell.Key.Type == PlanetNavigationRegionType::Ground ? 1 : 0;
            flyingCount += cell.Key.Type == PlanetNavigationRegionType::Flying ? 1 : 0;
        }
        CHECK(groundCount == 7);
        CHECK(flyingCount == 7);
        CHECK(invalidIndex == -1);
    }

    SECTION("tracked cells flow into region planning for retention and removal")
    {
        existing.Add(CellKey(1, 0, 0, PlanetNavigationRegionType::Ground));
        existing.Add(CellKey(5, 0, 0, PlanetNavigationRegionType::Ground));
        REQUIRE(CollectPlanetNavigationCells(Vector3::Zero, 1.0, 100, invokers, existing, cells, invalidIndex) == PlanetNavigationCellResult::Success);
        REQUIRE(cells.Count() == 15);
        CHECK(cells[0].Key == existing[0]);
        CHECK(cells[1].Key == existing[1]);
        CHECK(cells[0].Region.Existing);
        Array<PlanetNavigationRegion> regions;
        for (const auto& cell : cells)
            regions.Add(cell.Region);
        Array<PlanetNavigationRegionAction> actions;
        REQUIRE(PlanPlanetNavigationRegions(invokers, regions, actions, invalidIndex) == PlanetNavigationRegionResult::Success);
        REQUIRE(actions.Count() == 15);
        CHECK(actions[0] == PlanetNavigationRegionAction::Retain);
        CHECK(actions[1] == PlanetNavigationRegionAction::Remove);
        for (int32 i = 2; i < actions.Count(); i++)
            CHECK(actions[i] == PlanetNavigationRegionAction::Generate);
    }

    SECTION("rejects invalid input and preserves prior output")
    {
        cells.Resize(1);
        cells[0].Key = CellKey(99, 0, 0, PlanetNavigationRegionType::Ground);
        CHECK(CollectPlanetNavigationCells(Vector3::Zero, 0.0, 100, invokers, existing, cells, invalidIndex) == PlanetNavigationCellResult::InvalidGrid);
        CHECK(CollectPlanetNavigationCells(Vector3::Zero, 1.0, 63, invokers, existing, cells, invalidIndex) == PlanetNavigationCellResult::WorkLimitExceeded);
        CHECK(invalidIndex == 0);
        REQUIRE(cells.Count() == 1);
        CHECK(cells[0].Key.Coordinate == Int3(99, 0, 0));
        invokers[0].Position.X = std::numeric_limits<float>::infinity();
        CHECK(CollectPlanetNavigationCells(Vector3::Zero, 1.0, 100, invokers, existing, cells, invalidIndex) == PlanetNavigationCellResult::InvalidInvoker);
        CHECK(invalidIndex == 0);
        invokers[0] = CellTestInvoker();
        existing.Add(CellKey(0, 0, 0, PlanetNavigationRegionType::Ground));
        existing.Add(CellKey(0, 0, 0, PlanetNavigationRegionType::Ground));
        CHECK(CollectPlanetNavigationCells(Vector3::Zero, 1.0, 100, invokers, existing, cells, invalidIndex) == PlanetNavigationCellResult::InvalidExistingCell);
        CHECK(invalidIndex == 1);
        REQUIRE(cells.Count() == 1);
        CHECK(cells[0].Key.Coordinate == Int3(99, 0, 0));
    }

    SECTION("rejects coordinates outside grid range and precision")
    {
        invokers[0].Position = Vector3((Real)1e20, 0, 0);
        CHECK(CollectPlanetNavigationCells(Vector3::Zero, 1.0, 100, invokers, existing, cells, invalidIndex) == PlanetNavigationCellResult::CoordinateOutOfRange);
        CHECK(invalidIndex == 0);
        invokers.Clear();
        existing.Add(CellKey(0, 0, 0, PlanetNavigationRegionType::Flying));
        CHECK(CollectPlanetNavigationCells(Vector3((Real)1e20, 0, 0), 1.0, 100, invokers, existing, cells, invalidIndex) == PlanetNavigationCellResult::InvalidExistingCell);
        CHECK(invalidIndex == 0);
    }

    SECTION("empty invokers preserve tracked cells for removal")
    {
        invokers.Clear();
        existing.Add(CellKey(-1, 2, -3, PlanetNavigationRegionType::Flying));
        REQUIRE(CollectPlanetNavigationCells(Vector3(10, 20, 30), 2.0, 1, invokers, existing, cells, invalidIndex) == PlanetNavigationCellResult::Success);
        REQUIRE(cells.Count() == 1);
        CHECK(cells[0].Region.Bounds.Minimum == Vector3(8, 24, 24));
        CHECK(cells[0].Region.Bounds.Maximum == Vector3(10, 26, 26));
        CHECK(cells[0].Region.Existing);
        BoundingBox bounds;
        REQUIRE(TryGetPlanetNavigationCellBounds(Vector3(10, 20, 30), 2.0, existing[0].Coordinate, bounds));
        CHECK(bounds.Minimum == cells[0].Region.Bounds.Minimum);
        CHECK(bounds.Maximum == cells[0].Region.Bounds.Maximum);
        CHECK_FALSE(TryGetPlanetNavigationCellBounds(Vector3::Zero, 0.0, existing[0].Coordinate, bounds));
        CHECK(bounds.Minimum == Vector3(8, 24, 24));
        CHECK(bounds.Maximum == Vector3(10, 26, 26));
    }
}
