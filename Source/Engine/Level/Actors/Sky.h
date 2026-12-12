// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "../Actor.h"
#include "Engine/Core/Math/Int2.h"
#include "Engine/Content/AssetReference.h"
#include "Engine/Content/Assets/Shader.h"
#include "Engine/Content/Assets/CubeTexture.h"
#include "Engine/Content/Assets/MaterialBase.h"
#include "Engine/Scripting/ScriptingObjectReference.h"
#include "Engine/Renderer/Config.h"
#include "Engine/Renderer/DrawCall.h"

class GPUPipelineState;
class GPUTexture;

/// <summary>
/// Sky actor renders atmosphere around the scene with fog and sky.
/// </summary>
API_CLASS(Attributes="ActorContextMenu(\"New/Visuals/Sky/Sky\"), ActorToolbox(\"Visuals\")")
class FLAXENGINE_API Sky : public Actor, public IAtmosphericFogRenderer, public ISkyRenderer
{
    DECLARE_SCENE_OBJECT(Sky);
private:
    AssetReference<Shader> _shader;
    GPUPipelineState* _psSky = nullptr;
    int32 _sceneRenderingKey = -1;

public:
    ~Sky();

public:
    /// <summary>
    /// Directional light that is used to simulate the sun.
    /// </summary>
    API_FIELD(Attributes="EditorOrder(10), EditorDisplay(\"Sky\")")
    ScriptingObjectReference<DirectionalLight> SunLight;

    /// <summary>
    /// The sun disc scale.
    /// </summary>
    API_FIELD(Attributes="EditorOrder(20), EditorDisplay(\"Sky\"), Limit(0, 100, 0.01f)")
    float SunDiscScale = 2.0f;

    /// <summary>
    /// The sun power.
    /// </summary>
    API_FIELD(Attributes="EditorOrder(30), EditorDisplay(\"Sky\"), Limit(0, 1000, 0.01f)")
    float SunPower = 8.0f;

    /// <summary>
    /// Controls how much sky will contribute indirect lighting. When set to 0, there is no GI from the sky. The default value is 1.
    /// </summary>
    API_FIELD(Attributes="EditorOrder(40), Limit(0, 100, 0.1f), EditorDisplay(\"Sky\")")
    float IndirectLightingIntensity = 1.0f;

private:
#if COMPILE_WITH_DEV_ENV
    void OnShaderReloading(Asset* obj)
    {
        _psSky = nullptr;
    }
#endif
    void InitConfig(ShaderAtmosphericFogData& config) const;

public:
    // [Actor]
#if USE_EDITOR
    BoundingBox GetEditorBoundingBox() const override
    {
        const Vector3 size(50);
        return BoundingBox(_transform.Translation - size, _transform.Translation + size);
    }
#endif
    void Draw(RenderContextBatch& renderContextBatch) override;
    void Serialize(SerializeStream& stream, const void* otherObj) override;
    void Deserialize(DeserializeStream& stream, ISerializeModifier* modifier) override;
    bool HasContentLoaded() const override;
    bool IntersectsItself(const Ray& ray, Real& distance, Vector3& normal) override;

    // [IAtmosphericFogRenderer]
    void DrawFog(GPUContext* context, RenderContext& renderContext, GPUTextureView* output) override;

    // [ISkyRenderer]
    bool IsDynamicSky() const override;
    float GetIndirectLightingIntensity() const override;
    void ApplySky(GPUContext* context, RenderContext& renderContext, const Matrix& world) override;

protected:
    // [Actor]
    void EndPlay() override;
    void OnEnable() override;
    void OnDisable() override;
    void OnTransformChanged() override;
};

/// <summary>Procedural noise pattern used to shape planetary volumetric clouds.</summary>
API_ENUM() enum class PlanetCloudNoiseType
{
    Value,
    Perlin,
};

/// <summary>Temporary diagnostic visualization of cloud distance and foreground fog.</summary>
API_ENUM() enum class PlanetCloudFogDebugMode
{
    None,
    Distance,
    Transmittance,
    FogColor,
    CompareFogColor,
    FogFactors,
};

/// <summary>
/// Raymarched clouds in a spherical layer around a planet. An active planet sky supplies the center, radius, and sun.
/// Clouds are composited against opaque scene depth and are not included in sky captures. Optional experimental shadows affect deferred-lit opaque receivers below the layer.
/// </summary>
API_CLASS(Attributes="ActorContextMenu(\"New/Visuals/Sky/Planet Volumetric Clouds\"), ActorToolbox(\"Visuals\")")
class FLAXENGINE_API PlanetVolumetricClouds : public Actor, public IAtmosphericFogRenderer
{
    DECLARE_SCENE_OBJECT(PlanetVolumetricClouds);
private:
    AssetReference<Shader> _shader;
    GPUPipelineState* _pipeline = nullptr;
    GPUPipelineState* _raymarchPipeline = nullptr;
    GPUPipelineState* _temporalRaymarchPipeline = nullptr;
    GPUPipelineState* _temporalResolvePipeline = nullptr;
    GPUPipelineState* _temporalUpscalePipeline = nullptr;
    GPUPipelineState* _kuwaharaPipeline = nullptr;
    GPUTexture* _cloudDetailTexture = nullptr;
    GPUTexture* _cloudShapeNoiseTexture = nullptr;
    bool _temporalUnavailable = false;
    bool _temporalUpscaleUnavailable = false;
    bool _cloudShadowMapUnavailable = false;
    int32 _cloudShadowMapFailedResolution = 0;
    bool _cloudDetailUnavailable = false;
    bool _cloudShapeNoiseUnavailable = false;
    bool _cloudOccupancyUnavailable = false;
    bool _cloudOccupancyHierarchyUnavailable = false;
    bool _cloudOccupancyPerlinNotice = false;
    bool _integratedFogUnavailable = false;
    bool _kuwaharaUnavailable = false;
    uint32 _temporalVersion = 0;
    int32 _sceneRenderingKey = -1;

public:
    ~PlanetVolumetricClouds();

    /// <summary>Planet radius in world units when no planet atmosphere is active. The actor position is the planet center.</summary>
    API_FIELD(Attributes="EditorOrder(10), DefaultValue(60000000.0f), Limit(1), EditorDisplay(\"Cloud Layer\")")
    float PlanetRadius = 60000000.0f;

    /// <summary>Height of the bottom of the cloud layer above the planet surface, in world units.</summary>
    API_FIELD(Attributes="EditorOrder(20), DefaultValue(200000.0f), Limit(0), EditorDisplay(\"Cloud Layer\")")
    float CloudBaseHeight = 200000.0f;

    /// <summary>Thickness of the cloud layer in world units.</summary>
    API_FIELD(Attributes="EditorOrder(30), DefaultValue(300000.0f), Limit(1), EditorDisplay(\"Cloud Layer\")")
    float CloudThickness = 300000.0f;

    /// <summary>Fraction of cloud thickness over which density fades in above the base. Larger values soften the lower boundary.</summary>
    API_FIELD(Attributes="EditorOrder(40), DefaultValue(0.15f), Limit(0.01f, 1.0f, 0.01f), EditorDisplay(\"Cloud Layer\")")
    float CloudBaseFalloff = 0.15f;

    /// <summary>Fraction of cloud thickness over which density fades out below the top. Larger values soften the upper boundary.</summary>
    API_FIELD(Attributes="EditorOrder(50), DefaultValue(0.3f), Limit(0.01f, 1.0f, 0.01f), EditorDisplay(\"Cloud Layer\")")
    float CloudTopFalloff = 0.3f;

    /// <summary>Reduces coverage near the top and base to break up flat-looking boundaries. Zero preserves the original cloud shape; larger values thin the layer edges.</summary>
    API_FIELD(Attributes="EditorOrder(60), DefaultValue(0.0f), Limit(0, 1, 0.01f), EditorDisplay(\"Cloud Layer\")")
    float CloudBoundaryErosion = 0.0f;

    /// <summary>Cloud coverage from clear to overcast.</summary>
    API_FIELD(Attributes="EditorOrder(70), DefaultValue(0.55f), Limit(0, 1, 0.01f), EditorDisplay(\"Cloud Layer\")")
    float Coverage = 0.55f;

    /// <summary>Cloud extinction per kilometer.</summary>
    API_FIELD(Attributes="EditorOrder(80), DefaultValue(1.0f), Limit(0), EditorDisplay(\"Cloud Layer\")")
    float Density = 1.0f;

    /// <summary>Size of cloud formations in world units.</summary>
    API_FIELD(Attributes="EditorOrder(110), DefaultValue(800000.0f), Limit(1), EditorDisplay(\"Cloud Shape\")")
    float CloudScale = 800000.0f;

    /// <summary>Noise pattern used for cloud shape.</summary>
    API_FIELD(Attributes="EditorOrder(120), EditorDisplay(\"Cloud Shape\")")
    PlanetCloudNoiseType NoiseType = PlanetCloudNoiseType::Value;

    /// <summary>Number of procedural cloud noise octaves, from one to twelve. Fewer octaves reduce detail and sampling cost; omitted octaves use their midpoint to reduce coverage shifts. Coarse shadow and fog settings may use fewer detail octaves.</summary>
    API_FIELD(Attributes="EditorOrder(130), DefaultValue(4), Limit(1, 12), EditorDisplay(\"Cloud Shape\")")
    int32 NoiseOctaves = 4;

    /// <summary>Frequency multiplier for successive cloud noise octaves from the third onward. Lower values keep extra detail larger; higher values make it finer.</summary>
    API_FIELD(Attributes="EditorOrder(140), DefaultValue(2.0f), Limit(1.0f, 4.0f, 0.01f), EditorDisplay(\"Cloud Shape\")")
    float NoiseLacunarity = 2.0f;

    /// <summary>Amplitude multiplier for successive cloud noise octaves from the third onward. Higher values make detail more prominent and may change coverage or increase aliasing.</summary>
    API_FIELD(Attributes="EditorOrder(150), DefaultValue(0.5f), Limit(0.0f, 1.0f, 0.01f), EditorDisplay(\"Cloud Shape\")")
    float NoiseGain = 0.5f;

    /// <summary>Use a reusable 64-cubed 3D noise volume for the cloud raymarch, self-shadows, and cloud shadow map. Changes cloud shapes and introduces repetition; volumetric fog density remains procedural. Requires shader model 5 and 3D texture compute support.</summary>
    API_FIELD(Attributes="EditorOrder(910), DefaultValue(false), EditorDisplay(\"Cloud Performance\")")
    bool CacheCloudShapeNoise = false;

    /// <summary>Build a conservative 32-cubed camera-local occupancy volume spanning eight cloud scales to skip known-empty regions in the view and self-shadow raymarches. Rebuilt per view for animation; samples outside it use normal density evaluation. Procedural Perlin requires the shape noise cache for skipping. Adds a compute pass and may be slower in dense clouds.</summary>
    API_FIELD(Attributes="EditorOrder(920), DefaultValue(false), EditorDisplay(\"Cloud Performance\")")
    bool CloudEmptySpaceSkipping = false;

    /// <summary>Build a conservative hierarchy over the occupancy volume to skip larger empty regions in the view raymarch. Requires Cloud Empty Space Skipping; adds compute passes and temporary GPU memory and can be slower in dense clouds. Disable to compare with the single-level cache.</summary>
    API_FIELD(Attributes="EditorOrder(930), DefaultValue(true), EditorDisplay(\"Cloud Performance\")")
    bool CloudHierarchicalSkipping = true;

    /// <summary>Apply generated, mipmapped cellular erosion to visible cloud density. Fine detail is filtered by ray step and pixel footprint; cloud shadow maps and volumetric fog remain coarse. Requires 3D texture support.</summary>
    API_FIELD(Attributes="EditorOrder(210), DefaultValue(false), EditorDisplay(\"Cloud Detail\")")
    bool FineCloudDetail = false;

    /// <summary>Strength of fine cloud erosion. Higher values remove more density near cloud edges.</summary>
    API_FIELD(Attributes="EditorOrder(220), DefaultValue(0.35f), Limit(0, 1, 0.01f), EditorDisplay(\"Cloud Detail\")")
    float FineCloudDetailStrength = 0.35f;

    /// <summary>Approximate size of a cellular detail feature in world units.</summary>
    API_FIELD(Attributes="EditorOrder(230), DefaultValue(100000.0f), Limit(100, 100000000), EditorDisplay(\"Cloud Detail\")")
    float FineCloudDetailScale = 100000.0f;

    /// <summary>Direction clouds drift across the planet. A zero vector disables wind motion.</summary>
    API_FIELD(Attributes="EditorOrder(310), EditorDisplay(\"Cloud Animation\")")
    Vector3 CloudWindDirection = Vector3::Forward;

    /// <summary>Cloud drift speed in world units per second. Zero pauses cloud animation.</summary>
    API_FIELD(Attributes="EditorOrder(320), Limit(0), EditorDisplay(\"Cloud Animation\")")
    float CloudAnimationSpeed = 1000.0f;

    /// <summary>How strongly the noise samples move independently, causing cloud formations to evolve instead of only drifting.</summary>
    API_FIELD(Attributes="EditorOrder(330), Limit(0, 1, 0.01f), EditorDisplay(\"Cloud Animation\")")
    float CloudEvolution = 0.5f;

    /// <summary>Cloud tint.</summary>
    API_FIELD(Attributes="EditorOrder(410), DefaultValue(typeof(Color), \"1,1,1,1\"), EditorDisplay(\"Cloud Lighting\")")
    Color CloudColor = Color::White;

    /// <summary>Fallback sun when no planet atmosphere is active.</summary>
    API_FIELD(Attributes="EditorOrder(420), EditorDisplay(\"Cloud Lighting\")")
    ScriptingObjectReference<DirectionalLight> SunLight;

    /// <summary>Strength of the active planet atmosphere's color influence on cloud lighting. In physical lighting mode, zero removes atmospheric color but keeps sunlight attenuation.</summary>
    API_FIELD(Attributes="EditorOrder(430), DefaultValue(0.5f), Limit(0, 1, 0.01f), EditorDisplay(\"Cloud Lighting\")")
    float AtmosphereColorInfluence = 0.5f;

    /// <summary>Strength of the captured planet atmosphere's brightness contribution to cloud lighting. Zero disables it.</summary>
    API_FIELD(Attributes="EditorOrder(440), DefaultValue(1.0f), Limit(0), EditorDisplay(\"Cloud Lighting\")")
    float AtmosphereBrightnessInfluence = 1.0f;

    /// <summary>Overall cloud lighting brightness multiplier. Does not change cloud opacity.</summary>
    API_FIELD(Attributes="EditorOrder(450), DefaultValue(1.0f), Limit(0), EditorDisplay(\"Cloud Lighting\")")
    float CloudBrightness = 1.0f;

    /// <summary>Cloud emission at night, faded out as the sun rises. Tinted by Cloud Color and scaled by Cloud Brightness; zero disables it.</summary>
    API_FIELD(Attributes="EditorOrder(460), DefaultValue(0.05f), Limit(0), EditorDisplay(\"Cloud Lighting\")")
    float NightEmission = 0.05f;

    /// <summary>Enable procedural branched in-cloud lightning and localized flashes near the view. Lightning affects cloud rendering only, not scene lighting, shadows, or audio. Lightning is rendered separately from temporal accumulation and Kuwahara filtering, with an additional full-resolution raymarch during flashes.</summary>
    API_FIELD(Attributes="EditorOrder(10), DefaultValue(false), EditorDisplay(\"Thunderstorms\")")
    bool Thunderstorms = false;

    /// <summary>Attempted lightning strikes per minute near the view. Strikes in clear areas are suppressed; zero disables lightning.</summary>
    API_FIELD(Attributes="EditorOrder(20), DefaultValue(10.0f), Limit(0, 60, 0.1f), EditorDisplay(\"Thunderstorms\")")
    float LightningFrequency = 10.0f;

    /// <summary>Brightness of lightning bolts and the surrounding cloud flash. Zero disables lightning.</summary>
    API_FIELD(Attributes="EditorOrder(30), DefaultValue(5.0f), Limit(0, 100, 0.1f), EditorDisplay(\"Thunderstorms\")")
    float LightningIntensity = 5.0f;

    /// <summary>Tint of lightning bolts and illuminated clouds.</summary>
    API_FIELD(Attributes="EditorOrder(40), DefaultValue(typeof(Color), \"1,1,1,1\"), EditorDisplay(\"Thunderstorms\")")
    Color LightningColor = Color::White;

    /// <summary>Number of raymarch samples per cloud layer segment. Lower values improve performance but can miss detail.</summary>
    API_FIELD(Attributes="EditorOrder(710), DefaultValue(48), Limit(1, 128), EditorDisplay(\"Cloud Quality\")")
    int32 RaymarchSteps = 48;

    /// <summary>Concentrate raymarch samples near the camera on long rays starting inside the cloud layer. Uses the same step budget, so distant portions receive fewer samples.</summary>
    API_FIELD(Attributes="EditorOrder(730), DefaultValue(false), EditorDisplay(\"Cloud Quality\")")
    bool AdaptiveCloudSteps = false;

    /// <summary>Number of consecutive lit cloud samples that share a shadow sample. One evaluates every sample.</summary>
    API_FIELD(Attributes="EditorOrder(510), DefaultValue(1), Limit(1, 16), EditorDisplay(\"Cloud Shadows\")")
    int32 ShadowSampleFrequency = 1;

    /// <summary>Maximum distance in world units over which a self-shadow result can be reused, including across empty samples. Zero disables distance-based reuse. When enabled, this distance overrides Shadow Sample Frequency; larger values reduce shadow raymarches but may smear lighting across cloud features.</summary>
    API_FIELD(Attributes="EditorOrder(520), DefaultValue(0.0f), Limit(0), EditorDisplay(\"Cloud Shadows\")")
    float CloudSelfShadowReuseDistance = 0.0f;

    /// <summary>Maximum shadow-ray samples per cloud-layer segment for physical lighting and low-angle legacy lighting. Longer rays use more samples up to this limit; increasing it reduces grazing-angle artifacts at additional GPU cost.</summary>
    API_FIELD(Attributes="EditorOrder(530), DefaultValue(48), Limit(4, 64), EditorDisplay(\"Cloud Shadows\")")
    int32 ShadowRaymarchSteps = 48;

    /// <summary>Maximum cloud-shadow integration distance along the sun ray, in world units. Shadowing fades over the final 20% of this distance. The model and fog shadow map measures from the cloud base. Zero disables the limit. Does not limit planet or atmosphere shadowing.</summary>
    API_FIELD(Attributes="EditorOrder(540), DefaultValue(0.0f), Limit(0), EditorDisplay(\"Cloud Shadows\")")
    float ShadowMaxDistance = 0.0f;

    /// <summary>Strength of the additional cloud density in volumetric fog. Zero disables the contribution; the cloud raymarch remains unchanged.</summary>
    API_FIELD(Attributes="EditorOrder(610), DefaultValue(1.0f), Limit(0), EditorDisplay(\"Cloud Fog\")")
    float VolumetricFogContribution = 1.0f;

    /// <summary>Experimentally integrate radial exponential fog and clouds along the same ray. Requires shader model 5, an active radial fog without volumetric fog or a fog cutoff, and adds GPU cost. Unsupported configurations use the existing foreground-fog composite.</summary>
    API_FIELD(Attributes="EditorOrder(620), DefaultValue(false), EditorDisplay(\"Cloud Fog\")")
    bool IntegrateRadialFog = false;

    /// <summary>Cloud raymarch resolution as a fraction of each view dimension. 0.25 is quarter, 0.5 is half, and 1 is full resolution. Changes apply at runtime.</summary>
    API_FIELD(Attributes="EditorOrder(720), DefaultValue(0.5f), Limit(0.25f, 1.0f, 0.01f), EditorDisplay(\"Cloud Quality\")")
    float RenderResolutionScale = 0.5f;

    /// <summary>Accumulate jittered cloud samples across frames on supported GPUs, including across large-world origin shifts. Allows fewer raymarch steps at the cost of history memory and possible ghosting. Foreground geometry and single-frame views use the non-temporal path.</summary>
    API_FIELD(Attributes="EditorOrder(810), DefaultValue(false), EditorDisplay(\"Cloud Temporal\")")
    bool TemporalAccumulation = false;

    /// <summary>Reconstruct clouds into a full-view temporal history from jittered lower-resolution raymarches. Requires Temporal Accumulation, uses more history memory, and may ghost during rapid cloud changes. Foreground geometry and single-frame views do not accumulate history.</summary>
    API_FIELD(Attributes="EditorOrder(820), DefaultValue(false), EditorDisplay(\"Cloud Temporal\")")
    bool TemporalUpscaling = false;

    /// <summary>Fraction of the previous cloud image retained when temporal accumulation is enabled. Higher values smooth more but respond more slowly to changes.</summary>
    API_FIELD(Attributes="EditorOrder(830), DefaultValue(0.85f), Limit(0, 0.95f, 0.01f), EditorDisplay(\"Cloud Temporal\")")
    float TemporalHistoryWeight = 0.85f;

    /// <summary>Use a per-pixel scrambled low-discrepancy jitter sequence for temporal cloud accumulation instead of independent frame hashes. Requires Temporal Accumulation.</summary>
    API_FIELD(Attributes="EditorOrder(840), DefaultValue(false), EditorDisplay(\"Cloud Temporal\")")
    bool LowDiscrepancyCloudJitter = false;

    /// <summary>Alternate two per-pixel raymarch offsets separated by half a step on consecutive frames. Reconstructs some empty background samples using nearby cloud distances and validated history; adds a metadata target when temporal upscaling is off. Uses accumulated history rather than an exact two-frame average, and takes precedence over Low Discrepancy Cloud Jitter. Requires Temporal Accumulation and can flicker or ghost.</summary>
    API_FIELD(Attributes="EditorOrder(850), DefaultValue(false), EditorDisplay(\"Cloud Temporal\")")
    bool TemporalCloudInterlacing = false;

    /// <summary>Spatially filter temporal cloud samples using cloud distance and opacity to reduce raymarch grain. Requires Temporal Accumulation; adds texture samples and may soften detail. Foreground geometry is not filtered.</summary>
    API_FIELD(Attributes="EditorOrder(860), DefaultValue(false), EditorDisplay(\"Cloud Temporal\")")
    bool TemporalCloudDenoising = false;

    /// <summary>Use more tolerant temporal history and neighborhood clamping when the camera is inside the cloud layer. Requires Temporal Accumulation and can increase ghosting.</summary>
    API_FIELD(Attributes="EditorOrder(870), DefaultValue(false), EditorDisplay(\"Cloud Temporal\")")
    bool InsideCloudTemporalStabilization = false;

    /// <summary>Temporally stabilize borderline cloud-history distance matches to reduce flickering rejection. Requires Temporal Accumulation, adds a metadata target when temporal upscaling is off, and can increase ghosting.</summary>
    API_FIELD(Attributes="EditorOrder(880), DefaultValue(false), EditorDisplay(\"Cloud Temporal\")")
    bool TemporalHistoryStabilization = false;

    /// <summary>Maximum distance mismatch for stabilized history, as a multiple of the normal history distance tolerance. Larger values reduce rejection but can increase ghosting. Inside-cloud stabilization may extend the range further.</summary>
    API_FIELD(Attributes="EditorOrder(890), DefaultValue(3.0f), Limit(1.01f, 10.0f, 0.1f), EditorDisplay(\"Cloud Temporal\")")
    float TemporalHistoryStabilizationTolerance = 3.0f;

    /// <summary>Ease borderline temporal history rejection and retain a small contribution from nearby rejected cloud samples. Zero preserves existing rejection. Higher values can reduce flickering but may introduce ghosting; invalid reprojections and foreground pixels remain rejected. Requires Temporal Accumulation.</summary>
    API_FIELD(Attributes="EditorOrder(900), DefaultValue(0.0f), Limit(0, 1, 0.01f), EditorDisplay(\"Cloud Temporal\")")
    float TemporalHistoryRejectionEasing = 0.0f;

    /// <summary>Apply a depth-aware Kuwahara filter to the cloud layer after temporal accumulation and before scene composition. Adds a render pass and may soften cloud detail. Depth-edge fallback pixels and cloud debug views bypass the filter. Requires shader model 5.</summary>
    API_FIELD(Attributes="EditorOrder(1010), DefaultValue(false), EditorDisplay(\"Cloud Stylization\")")
    bool CloudKuwahara = false;

    /// <summary>Filter radius in cloud-buffer pixels. Larger values increase the painterly effect and GPU cost.</summary>
    API_FIELD(Attributes="EditorOrder(1020), DefaultValue(2), Limit(1, 4), EditorDisplay(\"Cloud Stylization\")")
    int32 CloudKuwaharaRadius = 2;

    /// <summary>Blend between unfiltered and Kuwahara-filtered cloud color and opacity.</summary>
    API_FIELD(Attributes="EditorOrder(1030), DefaultValue(1.0f), Limit(0, 1, 0.01f), EditorDisplay(\"Cloud Stylization\")")
    float CloudKuwaharaStrength = 1.0f;

    /// <summary>Filter procedural noise octaves according to ray-step and pixel footprint in the main cloud raymarch. Reduces undersampling at the cost of fine detail; shadow and fog density are unchanged.</summary>
    API_FIELD(Attributes="EditorOrder(740), DefaultValue(false), EditorDisplay(\"Cloud Quality\")")
    bool FilterCloudNoiseFootprint = false;

    /// <summary>Fade fine procedural cloud detail with distance to reduce aliasing and rendering cost.</summary>
    API_FIELD(Attributes="EditorOrder(750), DefaultValue(true), EditorDisplay(\"Cloud Quality\")")
    bool FadeDistantCloudDetail = true;

    /// <summary>Use coarser procedural density for cloud self-shadow samples. Can soften shadows but reduces rendering cost.</summary>
    API_FIELD(Attributes="EditorOrder(550), DefaultValue(true), EditorDisplay(\"Cloud Shadows\")")
    bool CoarseCloudSelfShadows = true;

    /// <summary>Use coarser procedural cloud density in volumetric fog. Does not change the main cloud raymarch.</summary>
    API_FIELD(Attributes="EditorOrder(630), DefaultValue(true), EditorDisplay(\"Cloud Fog\")")
    bool CoarseCloudFogDensity = true;

    /// <summary>Limit depth-edge fallback raymarches to eight samples per cloud segment. Can introduce artifacts around foreground geometry.</summary>
    API_FIELD(Attributes="EditorOrder(760), DefaultValue(true), EditorDisplay(\"Cloud Quality\")")
    bool LimitCloudDepthEdgeSteps = true;

    /// <summary>Legacy combined optimization control. Reading returns true only when all four optimizations are enabled; setting changes all four.</summary>
    API_PROPERTY(Attributes="HideInEditor, NoSerialize") bool GetOptimizeCloudRendering() const
    {
        return FadeDistantCloudDetail && CoarseCloudSelfShadows && CoarseCloudFogDensity && LimitCloudDepthEdgeSteps;
    }

    /// <summary>Sets all four legacy cloud optimizations.</summary>
    API_PROPERTY() void SetOptimizeCloudRendering(bool value)
    {
        FadeDistantCloudDetail = value;
        CoarseCloudSelfShadows = value;
        CoarseCloudFogDensity = value;
        LimitCloudDepthEdgeSteps = value;
    }

    /// <summary>Use approximate physical cloud lighting with atmospheric sun attenuation, sky fill, and optional multiple scattering. Costs more than legacy lighting and may require retuning Cloud Brightness and Night Emission.</summary>
    API_FIELD(Attributes="EditorOrder(470), DefaultValue(false), EditorDisplay(\"Cloud Lighting\")")
    bool PhysicalLighting = false;

    /// <summary>Strength of approximate multiple-scattered sunlight in physical lighting mode. Brightens sunlit clouds and softens self-shadowing; zero restores single-scattering lighting. Does not change cloud shadows cast on the scene.</summary>
    API_FIELD(Attributes="EditorOrder(480), DefaultValue(1.0f), Limit(0, 2, 0.01f), EditorDisplay(\"Cloud Lighting\")")
    float MultipleScatteringStrength = 1.0f;

    /// <summary>Experimental cloud shadows on deferred-lit opaque receivers and matching directional fog lighting below the cloud layer. Generates a low-resolution camera-local map with up to 16 cloud samples per segment. Coverage, detail, and performance are limited. Requires compute support. Forward-lit materials are not affected.</summary>
    API_FIELD(Attributes="EditorOrder(560), DefaultValue(false), EditorDisplay(\"Cloud Shadows\")")
    bool CastCloudShadows = false;

    /// <summary>Width and height in pixels of the cloud shadow map. Larger maps improve spatial detail but increase memory and update cost.</summary>
    API_FIELD(Attributes="EditorOrder(570), DefaultValue(256), Limit(64, 2048), EditorDisplay(\"Cloud Shadows\")")
    int32 CloudShadowMapResolution = 256;

    /// <summary>Raymarch one quarter of the shadow-map tiles every other frame and blend each update over two frames. Requires two extra shadow maps; animated shadows can lag, ghost, or show tile boundaries. Camera cuts, large moves, and relevant setting changes force a full update.</summary>
    API_FIELD(Attributes="EditorOrder(580), DefaultValue(false), EditorDisplay(\"Cloud Shadows\")")
    bool TemporalCloudShadowUpdates = false;

    /// <summary>Temporary cloud fog diagnostic. Distance maps black to zero and white to 200 kilometers; transmittance maps black to fully fogged and white to clear. Fog Color shows foreground fog radiance over clouds. Compare Fog Color alternates foreground and background scene fog radiance in 32-pixel vertical stripes over clouds. Fog Factors shows cloud opacity in red and its foreground fog opacity in green, weighted by cloud opacity; bright red is opaque cloud with little foreground fog, yellow is opaque cloud with dense foreground fog, and black is transparent cloud. Magenta means no cloud distance. Post-processing can alter the displayed colors. Requires shader model 5. This setting is not saved.</summary>
    API_FIELD(Attributes="EditorOrder(1110), NoSerialize, EditorDisplay(\"Cloud Debug\")")
    PlanetCloudFogDebugMode FogDebug = PlanetCloudFogDebugMode::None;

    /// <summary>Show the temporal blend weight after history rejection but before neighborhood clamping: red means rejected, green means retained, black means no cloud sample, and blue means foreground geometry. Magenta means temporal history is unavailable. Requires shader model 5. Post-processing may alter the colors. This temporary diagnostic is not saved.</summary>
    API_FIELD(Attributes="EditorOrder(1120), NoSerialize, EditorDisplay(\"Cloud Debug\")")
    bool TemporalHistoryDebug = false;

    /// <summary>Calculates the cloud raymarch target dimensions for the given view size.</summary>
    Int2 GetCloudRenderSize(int32 width, int32 height) const;

    /// <summary>Gets the noise octave count clamped to the supported range.</summary>
    int32 GetNoiseOctaveCount() const;

    /// <summary>Gets the clamped noise count and cloud height profile for rendering.</summary>
    Float4 GetCloudNoiseOptions() const;

    /// <summary>Gets the clamped cloud noise lacunarity and gain for rendering.</summary>
    Float4 GetCloudNoiseFractal() const;

    /// <summary>Gets the clamped temporal history stabilization tolerance multiplier.</summary>
    float GetTemporalHistoryStabilizationTolerance() const;

    /// <summary>Gets the cloud shadow-map resolution clamped to the supported range.</summary>
    int32 GetCloudShadowMapResolution() const;

private:
    bool EnsureCloudDetailTexture(GPUContext* context);
    bool EnsureCloudShapeNoiseTexture(GPUContext* context);
#if COMPILE_WITH_DEV_ENV
    void OnShaderReloading(Asset* obj);
#endif
public:
#if USE_EDITOR
    BoundingBox GetEditorBoundingBox() const override
    {
        const Vector3 size(50);
        return BoundingBox(_transform.Translation - size, _transform.Translation + size);
    }
#endif
    void Draw(RenderContextBatch& renderContextBatch) override;
    void Serialize(SerializeStream& stream, const void* otherObj) override;
    void Deserialize(DeserializeStream& stream, ISerializeModifier* modifier) override;
    bool HasContentLoaded() const override;
    bool IntersectsItself(const Ray& ray, Real& distance, Vector3& normal) override;
    void DrawFog(GPUContext* context, RenderContext& renderContext, GPUTextureView* output) override;
    void RenderCloudShadowMap(GPUContext* context, RenderContext& renderContext);

protected:
    void EndPlay() override;
    void OnEnable() override;
    void OnDisable() override;
    void OnTransformChanged() override;
};

/// <summary>
/// A planet-centered sky with Rayleigh scattering and sun-driven color controls.
/// </summary>
API_CLASS(Attributes="ActorContextMenu(\"New/Visuals/Sky/Planet Sky Atmosphere\"), ActorToolbox(\"Visuals\")")
class FLAXENGINE_API PlanetSkyAtmosphere : public Actor, public ISkyRenderer
{
    DECLARE_SCENE_OBJECT(PlanetSkyAtmosphere);
private:
    AssetReference<Shader> _shader;
    GPUPipelineState* _psSky = nullptr;
    GPUTexture* _sunDiskTexture = nullptr;
    bool _sunDiskMaterialReady = false;
    int32 _sceneRenderingKey = -1;

public:
    ~PlanetSkyAtmosphere();

    /// <summary>The directional light used as the sun.</summary>
    API_FIELD(Attributes="EditorOrder(10), EditorDisplay(\"Atmosphere\")")
    ScriptingObjectReference<DirectionalLight> SunLight;

    /// <summary>Planet radius in world units. The actor position is the planet center.</summary>
    API_FIELD(Attributes="EditorOrder(20), DefaultValue(60000000.0f), Limit(1), EditorDisplay(\"Atmosphere\")")
    float PlanetRadius = 60000000.0f;

    /// <summary>Atmosphere thickness in world units.</summary>
    API_FIELD(Attributes="EditorOrder(30), DefaultValue(6000000.0f), Limit(1), EditorDisplay(\"Atmosphere\")")
    float AtmosphereHeight = 6000000.0f;

    /// <summary>Rayleigh density scale height in world units.</summary>
    API_FIELD(Attributes="EditorOrder(40), DefaultValue(800000.0f), Limit(1), EditorDisplay(\"Atmosphere\")")
    float RayleighScaleHeight = 800000.0f;

    /// <summary>Rayleigh scattering coefficients per kilometer.</summary>
    API_FIELD(Attributes="EditorOrder(50), EditorDisplay(\"Atmosphere\")")
    Float3 RayleighScattering = Float3(0.0058f, 0.0135f, 0.0331f);

    /// <summary>Scales the strength of the scattering coefficients.</summary>
    API_FIELD(Attributes="EditorOrder(60), DefaultValue(1.0f), Limit(0), EditorDisplay(\"Atmosphere\")")
    float ScatteringStrength = 1.0f;

    /// <summary>Scales the sun's contribution to the atmosphere.</summary>
    API_FIELD(Attributes="EditorOrder(70), DefaultValue(20.0f), Limit(0), EditorDisplay(\"Atmosphere\")")
    float SunIntensity = 20.0f;

    /// <summary>Overall tint applied to scattered light.</summary>
    API_FIELD(Attributes="EditorOrder(80), DefaultValue(typeof(Color), \"1,1,1,1\"), EditorDisplay(\"Artistic Controls\")")
    Color ScatteringTint = Color::White;

    /// <summary>Color added to the atmosphere in daylight.</summary>
    API_FIELD(Attributes="EditorOrder(90), DefaultValue(typeof(Color), \"0,0,0,1\"), EditorDisplay(\"Artistic Controls\")")
    Color DayColorOffset = Color::Black;

    /// <summary>Color added near sunrise and sunset.</summary>
    API_FIELD(Attributes="EditorOrder(100), DefaultValue(typeof(Color), \"0.03,0.01,0.002,1\"), EditorDisplay(\"Artistic Controls\")")
    Color DuskColorOffset = Color(0.03f, 0.01f, 0.002f);

    /// <summary>Color added when the sun is below the horizon.</summary>
    API_FIELD(Attributes="EditorOrder(110), DefaultValue(typeof(Color), \"0.001,0.002,0.006,1\"), EditorDisplay(\"Artistic Controls\")")
    Color NightColorOffset = Color(0.001f, 0.002f, 0.006f);

    /// <summary>Width of the dusk transition in sun elevation sine units.</summary>
    API_FIELD(Attributes="EditorOrder(120), DefaultValue(0.15f), Limit(0.001f, 1.0f), EditorDisplay(\"Artistic Controls\")")
    float DuskTransitionWidth = 0.15f;

    /// <summary>Scales the sky contribution to indirect lighting.</summary>
    API_FIELD(Attributes="EditorOrder(130), DefaultValue(1.0f), Limit(0), EditorDisplay(\"Atmosphere\")")
    float IndirectLightingIntensity = 1.0f;

    /// <summary>Optional space background, attenuated by the atmosphere and occluded by the planet.</summary>
    API_FIELD(Attributes="EditorOrder(140), DefaultValue(null), EditorDisplay(\"Skybox\")")
    AssetReference<CubeTexture> SkyboxTexture;

    /// <summary>Tint applied to the space background.</summary>
    API_FIELD(Attributes="EditorOrder(150), DefaultValue(typeof(Color), \"1,1,1,1\"), EditorDisplay(\"Skybox\")")
    Color SkyboxTint = Color::White;

    /// <summary>Space background exposure in stops.</summary>
    API_FIELD(Attributes="EditorOrder(160), DefaultValue(0.0f), Limit(-100, 100, 0.01f), EditorDisplay(\"Skybox\")")
    float SkyboxExposure = 0.0f;

    /// <summary>Rotation of the space background around the world Y axis, in degrees.</summary>
    API_FIELD(Attributes="EditorOrder(170), DefaultValue(0.0f), EditorDisplay(\"Skybox\")")
    float SkyboxRotation = 0.0f;

    /// <summary>Apparent angular diameter of the sun disk, in degrees. Set to zero to hide the disk.</summary>
    API_FIELD(Attributes="EditorOrder(180), DefaultValue(0.5332f), Limit(0, 90, 0.001f), EditorDisplay(\"Sun Disk\"), ValueCategory(Utils.ValueCategory.Angle)")
    float SunDiskDiameter = 0.5332f;

    /// <summary>Brightness of the sun disk before atmospheric attenuation.</summary>
    API_FIELD(Attributes="EditorOrder(190), DefaultValue(10.0f), Limit(0), EditorDisplay(\"Sun Disk\")")
    float SunDiskIntensity = 10.0f;

    /// <summary>Optional post-process material drawn across the disk. Emissive and opacity modulate its color; the output is automatically masked to the circular disk. Scene color input is unavailable.</summary>
    API_FIELD(Attributes="EditorOrder(200), DefaultValue(null), EditorDisplay(\"Sun Disk\")")
    AssetReference<MaterialBase> SunDiskMaterial;

    /// <summary>Intensity of the procedural sun-disk flare relative to the disk. Set to zero to disable it.</summary>
    API_FIELD(Attributes="EditorOrder(210), DefaultValue(0.0f), Limit(0, 100, 0.01f), EditorDisplay(\"Sun Flare\")")
    float SunFlareIntensity = 0.0f;

    /// <summary>Angular radius of the flare in degrees.</summary>
    API_FIELD(Attributes="EditorOrder(220), DefaultValue(5.0f), Limit(0.01f, 60.0f, 0.1f), EditorDisplay(\"Sun Flare\"), ValueCategory(Utils.ValueCategory.Angle)")
    float SunFlareRadius = 5.0f;

    /// <summary>Angular radius in degrees where the flare begins to taper. Clamped below the outer flare radius.</summary>
    API_FIELD(Attributes="EditorOrder(225), DefaultValue(0.0f), Limit(0, 60.0f, 0.1f), EditorDisplay(\"Sun Flare\"), ValueCategory(Utils.ValueCategory.Angle)")
    float SunFlareInnerRadius = 0.0f;

    /// <summary>Strength of the radial starburst relative to the circular halo.</summary>
    API_FIELD(Attributes="EditorOrder(230), DefaultValue(1.0f), Limit(0, 10.0f, 0.01f), EditorDisplay(\"Sun Flare\")")
    float SunFlareStarIntensity = 1.0f;

    /// <summary>Number of equally spaced flare rays.</summary>
    API_FIELD(Attributes="EditorOrder(240), DefaultValue(6), Limit(2, 16, 1), EditorDisplay(\"Sun Flare\")")
    int32 SunFlareRays = 6;

    /// <summary>Rotation of the flare rays around the sun direction in degrees, relative to the selected alignment.</summary>
    API_FIELD(Attributes="EditorOrder(250), DefaultValue(0.0f), Limit(-180, 180, 1), EditorDisplay(\"Sun Flare\"), ValueCategory(Utils.ValueCategory.Angle)")
    float SunFlareRotation = 0.0f;

    /// <summary>Aligns the flare rays and glint with the camera. Disable to align them with world up.</summary>
    API_FIELD(Attributes="EditorOrder(255), DefaultValue(true), EditorDisplay(\"Sun Flare\")")
    bool SunFlareCameraAligned = true;

    /// <summary>Tint of the flare, multiplied by the sun color.</summary>
    API_FIELD(Attributes="EditorOrder(260), DefaultValue(typeof(Color), \"1,1,1,1\"), EditorDisplay(\"Sun Flare\")")
    Color SunFlareColor = Color::White;

    /// <summary>Variation in brightness and width between starburst rays. Zero keeps the rays uniform.</summary>
    API_FIELD(Attributes="EditorOrder(270), DefaultValue(0.0f), Limit(0, 1, 0.01f), EditorDisplay(\"Sun Flare\")")
    float SunFlareRayVariation = 0.0f;

    /// <summary>Strength of the procedural breakup across the starburst rays, in the selected flare alignment.</summary>
    API_FIELD(Attributes="EditorOrder(280), DefaultValue(0.0f), Limit(0, 1, 0.01f), EditorDisplay(\"Sun Flare\")")
    float SunFlareRayBreakup = 0.0f;

    /// <summary>Intensity of the horizontal glint relative to the flare halo.</summary>
    API_FIELD(Attributes="EditorOrder(290), DefaultValue(0.0f), Limit(0, 10, 0.01f), EditorDisplay(\"Sun Flare\")")
    float SunFlareGlintIntensity = 0.0f;

    /// <summary>Angular half-width of the horizontal glint in degrees.</summary>
    API_FIELD(Attributes="EditorOrder(300), DefaultValue(0.05f), Limit(0.001f, 10.0f, 0.01f), EditorDisplay(\"Sun Flare\"), ValueCategory(Utils.ValueCategory.Angle)")
    float SunFlareGlintWidth = 0.05f;

private:
#if COMPILE_WITH_DEV_ENV
    void OnShaderReloading(Asset* obj);
#endif
    void ApplySkyInternal(GPUContext* context, RenderContext& renderContext, const Matrix& world, bool includeSkybox);
public:
#if USE_EDITOR
    BoundingBox GetEditorBoundingBox() const override
    {
        const Vector3 size(50);
        return BoundingBox(_transform.Translation - size, _transform.Translation + size);
    }
#endif
    void Draw(RenderContextBatch& renderContextBatch) override;
    void Serialize(SerializeStream& stream, const void* otherObj) override;
    void Deserialize(DeserializeStream& stream, ISerializeModifier* modifier) override;
    bool HasContentLoaded() const override;
    bool IntersectsItself(const Ray& ray, Real& distance, Vector3& normal) override;
    bool IsDynamicSky() const override;
    float GetIndirectLightingIntensity() const override;
    void PrepareSky(GPUContext* context, RenderContext& renderContext) override;
    void ApplySky(GPUContext* context, RenderContext& renderContext, const Matrix& world) override;
    void ApplyAtmosphereOnly(GPUContext* context, RenderContext& renderContext, const Matrix& world);

protected:
    void EndPlay() override;
    void OnEnable() override;
    void OnDisable() override;
    void OnTransformChanged() override;
};
