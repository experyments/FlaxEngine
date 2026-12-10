// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Core/Types/BaseTypes.h"

class Collider;
class PhysicsColliderActor;
class PhysicsScene;
class PlanetGroundRecastStream;

/// <summary>Optionally invalidates a ground stream for Collider-managed shape changes.</summary>
/// <remarks>
/// Start and Stop must run on the main thread at a synchronization point with no concurrent collider
/// changes or simulation callbacks. The stream and physics scene must outlive the observer and all
/// callbacks. The layer mask must include every layer used by the stream's geometry capture, and actor
/// layers and scene membership must not be changed concurrently with simulation callbacks.
///
/// Main-thread changes to installed static shapes invalidate their old and new PhysX bounds. Unknown
/// bounds, non-static shapes, worker callbacks, and ambiguous scene transitions invalidate the whole
/// stream. Worker callbacks are filtered by layer before falling back to whole-stream invalidation;
/// layer and scene changes with unknown previous values cannot always be filtered. Repeated static
/// changes scan the tracked cells and may be expensive under high churn. Moving relevant rigid bodies
/// can force whole-stream rebuilds; keep unrelated entities on excluded layers.
///
/// Simulation temporarily blocks stream snapshots and updates without invalidating unchanged patches;
/// origin shifts invalidate the whole stream before the shift. This is not a complete change detector.
/// Selected terrain collision changes also invalidate the whole stream; terrain geometry capture is
/// not yet supported. This does not cover every physics-driven motion,
/// custom/native physics operations, asset readiness,
/// gravity or geometry changes outside Collider hooks. Continue reporting all unobserved changes with
/// InvalidateBounds or a new caller generation. Never query, accept routes, or Update during simulation,
/// scene mutation, or their callbacks. Discard paths already in use after any relevant change. The
/// optional lifecycle observer covers selected additional Level events but can invalidate more broadly.
/// </remarks>
class FLAXENGINE_API PlanetGroundNavigationColliderObserver
{
public:
    PlanetGroundNavigationColliderObserver() = default;
    ~PlanetGroundNavigationColliderObserver();
    PlanetGroundNavigationColliderObserver(const PlanetGroundNavigationColliderObserver&) = delete;
    PlanetGroundNavigationColliderObserver& operator=(const PlanetGroundNavigationColliderObserver&) = delete;

    /// <summary>Starts observing a scene and layer mask, invalidating previously built data.</summary>
    /// <returns>False for the wrong thread, an empty mask, an uninitialized scene, or a running simulation.</returns>
    bool Start(PlanetGroundRecastStream& stream, PhysicsScene& scene, uint32 layerMask);

    /// <summary>Stops observing and invalidates the previously observed stream.</summary>
    void Stop();

private:
    void OnShapeChanging(Collider* collider, bool previousLayerUnknown);
    void OnOtherGeometryChanging(PhysicsColliderActor* actor, bool previousUnknown);
    void OnSimulationStarting();
    void OnSimulationFinished();
    void OnOriginChanging();

    PlanetGroundRecastStream* _stream = nullptr;
    PhysicsScene* _scene = nullptr;
    uint32 _layerMask = 0;
    bool _simulationBlocked = false;
};
