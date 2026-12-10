// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Core/Types/BaseTypes.h"

class Actor;
class Scene;
class PlanetGroundRecastStream;

/// <summary>Optionally invalidates a ground stream for level and collider hierarchy lifecycle events.</summary>
/// <remarks>
/// Start, Stop, destruction, observed level events, and all stream access must occur on the main thread.
/// The stream must outlive this observer. Start and Stop invalidate the stream. Level's ActorSpawned,
/// ActorDeleted, ActorParentChanged and ActorActiveChanged events invalidate the entire stream if the
/// reported actor's subtree contains a PhysicsColliderActor, as do SceneLoaded and SceneUnloading.
/// The bounded hierarchy scan conservatively
/// invalidates when its visit budget is exceeded. Events in every scene are observed, including
/// unrelated scenes; this may cause expensive rebuilds under frequent actor churn.
///
/// This is not a complete scene-change observer. Collider transforms, physics simulation, shape or
/// layer changes, mesh recooking, terrain edits, scene origin, asset readiness, custom physics, and
/// hierarchy operations that do not emit these events (such as DestroyChildren) are not observed.
/// PlanetGroundNavigationColliderObserver can additionally observe selected Collider-managed shape
/// changes, but has its own limitations and does not replace explicit tracking of unobserved changes.
/// Continue reporting conservative old/new bounds via InvalidateBounds or
/// advancing the caller's generation for every unobserved change. Level events can occur after the
/// mutation and after other event handlers; do not query or accept paths during scene mutations or
/// their callbacks. No Update may run until the mutation and all notifications have completed.
/// </remarks>
class FLAXENGINE_API PlanetGroundNavigationLifecycle
{
public:
    PlanetGroundNavigationLifecycle() = default;
    ~PlanetGroundNavigationLifecycle();
    PlanetGroundNavigationLifecycle(const PlanetGroundNavigationLifecycle&) = delete;
    PlanetGroundNavigationLifecycle& operator=(const PlanetGroundNavigationLifecycle&) = delete;

    /// <summary>Starts observing global level events. Returns false for an invalid budget or thread.</summary>
    bool Start(PlanetGroundRecastStream& stream, int32 maxHierarchyVisits);

    /// <summary>Unsubscribes and invalidates the previously observed stream.</summary>
    void Stop();

private:
    void OnActor(Actor* actor);
    void OnParentChanged(Actor* actor, Actor* previousParent);
    void OnScene(Scene* scene, const Guid& id);
    void Invalidate();

    PlanetGroundRecastStream* _stream = nullptr;
    int32 _maxHierarchyVisits = 0;
};
