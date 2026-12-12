// Copyright (c) Wojciech Figat. All rights reserved.

#ifndef __PLANET_CLOUD_SHADOW_MAP__
#define __PLANET_CLOUD_SHADOW_MAP__

#include "./Flax/Lighting/PlanetCloudGeometry.hlsl"

struct PlanetCloudShadowMapData
{
    float4 CameraFromCenter;
    float4 Geometry;
    float4 MapU;
    float4 MapV;
    float4 SunAndExtent;
};

#if CAN_USE_COMPUTE_SHADER
float SamplePlanetCloudShadow(Texture2D shadowMap, PlanetCloudShadowMapData data, float3 cameraToReceiver)
{
    BRANCH
    if (data.SunAndExtent.w <= 0.0f)
        return 1.0f;
    float3 offset = cameraToReceiver * 0.00001f;
    float3 camera = data.CameraFromCenter.xyz;
    float3 position = camera + offset;
    float altitude = CloudAltitude(camera, length(camera), data.CameraFromCenter.w, offset);
    if (altitude < -0.001f || altitude > data.Geometry.y)
        return 1.0f;
    float3 sun = data.SunAndExtent.xyz;
    float2 ground = PlanetCloudSphereIntersections(position, altitude, data.Geometry.x, 0.0f, sun);
    if ((ground.x > 0.00001f && ground.y > ground.x) || (altitude <= 0.00001f && dot(position, sun) < 0.0f))
        return 1.0f;
    float2 base = PlanetCloudSphereIntersections(position, altitude, data.Geometry.x, data.Geometry.y, sun);
    if (base.x > base.y || base.y < 0.0f)
        return 1.0f;
    float3 baseOffset = offset + sun * base.y;
    if (dot(camera + baseOffset, camera) <= 0.0f)
        return 1.0f;
    float2 uv = (float2(dot(baseOffset, data.MapU.xyz) - data.MapU.w,
                        dot(baseOffset, data.MapV.xyz) - data.MapV.w) / data.SunAndExtent.w) + 0.5f;
    if (any(uv < 0.0f) || any(uv >= 1.0f))
        return 1.0f;
    return shadowMap.SampleLevel(SamplerLinearClamp, uv, 0).r;
}
#endif

#endif
