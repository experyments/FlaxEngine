// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Core/Math/Vector3.h"
#include "Engine/Core/Math/Vector4.h"

struct PlanetCloudVoxelRegion
{
    Int3 Start;
    Int3 Size;
};

struct PlanetCloudVoxelGrid
{
    static constexpr int32 Resolution = 64;

    Double3 Origin = Double3::Zero;
    Int3 Offset = Int3::Zero;
    bool Initialized = false;

    static Double3 GetAnchor(const Double3& cameraKm, const Float3& wind, float cloudScaleKm, float voxelSizeKm)
    {
        return Double3(Math::Floor((cameraKm.X + (double)wind.X * cloudScaleKm) / voxelSizeKm),
                       Math::Floor((cameraKm.Y + (double)wind.Y * cloudScaleKm) / voxelSizeKm),
                       Math::Floor((cameraKm.Z + (double)wind.Z * cloudScaleKm) / voxelSizeKm));
    }

    static bool RequiresRebuild(bool previousShapeCache, bool shapeCache, const Float4& previousAnimation,
                                const Float4& animation, float previousCoverage, float coverage)
    {
        return previousShapeCache != shapeCache || (shapeCache ? previousAnimation.W != animation.W :
            previousAnimation != animation || previousCoverage != coverage);
    }

    // Returns true when the whole volume must be rebuilt; otherwise Delta identifies the exposed slabs.
    bool Update(const Double3& origin, bool invalidate, Int3& delta)
    {
        const Double3 movement = origin - Origin;
        const bool rebuild = !Initialized || invalidate ||
            movement.X <= -Resolution || movement.X >= Resolution ||
            movement.Y <= -Resolution || movement.Y >= Resolution ||
            movement.Z <= -Resolution || movement.Z >= Resolution;
        if (rebuild)
        {
            delta = Int3::Zero;
            Offset = Int3::Zero;
        }
        else
        {
            delta = Int3((int32)movement.X, (int32)movement.Y, (int32)movement.Z);
            Offset = Int3((Offset.X + delta.X + Resolution) % Resolution,
                          (Offset.Y + delta.Y + Resolution) % Resolution,
                          (Offset.Z + delta.Z + Resolution) % Resolution);
        }
        Origin = origin;
        Initialized = true;
        return rebuild;
    }

    // Delta must be the result of Update; rebuilding replaces the entire volume.
    static int32 GetUpdateRegions(const Int3& delta, bool rebuild, PlanetCloudVoxelRegion (&regions)[3])
    {
        if (rebuild)
        {
            regions[0] = { Int3::Zero, Int3(Resolution, Resolution, Resolution) };
            return 1;
        }

        const int32 sizeX = delta.X < 0 ? -delta.X : delta.X;
        const int32 sizeY = delta.Y < 0 ? -delta.Y : delta.Y;
        const int32 sizeZ = delta.Z < 0 ? -delta.Z : delta.Z;
        const int32 overlapX = delta.X < 0 ? sizeX : 0;
        const int32 overlapY = delta.Y < 0 ? sizeY : 0;
        int32 count = 0;
        if (sizeX)
            regions[count++] = { Int3(delta.X > 0 ? Resolution - sizeX : 0, 0, 0), Int3(sizeX, Resolution, Resolution) };
        if (sizeY)
            regions[count++] = { Int3(overlapX, delta.Y > 0 ? Resolution - sizeY : 0, 0), Int3(Resolution - sizeX, sizeY, Resolution) };
        if (sizeZ)
            regions[count++] = { Int3(overlapX, overlapY, delta.Z > 0 ? Resolution - sizeZ : 0), Int3(Resolution - sizeX, Resolution - sizeY, sizeZ) };
        return count;
    }
};
