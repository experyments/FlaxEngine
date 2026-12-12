// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Core/Math/Vector2.h"
#include "Engine/Core/Math/Vector3.h"

struct PlanetCloudTemporal
{
    static Float2 GetUpscaleJitter(uint64 frame)
    {
        const uint32 x = (uint32)(frame % 4);
        const uint32 y = (uint32)((frame / 4 + x * 2) % 4);
        return Float2(((float)x + 0.5f) * 0.25f - 0.5f, ((float)y + 0.5f) * 0.25f - 0.5f);
    }

    static Float3 GetPreviousPositionOffset(const Vector3& currentOrigin, const Vector3& previousOrigin,
                                            const Float3& currentWind, const Float3& previousWind, float cloudScaleKm)
    {
        const Float3 originOffset = (Float3)(currentOrigin - previousOrigin);
        return originOffset + (currentWind - previousWind) * (cloudScaleKm * 100000.0f);
    }
};
