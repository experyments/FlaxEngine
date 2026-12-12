// Copyright (c) Wojciech Figat. All rights reserved.

#ifndef __PLANET_CLOUDS__
#define __PLANET_CLOUDS__

#include "./Flax/Lighting/PlanetCloudGeometry.hlsl"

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
#if defined(PLANET_CLOUD_CACHED_NOISE_AVAILABLE)
    BRANCH
    if (CloudNoiseFractal.w > 0.5f)
    {
        float2 noise = PlanetCloudShapeNoise.SampleLevel(SamplerLinearWrap, p * (1.0f / 8.0f), 0);
        return noiseType == 1 ? noise.y : noise.x;
    }
#endif
    BRANCH
    if (noiseType == 1)
        return CloudPerlinNoise(p);
    return CloudValueNoise(p);
}

float PlanetCloudShapeOctaves(float3 p, float3 wind, float evolution, int noiseType, int noiseOctaves, float2 noiseFractal, float2 detailWeight, float footprint, float coverage, bool useDensityBounds)
{
    detailWeight *= float2(noiseOctaves >= 3 ? 1.0f : 0.0f, noiseOctaves >= 4 ? 1.0f : 0.0f);
    float lacunarity = noiseFractal.x;
    float gain = noiseFractal.y;
    float frequencyScale = lacunarity * 0.5f;
    float amplitude2 = 0.4f * gain;
    float amplitude3 = 0.2f * gain * gain;
    float extraFrequency = 4.07f * frequencyScale * frequencyScale;
    float extraAmplitude = amplitude3;
    float shape = 0.0f;
    LOOP
    for (int octave = 0; octave < max(noiseOctaves, 4); octave++)
    {
        if (octave == 1 && noiseOctaves < 2)
        {
            shape += 0.2f;
            continue;
        }
        if (octave == 2)
        {
            // Replace faded octaves by their midpoint to avoid shifting coverage.
            shape += dot(1.0f - detailWeight, float2(amplitude2, amplitude3)) * 0.5f;
            float threshold = 1.0f - coverage;
            float remaining = dot(detailWeight, float2(amplitude2, amplitude3));
            // Bound the geometric series of later centered octaves in either direction.
            float extraBound = 0.5f * amplitude3 * gain * min((float)max(noiseOctaves - 4, 0), 1.0f / max(1.0f - gain, 0.00001f)) * detailWeight.y;
            if (useDensityBounds && (shape + remaining + extraBound + 0.00001f < threshold || shape - extraBound > threshold + 0.25001f))
                return shape;
        }
        float weight = octave < 2 ? 1.0f : (octave == 2 ? detailWeight.x : detailWeight.y);
        if (weight <= 0.0f)
        {
            if (octave >= 3)
                break;
            continue;
        }
        if (octave >= 4)
        {
            extraFrequency *= lacunarity;
            extraAmplitude *= gain;
        }
        float frequency = octave == 0 ? 0.25f : (octave == 1 ? 1.0f : (octave == 2 ? 2.03f * frequencyScale : (octave == 3 ? 4.07f * frequencyScale * frequencyScale : extraFrequency)));
        float offset = octave == 0 ? 7.0f : (octave == 1 ? 0.0f : (octave == 2 ? 17.0f : (octave == 3 ? 37.0f : 37.0f + 19.0f * (octave - 3))));
        float3 evolutionDirection = octave == 0 ? float3(0.13f, 0.07f, -0.11f) :
            (octave == 1 ? float3(-0.09f, 0.16f, 0.05f) :
                (octave == 2 ? float3(0.17f, -0.12f, 0.08f) :
                    (octave == 3 ? float3(-0.14f, -0.06f, 0.19f) : ((octave & 1) == 0 ? float3(0.11f, -0.13f, 0.17f) : float3(-0.11f, 0.13f, -0.17f)))));
        float amplitude = octave == 0 ? 0.35f : (octave == 1 ? 0.4f : (octave == 2 ? amplitude2 : (octave == 3 ? amplitude3 : extraAmplitude)));
        float filterWeight = 1.0f - smoothstep(0.25f, 0.5f, footprint * frequency);
        if (octave < 4)
            shape += 0.5f * amplitude * weight * (1.0f - filterWeight);
        if (filterWeight > 0.0f)
        {
            float noise = CloudNoise(p * frequency + offset + wind * frequency + evolution * evolutionDirection, noiseType);
            float filteredAmplitude = amplitude * weight * filterWeight;
            shape += noise * filteredAmplitude;
            if (octave >= 4)
                shape -= 0.5f * filteredAmplitude;
        }
    }
    return shape;
}

float PlanetCloudLayer(float h, float2 falloff)
{
    return smoothstep(0.0f, falloff.x, h) * (1.0f - smoothstep(1.0f - falloff.y, 1.0f, h));
}

float PlanetCloudHeightCoverage(float coverage, float layer, float erosion)
{
    return coverage - (1.0f - layer) * erosion;
}

float PlanetCloudDensityFromShape(float shape, float layer, float coverage, float density)
{
    return saturate((shape - (1.0f - coverage)) * 4.0f) * layer * density;
}

float PlanetCloudDensity(float3 position, float altitude, float4 geometry, float coverage, float density, int noiseType, float4 noiseOptions, float2 noiseFractal, float4 animation, float2 detailWeight, float footprint)
{
    float h = (altitude - geometry.y) / geometry.z;
    if (h <= 0.0f || h >= 1.0f)
        return 0.0f;
    float layer = PlanetCloudLayer(h, noiseOptions.yz);
    coverage = PlanetCloudHeightCoverage(coverage, layer, noiseOptions.w);
    float3 p = position / geometry.w;
    float3 wind = animation.xyz;
    float evolution = animation.w;
    float shape = PlanetCloudShapeOctaves(p, wind, evolution, noiseType, (int)noiseOptions.x, noiseFractal, detailWeight, footprint / geometry.w, coverage, true);
    return PlanetCloudDensityFromShape(shape, layer, coverage, density);
}

#endif
