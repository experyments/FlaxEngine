// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetNavigationPhysics.h"
#include <cmath>
#include <limits>

bool PlanetNavigationPhysics::GetQueryBox(const BoundingBox& bounds, const Vector3& sceneOrigin, double clearance,
    Vector3& center, Vector3& halfExtents)
{
    for (int32 axis = 0; axis < 3; axis++)
    {
        const double minimum = bounds.Minimum.Raw[axis];
        const double maximum = bounds.Maximum.Raw[axis];
        const double midpoint = minimum * 0.5 + maximum * 0.5;
        if (!std::isfinite(midpoint) || midpoint < (double)MIN_Real || midpoint > (double)MAX_Real)
            return false;
        center.Raw[axis] = (Real)midpoint;
    }
    const Vector3 localCenter = center - sceneOrigin;
    if (localCenter.IsNanOrInfinity())
        return false;
    for (int32 axis = 0; axis < 3; axis++)
    {
        const double local = localCenter.Raw[axis];
        if (std::abs(local) > MAX_float)
            return false;
        const float physicsCenter = (float)local;
        const double minimum = (double)bounds.Minimum.Raw[axis] - (double)sceneOrigin.Raw[axis];
        const double maximum = (double)bounds.Maximum.Raw[axis] - (double)sceneOrigin.Raw[axis];
        const double half = Math::Max((double)physicsCenter - minimum, maximum - (double)physicsCenter) + clearance;
        if (!std::isfinite(half) || half <= 0.0 || half >= MAX_float)
            return false;
        const float physicsHalf = std::nextafter((float)half, std::numeric_limits<float>::infinity());
        if (!std::isfinite(physicsHalf) || physicsHalf < std::numeric_limits<float>::min() ||
            std::abs((double)physicsCenter) + physicsHalf > MAX_float)
            return false;
        halfExtents.Raw[axis] = (Real)physicsHalf;
    }
    return true;
}
