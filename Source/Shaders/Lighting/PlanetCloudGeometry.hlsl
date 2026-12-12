// Copyright (c) Wojciech Figat. All rights reserved.

#ifndef __PLANET_CLOUD_GEOMETRY__
#define __PLANET_CLOUD_GEOMETRY__

float CloudAltitude(float3 camera, float cameraLength, float altitude, float3 offset)
{
    float3 end = camera + offset;
    return altitude + dot(offset, camera + end) / max(cameraLength + length(end), 0.000001f);
}

float2 PlanetCloudSphereIntersections(float3 position, float altitude, float radius, float height, float3 direction)
{
    float b = dot(position, direction);
    float c = (altitude - height) * (2.0f * radius + altitude + height);
    float discriminant = b * b - c;
    if (discriminant < 0.0f)
        return float2(1.0f, -1.0f);
    float root = sqrt(discriminant);
    float nearRoot = -b - root;
    float farRoot = -b + root;
    if (abs(farRoot) > abs(nearRoot) && abs(farRoot) > 0.000001f)
        nearRoot = c / farRoot;
    else if (abs(nearRoot) > 0.000001f)
        farRoot = c / nearRoot;
    return float2(nearRoot, farRoot);
}

#endif
