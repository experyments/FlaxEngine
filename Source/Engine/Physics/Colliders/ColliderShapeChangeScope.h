// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Collider.h"

class ColliderShapeChangeScope
{
    Collider* _collider;
    bool _allLayers;
    bool _enabled;

public:
    ColliderShapeChangeScope(Collider* collider, bool allLayers = false, bool includeMissingShape = false)
        : _collider(collider)
        , _allLayers(allLayers)
        , _enabled((includeMissingShape || collider->GetPhysicsShape()) && Collider::ShapeChanging.IsBinded())
    {
        if (_enabled)
            Collider::ShapeChanging(_collider, _allLayers);
    }

    ~ColliderShapeChangeScope()
    {
        if (_enabled)
            Collider::ShapeChanging(_collider, _allLayers);
    }

    ColliderShapeChangeScope(const ColliderShapeChangeScope&) = delete;
    ColliderShapeChangeScope& operator=(const ColliderShapeChangeScope&) = delete;
};
