// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Graphics/PixelFormat.h"

namespace AmbientOcclusionDepth
{
    inline PixelFormat SelectFormat(float nearPlane, float farPlane)
    {
        // Avoid subnormal half-float depths throughout the visible range.
        constexpr float minNormalHalf = 1.0f / 16384.0f;
        return nearPlane < farPlane * minNormalHalf ? PixelFormat::R32_Float : PixelFormat::R16_Float;
    }
}
