// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationLifecycle.h"
#include "PlanetGroundNavigationRecastStream.h"
#include "Engine/Core/Log.h"
#include "Engine/Level/Actor.h"
#include "Engine/Level/Level.h"
#include "Engine/Physics/Actors/PhysicsColliderActor.h"
#include "Engine/Threading/Threading.h"

PlanetGroundNavigationLifecycle::~PlanetGroundNavigationLifecycle()
{
    Stop();
}

bool PlanetGroundNavigationLifecycle::Start(PlanetGroundRecastStream& stream, int32 maxHierarchyVisits)
{
    if (!IsInMainThread() || maxHierarchyVisits <= 0)
        return false;
    Stop();
    _stream = &stream;
    _maxHierarchyVisits = maxHierarchyVisits;
    Level::ActorSpawned.Bind<PlanetGroundNavigationLifecycle, &PlanetGroundNavigationLifecycle::OnActor>(this);
    Level::ActorDeleted.Bind<PlanetGroundNavigationLifecycle, &PlanetGroundNavigationLifecycle::OnActor>(this);
    Level::ActorActiveChanged.Bind<PlanetGroundNavigationLifecycle, &PlanetGroundNavigationLifecycle::OnActor>(this);
    Level::ActorParentChanged.Bind<PlanetGroundNavigationLifecycle, &PlanetGroundNavigationLifecycle::OnParentChanged>(this);
    Level::SceneLoaded.Bind<PlanetGroundNavigationLifecycle, &PlanetGroundNavigationLifecycle::OnScene>(this);
    Level::SceneUnloading.Bind<PlanetGroundNavigationLifecycle, &PlanetGroundNavigationLifecycle::OnScene>(this);
    Invalidate();
    return true;
}

void PlanetGroundNavigationLifecycle::Stop()
{
    ASSERT(IsInMainThread());
    if (!_stream)
        return;
    Level::ActorSpawned.Unbind<PlanetGroundNavigationLifecycle, &PlanetGroundNavigationLifecycle::OnActor>(this);
    Level::ActorDeleted.Unbind<PlanetGroundNavigationLifecycle, &PlanetGroundNavigationLifecycle::OnActor>(this);
    Level::ActorActiveChanged.Unbind<PlanetGroundNavigationLifecycle, &PlanetGroundNavigationLifecycle::OnActor>(this);
    Level::ActorParentChanged.Unbind<PlanetGroundNavigationLifecycle, &PlanetGroundNavigationLifecycle::OnParentChanged>(this);
    Level::SceneLoaded.Unbind<PlanetGroundNavigationLifecycle, &PlanetGroundNavigationLifecycle::OnScene>(this);
    Level::SceneUnloading.Unbind<PlanetGroundNavigationLifecycle, &PlanetGroundNavigationLifecycle::OnScene>(this);
    Invalidate();
    _stream = nullptr;
}

void PlanetGroundNavigationLifecycle::Invalidate()
{
    ASSERT(IsInMainThread());
    if (!_stream->InvalidateAll())
        LOG(Error, "Planet ground lifecycle invalidation requires the main thread.");
}

void PlanetGroundNavigationLifecycle::OnActor(Actor* actor)
{
    ASSERT(IsInMainThread());
    if (!IsInMainThread())
    {
        LOG(Error, "Planet ground lifecycle events require the main thread; navigation is stale.");
        return;
    }
    if (!actor)
    {
        Invalidate();
        return;
    }
    Array<Actor*> pending;
    pending.Add(actor);
    int32 visited = 0;
    while (!pending.IsEmpty())
    {
        Actor* current = pending.Last();
        pending.RemoveAt(pending.Count() - 1);
        visited++;
        if (ScriptingObject::Cast<PhysicsColliderActor>(current) || current->Children.Count() > _maxHierarchyVisits - visited - pending.Count())
        {
            Invalidate();
            return;
        }
        for (Actor* child : current->Children)
            pending.Add(child);
    }
}

void PlanetGroundNavigationLifecycle::OnParentChanged(Actor* actor, Actor* previousParent)
{
    OnActor(actor);
}

void PlanetGroundNavigationLifecycle::OnScene(Scene* scene, const Guid& id)
{
    Invalidate();
}
