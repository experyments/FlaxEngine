// Copyright (c) Wojciech Figat. All rights reserved.

#define NO_GBUFFER_SAMPLING

#include "./Flax/Common.hlsl"
#include "./Flax/GBufferCommon.hlsl"
#include "./Flax/GBuffer.hlsl"
#include "./Flax/Lighting/VolumetricFog.hlsl"
#if CAN_USE_COMPUTE_SHADER
#include "./Flax/Lighting/PlanetCloudShadowMap.hlsl"
#define PLANET_CLOUD_RADIAL_SHADOWS 1
bool PlanetCloudFogShadowsEnabled();
float PlanetCloudFogVisibility(float3 cameraToPosition);
#endif
#include "./Flax/Lighting/ExponentialHeightFog.hlsl"
#include "./Flax/Lighting/AtmosphereFogColor.hlsl"

// Disable Volumetric Fog if is not supported
#if VOLUMETRIC_FOG && !CAN_USE_COMPUTE_SHADER
#undef VOLUMETRIC_FOG
#define VOLUMETRIC_FOG 0
#endif

META_CB_BEGIN(0, Data)
GBufferData GBuffer;
ExponentialHeightFogData ExponentialHeightFog;
VolumetricFogData VolumetricFog;
float4 TemporalAAJitter;
float4 CloudCompositeFog; // Enabled, volumetric fog available, cloud-distance metadata available, full-resolution clouds
float4 CloudFogDebug; // Fog diagnostic, integrated radial fog, temporal history diagnostic, history stabilization tolerance
META_CB_END

META_CB_BEGIN(1, PlanetCloudData)
GBufferData CloudGBuffer;
float4 CloudCameraFromCenter;
float4 CloudGeometry;
float4 CloudSettings;
float4 CloudSunDirection;
float4 CloudSunColor;
float4 CloudTint;
float4 CloudRenderSize;
float4 CloudQuality; // Raymarch steps, shadow sample frequency, night emission, noise type
float4 CloudAnimation; // Wind offset and independent sample evolution
float4 CloudAtmosphereGeometry; // Atmosphere height, scale height, physical lighting, atmosphere present
float4 CloudAtmosphereScattering; // Rayleigh extinction per kilometer, multiple-scattering strength
float4 CloudShadowSettings; // Maximum shadow samples, maximum shadow distance, self-shadow reuse distance (kilometers; zero disables)
float4 CloudOptimizations; // Distant detail fade, coarse self-shadows, depth-edge step limit, adaptive view steps
float4 CloudNoiseOptions; // Noise octave count, base and top falloff, boundary erosion
float4 CloudNoiseFractal; // Lacunarity, gain, footprint filtering, cached noise
float4 CloudDetailSettings; // Strength, inverse tile size, feature size in kilometers, maximum mip
float4 CloudDetailPhase; // Camera and wind phase within the periodic texture
float4 CloudKuwahara; // Radius, strength, inverse input dimensions
float4 CloudAcceleration; // Occupancy cache available, occupancy hierarchy available
float4 CloudLightning; // Seconds since strike, strike seed, intensity
float4 CloudLightningColor;
META_CB_END

META_CB_BEGIN(2, PlanetCloudTemporalData)
float4x4 CloudPrevViewProjection;
float4 CloudPrevCameraPosition;
float4 CloudTemporalReprojectionOffset; // Current-to-previous origin offset and wind displacement; inside-cloud stabilization
float4 CloudTemporalSettings; // History weight, frame index, low-discrepancy jitter, denoising
float4 CloudTemporalUpscale; // Input sample offset in UVs, inverse history dimensions
float4 CloudTemporalRefinement; // Two-phase raymarch jitter, rejection easing, interlaced gap reconstruction
META_CB_END

META_CB_BEGIN(3, PlanetCloudShadowMapConstants)
float4 ShadowMapCameraFromCenter;
float4 ShadowMapGeometry;
float4 ShadowMapU;
float4 ShadowMapV;
float4 ShadowMapSunAndExtent;
META_CB_END

DECLARE_GBUFFERDATA_ACCESS(GBuffer)

Texture2D Depth : register(t0);
#if VOLUMETRIC_FOG || CAN_USE_COMPUTE_SHADER
Texture3D VolumetricFogTexture : register(t1);
#endif
TextureCube AtmosphereSky : register(t2);
Texture2D PlanetCloudTexture : register(t3);
Texture2D PlanetCloudMetadata : register(t4);
Texture2D PlanetCloudHistory : register(t5);
Texture2D PlanetCloudHistoryMetadata : register(t6);
#if CAN_USE_COMPUTE_SHADER
RWTexture2D<float> RWPlanetCloudShadowMap : register(u2);
RWTexture2D<float> RWPlanetCloudShadowTarget : register(u1);
Texture2D PlanetCloudFogShadowTexture : register(t9);
Texture3D<float> PlanetCloudDetailTexture : register(t10);
TextureCube PlanetCloudFogAtmosphereSky : register(t11);
Texture3D<float2> PlanetCloudShapeNoise : register(t12);
RWTexture3D<float2> RWPlanetCloudShapeNoise : register(u3);
Texture3D<float> PlanetCloudOccupancy : register(t13);
Texture3D<float> PlanetCloudOccupancyLevel1 : register(t14);
Texture3D<float> PlanetCloudOccupancyLevel2 : register(t15);
Texture3D<float> PlanetCloudOccupancyLevel3 : register(t16);
Texture2D<float> PlanetCloudPreviousShadow : register(t17);
RWTexture3D<float> RWPlanetCloudOccupancy : register(u0);
#define PLANET_CLOUD_CACHED_NOISE_AVAILABLE
#endif

#include "./Flax/Lighting/PlanetClouds.hlsl"

#if CAN_USE_COMPUTE_SHADER
float2 CloudPeriodicNoiseCorner(float3 cell, float3 offset, float3 fraction)
{
	float3 wrappedCell = fmod(cell + offset, 8.0f);
	float3 gradient = normalize(CloudHash3(wrappedCell) * 2.0f - 1.0f);
	return float2(CloudHash(wrappedCell), dot(gradient, fraction - offset));
}

float CloudNoiseTrilinear(float a, float b, float c, float d, float e, float f, float g, float h, float3 weight)
{
	return lerp(lerp(lerp(a, b, weight.x), lerp(c, d, weight.x), weight.y),
		lerp(lerp(e, f, weight.x), lerp(g, h, weight.x), weight.y), weight.z);
}

META_CS(true, FEATURE_LEVEL_SM5)
[numthreads(4, 4, 4)]
void CS_PlanetCloudShapeNoise(uint3 id : SV_DispatchThreadID)
{
	uint width, height, depth;
	RWPlanetCloudShapeNoise.GetDimensions(width, height, depth);
	if (id.x >= width || id.y >= height || id.z >= depth)
		return;
	float3 position = (float3(id) + 0.5f) * 8.0f / float3(width, height, depth);
	float3 cell = floor(position);
	float3 fraction = frac(position);
	float2 a = CloudPeriodicNoiseCorner(cell, float3(0, 0, 0), fraction);
	float2 b = CloudPeriodicNoiseCorner(cell, float3(1, 0, 0), fraction);
	float2 c = CloudPeriodicNoiseCorner(cell, float3(0, 1, 0), fraction);
	float2 d = CloudPeriodicNoiseCorner(cell, float3(1, 1, 0), fraction);
	float2 e = CloudPeriodicNoiseCorner(cell, float3(0, 0, 1), fraction);
	float2 f = CloudPeriodicNoiseCorner(cell, float3(1, 0, 1), fraction);
	float2 g = CloudPeriodicNoiseCorner(cell, float3(0, 1, 1), fraction);
	float2 h = CloudPeriodicNoiseCorner(cell, float3(1, 1, 1), fraction);
	float3 valueWeight = fraction * fraction * (3.0f - 2.0f * fraction);
	float3 perlinWeight = fraction * fraction * fraction * (fraction * (fraction * 6.0f - 15.0f) + 10.0f);
	float value = CloudNoiseTrilinear(a.x, b.x, c.x, d.x, e.x, f.x, g.x, h.x, valueWeight);
	float perlin = CloudNoiseTrilinear(a.y, b.y, c.y, d.y, e.y, f.y, g.y, h.y, perlinWeight);
	RWPlanetCloudShapeNoise[id] = float2(value, saturate(perlin * 1.7f + 0.5f));
}

float CloudNoiseUpperBound(float3 center, float radius, int noiseType)
{
	if (radius >= 0.5f)
		return 1.0f;
	if (CloudNoiseFractal.w > 0.5f)
	{
		float3 first = floor((center - radius) * 8.0f - 0.5f);
		float3 last = floor((center + radius) * 8.0f - 0.5f) + 1.0f;
		int3 low = (int3)first;
		int3 high = (int3)last;
		float maximum = 0.0f;
		LOOP
		for (int z = low.z; z <= high.z; z++)
		{
			LOOP
			for (int y = low.y; y <= high.y; y++)
			{
				LOOP
				for (int x = low.x; x <= high.x; x++)
				{
					int3 texel = int3(x, y, z) & int3(63, 63, 63);
					float2 value = PlanetCloudShapeNoise.Load(int4(texel, 0));
					maximum = max(maximum, noiseType == 1 ? value.y : value.x);
				}
			}
		}
		return min(maximum + 0.0001f, 1.0f);
	}
	if (noiseType == 1)
		return 1.0f;
	float3 lower = center - radius;
	float3 upper = center + radius;
	float3 firstCell = floor(lower);
	float3 lastCell = floor(upper);
	float maximum = 0.0f;
	LOOP
	for (int z = 0; z < 3; z++)
	{
		if (z == 2 && firstCell.z == lastCell.z)
			continue;
		float sampleZ = z == 0 ? lower.z : (z == 1 ? upper.z : firstCell.z + 1.0f);
		LOOP
		for (int y = 0; y < 3; y++)
		{
			if (y == 2 && firstCell.y == lastCell.y)
				continue;
			float sampleY = y == 0 ? lower.y : (y == 1 ? upper.y : firstCell.y + 1.0f);
			LOOP
			for (int x = 0; x < 3; x++)
			{
				if (x == 2 && firstCell.x == lastCell.x)
					continue;
				float sampleX = x == 0 ? lower.x : (x == 1 ? upper.x : firstCell.x + 1.0f);
				maximum = max(maximum, CloudValueNoise(float3(sampleX, sampleY, sampleZ)));
			}
		}
	}
	return min(maximum + 0.0001f, 1.0f);
}

META_CS(true, FEATURE_LEVEL_SM5)
[numthreads(4, 4, 4)]
void CS_PlanetCloudOccupancy(uint3 id : SV_DispatchThreadID)
{
	uint width, height, depth;
	RWPlanetCloudOccupancy.GetDimensions(width, height, depth);
	if (id.x >= width || id.y >= height || id.z >= depth)
		return;
	float3 position = CloudCameraFromCenter.xyz + (float3(id) + 0.5f - 16.0f) * (CloudGeometry.w * 0.25f);
	float3 p = position / CloudGeometry.w;
	float error = 0.126f + max(abs(p.x), max(abs(p.y), abs(p.z))) * 0.00001f;
	float3 lowFrequency = p * 0.25f + 7.0f + CloudAnimation.xyz * 0.25f + CloudAnimation.w * float3(0.13f, 0.07f, -0.11f);
	float3 mainFrequency = p + CloudAnimation.xyz + CloudAnimation.w * float3(-0.09f, 0.16f, 0.05f);
	float animationError = max(max(abs(lowFrequency.x), max(abs(lowFrequency.y), abs(lowFrequency.z))),
		max(abs(mainFrequency.x), max(abs(mainFrequency.y), abs(mainFrequency.z)))) * 0.00001f;
	error += animationError;
	float gain = CloudNoiseFractal.y;
	float amplitude2 = 0.4f * gain;
	float amplitude3 = 0.2f * gain * gain;
	// Later octaves are bounded independently; height erosion and fine detail only remove density.
	float upper = amplitude2 + amplitude3;
	float extra = 0.5f * amplitude3;
	LOOP
	for (int octave = 4; octave < (int)CloudNoiseOptions.x; octave++)
	{
		extra *= gain;
		upper += extra;
	}
	float threshold = 1.0f - CloudSettings.x;
	float secondMinimum = CloudNoiseOptions.x < 2.0f || CloudNoiseFractal.z > 0.5f ? 0.5f : 0.0f;
	if (upper + 0.4f * secondMinimum + 0.001f >= threshold)
	{
		RWPlanetCloudOccupancy[id] = 1.0f;
		return;
	}
	int noiseType = (int)CloudQuality.w;
	float first = CloudNoiseUpperBound(lowFrequency, error * 0.25f + animationError, noiseType);
	if (CloudNoiseFractal.z > 0.5f)
		first = max(first, 0.5f);
	upper += 0.35f * first;
	if (upper + 0.4f * secondMinimum + 0.001f >= threshold)
	{
		RWPlanetCloudOccupancy[id] = 1.0f;
		return;
	}
	float second = CloudNoiseOptions.x >= 2.0f ? CloudNoiseUpperBound(mainFrequency, error, noiseType) : 0.5f;
	if (CloudNoiseFractal.z > 0.5f)
		second = max(second, 0.5f);
	upper += 0.4f * second;
	RWPlanetCloudOccupancy[id] = upper + 0.001f < threshold ? 0.0f : 1.0f;
}

META_CS(true, FEATURE_LEVEL_SM5)
[numthreads(4, 4, 4)]
void CS_PlanetCloudOccupancyReduce(uint3 id : SV_DispatchThreadID)
{
	uint width, height, depth;
	RWPlanetCloudOccupancy.GetDimensions(width, height, depth);
	if (id.x >= width || id.y >= height || id.z >= depth)
		return;
	float occupied = 0.0f;
	UNROLL
	for (int z = 0; z < 2; z++)
	{
		UNROLL
		for (int y = 0; y < 2; y++)
		{
			UNROLL
			for (int x = 0; x < 2; x++)
				occupied = max(occupied, PlanetCloudOccupancy.Load(int4(int3(id * 2) + int3(x, y, z), 0)));
		}
	}
	RWPlanetCloudOccupancy[id] = occupied;
}

bool PlanetCloudFogShadowsEnabled()
{
	return ShadowMapSunAndExtent.w > 0.0f;
}

float PlanetCloudFogVisibility(float3 cameraToPosition)
{
	PlanetCloudShadowMapData data;
	data.CameraFromCenter = ShadowMapCameraFromCenter;
	data.Geometry = ShadowMapGeometry;
	data.MapU = ShadowMapU;
	data.MapV = ShadowMapV;
	data.SunAndExtent = ShadowMapSunAndExtent;
	return SamplePlanetCloudShadow(PlanetCloudFogShadowTexture, data, cameraToPosition);
}
#endif

float3 GetSceneFogWorldPosition(GBufferData gBufferData, float2 uv, float rawDepth, float3 worldPos)
{
#if CAN_USE_COMPUTE_SHADER
#if REVERSE_Z
	bool background = rawDepth <= 0.0f;
#else
	bool background = rawDepth >= 1.0f;
#endif
	if (background && ExponentialHeightFog.RadialParameters.y > 0.0f && PlanetCloudFogShadowsEnabled())
	{
		float3 rayViewPos = GetViewPos(gBufferData, uv, 0.5f);
		float3 direction = normalize(mul(float4(rayViewPos, 0), gBufferData.InvViewMatrix).xyz);
		float4 radialCamera = ExponentialHeightFog.RadialCameraPosition;
		float radius = ExponentialHeightFog.RadialParameters.x;
		float shellHeight = 32.0f / max(ExponentialHeightFog.FogHeightFalloff, 0.0000001f);
		float2 shell = PlanetCloudSphereIntersections(radialCamera.xyz, radialCamera.w, radius, shellHeight, direction);
		float2 ground = PlanetCloudSphereIntersections(radialCamera.xyz, radialCamera.w, radius, 0.0f, direction);
		float distance = shell.y;
		if (ground.x >= 0.0f && ground.x < ground.y)
			distance = min(distance, ground.x);
		if (shell.x <= shell.y && distance >= 0.0f)
			worldPos = GBuffer.ViewPos + direction * distance;
	}
#endif
	return worldPos;
}

META_PS(true, FEATURE_LEVEL_ES2)
META_PERMUTATION_1(VOLUMETRIC_FOG=0)
META_PERMUTATION_1(VOLUMETRIC_FOG=1)
float4 PS_Fog(Quad_VS2PS input) : SV_Target0
{
	// Get world space position at given pixel coordinate
	float rawDepth = SAMPLE_RT_DEPTH(Depth, input.TexCoord);
	GBufferData gBufferData = GetGBufferData();
	float3 viewPos = GetViewPos(gBufferData, input.TexCoord, rawDepth);
	float3 worldPos = mul(float4(viewPos, 1), gBufferData.InvViewMatrix).xyz;
	worldPos = GetSceneFogWorldPosition(gBufferData, input.TexCoord, rawDepth, worldPos);

    float skipDistance = 0;
#if VOLUMETRIC_FOG
	skipDistance = max(ExponentialHeightFog.VolumetricFogMaxDistance - 100, 0);
#endif

	// Match the radial fog to the planet atmosphere without changing its opacity
	// or directional-light inscattering.
	ExponentialHeightFogData fogData = ExponentialHeightFog;
	float influence = saturate(fogData.RadialParameters.z);
	float3 atmosphereColor = ApplyAtmosphereFogColor(AtmosphereSky, fogData, worldPos - GBuffer.ViewPos);
	float4 fog = GetExponentialHeightFog(fogData, worldPos, GBuffer.ViewPos, skipDistance, viewPos.z);

#if VOLUMETRIC_FOG
    // Sample volumetric fog and mix it in
	float4 volumetricFog = SampleVolumetricFog(VolumetricFogTexture, VolumetricFog, worldPos - GBuffer.ViewPos, input.TexCoord, TemporalAAJitter);
	// Tint the accumulated volumetric lighting, retaining its light and shadow
	// structure and its transmittance rather than replacing it with sky color.
	volumetricFog.rgb *= lerp(float3(1, 1, 1), atmosphereColor, influence);
	fog = CombineVolumetricFog(fog, volumetricFog);
#endif

	return fog;
}

float2 CloudSphereIntersections(float3 camera, float altitude, float height, float3 direction)
{
	return PlanetCloudSphereIntersections(camera, altitude, CloudGeometry.x, height, direction);
}

float CloudDensityAtUnchecked(float3 position, float altitude, float2 detailWeight, float footprint)
{
	return PlanetCloudDensity(position, altitude, CloudGeometry, CloudSettings.x, CloudSettings.y, (int)CloudQuality.w, CloudNoiseOptions, CloudNoiseFractal.xy, CloudAnimation, detailWeight, footprint);
}

#if CAN_USE_COMPUTE_SHADER
bool CloudOccupancyEmpty(float3 position, out float3 gridPosition)
{
	gridPosition = (position - CloudCameraFromCenter.xyz) / (CloudGeometry.w * 0.25f) + 16.0f;
	if (CloudAcceleration.x <= 0.0f || any(gridPosition < 0.0f) || any(gridPosition >= 32.0f))
		return false;
	return PlanetCloudOccupancy.Load(int4((int3)gridPosition, 0)) < 0.5f;
}
#endif

float CloudDensityAt(float3 position, float altitude, float2 detailWeight, float footprint)
{
#if CAN_USE_COMPUTE_SHADER
	float3 gridPosition;
	if (CloudOccupancyEmpty(position, gridPosition))
		return 0.0f;
#endif
	return CloudDensityAtUnchecked(position, altitude, detailWeight, footprint);
}

float CloudLightningSegment(float3 camera, float3 direction, float start, float end, float3 a, float3 b, out float distance, out float alongSegment)
{
	float3 segment = b - a;
	float3 relative = camera - a;
	float lengthSquared = max(dot(segment, segment), 0.00000001f);
	float alongRay = dot(direction, segment);
	float denominator = max(lengthSquared - alongRay * alongRay, 0.00000001f);
	alongSegment = saturate((dot(segment, relative) - alongRay * dot(direction, relative)) / denominator);
	distance = clamp(dot(direction, a + segment * alongSegment - camera), start, end);
	alongSegment = saturate(dot(segment, camera + direction * distance - a) / lengthSquared);
	distance = clamp(dot(direction, a + segment * alongSegment - camera), start, end);
	return length(camera + direction * distance - (a + segment * alongSegment));
}

void CloudLightningChannel(float3 camera, float3 direction, float start, float end, float3 a, float3 b,
	float radiusStart, float radiusEnd, float strength, inout float brightness, inout float boltDistance)
{
	float distance, alongSegment;
	float separation = CloudLightningSegment(camera, direction, start, end, a, b, distance, alongSegment);
	float radius = lerp(radiusStart, radiusEnd, alongSegment);
	float pixelWidth = distance * max(2.0f * abs(CloudGBuffer.ViewInfo.x) * CloudGBuffer.ScreenSize.z,
		2.0f * abs(CloudGBuffer.ViewInfo.y) * CloudGBuffer.ScreenSize.w);
	float width = max(radius, pixelWidth);
	float core = saturate(radius / width) * (1.0f - smoothstep(width * 0.5f, width * 1.5f, separation));
	float haloWidth = max(radius * 4.0f, width);
	float halo = 0.18f * saturate(radius * 4.0f / haloWidth) * (1.0f - smoothstep(0.0f, haloWidth * 2.0f, separation));
	float contribution = strength * (core + halo);
	if (contribution > brightness)
	{
		brightness = contribution;
		boltDistance = distance;
	}
}

void CloudLightningDetailedChannel(float3 camera, float3 direction, float start, float end, float3 a, float3 b,
	float radiusStart, float radiusEnd, float strength, float3 seed, inout float brightness, inout float boltDistance)
{
	float3 segment = b - a;
	float segmentLength = length(segment);
	float detailSize = segmentLength * 0.12f;
	float segmentDistance = length((a + b) * 0.5f - camera);
	float pixelWidth = segmentDistance * max(2.0f * abs(CloudGBuffer.ViewInfo.x) * CloudGBuffer.ScreenSize.z,
		2.0f * abs(CloudGBuffer.ViewInfo.y) * CloudGBuffer.ScreenSize.w);
	float detailFade = smoothstep(pixelWidth * 0.75f, max(pixelWidth * 2.0f, 0.000001f), detailSize);
	if (detailFade <= 0.0f || segmentLength <= 0.00001f)
	{
		CloudLightningChannel(camera, direction, start, end, a, b, radiusStart, radiusEnd, strength, brightness, boltDistance);
		return;
	}

	float3 axis = segment / segmentLength;
	float3 bend = CloudHash3(seed + 173.0f) * 2.0f - 1.0f;
	float3 fineA = CloudHash3(seed + 317.0f) * 2.0f - 1.0f;
	float3 fineB = CloudHash3(seed + 521.0f) * 2.0f - 1.0f;
	bend = (bend - axis * dot(bend, axis)) * detailSize * detailFade;
	fineA = (fineA - axis * dot(fineA, axis)) * (segmentLength * 0.045f * detailFade);
	fineB = (fineB - axis * dot(fineB, axis)) * (segmentLength * 0.045f * detailFade);
	float3 p1 = lerp(a, b, 0.25f) + bend * 0.75f + fineA;
	float3 p2 = lerp(a, b, 0.5f) + bend;
	float3 p3 = lerp(a, b, 0.75f) + bend * 0.75f + fineB;
	float r1 = lerp(radiusStart, radiusEnd, 0.25f);
	float r2 = lerp(radiusStart, radiusEnd, 0.5f);
	float r3 = lerp(radiusStart, radiusEnd, 0.75f);
	CloudLightningChannel(camera, direction, start, end, a, p1, radiusStart, r1, strength, brightness, boltDistance);
	CloudLightningChannel(camera, direction, start, end, p1, p2, r1, r2, strength, brightness, boltDistance);
	CloudLightningChannel(camera, direction, start, end, p2, p3, r2, r3, strength, brightness, boltDistance);
	CloudLightningChannel(camera, direction, start, end, p3, b, r3, radiusEnd, strength, brightness, boltDistance);
}

#if CAN_USE_COMPUTE_SHADER
float CloudFineDetail(float density, float3 position, float altitude, float distance, float stepLength)
{
	if (CloudDetailSettings.x <= 0.0f || density <= 0.0f)
		return density;
	float pixelFootprint = distance * max(2.0f * abs(CloudGBuffer.ViewInfo.x) * CloudRenderSize.z,
		2.0f * abs(CloudGBuffer.ViewInfo.y) * CloudRenderSize.w);
	float footprint = max(stepLength, pixelFootprint);
	float weight = 1.0f - smoothstep(CloudDetailSettings.z, CloudDetailSettings.z * 2.0f, footprint);
	if (weight <= 0.0f)
		return density;
	float mip = clamp(log2(max(footprint * CloudDetailSettings.y * 64.0f, 1.0f)), 0.0f, CloudDetailSettings.w);
	float3 uv = (position - CloudCameraFromCenter.xyz) * CloudDetailSettings.y + CloudDetailPhase.xyz;
	float erosion = PlanetCloudDetailTexture.SampleLevel(SamplerLinearWrap, uv, mip);
	float layer = PlanetCloudLayer((altitude - CloudGeometry.y) / CloudGeometry.z, CloudNoiseOptions.yz);
	return max(density - erosion * CloudDetailSettings.x * weight * CloudSettings.y * layer, 0.0f);
}
#endif

float3 CloudSunAtmosphereTransmittance(float3 position, float altitude, float3 sun)
{
	float2 ground = CloudSphereIntersections(position, altitude, 0.0f, sun);
	if ((ground.x > 0.00001f && ground.y > ground.x) || (altitude <= 0.00001f && dot(position, sun) < 0.0f))
		return 0.0f;
	if (CloudAtmosphereGeometry.w < 0.5f)
		return 1.0f;
	float2 atmosphere = CloudSphereIntersections(position, altitude, CloudAtmosphereGeometry.x, sun);
	float start = max(atmosphere.x, 0.0f);
	float end = atmosphere.y;
	if (end <= start)
		return 1.0f;
	float stepLength = (end - start) / 8.0f;
	float opticalDepth = 0.0f;
	float positionLength = length(position);
	LOOP
	for (int i = 0; i < 8; i++)
	{
		float sampleAltitude = CloudAltitude(position, positionLength, altitude, sun * (start + (i + 0.5f) * stepLength));
		opticalDepth += exp(-max(sampleAltitude, 0.0f) / CloudAtmosphereGeometry.y) * stepLength;
	}
	float3 transmittance = exp(-max(CloudAtmosphereScattering.rgb, 0.0f) * opticalDepth);
	float neutral = dot(transmittance, float3(0.2126f, 0.7152f, 0.0722f));
	return lerp(neutral.xxx, transmittance, saturate(CloudSettings.z));
}

float CloudShadowDistanceWeight(float distance)
{
	if (CloudShadowSettings.y <= 0.0f)
		return 1.0f;
	return 1.0f - smoothstep(0.8f, 1.0f, distance / CloudShadowSettings.y);
}

float CloudSunTransmittance(float3 camera, float cameraLength, float cameraAltitude, float3 offset, float3 position, float altitude, float3 sun, float2 detailWeight)
{
	float2 ground = CloudSphereIntersections(position, altitude, 0.0f, sun);
	if ((ground.x > 0.00001f && ground.y > ground.x) || (altitude <= 0.00001f && dot(position, sun) < 0.0f))
		return 0.0f;
	float2 outer = CloudSphereIntersections(position, altitude, CloudGeometry.y + CloudGeometry.z, sun);
	float end = max(outer.y, 0.0f);
	if (CloudShadowSettings.y > 0.0f)
		end = min(end, CloudShadowSettings.y);
	float2 inner = CloudSphereIntersections(position, altitude, CloudGeometry.y, sun);
	float opticalDepth = 0.0f;
	LOOP
	for (int segment = 0; segment < 2; segment++)
	{
		float segmentStart = 0.0f;
		float segmentEnd = end;
		if (inner.x <= inner.y)
		{
			if (segment == 0)
				segmentEnd = min(end, inner.x);
			else
				segmentStart = max(0.0f, inner.y);
		}
		else if (segment == 1)
			break;
		if (segmentEnd <= segmentStart)
			continue;
		float segmentLength = segmentEnd - segmentStart;
		float targetStep = max(CloudGeometry.w * 0.125f, 0.00001f);
		int shadowSteps = (int)ceil(clamp(segmentLength / targetStep, 4.0f, CloudShadowSettings.x));
		float stepLength = segmentLength / shadowSteps;
		float2 resolvedDetail = detailWeight * float2(
			1.0f - smoothstep(CloudGeometry.w * 0.25f, CloudGeometry.w * 0.5f, stepLength),
			1.0f - smoothstep(CloudGeometry.w * 0.125f, CloudGeometry.w * 0.25f, stepLength));
		// Density evaluation is large; keep one copy instead of unrolling it per shadow sample.
		LOOP
		for (int i = 0; i < shadowSteps; i++)
		{
			float sunDistance = segmentStart + (i + 0.5f) * stepLength;
			float3 sunOffset = sun * sunDistance;
			float sampleAltitude = CloudAltitude(camera, cameraLength, cameraAltitude, offset + sunOffset);
			opticalDepth += CloudDensityAt(position + sunOffset, sampleAltitude, resolvedDetail, 0.0f) * (stepLength * CloudShadowDistanceWeight(sunDistance));
			if (opticalDepth >= 16.0f)
				return exp(-opticalDepth);
		}
	}
	return exp(-opticalDepth);
}

float3 CloudSkyAmbient(float3 camera, float cameraLength)
{
	if (CloudSettings.w <= 0.0f)
		return 0.0f;
	float3 up = camera / max(cameraLength, 0.000001f);
	float3 tangent = normalize(cross(up, abs(up.y) < 0.9f ? float3(0, 1, 0) : float3(1, 0, 0)));
	float3 side = cross(up, tangent);
	float3 sky = SampleAtmosphereFogColor(AtmosphereSky, up, CloudCameraFromCenter);
	sky += SampleAtmosphereFogColor(AtmosphereSky, up * 0.5f + tangent * 0.8660254f, CloudCameraFromCenter);
	sky += SampleAtmosphereFogColor(AtmosphereSky, up * 0.5f - tangent * 0.4330127f + side * 0.75f, CloudCameraFromCenter);
	sky += SampleAtmosphereFogColor(AtmosphereSky, up * 0.5f - tangent * 0.4330127f - side * 0.75f, CloudCameraFromCenter);
	sky = max(sky * 0.25f, 0.0f);
	float neutral = dot(sky, float3(0.2126f, 0.7152f, 0.0722f));
	return lerp(neutral.xxx, sky, saturate(CloudSettings.z)) * (0.5f * CloudSettings.w);
}

#if CAN_USE_COMPUTE_SHADER
META_CS(true, FEATURE_LEVEL_SM5)
[numthreads(8, 8, 1)]
void CS_PlanetCloudShadowMap(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID)
{
	uint width, height;
	RWPlanetCloudShadowMap.GetDimensions(width, height);
	if (id.x >= width || id.y >= height)
		return;
	bool temporal = CloudRenderSize.y > 0.5f;
	float previous = 1.0f;
	BRANCH
	if (temporal)
		previous = PlanetCloudPreviousShadow.Load(int3(id.xy, 0));
	BRANCH
	if (temporal && ((group.x & 1u) + ((group.y & 1u) << 1)) != (uint)CloudRenderSize.x)
	{
		RWPlanetCloudShadowTarget[id.xy] = previous;
		RWPlanetCloudShadowMap[id.xy] = previous;
		return;
	}
	float2 mapPosition = ((float2(id.xy) + 0.5f) / float2(width, height) - 0.5f) * ShadowMapSunAndExtent.w;
	float3 offset = ShadowMapU.xyz * (mapPosition.x + ShadowMapU.w) + ShadowMapV.xyz * (mapPosition.y + ShadowMapV.w);
	float3 camera = ShadowMapCameraFromCenter.xyz;
	float cameraLength = length(camera);
	float3 up = normalize(cross(ShadowMapU.xyz, ShadowMapV.xyz));
	float altitude = CloudAltitude(camera, cameraLength, ShadowMapCameraFromCenter.w, offset);
	float3 planePosition = camera + offset;
	float2 base = CloudSphereIntersections(planePosition, altitude, ShadowMapGeometry.y, up);
	float visibility = 1.0f;
	if (base.x <= base.y)
	{
		float3 baseOffset = offset + up * base.y;
		float3 basePosition = camera + baseOffset;
		visibility = CloudSunTransmittance(camera, cameraLength, ShadowMapCameraFromCenter.w,
			baseOffset, basePosition, ShadowMapGeometry.y, ShadowMapSunAndExtent.xyz, float2(0, 0));
	}
	BRANCH
	if (temporal)
	{
		RWPlanetCloudShadowTarget[id.xy] = visibility;
		visibility = lerp(previous, visibility, 0.5f);
	}
	RWPlanetCloudShadowMap[id.xy] = visibility;
}
#endif

#if CAN_USE_COMPUTE_SHADER
struct IntegratedCloudFogState
{
	float Distance;
	float2 Range;
	float OpticalDepth;
	float DirectionalDepth;
	float3 Radiance;
	float CachedEnd;
	float CachedAltitude;
	float CameraLength;
};

float IntegratedCloudFogTransmittance(IntegratedCloudFogState state, ExponentialHeightFogData fog)
{
	return max(exp2(-state.OpticalDepth), fog.FogMinOpacity);
}

void AdvanceIntegratedCloudFogSegment(inout IntegratedCloudFogState state, ExponentialHeightFogData fog, float3 direction, float start, float end)
{
	float startWorld = max(max(start, state.Range.x) * 100000.0f, fog.StartDistance);
	float endWorld = min(end, state.Range.y) * 100000.0f;
	if (endWorld <= startWorld)
		return;
	float altitude0 = state.CachedEnd == startWorld ? state.CachedAltitude : GetRadialFogAltitude(fog.RadialCameraPosition, direction * startWorld, state.CameraLength);
	float altitude1 = GetRadialFogAltitude(fog.RadialCameraPosition, direction * endWorld, state.CameraLength);
	state.CachedEnd = endWorld;
	state.CachedAltitude = altitude1;
	float previousTransmittance = IntegratedCloudFogTransmittance(state, fog);
	float fogSegmentDepth = GetRadialFogSegmentIntegral(fog.FogDensity, fog.FogHeightFalloff, altitude0, altitude1, endWorld - startWorld);
	state.OpticalDepth += fogSegmentDepth;
	float nextTransmittance = IntegratedCloudFogTransmittance(state, fog);
	state.Radiance += fog.FogInscatteringColor * (previousTransmittance - nextTransmittance);
	float directionalStart = max(startWorld, fog.StartDistance + fog.DirectionalInscatteringStartDistance);
	if (fog.ApplyDirectionalInscattering > 0.0f && directionalStart < endWorld)
	{
		float directionalAltitude = altitude0;
		float segmentDepth = fogSegmentDepth;
		if (directionalStart > startWorld)
		{
			float fraction = (directionalStart - startWorld) / (endWorld - startWorld);
			directionalAltitude = lerp(altitude0, altitude1, fraction);
			segmentDepth = GetRadialFogSegmentIntegral(fog.FogDensity, fog.FogHeightFalloff, directionalAltitude, altitude1, endWorld - directionalStart);
		}
		float shadowFraction = GetRadialFogShadowSampleFraction(fog.FogHeightFalloff, directionalAltitude, altitude1, segmentDepth);
		float3 shadowOffset = direction * lerp(directionalStart, endWorld, shadowFraction);
		float visibility = GetRadialFogPlanetVisibility(fog.RadialCameraPosition, fog.RadialParameters.x, shadowOffset, fog.InscatteringLightDirection);
		if (PlanetCloudFogShadowsEnabled() && visibility > 0.0f)
			visibility *= PlanetCloudFogVisibility(shadowOffset);
		float scattering = exp2(-state.DirectionalDepth) * (1.0f - exp2(-segmentDepth));
		state.Radiance += fog.DirectionalInscatteringColor * (scattering * visibility);
		state.DirectionalDepth += segmentDepth;
	}
}

void AdvanceIntegratedCloudFogGap(inout IntegratedCloudFogState state, ExponentialHeightFogData fog, float3 direction, float end)
{
	if (end - state.Distance <= max(0.00001f, abs(end) * 0.000001f))
		return;
	float start = max(state.Distance, state.Range.x);
	float clippedEnd = min(end, state.Range.y);
	if (clippedEnd > start)
	{
		LOOP
		for (int i = 0; i < 8; i++)
			AdvanceIntegratedCloudFogSegment(state, fog, direction, lerp(start, clippedEnd, (float)i / 8.0f), lerp(start, clippedEnd, (float)(i + 1) / 8.0f));
	}
	state.Distance = end;
}

float IntegratedCloudFogStepFactor(float opticalDepth)
{
	return opticalDepth > 0.0001f ? (1.0f - exp(-opticalDepth)) / opticalDepth : 1.0f - 0.5f * opticalDepth;
}
#endif

float4 RaymarchPlanetClouds(Quad_VS2PS input, float jitter, int maxSteps, bool lightningOnly, out float representativeDistance)
{
	representativeDistance = 0.0f;
	if (CloudSettings.x <= 0.0f || CloudSettings.y <= 0.0f || CloudCameraFromCenter.w < 0.0f)
		return float4(0, 0, 0, 1);
	float rawDepth = SAMPLE_RT_DEPTH(Depth, input.TexCoord);
#if REVERSE_Z
	bool background = rawDepth <= 0.0f;
#else
	bool background = rawDepth >= 1.0f;
#endif
	float3 viewPos = GetViewPos(CloudGBuffer, input.TexCoord, background ? 0.5f : rawDepth);
	float3 ray = mul(float4(viewPos, 0), CloudGBuffer.InvViewMatrix).xyz;
	float3 direction = normalize(ray);
	float maxDistance = background ? 1e20f : length(ray) * 0.00001f;
	float3 camera = CloudCameraFromCenter.xyz;
	float altitude = CloudCameraFromCenter.w;
	float2 outer = CloudSphereIntersections(camera, altitude, CloudGeometry.y + CloudGeometry.z, direction);
	float start = max(outer.x, 0.0f);
	float end = min(outer.y, maxDistance);
	float2 ground = CloudSphereIntersections(camera, altitude, 0.0f, direction);
	if (ground.x > 0.00001f && ground.x <= ground.y)
		end = min(end, ground.x);
	else if (altitude <= 0.00001f && dot(camera, direction) < 0.0f)
		end = start;
	if (end <= start)
		return float4(0, 0, 0, 1);

	float2 inner = CloudSphereIntersections(camera, altitude, CloudGeometry.y, direction);
	float3 sun = normalize(CloudSunDirection.xyz);
	float cameraLength = length(camera);
	bool physicalLighting = CloudAtmosphereGeometry.z > 0.5f;
	float mu = dot(direction, sun);
	float phase = physicalLighting ? (0.64f / (4.0f * PI * pow(max(1.36f - 1.2f * mu, 0.0001f), 1.5f))) :
		0.6f + 0.4f * pow(saturate(mu), 8.0f);
	float3 skyAmbient = physicalLighting ? CloudSkyAmbient(camera, cameraLength) : 0.0f;
	int stepCount = min((int)CloudQuality.x, maxSteps);
	float nearLength = inner.x <= inner.y ? max(min(end, inner.x) - start, 0.0f) : end - start;
	float farLength = inner.x <= inner.y ? max(end - max(start, inner.y), 0.0f) : 0.0f;
	float totalCloudLength = nearLength + farLength;
	int shadowFrequency = (int)CloudQuality.y;
	float3 light = 0.0f;
	float nightEmission = 0.0f;
	float transmittance = 1.0f;
	float distanceWeight = 0.0f;
	float weightedDistance = 0.0f;
	float3 lightningPosition = 0.0f;
	float lightningFlash = 0.0f;
	float boltBrightness = 0.0f;
	float boltDistance = end;
	float boltVisibility = 1.0f;
	bool boltReached = false;
	BRANCH
	if (lightningOnly && CloudLightning.z > 0.0f && CloudLightning.x < 0.32f)
	{
		float cellSize = max(CloudGeometry.w * 2.0f, CloudGeometry.z * 4.0f);
		float3 cell = floor(camera / cellSize);
		float3 seed = cell + CloudLightning.y * float3(1.0f, 3.0f, 7.0f);
		float3 up = normalize((cell + 0.5f) * cellSize);
		float3 tangent = normalize(cross(up, abs(up.y) < 0.9f ? float3(0, 1, 0) : float3(1, 0, 0)));
		float3 bitangent = cross(up, tangent);
		float3 random = CloudHash3(seed);
		float3 strikeDirection = normalize(up * (CloudGeometry.x + CloudGeometry.y) +
			(tangent * (random.x - 0.5f) + bitangent * (random.y - 0.5f)) * cellSize);
		lightningPosition = strikeDirection * (CloudGeometry.x + CloudGeometry.y + CloudGeometry.z * 0.5f);
		float strikeDensity = CloudDensityAtUnchecked(lightningPosition, CloudGeometry.y + CloudGeometry.z * 0.5f, float2(1, 1), 0.0f);
		float secondStroke = lerp(0.13f, 0.18f, random.z);
		float pulse = 1.0f - smoothstep(0.015f, 0.10f, CloudLightning.x);
		pulse += lerp(0.4f, 0.8f, random.x) * smoothstep(secondStroke, secondStroke + 0.01f, CloudLightning.x) *
			(1.0f - smoothstep(secondStroke + 0.04f, secondStroke + 0.13f, CloudLightning.x));
		lightningFlash = strikeDensity > CloudSettings.y * 0.05f ? pulse * CloudLightning.z : 0.0f;
		float closestStrikeDistance = clamp(dot(direction, lightningPosition - camera), start, end);
		float3 closestStrikeOffset = camera + direction * closestStrikeDistance - lightningPosition;
		if (lightningFlash > 0.0f && dot(closestStrikeOffset, closestStrikeOffset) < CloudGeometry.z * CloudGeometry.z)
		{
			float3 previous = lightningPosition + strikeDirection * (CloudGeometry.z * 0.35f);
			float radius = CloudGeometry.z * 0.006f;
			float channelBrightness = 0.0f;
			LOOP
			for (int boltSegment = 1; boltSegment <= 8; boltSegment++)
			{
				float fraction = (float)boltSegment / 8.0f;
				float3 offset = (CloudHash3(seed + boltSegment * 13.0f) - 0.5f) * CloudGeometry.z * 0.18f;
				offset -= strikeDirection * dot(offset, strikeDirection);
				float3 boltEnd = lightningPosition + strikeDirection * (CloudGeometry.z * (0.35f - 0.7f * fraction)) + offset;
				CloudLightningDetailedChannel(camera, direction, start, end, previous, boltEnd,
					radius * (1.0f - 0.5f * (fraction - 0.125f)), radius * (1.0f - 0.5f * fraction), 1.0f,
					seed + boltSegment * 131.0f, channelBrightness, boltDistance);
				if (boltSegment == 2 || boltSegment == 4 || boltSegment == 6)
				{
					float3 branchRandom = CloudHash3(seed + boltSegment * 37.0f + 91.0f);
					float angle = branchRandom.x * (2.0f * PI);
					float3 branchDirection = tangent * cos(angle) + bitangent * sin(angle);
					branchDirection -= strikeDirection * dot(branchDirection, strikeDirection);
					branchDirection /= max(length(branchDirection), 0.00001f);
					float branchLength = CloudGeometry.z * lerp(0.1f, 0.24f, branchRandom.y);
					float drop = CloudGeometry.z * min(0.25f, (1.0f - fraction) * 0.55f);
					float3 branchPrevious = boltEnd;
					LOOP
					for (int branchSegment = 1; branchSegment <= 3; branchSegment++)
					{
						float branchFraction = (float)branchSegment / 3.0f;
						float3 branchOffset = (CloudHash3(seed + boltSegment * 59.0f + branchSegment * 17.0f) - 0.5f) * CloudGeometry.z * 0.06f * branchFraction;
						branchOffset -= strikeDirection * dot(branchOffset, strikeDirection);
						float3 branchEnd = boltEnd + branchDirection * (branchLength * branchFraction) - strikeDirection * (drop * branchFraction) + branchOffset;
						CloudLightningDetailedChannel(camera, direction, start, end, branchPrevious, branchEnd,
							radius * 0.5f * (1.0f - (branchFraction - 1.0f / 3.0f) * 0.85f),
							radius * 0.5f * (1.0f - branchFraction * 0.85f), 0.8f,
							seed + boltSegment * 197.0f + branchSegment * 83.0f, channelBrightness, boltDistance);
						branchPrevious = branchEnd;
					}
				}
				previous = boltEnd;
			}
			boltBrightness = lightningFlash * channelBrightness;
		}
	}
	if (lightningOnly && lightningFlash <= 0.0f)
		return float4(0, 0, 0, 1);
	float3 lightningLight = 0.0f;
#if CAN_USE_COMPUTE_SHADER
	bool integratedFog = CloudFogDebug.y > 0.0f;
	ExponentialHeightFogData integratedFogData = ExponentialHeightFog;
	IntegratedCloudFogState fogState;
	fogState.Distance = 0.0f;
	fogState.Range = 0.0f;
	fogState.OpticalDepth = 0.0f;
	fogState.DirectionalDepth = 0.0f;
	fogState.Radiance = 0.0f;
	fogState.CachedEnd = -1.0f;
	fogState.CachedAltitude = 0.0f;
	fogState.CameraLength = 0.0f;
	float3 fogCorrection = 0.0f;
	float integratedLightWeight = 0.0f;
	BRANCH
	if (integratedFog)
	{
		fogState.CameraLength = length(integratedFogData.RadialCameraPosition.xyz);
		float shellHeight = 32.0f / max(integratedFogData.FogHeightFalloff, 0.0000001f);
		fogState.Range = PlanetCloudSphereIntersections(integratedFogData.RadialCameraPosition.xyz,
			integratedFogData.RadialCameraPosition.w, integratedFogData.RadialParameters.x, shellHeight, direction) * 0.00001f;
		ApplyAtmosphereFogColor(PlanetCloudFogAtmosphereSky, integratedFogData, direction);
		float fogPhase = pow(saturate(dot(direction, integratedFogData.InscatteringLightDirection)), integratedFogData.DirectionalInscatteringExponent);
		integratedFogData.DirectionalInscatteringColor *= integratedFogData.ApplyDirectionalInscattering * fogPhase;
	}
#endif
	LOOP
	for (int segment = 0; segment < 2; segment++)
	{
		float segmentStart = start;
		float segmentEnd = end;
		if (inner.x <= inner.y)
		{
			if (segment == 0)
				segmentEnd = min(end, inner.x);
			else
				segmentStart = max(start, inner.y);
		}
		else if (segment == 1)
			break;
		if (segmentEnd <= segmentStart)
			continue;
		float segmentLength = segmentEnd - segmentStart;
		float uniformStep = segmentLength / stepCount;
		float adaptive = 0.0f;
		if (CloudOptimizations.w > 0.5f && segmentStart <= 0.00001f &&
			altitude > CloudGeometry.y && altitude < CloudGeometry.y + CloudGeometry.z)
			adaptive = 0.85f * smoothstep(CloudGeometry.z * 2.0f, CloudGeometry.z * 8.0f, segmentLength);
		int shadowSamplesRemaining = 0;
		float lastShadowDistance = -1e20f;
		float sunVisibility = 1.0f;
		float3 atmosphereVisibility = 1.0f;
		[loop]
		for (int i = 0; i < stepCount; i++)
		{
			float stepLength = uniformStep;
			float stepStart = segmentStart + i * uniformStep;
			float stepEnd = stepStart + uniformStep;
			float sampleDistance = segmentStart + (i + jitter) * uniformStep;
			if (adaptive > 0.0f)
			{
				float u0 = (float)i / stepCount;
				float u1 = (float)(i + 1) / stepCount;
				float d0 = segmentLength * lerp(u0, u0 * u0, adaptive);
				float d1 = segmentLength * lerp(u1, u1 * u1, adaptive);
				stepStart = segmentStart + d0;
				stepEnd = segmentStart + d1;
				stepLength = d1 - d0;
				sampleDistance = segmentStart + lerp(d0, d1, jitter);
			}
			float3 offset = direction * sampleDistance;
			float3 position = camera + offset;
			if (boltBrightness > 0.0f && !boltReached && sampleDistance >= boltDistance)
			{
				boltVisibility = transmittance;
				boltReached = true;
			}
#if CAN_USE_COMPUTE_SHADER
			float3 occupancyPosition;
			if (CloudOccupancyEmpty(position, occupancyPosition))
			{
				if (CloudShadowSettings.z <= 0.0f)
					shadowSamplesRemaining = 0;
				if (adaptive <= 0.0f || CloudAcceleration.y > 0.0f)
				{
					float cellScale = 1.0f;
					if (CloudAcceleration.y > 0.0f)
					{
						if (PlanetCloudOccupancyLevel3.Load(int4((int3)(occupancyPosition * 0.125f), 0)) < 0.5f)
							cellScale = 8.0f;
						else if (PlanetCloudOccupancyLevel2.Load(int4((int3)(occupancyPosition * 0.25f), 0)) < 0.5f)
							cellScale = 4.0f;
						else if (PlanetCloudOccupancyLevel1.Load(int4((int3)(occupancyPosition * 0.5f), 0)) < 0.5f)
							cellScale = 2.0f;
					}
					float3 blockPosition = occupancyPosition / cellScale;
					float3 cell = floor(blockPosition);
					float3 boundary = cell + float3(direction.x > 0.0f ? 1.0f : 0.0f, direction.y > 0.0f ? 1.0f : 0.0f, direction.z > 0.0f ? 1.0f : 0.0f);
					float3 exitDistance = float3(direction.x != 0.0f ? (boundary.x - blockPosition.x) / direction.x : 1e30f,
						direction.y != 0.0f ? (boundary.y - blockPosition.y) / direction.y : 1e30f,
						direction.z != 0.0f ? (boundary.z - blockPosition.z) / direction.z : 1e30f) * (CloudGeometry.w * 0.25f * cellScale);
					float margin = max(CloudGeometry.w * 0.005f, max(abs(camera.x), max(abs(camera.y), abs(camera.z))) * 0.00001f);
					float safeDistance = max(min(exitDistance.x, min(exitDistance.y, exitDistance.z)) - margin, 0.0f);
					if (adaptive <= 0.0f)
					{
						int skip = (int)min(max(floor(safeDistance / uniformStep) - 1.0f, 0.0f), (float)(stepCount - i - 1));
						i += skip;
					}
					else
					{
						int low = i;
						int high = stepCount - 1;
						LOOP
						while (low < high)
						{
							int middle = (low + high + 1) / 2;
							float u0 = (float)middle / stepCount;
							float u1 = (float)(middle + 1) / stepCount;
							float d0 = segmentLength * lerp(u0, u0 * u0, adaptive);
							float d1 = segmentLength * lerp(u1, u1 * u1, adaptive);
							float candidate = segmentStart + lerp(d0, d1, jitter);
							if (candidate - sampleDistance <= safeDistance)
								low = middle;
							else
								high = middle - 1;
						}
						i = low;
					}
				}
				continue;
			}
#endif
			float sampleAltitude = CloudAltitude(camera, cameraLength, altitude, offset);
			float scaledDistance = sampleDistance / CloudGeometry.w;
			float2 detailWeight = CloudOptimizations.x > 0.5f ? float2(1.0f - smoothstep(4.0f, 8.0f, scaledDistance), 1.0f - smoothstep(2.0f, 4.0f, scaledDistance)) : float2(1, 1);
			// Use a consistent detail footprint when the inner sphere splits the ray into two segments.
			float detailStepLength = stepLength * (totalCloudLength / segmentLength);
			float pixelFootprint = sampleDistance * max(2.0f * abs(CloudGBuffer.ViewInfo.x) * CloudRenderSize.z,
				2.0f * abs(CloudGBuffer.ViewInfo.y) * CloudRenderSize.w);
			float footprint = CloudNoiseFractal.z > 0.5f ? max(detailStepLength, pixelFootprint) : 0.0f;
			float density = CloudDensityAtUnchecked(position, sampleAltitude, detailWeight, footprint);
#if CAN_USE_COMPUTE_SHADER
			density = CloudFineDetail(density, position, sampleAltitude, sampleDistance, detailStepLength);
#endif
			if (density <= 0.0f)
			{
				if (CloudShadowSettings.z <= 0.0f)
					shadowSamplesRemaining = 0;
				continue;
			}
			float extinction = exp(-density * stepLength);
			float sunElevation = dot(normalize(position), sun);
			float daylight = smoothstep(-0.02f, 0.08f, sunElevation);
			float3 illumination = physicalLighting ? skyAmbient : 0.04f;
			if (!lightningOnly && (physicalLighting ? any(CloudSunColor.rgb > 0.0f) : daylight > 0.0f))
			{
				if (CloudShadowSettings.z > 0.0f)
				{
					if (lastShadowDistance < 0.0f || sampleDistance - lastShadowDistance > CloudShadowSettings.z)
						shadowSamplesRemaining = 0;
					else if (shadowSamplesRemaining == 0)
						shadowSamplesRemaining = 1;
				}
				if (shadowSamplesRemaining == 0)
				{
					float2 shadowDetail = CloudOptimizations.y > 0.5f ? float2(0, 0) : float2(1, 1);
					if (physicalLighting)
						atmosphereVisibility = CloudSunAtmosphereTransmittance(position, sampleAltitude, sun);
					float horizonWeight = physicalLighting ? 1.0f : 1.0f - smoothstep(0.1f, 0.2f, sunElevation);
					float legacyVisibility = 1.0f;
					if (horizonWeight < 1.0f)
					{
						float sunDistance = CloudGeometry.z * 0.35f / max(sunElevation, 0.2f);
						float shadowAltitude = CloudAltitude(camera, cameraLength, altitude, offset + sun * sunDistance);
						float shadowDensity = CloudDensityAt(position + sun * sunDistance, shadowAltitude, shadowDetail, 0.0f);
						legacyVisibility = exp(-shadowDensity * sunDistance * CloudShadowDistanceWeight(sunDistance));
					}
					BRANCH
					if (horizonWeight > 0.0f && (!physicalLighting || any(atmosphereVisibility > 0.0f)))
					{
						float marchedVisibility = CloudSunTransmittance(camera, cameraLength, altitude, offset, position, sampleAltitude, sun, shadowDetail);
						sunVisibility = lerp(legacyVisibility, marchedVisibility, horizonWeight);
					}
					else
						sunVisibility = physicalLighting ? 0.0f : legacyVisibility;
					shadowSamplesRemaining = shadowFrequency;
					lastShadowDistance = sampleDistance;
				}
				shadowSamplesRemaining--;
				float sunlight = phase * sunVisibility;
				if (physicalLighting && CloudAtmosphereScattering.w > 0.0f)
				{
					float softenedVisibility = sqrt(saturate(sunVisibility));
					float multipleScattering = (0.8f * softenedVisibility + 0.4f * sqrt(softenedVisibility)) / (4.0f * PI);
					float scatteringMedium = 1.0f - exp(-density * CloudGeometry.z);
					sunlight += CloudAtmosphereScattering.w * scatteringMedium * multipleScattering;
				}
				illumination += CloudSunColor.rgb * (physicalLighting ? atmosphereVisibility : daylight.xxx) * sunlight;
			}
			else
			{
				shadowSamplesRemaining = 0;
				lastShadowDistance = -1e20f;
			}
			float sampleWeight = transmittance * (1.0f - extinction);
			weightedDistance += sampleDistance * sampleWeight;
			distanceWeight += sampleWeight;
			float lightingWeight = sampleWeight;
#if CAN_USE_COMPUTE_SHADER
			BRANCH
			if (integratedFog)
			{
				AdvanceIntegratedCloudFogGap(fogState, integratedFogData, direction, stepStart);
				float fogTransmittance = IntegratedCloudFogTransmittance(fogState, integratedFogData);
				float3 previousFog = fogState.Radiance;
				AdvanceIntegratedCloudFogSegment(fogState, integratedFogData, direction, stepStart, stepEnd);
				fogState.Distance = stepEnd;
				float nextFogTransmittance = IntegratedCloudFogTransmittance(fogState, integratedFogData);
				float fogStepTransmittance = fogTransmittance > 1e-20f ? saturate(nextFogTransmittance / fogTransmittance) : 1.0f;
				float fogOpticalDepth = -log(max(fogStepTransmittance, 1e-20f));
				float cloudOpticalDepth = density * stepLength;
				float combinedFactor = IntegratedCloudFogStepFactor(cloudOpticalDepth + fogOpticalDepth);
				float fogFactor = IntegratedCloudFogStepFactor(fogOpticalDepth);
				float fogOverlap = max(extinction, saturate(combinedFactor / fogFactor));
				lightingWeight = transmittance * fogTransmittance * cloudOpticalDepth * combinedFactor;
				// The scene already contains fog, so retain only the cloud-induced change to its fog radiance.
				fogCorrection += transmittance * ((1.0f - extinction) * previousFog + (fogState.Radiance - previousFog) * (fogOverlap - extinction));
				integratedLightWeight += lightingWeight;
			}
#endif
			light += lightingWeight * CloudTint.rgb * illumination;
			nightEmission += lightingWeight * (1.0f - daylight);
			if (lightningFlash > 0.0f)
			{
				float3 delta = (position - lightningPosition) / max(CloudGeometry.z, 0.00001f);
				float distanceSquared = dot(delta, delta);
				float glow = 0.7f * exp(-distanceSquared * 4.0f) + 0.3f * exp(-distanceSquared);
				lightningLight += lightingWeight * lightningFlash * glow * CloudLightningColor.rgb;
			}
			transmittance *= extinction;
			if (transmittance < 0.01f)
				break;
		}
		if (transmittance < 0.01f)
			break;
	}
	if (!boltReached)
		boltVisibility = transmittance;
#if CAN_USE_COMPUTE_SHADER
	if (integratedFog && boltBrightness > 0.0f)
	{
		IntegratedCloudFogState boltFog = fogState;
		boltFog.Distance = 0.0f;
		boltFog.OpticalDepth = 0.0f;
		boltFog.DirectionalDepth = 0.0f;
		boltFog.Radiance = 0.0f;
		boltFog.CachedEnd = -1.0f;
		boltFog.CachedAltitude = 0.0f;
		AdvanceIntegratedCloudFogGap(boltFog, integratedFogData, direction, boltDistance);
		boltVisibility *= IntegratedCloudFogTransmittance(boltFog, integratedFogData);
	}
#endif
	lightningLight += boltBrightness * boltVisibility * CloudLightningColor.rgb;
	[branch]
	if (transmittance == 1.0f && boltBrightness <= 0.0f)
		return float4(0, 0, 0, 1);
	representativeDistance = distanceWeight > 0.0f ? weightedDistance / distanceWeight : (boltBrightness > 0.0f ? boltDistance : 0.0f);
	if (lightningOnly)
		return float4(lightningLight, transmittance);
	if (!physicalLighting && (CloudSettings.z > 0.0f || CloudSettings.w > 0.0f))
	{
		// Reflect downward views above the local horizon so the sky lookup remains
		// continuous at nadir instead of stretching a horizon ring into radial stripes.
		float3 up = camera / max(cameraLength, 0.000001f);
		float3 atmosphereDirection = direction - 2.0f * min(dot(direction, up), 0.0f) * up;
		float3 skyDirection = GetAtmosphereFogDirection(atmosphereDirection, CloudCameraFromCenter, CloudGeometry.x);
		float3 skyColor = max(SampleAtmosphereFogColor(AtmosphereSky, skyDirection, CloudCameraFromCenter), 0.0f);
		float peak = max(skyColor.r, max(skyColor.g, skyColor.b));
		float3 skyTint = peak > 0.0001f ? skyColor / peak : float3(1, 1, 1);
		float skyWeight = 1.0f - transmittance;
#if CAN_USE_COMPUTE_SHADER
		if (integratedFog)
			skyWeight = integratedLightWeight;
#endif
		light += skyWeight * CloudTint.rgb * peak * CloudSettings.w;
		light *= lerp(float3(1, 1, 1), skyTint, saturate(CloudSettings.z));
	}
	light += nightEmission * CloudQuality.z * CloudTint.rgb;
#if CAN_USE_COMPUTE_SHADER
	return float4(light * CloudTint.w + lightningLight + fogCorrection, transmittance);
#else
	return float4(light * CloudTint.w + lightningLight, transmittance);
#endif
}

META_PS(true, FEATURE_LEVEL_ES2)
float4 PS_PlanetClouds(Quad_VS2PS input) : SV_Target0
{
	float distance;
	return RaymarchPlanetClouds(input, 0.5f, (int)CloudQuality.x, false, distance);
}

struct PlanetCloudTemporalOutput
{
	float4 Color : SV_Target0;
	float2 Metadata : SV_Target1;
};

META_PS(true, FEATURE_LEVEL_SM5)
PlanetCloudTemporalOutput PS_PlanetCloudsTemporalRaymarch(Quad_VS2PS input)
{
	PlanetCloudTemporalOutput result;
	input.TexCoord = saturate(input.TexCoord + CloudTemporalUpscale.xy);
	float rawDepth = SAMPLE_RT_DEPTH(Depth, input.TexCoord);
#if REVERSE_Z
	result.Metadata.y = rawDepth <= 0.0f ? 1.0f : 0.0f;
#else
	result.Metadata.y = rawDepth >= 1.0f ? 1.0f : 0.0f;
#endif
	float jitter = 0.5f;
	if (CloudTemporalSettings.x > 0.0f && result.Metadata.y > 0.5f)
	{
		float2 pixel = floor(input.TexCoord * CloudRenderSize.xy);
		if (CloudTemporalRefinement.x > 0.5f)
		{
			float scramble = CloudHash(float3(pixel, 0.0f));
			jitter = frac(scramble + 0.5f * (float)((uint)CloudTemporalSettings.y & 1u));
		}
#if CAN_USE_COMPUTE_SHADER
		else if (CloudTemporalSettings.z > 0.5f)
		{
			float scramble = CloudHash(float3(pixel, 0.0f));
			float sequence = (float)(reversebits((uint)CloudTemporalSettings.y) >> 26) * (1.0f / 64.0f);
			jitter = frac(scramble + sequence);
		}
#endif
		else
			jitter = CloudHash(float3(pixel, CloudTemporalSettings.y));
	}
	float distance;
	result.Color = RaymarchPlanetClouds(input, jitter, (int)CloudQuality.x, false, distance);
	result.Metadata.x = distance;
	return result;
}

float4 DenoisePlanetClouds(float2 centerUV, float4 center, float2 metadata)
{
	if (CloudTemporalSettings.w <= 0.0f || metadata.x <= 0.0f || metadata.y < 0.5f)
		return center;

	float4 sum = center * 2.0f;
	float weightSum = 2.0f;
	float2 minimumUV = 0.5f * CloudRenderSize.zw;
	float2 maximumUV = 1.0f - minimumUV;
	float distanceTolerance = max(0.5f, metadata.x * 0.15f);
	UNROLL
	for (int y = -1; y <= 1; y++)
	{
		UNROLL
		for (int x = -1; x <= 1; x++)
		{
			float2 uv = clamp(centerUV + float2(x, y) * CloudRenderSize.zw, minimumUV, maximumUV);
			float2 neighborMetadata = SAMPLE_RT(PlanetCloudMetadata, uv).xy;
			if (neighborMetadata.y < 0.5f || neighborMetadata.x <= 0.0f)
				continue;
			float4 neighbor = SAMPLE_RT(PlanetCloudTexture, uv);
			float distanceWeight = 1.0f - smoothstep(0.0f, distanceTolerance, abs(neighborMetadata.x - metadata.x));
			float opacityWeight = 1.0f - smoothstep(0.1f, 0.4f, abs(neighbor.a - center.a));
			float spatialWeight = (x == 0 ? 1.0f : 0.5f) * (y == 0 ? 1.0f : 0.5f);
			float weight = distanceWeight * opacityWeight * spatialWeight;
			sum += neighbor * weight;
			weightSum += weight;
		}
	}
	return sum / weightSum;
}

float InsideCloudHistoryWeight(float opacity)
{
	float height = (CloudCameraFromCenter.w - CloudGeometry.y) / CloudGeometry.z;
	float inside = smoothstep(0.0f, 0.1f, height) * (1.0f - smoothstep(0.9f, 1.0f, height));
	return CloudTemporalReprojectionOffset.w * inside * smoothstep(0.2f, 0.6f, opacity);
}

float CloudHistoryDistanceWeight(float difference, float tolerance, float inside)
{
	if (inside <= 0.0001f)
		return difference <= tolerance ? 1.0f : 0.0f;
	float relaxedTolerance = tolerance + max(inside * max(0.5f, CloudGeometry.z * 0.25f), 0.0001f);
	return 1.0f - smoothstep(tolerance, relaxedTolerance, difference);
}

float CloudHistoryRejectionWeight(float difference, float tolerance, float inside, float previousMetadata, float currentAlpha, float previousAlpha)
{
	float weight = CloudHistoryDistanceWeight(difference, tolerance, inside);
	float stabilizedWeight = 0.0f;
	if (CloudFogDebug.w > 0.0f)
	{
		float previousConfidence = saturate((floor(previousMetadata) - 1.0f) / 1023.0f);
		float maximumDifference = max(tolerance * CloudFogDebug.w, tolerance + inside * max(0.5f, CloudGeometry.z * 0.25f));
		float safety = 1.0f - smoothstep(tolerance, maximumDifference, difference);
		stabilizedWeight = 0.75f * previousConfidence * safety;
	}
	if (CloudTemporalRefinement.y > 0.0f)
	{
		float start = tolerance * 0.75f;
		if (inside <= 0.0001f)
			weight = lerp(weight, 1.0f - smoothstep(start, tolerance, difference), CloudTemporalRefinement.y);
		float stabilizedLimit = max(tolerance * max(CloudFogDebug.w, 1.0f), tolerance + inside * max(0.5f, CloudGeometry.z * 0.25f));
		float tail = 0.125f * (1.0f - smoothstep(start, stabilizedLimit + tolerance, difference));
		float opacityMatch = 1.0f - smoothstep(0.1f, 0.35f, abs(previousAlpha - currentAlpha));
		weight = max(weight, CloudTemporalRefinement.y * tail * opacityMatch);
	}
	return max(weight, stabilizedWeight);
}

float CloudHistoryMetadataValue(float weight, float confidence)
{
	// Keep background eligibility in the integer part and the diagnostic weight in the fraction.
	if (CloudFogDebug.w > 0.0f)
		return 1.0f + floor(saturate(confidence) * 1023.0f + 0.5f) + saturate(weight) * 0.5f;
	return 1.0f + weight;
}

float4 ClampCloudHistory(float4 history, float4 minimum, float4 maximum, float4 current, float inside)
{
	if (inside <= 0.0f)
		return clamp(history, minimum, maximum);
	float4 margin = inside * ((maximum - minimum) * 0.1f + 0.01f * max(abs(current), 1.0f));
	minimum -= margin;
	maximum += margin;
	minimum.a = max(minimum.a, 0.0f);
	maximum.a = min(maximum.a, 1.0f);
	return clamp(history, minimum, maximum);
}

bool FindInterlacedCloudReference(float2 centerUV, out float distance, out float4 reference)
{
	distance = 0.0f;
	reference = float4(0, 0, 0, 1);
	float nearest = 10.0f;
	float2 minimumUV = 0.5f * CloudRenderSize.zw;
	float2 maximumUV = 1.0f - minimumUV;
	UNROLL
	for (int y = -1; y <= 1; y++)
	{
		UNROLL
		for (int x = -1; x <= 1; x++)
		{
			float offset = (float)(x * x + y * y);
			float2 uv = clamp(centerUV + float2(x, y) * CloudRenderSize.zw, minimumUV, maximumUV);
			float2 metadata = SAMPLE_RT(PlanetCloudMetadata, uv).xy;
			if (offset > 0.0f && offset < nearest && metadata.y >= 0.5f && metadata.x > 0.0f)
			{
				float4 cloud = SAMPLE_RT(PlanetCloudTexture, uv);
				if (cloud.a < 0.99999f)
				{
					nearest = offset;
					distance = metadata.x;
					reference = cloud;
				}
			}
		}
	}
	return distance > 0.0f;
}

float4 ResolvePlanetCloudsTemporal(Quad_VS2PS input, out float effectiveHistoryWeight, out float historyConfidence, out float resolvedDistance)
{
	effectiveHistoryWeight = 0.0f;
	historyConfidence = 0.0f;
	float4 current = SAMPLE_RT(PlanetCloudTexture, input.TexCoord);
	float2 metadata = SAMPLE_RT(PlanetCloudMetadata, input.TexCoord).xy;
	resolvedDistance = metadata.x;
	current = DenoisePlanetClouds(input.TexCoord, current, metadata);
	if (CloudTemporalSettings.x <= 0.0f || metadata.y < 0.5f)
		return current;
	bool missingCloud = metadata.x <= 0.0f;
	float4 reference = current;
	float referenceDistance = metadata.x;
	if (missingCloud && (CloudTemporalRefinement.z <= 0.0f || !FindInterlacedCloudReference(input.TexCoord, referenceDistance, reference)))
		return current;
	float3 viewPos = GetViewPos(CloudGBuffer, input.TexCoord, 0.5f);
	float3 direction = normalize(mul(float4(viewPos, 0), CloudGBuffer.InvViewMatrix).xyz);
	float3 previousPosition = CloudGBuffer.ViewPos + direction * (referenceDistance * 100000.0f) + CloudTemporalReprojectionOffset.xyz;
	float4 previousClip = mul(float4(previousPosition, 1), CloudPrevViewProjection);
	if (previousClip.w <= 0.0f)
		return current;
	float2 previousUV = ProjectClipToUV(previousClip.xy / previousClip.w);
	if (any(previousUV < 0.0f) || any(previousUV >= 1.0f))
		return current;
	float previousDistance = length(previousPosition - CloudPrevCameraPosition.xyz) * 0.00001f;
	float distanceTolerance = max(0.5f, previousDistance * 0.1f);
	float inside = InsideCloudHistoryWeight(1.0f - current.a);
	float2 historyPosition = previousUV * CloudRenderSize.xy - 0.5f;
	float2 historyBase = floor(historyPosition);
	float2 historyFraction = historyPosition - historyBase;
	float2 minimumUV = 0.5f * CloudRenderSize.zw;
	float2 maximumUV = 1.0f - minimumUV;
	float4 history = 0.0f;
	float historyCoverage = 0.0f;
	UNROLL
	for (int y = 0; y < 2; y++)
	{
		UNROLL
		for (int x = 0; x < 2; x++)
		{
			float2 tapUV = clamp((historyBase + float2(x + 0.5f, y + 0.5f)) * CloudRenderSize.zw, minimumUV, maximumUV);
			float2 previousMetadata = SAMPLE_RT(PlanetCloudHistoryMetadata, tapUV).xy;
			if (previousMetadata.y >= 0.5f && previousMetadata.x > 0.0f)
			{
				float weight = (x == 0 ? 1.0f - historyFraction.x : historyFraction.x) *
					(y == 0 ? 1.0f - historyFraction.y : historyFraction.y);
				float4 historySample = SAMPLE_RT(PlanetCloudHistory, tapUV);
				weight *= CloudHistoryRejectionWeight(abs(previousMetadata.x - previousDistance), distanceTolerance, inside, previousMetadata.y, missingCloud ? reference.a : current.a, historySample.a);
				if (missingCloud)
					weight *= 1.0f - smoothstep(0.25f, 0.6f, abs(historySample.a - reference.a));
				weight *= lerp(1.0f, 1.0f - smoothstep(0.15f, 0.5f, abs(historySample.a - current.a)), inside);
				history += historySample * weight;
				historyCoverage += weight;
			}
		}
	}
	if (historyCoverage <= 0.0001f)
		return current;
	float4 minimum = current;
	float4 maximum = current;
	UNROLL
	for (int y = -1; y <= 1; y++)
	{
		UNROLL
		for (int x = -1; x <= 1; x++)
		{
			float4 neighbor = SAMPLE_RT(PlanetCloudTexture, input.TexCoord + float2(x, y) * CloudRenderSize.zw);
			minimum = min(minimum, neighbor);
			maximum = max(maximum, neighbor);
		}
	}
	history = ClampCloudHistory(history / historyCoverage, minimum, maximum, current, inside);
	historyConfidence = saturate(historyCoverage);
	effectiveHistoryWeight = CloudTemporalSettings.x * saturate(historyCoverage * 2.0f);
	if (missingCloud)
	{
		effectiveHistoryWeight = min(effectiveHistoryWeight, 0.5f);
		resolvedDistance = referenceDistance;
	}
	return lerp(current, history, effectiveHistoryWeight);
}

META_PS(true, FEATURE_LEVEL_SM5)
PlanetCloudTemporalOutput PS_PlanetCloudsTemporalResolve(Quad_VS2PS input)
{
	PlanetCloudTemporalOutput result;
	float weight;
	float confidence;
	float distance;
	result.Color = ResolvePlanetCloudsTemporal(input, weight, confidence, distance);
	result.Metadata = SAMPLE_RT(PlanetCloudMetadata, input.TexCoord).xy;
	result.Metadata.x = distance;
	if ((CloudFogDebug.z == 1.0f || CloudFogDebug.w > 0.0f) && result.Metadata.y >= 0.5f)
		result.Metadata.y = CloudHistoryMetadataValue(weight, confidence);
	return result;
}

float CloudDepthMatch(float referenceDepth, float sampleDepth)
{
#if REVERSE_Z
	bool referenceBackground = referenceDepth <= 0.0f;
	bool sampleBackground = sampleDepth <= 0.0f;
#else
	bool referenceBackground = referenceDepth >= 1.0f;
	bool sampleBackground = sampleDepth >= 1.0f;
#endif
	if (referenceBackground || sampleBackground)
		return referenceBackground && sampleBackground ? 1.0f : 0.0f;
	float referenceLinear = abs(LinearizeZ(CloudGBuffer, referenceDepth));
	float sampleLinear = abs(LinearizeZ(CloudGBuffer, sampleDepth));
	return abs(sampleLinear - referenceLinear) <= max(referenceLinear * 0.02f, 1.0f) ? 1.0f : 0.0f;
}

META_PS(true, FEATURE_LEVEL_SM5)
PlanetCloudTemporalOutput PS_PlanetCloudsKuwahara(Quad_VS2PS input)
{
	PlanetCloudTemporalOutput result;
	float4 center = SAMPLE_RT(PlanetCloudTexture, input.TexCoord);
	result.Color = center;
	result.Metadata = 0.0f;
	bool hasMetadata = CloudCompositeFog.z > 0.0f;
	if (hasMetadata)
		result.Metadata = SAMPLE_RT(PlanetCloudMetadata, input.TexCoord).xy;
	if (center.a >= 0.99999f || (hasMetadata && result.Metadata.x < 0.0f))
		return result;

	int radius = (int)CloudKuwahara.x;
	float2 texel = CloudKuwahara.zw;
	float2 minimumUV = 0.5f * texel;
	float2 maximumUV = 1.0f - minimumUV;
	float referenceDepth = SAMPLE_RT_DEPTH(Depth, input.TexCoord);
	float bestVariance = 1e30f;
	float4 bestColor = center;
	float bestDistanceSum = 0.0f;
	float bestDistanceWeight = 0.0f;
	LOOP
	for (int quadrant = 0; quadrant < 4; quadrant++)
	{
		float2 direction = float2((quadrant & 1) == 0 ? -1.0f : 1.0f, (quadrant & 2) == 0 ? -1.0f : 1.0f);
		float4 sum = 0.0f;
		float4 squaredSum = 0.0f;
		float count = 0.0f;
		float distanceSum = 0.0f;
		float distanceWeight = 0.0f;
		LOOP
		for (int y = 0; y <= radius; y++)
		{
			LOOP
			for (int x = 0; x <= radius; x++)
			{
				float2 uv = clamp(input.TexCoord + float2(x, y) * direction * texel, minimumUV, maximumUV);
				if (CloudDepthMatch(referenceDepth, SAMPLE_RT_DEPTH(Depth, uv)) <= 0.0f)
					continue;
				float sampleDistance = 0.0f;
				if (hasMetadata)
				{
					sampleDistance = SAMPLE_RT(PlanetCloudMetadata, uv).x;
					if (sampleDistance < 0.0f)
						continue;
				}
				float4 sampleColor = SAMPLE_RT(PlanetCloudTexture, uv);
				sum += sampleColor;
				squaredSum += sampleColor * sampleColor;
				count += 1.0f;
				float opacityWeight = sampleDistance > 0.0f ? saturate(1.0f - sampleColor.a) : 0.0f;
				distanceSum += sampleDistance * opacityWeight;
				distanceWeight += opacityWeight;
			}
		}
		if (count < max(2.0f, (float)((radius + 1) * (radius + 1)) * 0.5f))
			continue;
		float4 mean = sum / count;
		float4 variance = max(squaredSum / count - mean * mean, 0.0f);
		float score = dot(variance, float4(0.2126f, 0.7152f, 0.0722f, 1.0f));
		if (score < bestVariance)
		{
			bestVariance = score;
			bestColor = mean;
			bestDistanceSum = distanceSum / count;
			bestDistanceWeight = distanceWeight / count;
		}
	}
	float strength = CloudKuwahara.y;
	result.Color = lerp(center, bestColor, strength);
	if (hasMetadata && bestVariance < 1e30f)
	{
		float centerWeight = result.Metadata.x > 0.0f ? saturate(1.0f - center.a) : 0.0f;
		float combinedWeight = lerp(centerWeight, bestDistanceWeight, strength);
		if (combinedWeight > 0.000001f)
			result.Metadata.x = lerp(result.Metadata.x * centerWeight, bestDistanceSum, strength) / combinedWeight;
	}
	return result;
}

META_PS(true, FEATURE_LEVEL_SM5)
PlanetCloudTemporalOutput PS_PlanetCloudsTemporalUpscale(Quad_VS2PS input)
{
	PlanetCloudTemporalOutput result;
	float depth = SAMPLE_RT_DEPTH(Depth, input.TexCoord);
#if REVERSE_Z
	result.Metadata.y = depth <= 0.0f ? 1.0f : 0.0f;
#else
	result.Metadata.y = depth >= 1.0f ? 1.0f : 0.0f;
#endif
	float2 position = (input.TexCoord - CloudTemporalUpscale.xy) * CloudRenderSize.xy - 0.5f;
	float2 base = floor(position);
	float2 fraction = position - base;
	float2 minimumUV = 0.5f * CloudRenderSize.zw;
	float2 maximumUV = 1.0f - minimumUV;
	float4 current = 0.0f;
	float4 minimum = float4(1e20f, 1e20f, 1e20f, 1e20f);
	float4 maximum = -minimum;
	float weightSum = 0.0f;
	float distanceSum = 0.0f;
	float distanceWeight = 0.0f;
	UNROLL
	for (int y = 0; y < 2; y++)
	{
		UNROLL
		for (int x = 0; x < 2; x++)
		{
			float2 tapUV = clamp((base + float2(x + 0.5f, y + 0.5f)) * CloudRenderSize.zw, minimumUV, maximumUV);
			float2 sampleUV = saturate(tapUV + CloudTemporalUpscale.xy);
			float weight = (x == 0 ? 1.0f - fraction.x : fraction.x) * (y == 0 ? 1.0f - fraction.y : fraction.y);
			weight *= CloudDepthMatch(depth, SAMPLE_RT_DEPTH(Depth, sampleUV));
			if (weight > 0.0f)
			{
				float4 cloudSample = SAMPLE_RT(PlanetCloudTexture, tapUV);
				float sampleDistance = SAMPLE_RT(PlanetCloudMetadata, tapUV).x;
				current += cloudSample * weight;
				weightSum += weight;
				minimum = min(minimum, cloudSample);
				maximum = max(maximum, cloudSample);
				float opacityWeight = weight * saturate(1.0f - cloudSample.a) * (sampleDistance > 0.0f ? 1.0f : 0.0f);
				distanceSum += sampleDistance * opacityWeight;
				distanceWeight += opacityWeight;
			}
		}
	}
	if (weightSum < 0.0001f)
	{
		result.Color = float4(0, 0, 0, 1);
		result.Metadata.x = -1.0f;
		return result;
	}
	result.Color = current / weightSum;
	result.Metadata.x = distanceWeight > 0.000001f ? distanceSum / distanceWeight : 0.0f;
	if (CloudTemporalSettings.w > 0.0f)
	{
		float2 denoiseUV = clamp((floor(position + 0.5f) + 0.5f) * CloudRenderSize.zw, minimumUV, maximumUV);
		result.Color = DenoisePlanetClouds(denoiseUV, result.Color, result.Metadata);
		minimum = min(minimum, result.Color);
		maximum = max(maximum, result.Color);
	}
	if (CloudTemporalSettings.x <= 0.0f || result.Metadata.y < 0.5f)
		return result;
	bool missingCloud = result.Metadata.x <= 0.0f;
	float referenceDistance = result.Metadata.x;
	float4 reference = result.Color;
	if (missingCloud)
	{
		float2 referenceUV = clamp((floor(position + 0.5f) + 0.5f) * CloudRenderSize.zw, minimumUV, maximumUV);
		if (CloudTemporalRefinement.z <= 0.0f || !FindInterlacedCloudReference(referenceUV, referenceDistance, reference))
			return result;
		minimum = min(minimum, reference);
		maximum = max(maximum, reference);
	}

	float3 viewPos = GetViewPos(CloudGBuffer, input.TexCoord, 0.5f);
	float3 direction = normalize(mul(float4(viewPos, 0), CloudGBuffer.InvViewMatrix).xyz);
	float3 previousPosition = CloudGBuffer.ViewPos + direction * (referenceDistance * 100000.0f) + CloudTemporalReprojectionOffset.xyz;
	float4 previousClip = mul(float4(previousPosition, 1), CloudPrevViewProjection);
	if (previousClip.w <= 0.0f)
		return result;
	float2 previousUV = ProjectClipToUV(previousClip.xy / previousClip.w);
	if (any(previousUV < 0.0f) || any(previousUV >= 1.0f))
		return result;
	float previousDistance = length(previousPosition - CloudPrevCameraPosition.xyz) * 0.00001f;
	float distanceTolerance = max(0.5f, previousDistance * 0.1f);
	float inside = InsideCloudHistoryWeight(1.0f - result.Color.a);
	float2 historyPosition = previousUV / CloudTemporalUpscale.zw - 0.5f;
	float2 historyBase = floor(historyPosition);
	float2 historyFraction = historyPosition - historyBase;
	float4 history = 0.0f;
	float historyCoverage = 0.0f;
	UNROLL
	for (int y = 0; y < 2; y++)
	{
		UNROLL
		for (int x = 0; x < 2; x++)
		{
			float2 tapUV = clamp((historyBase + float2(x + 0.5f, y + 0.5f)) * CloudTemporalUpscale.zw,
				0.5f * CloudTemporalUpscale.zw, 1.0f - 0.5f * CloudTemporalUpscale.zw);
			float2 previousMetadata = SAMPLE_RT(PlanetCloudHistoryMetadata, tapUV).xy;
			if (previousMetadata.y >= 0.5f && previousMetadata.x > 0.0f)
			{
				float weight = (x == 0 ? 1.0f - historyFraction.x : historyFraction.x) *
					(y == 0 ? 1.0f - historyFraction.y : historyFraction.y);
				float4 historySample = SAMPLE_RT(PlanetCloudHistory, tapUV);
				weight *= CloudHistoryRejectionWeight(abs(previousMetadata.x - previousDistance), distanceTolerance, inside, previousMetadata.y, missingCloud ? reference.a : result.Color.a, historySample.a);
				if (missingCloud)
					weight *= 1.0f - smoothstep(0.25f, 0.6f, abs(historySample.a - reference.a));
				weight *= lerp(1.0f, 1.0f - smoothstep(0.15f, 0.5f, abs(historySample.a - result.Color.a)), inside);
				history += historySample * weight;
				historyCoverage += weight;
			}
		}
	}
	if (historyCoverage > 0.0001f)
	{
		history = ClampCloudHistory(history / historyCoverage, minimum, maximum, result.Color, inside);
		float2 nearestOffset = min(fraction, 1.0f - fraction);
		float sampleDistance = saturate(length(nearestOffset) * 1.414214f);
		float historyWeight = CloudTemporalSettings.x + (1.0f - CloudTemporalSettings.x) * CloudTemporalSettings.x * (0.65f * sampleDistance);
		float effectiveHistoryWeight = historyWeight * saturate(historyCoverage * 2.0f);
		if (missingCloud)
		{
			effectiveHistoryWeight = min(effectiveHistoryWeight, 0.5f);
			result.Metadata.x = referenceDistance;
		}
		result.Color = lerp(result.Color, history, effectiveHistoryWeight);
		if (CloudFogDebug.z == 1.0f || CloudFogDebug.w > 0.0f)
			result.Metadata.y = CloudHistoryMetadataValue(effectiveHistoryWeight, saturate(historyCoverage));
	}
	return result;
}

#if CAN_USE_COMPUTE_SHADER
float4 ApplyForegroundFogToClouds(float4 cloud, float2 uv, float cloudDistance, bool emissionOnly)
{
	if (CloudFogDebug.y > 0.0f && CloudFogDebug.x == 0.0f)
		return cloud;
	if (CloudFogDebug.x > 0.0f)
	{
		if (cloud.a >= 0.99999f)
			return CloudFogDebug.x == 5.0f ? float4(0, 0, 0, 0) : (CloudFogDebug.x >= 3.0f ? cloud : float4(0.02f, 0.02f, 0.02f, 0.0f));
		if (CloudCompositeFog.x <= 0.0f)
			return float4(1, 0, 0, 0);
		if (cloudDistance <= 0.0f)
			return float4(1, 0, 1, 0);
	}
	BRANCH
	if (CloudCompositeFog.x <= 0.0f || cloud.a >= 0.99999f)
		return cloud;
	float3 viewPos = GetViewPos(CloudGBuffer, uv, 0.5f);
	float3 direction = normalize(mul(float4(viewPos, 0), GBuffer.InvViewMatrix).xyz);
	float rawDepth = SAMPLE_RT_DEPTH(Depth, uv);
#if REVERSE_Z
	bool background = rawDepth <= 0.0f;
#else
	bool background = rawDepth >= 1.0f;
#endif
	float sceneDistance = background ? 1e20f : length(GetViewPos(GBuffer, uv, rawDepth)) * 0.00001f;
	if (cloudDistance <= 0.0f)
	{
		float3 camera = CloudCameraFromCenter.xyz;
		float altitude = CloudCameraFromCenter.w;
		float2 outer = CloudSphereIntersections(camera, altitude, CloudGeometry.y + CloudGeometry.z, direction);
		float start = max(outer.x, 0.0f);
		float end = min(outer.y, sceneDistance);
		float2 ground = CloudSphereIntersections(camera, altitude, 0.0f, direction);
		if (ground.x > 0.00001f && ground.x <= ground.y)
			end = min(end, ground.x);
		else if (altitude <= 0.00001f && dot(camera, direction) < 0.0f)
			return cloud;
		float2 inner = CloudSphereIntersections(camera, altitude, CloudGeometry.y, direction);
		if (inner.x <= inner.y)
		{
			if (inner.x <= start && inner.y > start)
				start = inner.y;
			else if (inner.x > start)
				end = min(end, inner.x);
		}
		if (outer.x > outer.y || end <= start)
			return cloud;
		cloudDistance = start > 0.0f ? start : 0.5f * end;
	}
	cloudDistance = min(cloudDistance, sceneDistance);
	if (CloudFogDebug.x == 1.0f)
	{
		float value = saturate(cloudDistance / 200.0f);
		return float4(value, value, value, 0.0f);
	}
	float3 cameraToCloud = direction * (cloudDistance * 100000.0f);
	float sceneDepth = length(cameraToCloud) * viewPos.z / max(length(viewPos), 0.0001f);
	if (CloudFogDebug.x == 4.0f && (((uint)(uv.x * GBuffer.ScreenSize.x / 32.0f)) & 1u) != 0u)
	{
		float3 sceneViewPos = GetViewPos(GBuffer, uv, rawDepth);
		float3 sceneWorldPos = mul(float4(sceneViewPos, 1), GBuffer.InvViewMatrix).xyz;
		sceneWorldPos = GetSceneFogWorldPosition(GBuffer, uv, rawDepth, sceneWorldPos);
		cameraToCloud = sceneWorldPos - GBuffer.ViewPos;
		sceneDepth = sceneViewPos.z;
	}
	if (length(cameraToCloud) <= ExponentialHeightFog.StartDistance)
		return CloudFogDebug.x == 2.0f ? float4(1, 1, 1, 0) : (CloudFogDebug.x == 5.0f ? float4(saturate(1.0f - cloud.a), 0, 0, 0) : (CloudFogDebug.x >= 3.0f ? float4(0, 0, 0, 0) : cloud));
	float skipDistance = 0.0f;
#if CAN_USE_COMPUTE_SHADER
	if (CloudCompositeFog.y > 0.0f)
		skipDistance = max(ExponentialHeightFog.VolumetricFogMaxDistance - 100.0f, 0.0f);
#endif
	ExponentialHeightFogData fogData = ExponentialHeightFog;
	float influence = saturate(fogData.RadialParameters.z);
	float3 atmosphereColor = 1.0f;
	if (emissionOnly)
		fogData.ApplyDirectionalInscattering = 0.0f;
	else
		atmosphereColor = ApplyAtmosphereFogColor(PlanetCloudFogAtmosphereSky, fogData, cameraToCloud);
	float4 fog = GetExponentialHeightFog(fogData, GBuffer.ViewPos + cameraToCloud, GBuffer.ViewPos, skipDistance, sceneDepth);
#if CAN_USE_COMPUTE_SHADER
	if (CloudCompositeFog.y > 0.0f)
	{
		float4 volumetricFog = SampleVolumetricFog(VolumetricFogTexture, VolumetricFog, cameraToCloud, uv, TemporalAAJitter);
		volumetricFog.rgb *= lerp(float3(1, 1, 1), atmosphereColor, influence);
		fog = CombineVolumetricFog(fog, volumetricFog);
	}
#endif
	if (CloudFogDebug.x == 2.0f)
		return float4(fog.a.xxx, 0.0f);
	if (CloudFogDebug.x == 5.0f)
	{
		float opacity = saturate(1.0f - cloud.a);
		return float4(opacity, opacity * (1.0f - fog.a), 0, 0);
	}
	if (CloudFogDebug.x >= 3.0f)
		return float4(fog.rgb, 0.0f);
	cloud.rgb = cloud.rgb * fog.a + (emissionOnly ? 0.0f : (1.0f - cloud.a) * fog.rgb);
	return cloud;
}
#else
float4 ApplyForegroundFogToClouds(float4 cloud, float2 uv, float cloudDistance, bool emissionOnly)
{
	return cloud;
}
#endif

META_PS(true, FEATURE_LEVEL_ES2)
float4 PS_PlanetCloudsComposite(Quad_VS2PS input) : SV_Target0
{
#if CAN_USE_COMPUTE_SHADER
	if (CloudFogDebug.z > 0.0f)
	{
		if (CloudFogDebug.z > 1.0f)
			return float4(1, 0, 1, 0);
		float2 diagnostic = SAMPLE_RT(PlanetCloudMetadata, input.TexCoord).xy;
		if (diagnostic.y < 0.5f)
			return float4(0, 0, 1, 0);
		if (diagnostic.x <= 0.0f)
			return float4(0, 0, 0, 0);
		float weight = CloudFogDebug.w > 0.0f ? saturate(frac(diagnostic.y) * 2.0f) : saturate(diagnostic.y - 1.0f);
		return float4(1.0f - weight, weight, 0, 0);
	}
#endif
	float4 cloud = float4(0, 0, 0, 1);
	float cloudDistance = 0.0f;
	bool needsRaymarch = false;
	if (CloudCompositeFog.w > 0.0f)
	{
		cloud = SAMPLE_RT(PlanetCloudTexture, input.TexCoord);
		cloudDistance = SAMPLE_RT(PlanetCloudMetadata, input.TexCoord).x;
		needsRaymarch = cloudDistance < 0.0f;
	}
	else
	{
		float2 size = CloudRenderSize.xy;
		float2 texel = CloudRenderSize.zw;
		float2 position = input.TexCoord * size - 0.5f;
		float2 base = floor(position);
		float2 fraction = position - base;
		float2 minimumUV = 0.5f * texel;
		float2 maximumUV = 1.0f - minimumUV;
		float2 uv00 = clamp((base + float2(0.5f, 0.5f)) * texel, minimumUV, maximumUV);
		float2 uv10 = clamp((base + float2(1.5f, 0.5f)) * texel, minimumUV, maximumUV);
		float2 uv01 = clamp((base + float2(0.5f, 1.5f)) * texel, minimumUV, maximumUV);
		float2 uv11 = clamp((base + float2(1.5f, 1.5f)) * texel, minimumUV, maximumUV);
		float depth = SAMPLE_RT_DEPTH(Depth, input.TexCoord);
		float4 weights = float4((1.0f - fraction.x) * (1.0f - fraction.y), fraction.x * (1.0f - fraction.y),
			(1.0f - fraction.x) * fraction.y, fraction.x * fraction.y);
		weights *= float4(CloudDepthMatch(depth, SAMPLE_RT_DEPTH(Depth, uv00)), CloudDepthMatch(depth, SAMPLE_RT_DEPTH(Depth, uv10)),
			CloudDepthMatch(depth, SAMPLE_RT_DEPTH(Depth, uv01)), CloudDepthMatch(depth, SAMPLE_RT_DEPTH(Depth, uv11)));
		float weightSum = dot(weights, float4(1, 1, 1, 1));
		needsRaymarch = weightSum < 0.0001f;
		if (!needsRaymarch)
		{
			float4 cloud00 = SAMPLE_RT(PlanetCloudTexture, uv00);
			float4 cloud10 = SAMPLE_RT(PlanetCloudTexture, uv10);
			float4 cloud01 = SAMPLE_RT(PlanetCloudTexture, uv01);
			float4 cloud11 = SAMPLE_RT(PlanetCloudTexture, uv11);
			cloud = (cloud00 * weights.x + cloud10 * weights.y + cloud01 * weights.z + cloud11 * weights.w) / weightSum;
#if CAN_USE_COMPUTE_SHADER
			if (CloudCompositeFog.x > 0.0f && CloudCompositeFog.z > 0.0f)
			{
				// Match the cloud-color taps and weight their distances by cloud opacity.
				float4 distances = float4(SAMPLE_RT(PlanetCloudMetadata, uv00).x, SAMPLE_RT(PlanetCloudMetadata, uv10).x,
					SAMPLE_RT(PlanetCloudMetadata, uv01).x, SAMPLE_RT(PlanetCloudMetadata, uv11).x);
				float4 distanceWeights = weights * saturate(1.0f - float4(cloud00.a, cloud10.a, cloud01.a, cloud11.a));
				distanceWeights *= float4(distances.x > 0.0f ? 1.0f : 0.0f, distances.y > 0.0f ? 1.0f : 0.0f,
					distances.z > 0.0f ? 1.0f : 0.0f, distances.w > 0.0f ? 1.0f : 0.0f);
				float distanceWeight = dot(distanceWeights, float4(1, 1, 1, 1));
				if (distanceWeight > 0.000001f)
					cloudDistance = dot(distances, distanceWeights) / distanceWeight;
			}
#endif
		}
	}
	[branch]
	if (needsRaymarch)
	{
		int maxSteps = CloudOptimizations.z > 0.5f ? 8 : (int)CloudQuality.x;
		cloud = RaymarchPlanetClouds(input, 0.5f, maxSteps, false, cloudDistance);
	}
	cloud = ApplyForegroundFogToClouds(cloud, input.TexCoord, cloudDistance, false);
	BRANCH
	if (CloudLightning.z > 0.0f && CloudLightning.x < 0.32f && CloudFogDebug.x == 0.0f && CloudFogDebug.z == 0.0f)
	{
		float lightningDistance;
		float4 lightning = RaymarchPlanetClouds(input, 0.5f, (int)CloudQuality.x, true, lightningDistance);
		if (lightningDistance > 0.0f)
			cloud.rgb += ApplyForegroundFogToClouds(float4(lightning.rgb, 0.0f), input.TexCoord, lightningDistance, true).rgb;
	}
	return cloud;
}
