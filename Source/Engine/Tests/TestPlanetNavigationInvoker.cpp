// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Navigation/PlanetNavigationInvoker.h"
#include <ThirdParty/catch2/catch.hpp>
#include <limits>

namespace
{
    struct InvokerTestRegistry
    {
        using entity_type = int32;
        Array<entity_type> Entities;
        Array<PlanetNavigationInvoker> Invokers;

        struct View
        {
            const InvokerTestRegistry& Registry;

            const entity_type* begin() const { return Registry.Entities.begin(); }
            const entity_type* end() const { return Registry.Entities.end(); }

            template<typename T>
            const T& get(entity_type entity) const { return Registry.Invokers[entity]; }
        };

        template<typename T>
        View view() const { return { *this }; }
    };

    struct GameInvoker
    {
        double Radius = 0.0;
        bool Active = true;
    };

    struct GameInvokerTestRegistry
    {
        using entity_type = int32;
        Array<entity_type> Entities;
        Array<GameInvoker> Invokers;

        struct View
        {
            const GameInvokerTestRegistry& Registry;

            const entity_type* begin() const { return Registry.Entities.begin(); }
            const entity_type* end() const { return Registry.Entities.end(); }

            template<typename T>
            const T& get(entity_type entity) const { return Registry.Invokers[entity]; }
        };

        template<typename T>
        View view() const { return { *this }; }
    };
}

TEST_CASE("Planet navigation invoker collection")
{
    InvokerTestRegistry registry;
    registry.Entities.Add(0);
    registry.Entities.Add(1);
    registry.Invokers.Resize(2);
    registry.Invokers[0].GenerationRadius = 100.0;
    registry.Invokers[0].RemovalRadius = 150.0;
    registry.Invokers[0].Flying = true;
    registry.Invokers[1].Enabled = false;

    Array<PlanetNavigationInvokerSnapshot> snapshots;
    int32 failedEntity = -1;
    auto position = [](int32 entity, Vector3& result)
    {
        result = Vector3(entity + 10, 20, 30);
        return true;
    };

    SECTION("collects enabled invokers and replaces previous snapshots")
    {
        snapshots.Resize(2);
        REQUIRE(CollectPlanetNavigationInvokers(registry, position, snapshots, failedEntity) == PlanetNavigationInvokerCollectionResult::Success);
        REQUIRE(snapshots.Count() == 1);
        CHECK(snapshots[0].Position == Vector3(10, 20, 30));
        CHECK(snapshots[0].Settings.GenerationRadius == 100.0);
        CHECK(snapshots[0].Settings.RemovalRadius == 150.0);
        CHECK(snapshots[0].Settings.Ground);
        CHECK(snapshots[0].Settings.Flying);
        CHECK(failedEntity == -1);
    }

TEST_CASE("Planet navigation collects game-owned invoker components")
{
    GameInvokerTestRegistry registry;
    registry.Entities.Add(0);
    registry.Entities.Add(1);
    registry.Invokers.Resize(2);
    registry.Invokers[0].Radius = 20.0;
    registry.Invokers[1].Active = false;
    Array<PlanetNavigationInvokerSnapshot> snapshots;
    snapshots.Resize(1);
    snapshots[0].Position = Vector3(1, 2, 3);
    int32 failedEntity = -1;
    auto settings = [](int32, const GameInvoker& source, PlanetNavigationInvoker& result)
    {
        result.Enabled = source.Active;
        result.GenerationRadius = source.Radius;
        result.RemovalRadius = source.Radius * 2.0;
        result.Ground = false;
        result.Flying = true;
        return true;
    };
    auto position = [](int32 entity, Vector3& result)
    {
        if (entity != 0)
            return false;
        result = Vector3(10, 20, 30);
        return true;
    };

    SECTION("converts settings and skips disabled entities without reading their positions")
    {
        REQUIRE(CollectPlanetNavigationInvokers<GameInvoker>(registry, settings, position, snapshots, failedEntity) == PlanetNavigationInvokerCollectionResult::Success);
        REQUIRE(snapshots.Count() == 1);
        CHECK(snapshots[0].Position == Vector3(10, 20, 30));
        CHECK(snapshots[0].Settings.GenerationRadius == 20.0);
        CHECK(snapshots[0].Settings.RemovalRadius == 40.0);
        CHECK_FALSE(snapshots[0].Settings.Ground);
        CHECK(snapshots[0].Settings.Flying);
        CHECK(failedEntity == -1);
    }

    SECTION("reports unavailable settings without publishing partial output")
    {
        auto missingSettings = [&](int32 entity, const GameInvoker& source, PlanetNavigationInvoker& result)
        {
            return entity != 1 && settings(entity, source, result);
        };
        CHECK(CollectPlanetNavigationInvokers<GameInvoker>(registry, missingSettings, position, snapshots, failedEntity) == PlanetNavigationInvokerCollectionResult::SettingsUnavailable);
        CHECK(failedEntity == 1);
        REQUIRE(snapshots.Count() == 1);
        CHECK(snapshots[0].Position == Vector3(1, 2, 3));
    }

    SECTION("validates converted settings")
    {
        registry.Invokers[0].Radius = 0.0;
        CHECK(CollectPlanetNavigationInvokers<GameInvoker>(registry, settings, position, snapshots, failedEntity) == PlanetNavigationInvokerCollectionResult::InvalidRadii);
        CHECK(failedEntity == 0);
        REQUIRE(snapshots.Count() == 1);
        CHECK(snapshots[0].Position == Vector3(1, 2, 3));
    }
}

    SECTION("failure identifies the invoker and leaves snapshots untouched")
    {
        registry.Invokers[1].Enabled = true;
        snapshots.Resize(1);
        snapshots[0].Position = Vector3(1, 2, 3);

        REQUIRE(CollectPlanetNavigationInvokers(registry, position, snapshots, failedEntity) == PlanetNavigationInvokerCollectionResult::InvalidRadii);
        CHECK(failedEntity == 1);
        REQUIRE(snapshots.Count() == 1);
        CHECK(snapshots[0].Position == Vector3(1, 2, 3));
    }

    SECTION("rejects invalid radii and missing navigation modes")
    {
        registry.Invokers[0].GenerationRadius = std::numeric_limits<double>::infinity();
        CHECK(CollectPlanetNavigationInvokers(registry, position, snapshots, failedEntity) == PlanetNavigationInvokerCollectionResult::InvalidRadii);
        CHECK(failedEntity == 0);
        registry.Invokers[0].GenerationRadius = 100.0;
        registry.Invokers[0].RemovalRadius = 99.0;
        CHECK(CollectPlanetNavigationInvokers(registry, position, snapshots, failedEntity) == PlanetNavigationInvokerCollectionResult::InvalidRadii);
        registry.Invokers[0].RemovalRadius = 150.0;
        registry.Invokers[0].Ground = false;
        registry.Invokers[0].Flying = false;
        CHECK(CollectPlanetNavigationInvokers(registry, position, snapshots, failedEntity) == PlanetNavigationInvokerCollectionResult::NoNavigationMode);
    }

    SECTION("reports missing and invalid positions")
    {
        auto missingPosition = [](int32, Vector3&) { return false; };
        CHECK(CollectPlanetNavigationInvokers(registry, missingPosition, snapshots, failedEntity) == PlanetNavigationInvokerCollectionResult::PositionUnavailable);
        CHECK(failedEntity == 0);
        auto invalidPosition = [](int32, Vector3& result)
        {
            result = Vector3(std::numeric_limits<float>::quiet_NaN(), 0, 0);
            return true;
        };
        CHECK(CollectPlanetNavigationInvokers(registry, invalidPosition, snapshots, failedEntity) == PlanetNavigationInvokerCollectionResult::InvalidPosition);
    }
}
