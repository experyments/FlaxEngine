// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PhysicsColliderActor.h"

class PhysicsGeometryChangeScope
{
    PhysicsColliderActor* _actor;
    bool _unknownPrevious;
    bool _enabled;

public:
    PhysicsGeometryChangeScope(PhysicsColliderActor* actor, bool unknownPrevious = false)
        : _actor(actor)
        , _unknownPrevious(unknownPrevious)
        , _enabled(PhysicsColliderActor::NonColliderGeometryChanging.IsBinded())
    {
        if (_enabled)
            PhysicsColliderActor::NonColliderGeometryChanging(_actor, _unknownPrevious);
    }

    ~PhysicsGeometryChangeScope()
    {
        if (_enabled)
            PhysicsColliderActor::NonColliderGeometryChanging(_actor, _unknownPrevious);
    }

    PhysicsGeometryChangeScope(const PhysicsGeometryChangeScope&) = delete;
    PhysicsGeometryChangeScope& operator=(const PhysicsGeometryChangeScope&) = delete;
};
