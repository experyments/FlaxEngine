// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationColliderObserver.h"
#include "PlanetGroundNavigationRecastStream.h"
#include "Engine/Core/Log.h"
#include "Engine/Physics/Colliders/Collider.h"
#include "Engine/Physics/PhysicsScene.h"
#include "Engine/Threading/Threading.h"

PlanetGroundNavigationColliderObserver::~PlanetGroundNavigationColliderObserver()
{
    Stop();
}

bool PlanetGroundNavigationColliderObserver::Start(PlanetGroundRecastStream& stream, PhysicsScene& scene, uint32 layerMask)
{
    if (!IsInMainThread() || layerMask == 0 || !scene.GetPhysicsScene() || scene.IsDuringSimulation())
        return false;
    Stop();
    _stream = &stream;
    _scene = &scene;
    _layerMask = layerMask;
    Collider::ShapeChanging.Bind<PlanetGroundNavigationColliderObserver, &PlanetGroundNavigationColliderObserver::OnShapeChanging>(this);
    PhysicsColliderActor::NonColliderGeometryChanging.Bind<PlanetGroundNavigationColliderObserver, &PlanetGroundNavigationColliderObserver::OnOtherGeometryChanging>(this);
    scene.SimulationStarting.Bind<PlanetGroundNavigationColliderObserver, &PlanetGroundNavigationColliderObserver::OnSimulationStarting>(this);
    scene.SimulationFinished.Bind<PlanetGroundNavigationColliderObserver, &PlanetGroundNavigationColliderObserver::OnSimulationFinished>(this);
    scene.OriginChanging.Bind<PlanetGroundNavigationColliderObserver, &PlanetGroundNavigationColliderObserver::OnOriginChanging>(this);
    _stream->InvalidateAll();
    return true;
}

void PlanetGroundNavigationColliderObserver::Stop()
{
    ASSERT(IsInMainThread());
    if (!_stream)
        return;
    Collider::ShapeChanging.Unbind<PlanetGroundNavigationColliderObserver, &PlanetGroundNavigationColliderObserver::OnShapeChanging>(this);
    PhysicsColliderActor::NonColliderGeometryChanging.Unbind<PlanetGroundNavigationColliderObserver, &PlanetGroundNavigationColliderObserver::OnOtherGeometryChanging>(this);
    _scene->SimulationStarting.Unbind<PlanetGroundNavigationColliderObserver, &PlanetGroundNavigationColliderObserver::OnSimulationStarting>(this);
    _scene->SimulationFinished.Unbind<PlanetGroundNavigationColliderObserver, &PlanetGroundNavigationColliderObserver::OnSimulationFinished>(this);
    _scene->OriginChanging.Unbind<PlanetGroundNavigationColliderObserver, &PlanetGroundNavigationColliderObserver::OnOriginChanging>(this);
    if (_simulationBlocked)
    {
        _stream->NotifyUnboundedChange();
        if (!_stream->EndExternalChange())
            LOG(Error, "Failed to release planet ground navigation simulation block.");
        _simulationBlocked = false;
    }
    _stream->InvalidateAll();
    _stream = nullptr;
    _scene = nullptr;
    _layerMask = 0;
}

void PlanetGroundNavigationColliderObserver::OnSimulationStarting()
{
    _simulationBlocked = _stream->BeginExternalChange();
    if (!_simulationBlocked)
    {
        _stream->NotifyUnboundedChange();
        LOG(Error, "Failed to block planet ground navigation during physics simulation.");
    }
}

void PlanetGroundNavigationColliderObserver::OnSimulationFinished()
{
    if (!_simulationBlocked || !_stream->EndExternalChange())
    {
        _stream->NotifyUnboundedChange();
        LOG(Error, "Unbalanced planet ground navigation physics simulation notification.");
    }
    _simulationBlocked = false;
}

void PlanetGroundNavigationColliderObserver::OnOriginChanging()
{
    _stream->NotifyUnboundedChange();
}

void PlanetGroundNavigationColliderObserver::OnOtherGeometryChanging(PhysicsColliderActor* actor, bool previousUnknown)
{
    if (!actor || previousUnknown)
    {
        _stream->NotifyUnboundedChange();
        return;
    }
    if ((_layerMask & (1u << actor->GetLayer())) == 0)
        return;
    if (!IsInMainThread() || actor->GetPhysicsScene() == _scene)
        _stream->NotifyUnboundedChange();
}

void PlanetGroundNavigationColliderObserver::OnShapeChanging(Collider* collider, bool previousLayerUnknown)
{
    if (!collider)
    {
        _stream->NotifyUnboundedChange();
        return;
    }
    if (!previousLayerUnknown && (_layerMask & (1u << collider->GetLayer())) == 0)
        return;
    if (!IsInMainThread())
    {
        _stream->NotifyUnboundedChange();
        return;
    }
    if (collider->GetPhysicsScene() != _scene)
    {
        if (previousLayerUnknown)
            _stream->NotifyUnboundedChange();
        return;
    }
    void* shape = collider->GetPhysicsShape();
    if (!shape)
        return;
    if (!collider->HasStaticPhysicsActor())
    {
        _stream->NotifyUnboundedChange();
        return;
    }
    BoundingBox bounds;
    if (_scene->TryGetShapeBounds(shape, bounds) != PhysicsShapeBoundsResult::Success)
    {
        _stream->NotifyUnboundedChange();
        return;
    }
    int32 invalidated;
    if (_stream->InvalidateBounds(bounds, invalidated) != PlanetGroundRecastStreamInvalidationResult::Success)
        _stream->NotifyUnboundedChange();
}
