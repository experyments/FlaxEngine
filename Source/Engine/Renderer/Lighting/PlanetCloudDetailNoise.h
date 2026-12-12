// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Core/Collections/Array.h"
#include "Engine/Core/Math/Vector3.h"

namespace PlanetCloudDetailNoise
{
    constexpr int32 Resolution = 64;
    constexpr int32 Cells = 8;
    constexpr int32 MipLevels = 7;

    inline uint32 Hash(uint32 value)
    {
        value ^= value >> 16;
        value *= 0x7feb352du;
        value ^= value >> 15;
        value *= 0x846ca68bu;
        return value ^ (value >> 16);
    }

    inline void GeneratePoints(Float3* points)
    {
        for (int32 i = 0; i < Cells * Cells * Cells; i++)
        {
            const uint32 seed = (uint32)i * 3u;
            points[i] = Float3((Hash(seed) & 65535u) / 65536.0f,
                               (Hash(seed + 1u) & 65535u) / 65536.0f,
                               (Hash(seed + 2u) & 65535u) / 65536.0f);
        }
    }

    inline float Sample(const Float3& position, const Float3* points)
    {
        const int32 x = Math::FloorToInt(position.X);
        const int32 y = Math::FloorToInt(position.Y);
        const int32 z = Math::FloorToInt(position.Z);
        float nearest = 3.0f;
        for (int32 dz = -1; dz <= 1; dz++)
        {
            for (int32 dy = -1; dy <= 1; dy++)
            {
                for (int32 dx = -1; dx <= 1; dx++)
                {
                    const int32 cx = x + dx;
                    const int32 cy = y + dy;
                    const int32 cz = z + dz;
                    const int32 index = (cx & (Cells - 1)) + ((cy & (Cells - 1)) + (cz & (Cells - 1)) * Cells) * Cells;
                    const Float3 delta = Float3((float)cx, (float)cy, (float)cz) + points[index] - position;
                    nearest = Math::Min(nearest, Float3::Dot(delta, delta));
                }
            }
        }
        return Math::Saturate(1.0f - Math::Sqrt(nearest) * 0.577350269f);
    }

    inline void Generate(Array<byte>& data)
    {
        Float3 points[Cells * Cells * Cells];
        GeneratePoints(points);
        data.Resize(Resolution * Resolution * Resolution);
        for (int32 z = 0; z < Resolution; z++)
            for (int32 y = 0; y < Resolution; y++)
                for (int32 x = 0; x < Resolution; x++)
                {
                    const Float3 position = Float3((float)x + 0.5f, (float)y + 0.5f, (float)z + 0.5f) * ((float)Cells / Resolution);
                    data[x + (y + z * Resolution) * Resolution] = (byte)(Sample(position, points) * 255.0f + 0.5f);
                }
    }

    inline void Downsample(const Array<byte>& source, int32 size, Array<byte>& result)
    {
        const int32 nextSize = size / 2;
        result.Resize(nextSize * nextSize * nextSize);
        for (int32 z = 0; z < nextSize; z++)
            for (int32 y = 0; y < nextSize; y++)
                for (int32 x = 0; x < nextSize; x++)
                {
                    uint32 sum = 0;
                    for (int32 dz = 0; dz < 2; dz++)
                        for (int32 dy = 0; dy < 2; dy++)
                            for (int32 dx = 0; dx < 2; dx++)
                                sum += source[(x * 2 + dx) + ((y * 2 + dy) + (z * 2 + dz) * size) * size];
                    result[x + (y + z * nextSize) * nextSize] = (byte)((sum + 4) / 8);
                }
    }
}
