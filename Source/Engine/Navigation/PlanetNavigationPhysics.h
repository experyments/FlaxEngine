// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Core/Math/BoundingBox.h"

namespace PlanetNavigationPhysics
{
    bool GetQueryBox(const BoundingBox& bounds, const Vector3& sceneOrigin, double clearance,
        Vector3& center, Vector3& halfExtents);
}
