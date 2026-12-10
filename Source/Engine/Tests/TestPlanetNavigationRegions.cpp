// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Navigation/PlanetNavigationRegions.h"
#include <ThirdParty/catch2/catch.hpp>
#include <limits>

namespace
{
    PlanetNavigationInvokerSnapshot MakeInvoker(const Vector3& position, bool ground, bool flying)
    {
        PlanetNavigationInvokerSnapshot invoker;
        invoker.Position = position;
        invoker.Settings.GenerationRadius = 10.0;
        invoker.Settings.RemovalRadius = 20.0;
        invoker.Settings.Ground = ground;
        invoker.Settings.Flying = flying;
        return invoker;
    }

    PlanetNavigationRegion MakeRegion(const Vector3& minimum, const Vector3& maximum, PlanetNavigationRegionType type, bool existing)
    {
        PlanetNavigationRegion region;
        region.Bounds = BoundingBox(minimum, maximum);
        region.Type = type;
        region.Existing = existing;
        return region;
    }
}

TEST_CASE("Planet navigation region planning")
{
    Array<PlanetNavigationInvokerSnapshot> invokers;
    invokers.Add(MakeInvoker(Vector3::Zero, true, false));
    invokers.Add(MakeInvoker(Vector3(100, 0, 0), false, true));
    Array<PlanetNavigationRegion> regions;
    Array<PlanetNavigationRegionAction> actions;
    int32 invalidIndex = -1;

    SECTION("generates, retains, removes and ignores matching regions")
    {
        regions.Add(MakeRegion(Vector3(10, 0, 0), Vector3(12, 1, 1), PlanetNavigationRegionType::Ground, false));
        regions.Add(MakeRegion(Vector3(15, 0, 0), Vector3(16, 1, 1), PlanetNavigationRegionType::Ground, true));
        regions.Add(MakeRegion(Vector3(21, 0, 0), Vector3(22, 1, 1), PlanetNavigationRegionType::Ground, true));
        regions.Add(MakeRegion(Vector3(15, 0, 0), Vector3(16, 1, 1), PlanetNavigationRegionType::Ground, false));
        regions.Add(MakeRegion(Vector3(99, 0, 0), Vector3(101, 1, 1), PlanetNavigationRegionType::Flying, false));
        regions.Add(MakeRegion(Vector3(99, 0, 0), Vector3(101, 1, 1), PlanetNavigationRegionType::Ground, false));
        REQUIRE(PlanPlanetNavigationRegions(invokers, regions, actions, invalidIndex) == PlanetNavigationRegionResult::Success);
        REQUIRE(actions.Count() == 6);
        CHECK(actions[0] == PlanetNavigationRegionAction::Generate);
        CHECK(actions[1] == PlanetNavigationRegionAction::Retain);
        CHECK(actions[2] == PlanetNavigationRegionAction::Remove);
        CHECK(actions[3] == PlanetNavigationRegionAction::Ignore);
        CHECK(actions[4] == PlanetNavigationRegionAction::Generate);
        CHECK(actions[5] == PlanetNavigationRegionAction::Ignore);
        CHECK(invalidIndex == -1);
    }

    SECTION("overlapping invokers retain regions until all matching ranges leave")
    {
        invokers.Add(MakeInvoker(Vector3(30, 0, 0), true, false));
        regions.Add(MakeRegion(Vector3(24, 0, 0), Vector3(25, 1, 1), PlanetNavigationRegionType::Ground, true));
        REQUIRE(PlanPlanetNavigationRegions(invokers, regions, actions, invalidIndex) == PlanetNavigationRegionResult::Success);
        REQUIRE(actions.Count() == 1);
        CHECK(actions[0] == PlanetNavigationRegionAction::Retain);
        invokers[2].Settings.Enabled = false;
        REQUIRE(PlanPlanetNavigationRegions(invokers, regions, actions, invalidIndex) == PlanetNavigationRegionResult::Success);
        CHECK(actions[0] == PlanetNavigationRegionAction::Remove);
    }

    SECTION("uses spherical distance and includes the retention boundary")
    {
        regions.Add(MakeRegion(Vector3(9, 9, 0), Vector3(10, 10, 1), PlanetNavigationRegionType::Ground, false));
        regions.Add(MakeRegion(Vector3(20, 0, 0), Vector3(21, 1, 1), PlanetNavigationRegionType::Ground, true));
        REQUIRE(PlanPlanetNavigationRegions(invokers, regions, actions, invalidIndex) == PlanetNavigationRegionResult::Success);
        REQUIRE(actions.Count() == 2);
        CHECK(actions[0] == PlanetNavigationRegionAction::Ignore);
        CHECK(actions[1] == PlanetNavigationRegionAction::Retain);
    }

    SECTION("invalid inputs report their index without replacing actions")
    {
        actions.Add(PlanetNavigationRegionAction::Retain);
        invokers[1].Settings.RemovalRadius = 1.0;
        CHECK(PlanPlanetNavigationRegions(invokers, regions, actions, invalidIndex) == PlanetNavigationRegionResult::InvalidInvoker);
        CHECK(invalidIndex == 1);
        REQUIRE(actions.Count() == 1);
        CHECK(actions[0] == PlanetNavigationRegionAction::Retain);
        invokers[1].Settings.RemovalRadius = 20.0;
        regions.Add(PlanetNavigationRegion());
        CHECK(PlanPlanetNavigationRegions(invokers, regions, actions, invalidIndex) == PlanetNavigationRegionResult::InvalidRegion);
        CHECK(invalidIndex == 0);
        REQUIRE(actions.Count() == 1);
        CHECK(actions[0] == PlanetNavigationRegionAction::Retain);
    }

    SECTION("an empty invoker set removes existing regions but does not generate new ones")
    {
        invokers.Clear();
        regions.Add(MakeRegion(Vector3::Zero, Vector3::One, PlanetNavigationRegionType::Flying, true));
        regions.Add(MakeRegion(Vector3::Zero, Vector3::One, PlanetNavigationRegionType::Ground, false));
        REQUIRE(PlanPlanetNavigationRegions(invokers, regions, actions, invalidIndex) == PlanetNavigationRegionResult::Success);
        REQUIRE(actions.Count() == 2);
        CHECK(actions[0] == PlanetNavigationRegionAction::Remove);
        CHECK(actions[1] == PlanetNavigationRegionAction::Ignore);
    }

    SECTION("invalid positions and region types are rejected")
    {
        invokers[0].Position.X = std::numeric_limits<float>::infinity();
        CHECK(PlanPlanetNavigationRegions(invokers, regions, actions, invalidIndex) == PlanetNavigationRegionResult::InvalidInvoker);
        CHECK(invalidIndex == 0);
        invokers[0].Position = Vector3::Zero;
        auto region = MakeRegion(Vector3::Zero, Vector3::One, PlanetNavigationRegionType::Ground, true);
        region.Type = static_cast<PlanetNavigationRegionType>(255);
        regions.Add(region);
        CHECK(PlanPlanetNavigationRegions(invokers, regions, actions, invalidIndex) == PlanetNavigationRegionResult::InvalidRegion);
        CHECK(invalidIndex == 0);
    }
}

TEST_CASE("Planet navigation radial up")
{
    Vector3 up(9, 8, 7);
    CHECK(TryGetPlanetNavigationUp(Vector3(10, 20, 30), Vector3(10, 10, 30), up));
    CHECK(Vector3::NearEqual(up, Vector3(0, -1, 0)));
    CHECK(TryGetPlanetNavigationUp(Vector3::Zero, Vector3((Real)1e30, (Real)1e30, 0), up));
    CHECK(Vector3::NearEqual(up, Vector3((Real)0.70710678, (Real)0.70710678, 0)));
    up = Vector3(9, 8, 7);
    CHECK_FALSE(TryGetPlanetNavigationUp(Vector3::Zero, Vector3::Zero, up));
    CHECK(up == Vector3(9, 8, 7));
    CHECK_FALSE(TryGetPlanetNavigationUp(Vector3::Zero, Vector3(std::numeric_limits<float>::quiet_NaN(), 0, 0), up));
    CHECK(up == Vector3(9, 8, 7));
}
