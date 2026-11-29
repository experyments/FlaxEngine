// Copyright (c) Wojciech Figat. All rights reserved.

#ifndef __PLANET_CLOUDS__
#define __PLANET_CLOUDS__

float CloudHash(float3 p)
{
    p = frac(p * 0.1031f);
    p += dot(p, p.yzx + 33.33f);
    return frac((p.x + p.y) * p.z);
}

float3 CloudHash3(float3 p)
{
    p = frac(p * float3(0.1031f, 0.1030f, 0.0973f));
    p += dot(p, p.yxz + 33.33f);
    return frac((p.xxy + p.yxx) * p.zyx);
}

float CloudValueNoise(float3 p)
{
    float3 cell = floor(p);
    float3 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    float a = lerp(CloudHash(cell), CloudHash(cell + float3(1, 0, 0)), f.x);
    float b = lerp(CloudHash(cell + float3(0, 1, 0)), CloudHash(cell + float3(1, 1, 0)), f.x);
    float c = lerp(CloudHash(cell + float3(0, 0, 1)), CloudHash(cell + float3(1, 0, 1)), f.x);
    float d = lerp(CloudHash(cell + float3(0, 1, 1)), CloudHash(cell + float3(1, 1, 1)), f.x);
    return lerp(lerp(a, b, f.y), lerp(c, d, f.y), f.z);
}

float CloudGradientCorner(float3 cell, float3 offset, float3 f)
{
    float3 gradient = normalize(CloudHash3(cell + offset) * 2.0f - 1.0f);
    return dot(gradient, f - offset);
}

float CloudPerlinNoise(float3 p)
{
    float3 cell = floor(p);
    float3 f = frac(p);
    float3 fade = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
    float n000 = CloudGradientCorner(cell, float3(0, 0, 0), f);
    float n100 = CloudGradientCorner(cell, float3(1, 0, 0), f);
    float n010 = CloudGradientCorner(cell, float3(0, 1, 0), f);
    float n110 = CloudGradientCorner(cell, float3(1, 1, 0), f);
    float n001 = CloudGradientCorner(cell, float3(0, 0, 1), f);
    float n101 = CloudGradientCorner(cell, float3(1, 0, 1), f);
    float n011 = CloudGradientCorner(cell, float3(0, 1, 1), f);
    float n111 = CloudGradientCorner(cell, float3(1, 1, 1), f);
    float x00 = lerp(n000, n100, fade.x);
    float x10 = lerp(n010, n110, fade.x);
    float x01 = lerp(n001, n101, fade.x);
    float x11 = lerp(n011, n111, fade.x);
    return saturate(lerp(lerp(x00, x10, fade.y), lerp(x01, x11, fade.y), fade.z) * 1.7f + 0.5f);
}

float CloudNoise(float3 p, int noiseType)
{
    return noiseType == 1 ? CloudPerlinNoise(p) : CloudValueNoise(p);
}

float CloudAltitude(float3 camera, float cameraLength, float altitude, float3 offset)
{
    float3 end = camera + offset;
    return altitude + dot(offset, camera + end) / max(cameraLength + length(end), 0.000001f);
}

float PlanetCloudDensity(float3 position, float altitude, float4 geometry, float coverage, float density, int noiseType, float4 animation)
{
    float h = (altitude - geometry.y) / geometry.z;
    if (h <= 0.0f || h >= 1.0f)
        return 0.0f;
    float layer = smoothstep(0.0f, 0.15f, h) * (1.0f - smoothstep(0.7f, 1.0f, h));
    float3 p = position / geometry.w;
    float3 wind = animation.xyz;
    float evolution = animation.w;
    float shape = CloudNoise(p * 0.25f + 7.0f + wind * 0.25f + evolution * float3(0.13f, 0.07f, -0.11f), noiseType) * 0.35f +
        CloudNoise(p + wind + evolution * float3(-0.09f, 0.16f, 0.05f), noiseType) * 0.4f +
        CloudNoise(p * 2.03f + 17.0f + wind * 2.03f + evolution * float3(0.17f, -0.12f, 0.08f), noiseType) * 0.2f +
        CloudNoise(p * 4.07f + 37.0f + wind * 4.07f + evolution * float3(-0.14f, -0.06f, 0.19f), noiseType) * 0.05f;
    return saturate((shape - (1.0f - coverage)) * 4.0f) * layer * density;
}

#endif
