// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Core/Collections/Array.h"
#include "Engine/Core/Math/Vector3.h"
#include <cmath>

/// <summary>
/// Native EnTT component describing an area in which planetary navigation should be available.
/// This component and its collector do not themselves generate navigation data.
/// </summary>
struct PlanetNavigationInvoker
{
    /// <summary>World-space generation radius in engine units; must be finite and positive.</summary>
    double GenerationRadius = 0.0;
    /// <summary>World-space retention radius; must be finite and at least GenerationRadius.</summary>
    double RemovalRadius = 0.0;
    /// <summary>Whether this invoker participates in collection.</summary>
    bool Enabled = true;
    /// <summary>Request ground navigation around this invoker.</summary>
    bool Ground = true;
    /// <summary>Request flying navigation around this invoker.</summary>
    bool Flying = false;
};

/// <summary>A value-only invoker snapshot that can be passed to a navigation builder.</summary>
struct PlanetNavigationInvokerSnapshot
{
    Vector3 Position = Vector3::Zero;
    PlanetNavigationInvoker Settings;
};

/// <summary>Result of collecting invokers from a registry.</summary>
enum class PlanetNavigationInvokerCollectionResult
{
    Success,
    PositionUnavailable,
    InvalidPosition,
    InvalidRadii,
    NoNavigationMode,
    SettingsUnavailable,
};

/// <summary>Validates an enabled invoker's radii and navigation modes.</summary>
inline PlanetNavigationInvokerCollectionResult ValidatePlanetNavigationInvoker(const PlanetNavigationInvoker& invoker)
{
    if (!std::isfinite(invoker.GenerationRadius) || invoker.GenerationRadius <= 0.0 ||
        !std::isfinite(invoker.RemovalRadius) || invoker.RemovalRadius < invoker.GenerationRadius)
        return PlanetNavigationInvokerCollectionResult::InvalidRadii;
    if (!invoker.Ground && !invoker.Flying)
        return PlanetNavigationInvokerCollectionResult::NoNavigationMode;
    return PlanetNavigationInvokerCollectionResult::Success;
}

/// <summary>Collects invokers from a game-owned component in an EnTT-compatible registry.</summary>
/// <remarks>
/// Specify InvokerComponent explicitly. getSettings must have the signature
/// bool(entity, const InvokerComponent&amp;, PlanetNavigationInvoker&amp;); it copies the game component's
/// settings into the output and returns false if they are unavailable. getPosition must have the
/// signature bool(entity, Vector3&amp;) and return a world-space position. Disabled invokers do not
/// require a position. The caller must prevent concurrent registry mutation and neither callback may
/// mutate the registry. On failure, snapshots is unchanged and failedEntity identifies the first
/// failing entity. On success, snapshots is replaced and failedEntity is unchanged. Entity order is
/// unspecified. The returned values contain no registry references and may be handed to workers.
/// Handle every non-Success result before updating a stream; an empty successful result means no
/// enabled invokers. Collection does not schedule work, build navigation, or read planet gravity.
/// </remarks>
template<typename InvokerComponent, typename Registry, typename GetSettings, typename GetPosition>
PlanetNavigationInvokerCollectionResult CollectPlanetNavigationInvokers(
    const Registry& registry, GetSettings&& getSettings, GetPosition&& getPosition,
    Array<PlanetNavigationInvokerSnapshot>& snapshots, typename Registry::entity_type& failedEntity)
{
    Array<PlanetNavigationInvokerSnapshot> collected;
    const auto view = registry.template view<InvokerComponent>();
    for (const auto entity : view)
    {
        PlanetNavigationInvoker invoker;
        if (!getSettings(entity, view.template get<InvokerComponent>(entity), invoker))
        {
            failedEntity = entity;
            return PlanetNavigationInvokerCollectionResult::SettingsUnavailable;
        }
        if (!invoker.Enabled)
            continue;

        PlanetNavigationInvokerCollectionResult error = ValidatePlanetNavigationInvoker(invoker);

        Vector3 position = Vector3::Zero;
        if (error == PlanetNavigationInvokerCollectionResult::Success)
        {
            if (!getPosition(entity, position))
                error = PlanetNavigationInvokerCollectionResult::PositionUnavailable;
            else if (position.IsNanOrInfinity())
                error = PlanetNavigationInvokerCollectionResult::InvalidPosition;
        }
        if (error != PlanetNavigationInvokerCollectionResult::Success)
        {
            failedEntity = entity;
            return error;
        }

        auto& snapshot = collected.AddOne();
        snapshot.Position = position;
        snapshot.Settings = invoker;
    }
    snapshots.Swap(collected);
    return PlanetNavigationInvokerCollectionResult::Success;
}

/// <summary>Collects entities with the engine-provided invoker component.</summary>
/// <remarks>
/// Include EnTT in game code and provide a world-position callback that reads the game's transform.
/// The generic overload also supports game-defined invoker components. All collection, threading,
/// error and output guarantees of that overload apply.
/// </remarks>
template<typename Registry, typename GetPosition>
PlanetNavigationInvokerCollectionResult CollectPlanetNavigationInvokers(
    const Registry& registry, GetPosition&& getPosition, Array<PlanetNavigationInvokerSnapshot>& snapshots,
    typename Registry::entity_type& failedEntity)
{
    return CollectPlanetNavigationInvokers<PlanetNavigationInvoker>(registry,
        [](typename Registry::entity_type, const PlanetNavigationInvoker& source, PlanetNavigationInvoker& settings)
        {
            settings = source;
            return true;
        }, getPosition, snapshots, failedEntity);
}
