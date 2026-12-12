// Copyright (c) Wojciech Figat. All rights reserved.

#include "Sky.h"
#include "DirectionalLight.h"
#include "ExponentialHeightFog.h"
#include "Engine/Core/Math/Color.h"
#include "Engine/Core/Math/Mathd.h"
#include "Engine/Content/Content.h"
#include "Engine/Renderer/RenderList.h"
#include "Engine/Renderer/Renderer.h"
#include "Engine/Renderer/GBufferPass.h"
#include "Engine/Renderer/Lighting/AtmospherePreCompute.h"
#include "Engine/Renderer/Lighting/FogShaderData.h"
#include "Engine/Renderer/Lighting/PlanetCloudDetailNoise.h"
#include "Engine/Renderer/Lighting/PlanetCloudShadowMap.h"
#include "Engine/Renderer/Lighting/PlanetCloudTemporal.h"
#include "Engine/Graphics/RenderBuffers.h"
#include "Engine/Graphics/RenderView.h"
#include "Engine/Graphics/RenderContext.h"
#include "Engine/Graphics/RenderTask.h"
#include "Engine/Graphics/RenderTargetPool.h"
#include "Engine/Graphics/GPUContext.h"
#include "Engine/Graphics/GPUDevice.h"
#include "Engine/Graphics/Shaders/GPUConstantBuffer.h"
#include "Engine/Graphics/Shaders/GPUShader.h"
#include "Engine/Serialization/Serialization.h"
#include "Engine/Engine/Engine.h"
#include "Engine/Engine/Time.h"
#include "Engine/Level/Scene/SceneRendering.h"
#if USE_EDITOR
#include "Engine/Renderer/Lightmaps.h"
#endif

GPU_CB_STRUCT(Data {
    Matrix WorldViewProjection;
    Matrix InvViewProjection;
    Float3 ViewOffset;
    float NoiseScale;
    ShaderGBufferData GBuffer;
    ShaderAtmosphericFogData Fog;
    });

Sky::Sky(const SpawnParams& params)
    : Actor(params)
{
    _drawNoCulling = 1;
    _drawCategory = SceneRendering::PreRender;

    // Load shader
    _shader = Content::LoadAsyncInternal<Shader>(TEXT("Shaders/Lighting/Sky"));
    if (_shader == nullptr)
    {
        LOG(Fatal, "Cannot load sky shader.");
        return;
    }
#if COMPILE_WITH_DEV_ENV
    _shader.Get()->Reloading.Bind<Sky, &Sky::OnShaderReloading>(this);
#endif
}

Sky::~Sky()
{
    SAFE_DELETE_GPU_RESOURCE(_psSky);
}

void Sky::InitConfig(ShaderAtmosphericFogData& config) const
{
    config.AtmosphericFogDensityScale = 1.0f;
    config.AtmosphericFogSunDiscScale = SunDiscScale;
    config.AtmosphericFogDistanceScale = 1;
    config.AtmosphericFogGroundOffset = 0;

    config.AtmosphericFogAltitudeScale = 1;
    config.AtmosphericFogStartDistance = 0;
    config.AtmosphericFogPower = 1;
    config.AtmosphericFogDistanceOffset = 0;

    config.AtmosphericFogSunPower = SunPower;
    config.AtmosphericFogDensityOffset = 0.0f;
#if USE_EDITOR
    if (IsRunningRadiancePass)
    config.AtmosphericFogSunPower *= IndirectLightingIntensity;
#endif

    if (SunLight)
    {
        config.AtmosphericFogSunDirection = -SunLight->GetForward();
        config.AtmosphericFogSunColor = SunLight->Color.ToFloat3() * SunLight->Color.A;
    }
    else
    {
        config.AtmosphericFogSunDirection = Float3::UnitY;
        config.AtmosphericFogSunColor = Float3::One;
    }
}

void Sky::Draw(RenderContextBatch& renderContextBatch)
{
    const RenderContext& renderContext = renderContextBatch.GetMainContext();
    if (HasContentLoaded() && EnumHasAnyFlags(renderContext.View.Flags, ViewFlags::Sky))
    {
        // Ensure to have pipeline state cache created
        if (_psSky == nullptr)
        {
            const auto shader = _shader->GPU;

            // Create pipeline states
            if (_psSky == nullptr)
            {
                _psSky = GPUDevice::Instance->CreatePipelineState();
                auto psDesc = GPUPipelineState::Description::Default;
                psDesc.VS = shader->GetVS("VS");
                psDesc.PS = shader->GetPS("PS_Sky");
                psDesc.CullMode = CullMode::Inverted;
                psDesc.DepthWriteEnable = false;
                psDesc.DepthClipEnable = false;
                psDesc.DepthFunc = ComparisonFunc::DefaultEqual;
                if (_psSky->Init(psDesc))
                {
                    LOG(Warning, "Cannot create graphics pipeline state object for '{0}'.", ToString());
                }
            }
        }

        // Register for the sky and fog pass
        renderContext.List->Sky = this;
        //if(renderContext.View.Flags & ViewFlags::Fog) != 0)
        //renderContext.List->AtmosphericFog = this; // TODO: finish atmosphere fog
    }
}

void Sky::Serialize(SerializeStream& stream, const void* otherObj)
{
    Actor::Serialize(stream, otherObj);

    SERIALIZE_GET_OTHER_OBJ(Sky);

    SERIALIZE_MEMBER(Sun, SunLight);
    SERIALIZE(SunDiscScale);
    SERIALIZE(SunPower);
    SERIALIZE(IndirectLightingIntensity);
}

void Sky::Deserialize(DeserializeStream& stream, ISerializeModifier* modifier)
{
    Actor::Deserialize(stream, modifier);

    DESERIALIZE_MEMBER(Sun, SunLight);
    DESERIALIZE(SunDiscScale);
    DESERIALIZE(SunPower);
    DESERIALIZE(IndirectLightingIntensity);
}

bool Sky::HasContentLoaded() const
{
    return _shader && _shader->IsLoaded() && AtmospherePreCompute::GetCache(nullptr);
}

bool Sky::IntersectsItself(const Ray& ray, Real& distance, Vector3& normal)
{
    return false;
}

void Sky::DrawFog(GPUContext* context, RenderContext& renderContext, GPUTextureView* output)
{
    MISSING_CODE("sky fog");
}

bool Sky::IsDynamicSky() const
{
    return !IsStatic() || (SunLight && !SunLight->IsStatic());
}

float Sky::GetIndirectLightingIntensity() const
{
    return IndirectLightingIntensity;
}

void Sky::ApplySky(GPUContext* context, RenderContext& renderContext, const Matrix& world)
{
    // Get precomputed cache and bind it to the pipeline
    AtmosphereCache cache;
    if (!AtmospherePreCompute::GetCache(&cache))
        return;
    context->BindSR(4, cache.Transmittance);
    context->BindSR(5, cache.Irradiance);
    context->BindSR(6, cache.Inscatter->ViewVolume());

    // Setup constants data
    Matrix m;
    Data data;
    Matrix::Multiply(world, renderContext.View.ViewProjection(), m);
    Matrix::Transpose(m, data.WorldViewProjection);
    Matrix::Transpose(renderContext.View.IVP, data.InvViewProjection);
    GBufferPass::SetInputs(renderContext.View, data.GBuffer);
    data.ViewOffset = renderContext.View.Origin + GetPosition();
    data.NoiseScale = renderContext.View.IsSingleFrame ? 0.01f : 0.03f;
    InitConfig(data.Fog);
    //data.Fog.AtmosphericFogSunPower *= SunLight ? SunLight->Brightness : 1.0f;
    if (EnumHasNoneFlags(renderContext.View.Flags, ViewFlags::SpecularLight))
    {
        // Hide sun disc if specular light is disabled
        data.Fog.AtmosphericFogSunDiscScale = 0;
    }

    // Bind pipeline
    auto cb = _shader->GPU->GetCB(0);
    context->UpdateCB(cb, &data);
    context->BindCB(0, cb);
    context->SetState(_psSky);
}

void Sky::EndPlay()
{
    SAFE_DELETE_GPU_RESOURCE(_psSky);

    Actor::EndPlay();
}

void Sky::OnEnable()
{
    GetSceneRendering()->AddActor(this, _sceneRenderingKey);
#if USE_EDITOR
    GetSceneRendering()->AddViewportIcon(this);
#endif

    Actor::OnEnable();
}

void Sky::OnDisable()
{
#if USE_EDITOR
    GetSceneRendering()->RemoveViewportIcon(this);
#endif
    GetSceneRendering()->RemoveActor(this, _sceneRenderingKey);

    Actor::OnDisable();
}

void Sky::OnTransformChanged()
{
    Actor::OnTransformChanged();

    _box = BoundingBox(_transform.Translation);
    _sphere = BoundingSphere(_transform.Translation, 0.0f);
}

GPU_CB_STRUCT(PlanetSkyData {
    Float4 CameraFromCenter;
    Float4 Geometry;
    Float4 Scattering;
    Float4 SunDirection;
    Float4 SunColor;
    Float4 Tint;
    Float4 DayOffset;
    Float4 DuskOffset;
    Float4 NightOffset;
    Float4 SkyboxColor;
    Float4 SkyboxRotation;
    Float4 SunDisk;
    Float4 SunFlare;
    Float4 SunFlareColor;
    Float4 SunFlareDetail;
    Float4 SunFlareCameraUp;
    Float4 SunFlareCameraRight;
    });

PlanetSkyAtmosphere::PlanetSkyAtmosphere(const SpawnParams& params)
    : Actor(params)
{
    _drawNoCulling = 1;
    _drawCategory = SceneRendering::PreRender;
    _shader = Content::LoadAsyncInternal<Shader>(TEXT("Shaders/Lighting/Sky"));
#if COMPILE_WITH_DEV_ENV
    if (_shader)
        _shader.Get()->Reloading.Bind<PlanetSkyAtmosphere, &PlanetSkyAtmosphere::OnShaderReloading>(this);
#endif
}

PlanetSkyAtmosphere::~PlanetSkyAtmosphere()
{
    SAFE_DELETE_GPU_RESOURCE(_psSky);
    RenderTargetPool::Release(_sunDiskTexture);
}

#if COMPILE_WITH_DEV_ENV
void PlanetSkyAtmosphere::OnShaderReloading(Asset* obj)
{
    SAFE_DELETE_GPU_RESOURCE(_psSky);
}
#endif

void PlanetSkyAtmosphere::Draw(RenderContextBatch& renderContextBatch)
{
    const RenderContext& renderContext = renderContextBatch.GetMainContext();
    // Keep rendering the atmosphere while an optional background is loading.
    if (!_shader || !_shader->IsLoaded() || !EnumHasAnyFlags(renderContext.View.Flags, ViewFlags::Sky))
        return;
    if (!_psSky)
    {
        auto desc = GPUPipelineState::Description::Default;
        desc.VS = _shader->GPU->GetVS("VS");
        desc.PS = _shader->GPU->GetPS("PS_PlanetSky");
        desc.CullMode = CullMode::Inverted;
        desc.DepthWriteEnable = false;
        desc.DepthClipEnable = false;
        desc.DepthFunc = ComparisonFunc::DefaultEqual;
        _psSky = GPUDevice::Instance->CreatePipelineState();
        if (_psSky->Init(desc))
        {
            LOG(Warning, "Cannot create graphics pipeline state object for '{0}'.", ToString());
            SAFE_DELETE_GPU_RESOURCE(_psSky);
            return;
        }
    }
    renderContext.List->Sky = this;
}

void PlanetSkyAtmosphere::Serialize(SerializeStream& stream, const void* otherObj)
{
    Actor::Serialize(stream, otherObj);
    SERIALIZE_GET_OTHER_OBJ(PlanetSkyAtmosphere);
    SERIALIZE(SunLight);
    SERIALIZE(PlanetRadius);
    SERIALIZE(AtmosphereHeight);
    SERIALIZE(RayleighScaleHeight);
    SERIALIZE(RayleighScattering);
    SERIALIZE(ScatteringStrength);
    SERIALIZE(SunIntensity);
    SERIALIZE(ScatteringTint);
    SERIALIZE(DayColorOffset);
    SERIALIZE(DuskColorOffset);
    SERIALIZE(NightColorOffset);
    SERIALIZE(DuskTransitionWidth);
    SERIALIZE(IndirectLightingIntensity);
    SERIALIZE(SkyboxTexture);
    SERIALIZE(SkyboxTint);
    SERIALIZE(SkyboxExposure);
    SERIALIZE(SkyboxRotation);
    SERIALIZE(SunDiskDiameter);
    SERIALIZE(SunDiskIntensity);
    SERIALIZE(SunDiskMaterial);
    SERIALIZE(SunFlareIntensity);
    SERIALIZE(SunFlareRadius);
    SERIALIZE(SunFlareInnerRadius);
    SERIALIZE(SunFlareStarIntensity);
    SERIALIZE(SunFlareRays);
    SERIALIZE(SunFlareRotation);
    SERIALIZE(SunFlareCameraAligned);
    SERIALIZE(SunFlareColor);
    SERIALIZE(SunFlareRayVariation);
    SERIALIZE(SunFlareRayBreakup);
    SERIALIZE(SunFlareGlintIntensity);
    SERIALIZE(SunFlareGlintWidth);
}

void PlanetSkyAtmosphere::Deserialize(DeserializeStream& stream, ISerializeModifier* modifier)
{
    Actor::Deserialize(stream, modifier);
    DESERIALIZE(SunLight);
    DESERIALIZE(PlanetRadius);
    DESERIALIZE(AtmosphereHeight);
    DESERIALIZE(RayleighScaleHeight);
    DESERIALIZE(RayleighScattering);
    DESERIALIZE(ScatteringStrength);
    DESERIALIZE(SunIntensity);
    DESERIALIZE(ScatteringTint);
    DESERIALIZE(DayColorOffset);
    DESERIALIZE(DuskColorOffset);
    DESERIALIZE(NightColorOffset);
    DESERIALIZE(DuskTransitionWidth);
    DESERIALIZE(IndirectLightingIntensity);
    DESERIALIZE(SkyboxTexture);
    DESERIALIZE(SkyboxTint);
    DESERIALIZE(SkyboxExposure);
    DESERIALIZE(SkyboxRotation);
    DESERIALIZE(SunDiskDiameter);
    DESERIALIZE(SunDiskIntensity);
    DESERIALIZE(SunDiskMaterial);
    DESERIALIZE(SunFlareIntensity);
    DESERIALIZE(SunFlareRadius);
    DESERIALIZE(SunFlareInnerRadius);
    DESERIALIZE(SunFlareStarIntensity);
    DESERIALIZE(SunFlareRays);
    DESERIALIZE(SunFlareRotation);
    DESERIALIZE(SunFlareCameraAligned);
    DESERIALIZE(SunFlareColor);
    DESERIALIZE(SunFlareRayVariation);
    DESERIALIZE(SunFlareRayBreakup);
    DESERIALIZE(SunFlareGlintIntensity);
    DESERIALIZE(SunFlareGlintWidth);
}

bool PlanetSkyAtmosphere::HasContentLoaded() const
{
    return _shader && _shader->IsLoaded() && (!SkyboxTexture || SkyboxTexture->IsLoaded());
}

bool PlanetSkyAtmosphere::IntersectsItself(const Ray& ray, Real& distance, Vector3& normal)
{
    return false;
}

bool PlanetSkyAtmosphere::IsDynamicSky() const
{
    return !IsStatic() || (SunLight && !SunLight->IsStatic()) || SunDiskMaterial;
}

float PlanetSkyAtmosphere::GetIndirectLightingIntensity() const
{
    return IndirectLightingIntensity;
}

void PlanetSkyAtmosphere::PrepareSky(GPUContext* context, RenderContext& renderContext)
{
    _sunDiskMaterialReady = false;
    if (!SunDiskMaterial || !SunDiskMaterial->IsLoaded() || !SunDiskMaterial->IsReady() || !SunDiskMaterial->IsPostFx() ||
        SunDiskDiameter <= 0.0f || SunDiskIntensity <= 0.0f || EnumHasNoneFlags(renderContext.View.Flags, ViewFlags::SpecularLight))
        return;

    constexpr int32 resolution = 256;
    if (!_sunDiskTexture)
    {
        _sunDiskTexture = RenderTargetPool::Get(GPUTextureDescription::New2D(resolution, resolution, PixelFormat::R16G16B16A16_Float));
        if (!_sunDiskTexture)
            return;
        RENDER_TARGET_POOL_SET_NAME(_sunDiskTexture, "PlanetSky.SunDisk");
    }

    context->ResetSR();
    context->Clear(_sunDiskTexture->View(), Color::Transparent);
    context->SetViewportAndScissors(resolution, resolution);
    RenderContext materialContext = renderContext;
    materialContext.View.ScreenSize = Float4((float)resolution, (float)resolution, 1.0f / resolution, 1.0f / resolution);
    Renderer::DrawPostFxMaterial(context, materialContext, SunDiskMaterial.Get(), _sunDiskTexture, nullptr);
    context->ResetSR();
    _sunDiskMaterialReady = true;
}

void PlanetSkyAtmosphere::ApplySky(GPUContext* context, RenderContext& renderContext, const Matrix& world)
{
    ApplySkyInternal(context, renderContext, world, true);
}

void PlanetSkyAtmosphere::ApplyAtmosphereOnly(GPUContext* context, RenderContext& renderContext, const Matrix& world)
{
    ApplySkyInternal(context, renderContext, world, false);
}

void PlanetSkyAtmosphere::ApplySkyInternal(GPUContext* context, RenderContext& renderContext, const Matrix& world, bool includeSkybox)
{
    Data data{};
    Matrix matrix;
    Matrix::Multiply(world, renderContext.View.ViewProjection(), matrix);
    Matrix::Transpose(matrix, data.WorldViewProjection);
    Matrix::Transpose(renderContext.View.IVP, data.InvViewProjection);
    GBufferPass::SetInputs(renderContext.View, data.GBuffer);
    data.NoiseScale = renderContext.View.IsSingleFrame ? 0.01f : 0.03f;

    const Vector3 cameraFromCenter = renderContext.View.Origin + Vector3(renderContext.View.Position) - GetPosition();
    const float radius = Math::Max(PlanetRadius, 1.0f);
    PlanetSkyData planet;
    planet.CameraFromCenter = Float4((Float3)(cameraFromCenter * 0.00001), (float)((cameraFromCenter.Length() - radius) * 0.00001));
    planet.Geometry = Float4(radius * 0.00001f, Math::Max(AtmosphereHeight, 1.0f) * 0.00001f, Math::Max(RayleighScaleHeight, 1.0f) * 0.00001f, Math::Max(SunIntensity, 0.0f));
#if USE_EDITOR
    if (IsRunningRadiancePass)
        planet.Geometry.W *= IndirectLightingIntensity;
#endif
    planet.Scattering = Float4(RayleighScattering * Math::Max(ScatteringStrength, 0.0f), Math::Clamp(DuskTransitionWidth, 0.001f, 1.0f));
    planet.SunDirection = Float4(SunLight ? -SunLight->GetForward() : Float3::UnitY, 0.0f);
    planet.SunColor = Float4(SunLight ? SunLight->Color.ToFloat3() * SunLight->Color.A : Float3::One, 0.0f);
    planet.Tint = Float4(ScatteringTint.ToFloat3() * ScatteringTint.A, 0.0f);
    planet.DayOffset = Float4(DayColorOffset.ToFloat3() * DayColorOffset.A, 0.0f);
    planet.DuskOffset = Float4(DuskColorOffset.ToFloat3() * DuskColorOffset.A, 0.0f);
    planet.NightOffset = Float4(NightColorOffset.ToFloat3() * NightColorOffset.A, 0.0f);

    GPUTexture* skybox = nullptr;
    if (includeSkybox && SkyboxTexture && SkyboxTexture->IsLoaded())
    {
        SkyboxTexture->SetStreamingVisible();
        GPUTexture* texture = SkyboxTexture->GetTexture();
        if (texture && texture->ResidentMipLevels() > 0)
            skybox = texture;
    }
    planet.SkyboxColor = Float4(SkyboxTint.ToFloat3() * (SkyboxTint.A * Math::Exp2(SkyboxExposure)), skybox ? 1.0f : 0.0f);
    const float skyboxAngle = SkyboxRotation * DegreesToRadians;
    planet.SkyboxRotation = Float4(Math::Cos(skyboxAngle), Math::Sin(skyboxAngle), 0.0f, 0.0f);
    float diskIntensity = includeSkybox && EnumHasAnyFlags(renderContext.View.Flags, ViewFlags::SpecularLight) ? Math::Max(SunDiskIntensity, 0.0f) : 0.0f;
#if USE_EDITOR
    if (IsRunningRadiancePass)
        diskIntensity *= IndirectLightingIntensity;
#endif
    const float diskRadius = Math::Sin(Math::Clamp(SunDiskDiameter, 0.0f, 90.0f) * DegreesToRadians * 0.5f);
    const float flareRadius = Math::Max(Math::Sin(Math::Clamp(SunFlareRadius, 0.01f, 60.0f) * DegreesToRadians), diskRadius + 0.000001f);
    const float flareInnerRadius = Math::Min(Math::Sin(Math::Clamp(SunFlareInnerRadius, 0.0f, 60.0f) * DegreesToRadians), flareRadius - 0.000001f);
    planet.SunDisk = Float4(diskRadius, diskIntensity, flareInnerRadius, _sunDiskMaterialReady ? 1.0f : 0.0f);
    planet.SunFlare = Float4(flareRadius,
                            Math::Max(SunFlareIntensity, 0.0f), Math::Max(SunFlareStarIntensity, 0.0f),
                            (float)Math::Clamp(SunFlareRays, 2, 16));
    planet.SunFlareColor = Float4(SunFlareColor.ToFloat3() * SunFlareColor.A, SunFlareRotation * DegreesToRadians);
    planet.SunFlareDetail = Float4(Math::Clamp(SunFlareRayVariation, 0.0f, 1.0f), Math::Clamp(SunFlareRayBreakup, 0.0f, 1.0f),
                                  Math::Max(SunFlareGlintIntensity, 0.0f), Math::Sin(Math::Clamp(SunFlareGlintWidth, 0.001f, 10.0f) * DegreesToRadians));
    planet.SunFlareCameraUp = Float4(renderContext.View.IV.GetUp(), SunFlareCameraAligned ? 1.0f : 0.0f);
    planet.SunFlareCameraRight = Float4(renderContext.View.IV.GetRight(), 0.0f);

    auto cb = _shader->GPU->GetCB(0);
    context->UpdateCB(cb, &data);
    context->BindCB(0, cb);
    cb = _shader->GPU->GetCB(1);
    context->UpdateCB(cb, &planet);
    context->BindCB(1, cb);
    context->BindSR(7, skybox);
    context->BindSR(8, _sunDiskMaterialReady ? _sunDiskTexture : nullptr);
    context->SetState(_psSky);
}

void PlanetSkyAtmosphere::EndPlay()
{
    SAFE_DELETE_GPU_RESOURCE(_psSky);
    RenderTargetPool::Release(_sunDiskTexture);
    _sunDiskTexture = nullptr;
    _sunDiskMaterialReady = false;
    Actor::EndPlay();
}

void PlanetSkyAtmosphere::OnEnable()
{
    GetSceneRendering()->AddActor(this, _sceneRenderingKey);
#if USE_EDITOR
    GetSceneRendering()->AddViewportIcon(this);
#endif
    Actor::OnEnable();
}

void PlanetSkyAtmosphere::OnDisable()
{
#if USE_EDITOR
    GetSceneRendering()->RemoveViewportIcon(this);
#endif
    GetSceneRendering()->RemoveActor(this, _sceneRenderingKey);
    Actor::OnDisable();
}

void PlanetSkyAtmosphere::OnTransformChanged()
{
    Actor::OnTransformChanged();
    _box = BoundingBox(_transform.Translation);
    _sphere = BoundingSphere(_transform.Translation, 0.0f);
}

GPU_CB_STRUCT(PlanetCloudData {
    ShaderGBufferData GBuffer;
    Float4 CameraFromCenter;
    Float4 Geometry;
    Float4 Settings;
    Float4 SunDirection;
    Float4 SunColor;
    Float4 CloudColor;
    Float4 RenderSize;
    Float4 Quality;
    Float4 CloudAnimation;
    Float4 AtmosphereGeometry;
    Float4 AtmosphereScattering;
    Float4 ShadowSettings;
    Float4 Optimizations;
    Float4 NoiseOptions;
    Float4 NoiseFractal;
    Float4 DetailSettings;
    Float4 DetailPhase;
    Float4 Kuwahara;
    Float4 Acceleration;
    Float4 Lightning;
    Float4 LightningColor;
    });

GPU_CB_STRUCT(PlanetCloudTemporalData {
    Matrix PrevViewProjection;
    Float4 PrevCameraPosition;
    Float4 ReprojectionOffset;
    Float4 Settings;
    Float4 Upscale;
    Float4 Refinement;
    });

class PlanetCloudHistory : public RenderBuffers::CustomBuffer
{
public:
    GPUTexture* Color = nullptr;
    GPUTexture* Metadata = nullptr;
    uint32 Version = 0;
    Guid ActorId;
    Vector3 Center = Vector3::Zero;
    Vector3 Origin = Vector3::Zero;
    Float3 CameraPosition = Float3::Zero;
    Float4 Geometry;
    Float4 Settings;
    Float4 SunDirection;
    Float4 SunColor;
    Float4 CloudColor;
    Float4 Quality;
    Float4 Animation = Float4::Zero;
    Float4 AtmosphereGeometry = Float4::Zero;
    Float4 AtmosphereScattering = Float4::Zero;
    Float4 ShadowSettings = Float4::Zero;
    Float4 Optimizations = Float4::Zero;
    Float4 NoiseOptions = Float4::Zero;
    Float4 NoiseFractal = Float4::Zero;
    Float4 DetailSettings = Float4::Zero;
    Float4 Acceleration = Float4::Zero;
    ShaderExponentialHeightFogData Fog = {};
    Guid FogActorId;
    Vector3 FogCenter = Vector3::Zero;
    bool IntegratedFog = false;
    bool FogAtmosphere = false;
    bool FogCloudShadows = false;
    bool LowDiscrepancyJitter = false;
    bool Interlacing = false;
    bool Denoising = false;
    bool InsideStabilization = false;
    bool HistoryStabilization = false;
    float HistoryStabilizationTolerance = 3.0f;
    bool Upscaled = false;
    int32 SourceWidth = 0;
    int32 SourceHeight = 0;

    ~PlanetCloudHistory()
    {
        RenderTargetPool::Release(Color);
        RenderTargetPool::Release(Metadata);
    }
};

static bool MatchesIntegratedCloudFog(const ShaderExponentialHeightFogData& a, const ShaderExponentialHeightFogData& b)
{
    return a.FogInscatteringColor == b.FogInscatteringColor && a.FogMinOpacity == b.FogMinOpacity &&
        a.FogDensity == b.FogDensity && a.FogHeightFalloff == b.FogHeightFalloff &&
        a.InscatteringLightDirection == b.InscatteringLightDirection && a.ApplyDirectionalInscattering == b.ApplyDirectionalInscattering &&
        a.DirectionalInscatteringColor == b.DirectionalInscatteringColor && a.DirectionalInscatteringExponent == b.DirectionalInscatteringExponent &&
        a.FogCutoffDistance == b.FogCutoffDistance && a.DirectionalInscatteringStartDistance == b.DirectionalInscatteringStartDistance &&
        a.StartDistance == b.StartDistance && a.RadialParameters == b.RadialParameters;
}

PlanetVolumetricClouds::PlanetVolumetricClouds(const SpawnParams& params)
    : Actor(params)
{
    _drawNoCulling = 1;
    _drawCategory = SceneRendering::PreRender;
    _shader = Content::LoadAsyncInternal<Shader>(TEXT("Shaders/Lighting/Fog"));
#if COMPILE_WITH_DEV_ENV
    if (_shader)
        _shader.Get()->Reloading.Bind<PlanetVolumetricClouds, &PlanetVolumetricClouds::OnShaderReloading>(this);
#endif
}

PlanetVolumetricClouds::~PlanetVolumetricClouds()
{
    SAFE_DELETE_GPU_RESOURCE(_cloudDetailTexture);
    SAFE_DELETE_GPU_RESOURCE(_cloudShapeNoiseTexture);
    SAFE_DELETE_GPU_RESOURCE(_pipeline);
    SAFE_DELETE_GPU_RESOURCE(_raymarchPipeline);
    SAFE_DELETE_GPU_RESOURCE(_temporalRaymarchPipeline);
    SAFE_DELETE_GPU_RESOURCE(_temporalResolvePipeline);
    SAFE_DELETE_GPU_RESOURCE(_temporalUpscalePipeline);
    SAFE_DELETE_GPU_RESOURCE(_kuwaharaPipeline);
}

#if COMPILE_WITH_DEV_ENV
void PlanetVolumetricClouds::OnShaderReloading(Asset* obj)
{
    SAFE_DELETE_GPU_RESOURCE(_cloudShapeNoiseTexture);
    SAFE_DELETE_GPU_RESOURCE(_pipeline);
    SAFE_DELETE_GPU_RESOURCE(_raymarchPipeline);
    SAFE_DELETE_GPU_RESOURCE(_temporalRaymarchPipeline);
    SAFE_DELETE_GPU_RESOURCE(_temporalResolvePipeline);
    SAFE_DELETE_GPU_RESOURCE(_temporalUpscalePipeline);
    SAFE_DELETE_GPU_RESOURCE(_kuwaharaPipeline);
    _temporalUnavailable = false;
    _temporalUpscaleUnavailable = false;
    _cloudShadowMapUnavailable = false;
    _cloudShadowMapFailedResolution = 0;
    _cloudDetailUnavailable = false;
    _cloudShapeNoiseUnavailable = false;
    _cloudOccupancyUnavailable = false;
    _cloudOccupancyHierarchyUnavailable = false;
    _cloudOccupancyPerlinNotice = false;
    _integratedFogUnavailable = false;
    _kuwaharaUnavailable = false;
    _temporalVersion++;
}
#endif

void PlanetVolumetricClouds::Draw(RenderContextBatch& renderContextBatch)
{
    const RenderContext& renderContext = renderContextBatch.GetMainContext();
    if (!HasContentLoaded() || !renderContext.View.IsPerspectiveProjection() ||
        EnumHasNoneFlags(renderContext.View.Flags, ViewFlags::Sky) ||
        EnumHasNoneFlags(renderContext.View.Pass, DrawPass::GBuffer))
        return;
    if (!_pipeline)
    {
        if (!_shader->GPU->HasShader("PS_PlanetClouds") || !_shader->GPU->HasShader("PS_PlanetCloudsComposite") || !_shader->GPU->GetCB(1))
            return;
        auto desc = GPUPipelineState::Description::DefaultFullscreenTriangle;
        desc.PS = _shader->GPU->GetPS("PS_PlanetClouds");
        _raymarchPipeline = GPUDevice::Instance->CreatePipelineState();
        if (_raymarchPipeline->Init(desc))
        {
            LOG(Warning, "Cannot create graphics pipeline state object for '{0}'.", ToString());
            SAFE_DELETE_GPU_RESOURCE(_raymarchPipeline);
            return;
        }
        desc.PS = _shader->GPU->GetPS("PS_PlanetCloudsComposite");
        desc.BlendMode.BlendEnable = true;
        desc.BlendMode.SrcBlend = BlendingMode::Blend::One;
        desc.BlendMode.DestBlend = BlendingMode::Blend::SrcAlpha;
        desc.BlendMode.BlendOp = BlendingMode::Operation::Add;
        desc.BlendMode.SrcBlendAlpha = BlendingMode::Blend::One;
        desc.BlendMode.DestBlendAlpha = BlendingMode::Blend::Zero;
        desc.BlendMode.BlendOpAlpha = BlendingMode::Operation::Add;
        desc.BlendMode.RenderTargetWriteMask = BlendingMode::ColorWrite::RGB;
        _pipeline = GPUDevice::Instance->CreatePipelineState();
        if (_pipeline->Init(desc))
        {
            LOG(Warning, "Cannot create graphics pipeline state object for '{0}'.", ToString());
            SAFE_DELETE_GPU_RESOURCE(_pipeline);
            SAFE_DELETE_GPU_RESOURCE(_raymarchPipeline);
            return;
        }
    }
    const bool mayNeedFogDistance = EnumHasAnyFlags(renderContext.View.Flags, ViewFlags::Fog) &&
        GPUDevice::Instance->GetFeatureLevel() >= FeatureLevel::SM5;
    if ((TemporalAccumulation || CastCloudShadows || mayNeedFogDistance) && !_temporalRaymarchPipeline && !_temporalUnavailable)
    {
        const auto device = GPUDevice::Instance;
        const auto required = FormatSupport::Texture2D | FormatSupport::RenderTarget | FormatSupport::ShaderSample;
        if (device->GetFeatureLevel() < FeatureLevel::SM5 ||
            !EnumHasAllFlags(device->GetFormatFeatures(PixelFormat::R32G32_Float).Support, required) ||
            !_shader->GPU->HasShader("PS_PlanetCloudsTemporalRaymarch") ||
            !_shader->GPU->HasShader("PS_PlanetCloudsTemporalResolve") || !_shader->GPU->GetCB(2))
        {
            LOG(Warning, "Temporal planet clouds and cloud fog distance are not supported for '{0}'.", ToString());
            _temporalUnavailable = true;
        }
        else
        {
            auto desc = GPUPipelineState::Description::DefaultFullscreenTriangle;
            desc.PS = _shader->GPU->GetPS("PS_PlanetCloudsTemporalRaymarch");
            _temporalRaymarchPipeline = device->CreatePipelineState();
            if (!_temporalRaymarchPipeline->Init(desc))
            {
                desc.PS = _shader->GPU->GetPS("PS_PlanetCloudsTemporalResolve");
                _temporalResolvePipeline = device->CreatePipelineState();
                if (_temporalResolvePipeline->Init(desc))
                    SAFE_DELETE_GPU_RESOURCE(_temporalResolvePipeline);
            }
            if (!_temporalResolvePipeline)
            {
                LOG(Warning, "Cannot create planet cloud distance and temporal pipeline states for '{0}'.", ToString());
                SAFE_DELETE_GPU_RESOURCE(_temporalRaymarchPipeline);
                _temporalUnavailable = true;
            }
        }
    }
    if (TemporalUpscaling && _temporalRaymarchPipeline && !_temporalUpscalePipeline && !_temporalUpscaleUnavailable)
    {
        if (_shader->GPU->HasShader("PS_PlanetCloudsTemporalUpscale"))
        {
            auto desc = GPUPipelineState::Description::DefaultFullscreenTriangle;
            desc.PS = _shader->GPU->GetPS("PS_PlanetCloudsTemporalUpscale");
            _temporalUpscalePipeline = GPUDevice::Instance->CreatePipelineState();
            if (_temporalUpscalePipeline->Init(desc))
                SAFE_DELETE_GPU_RESOURCE(_temporalUpscalePipeline);
        }
        if (!_temporalUpscalePipeline)
        {
            LOG(Warning, "Cannot create temporal planet cloud upscaling pipeline for '{0}'; using low-resolution accumulation.", ToString());
            _temporalUpscaleUnavailable = true;
        }
    }
    if (!CloudKuwahara)
        _kuwaharaUnavailable = false;
    if (CloudKuwahara && !_kuwaharaPipeline && !_kuwaharaUnavailable)
    {
        const auto device = GPUDevice::Instance;
        if (device->GetFeatureLevel() >= FeatureLevel::SM5 && _shader->GPU->HasShader("PS_PlanetCloudsKuwahara"))
        {
            auto desc = GPUPipelineState::Description::DefaultFullscreenTriangle;
            desc.PS = _shader->GPU->GetPS("PS_PlanetCloudsKuwahara");
            _kuwaharaPipeline = device->CreatePipelineState();
            if (_kuwaharaPipeline->Init(desc))
                SAFE_DELETE_GPU_RESOURCE(_kuwaharaPipeline);
        }
        if (!_kuwaharaPipeline)
        {
            LOG(Warning, "Cannot create planet cloud Kuwahara filter for '{0}'; using unfiltered clouds.", ToString());
            _kuwaharaUnavailable = true;
        }
    }
    renderContext.List->PlanetClouds = this;
}

void PlanetVolumetricClouds::RenderCloudShadowMap(GPUContext* context, RenderContext& renderContext)
{
    if (!CastCloudShadows)
    {
        _cloudShadowMapUnavailable = false;
        _cloudShadowMapFailedResolution = 0;
        return;
    }
    const int32 resolution = GetCloudShadowMapResolution();
    if (_cloudShadowMapUnavailable && _cloudShadowMapFailedResolution != 0 && _cloudShadowMapFailedResolution != resolution)
    {
        _cloudShadowMapUnavailable = false;
        _cloudShadowMapFailedResolution = 0;
    }
    if (_cloudShadowMapUnavailable || !HasContentLoaded() || Coverage <= 0.0f || Density <= 0.0f)
        return;

    const auto sky = dynamic_cast<PlanetSkyAtmosphere*>(renderContext.List->Sky);
    const auto sun = sky ? sky->SunLight.Get() : SunLight.Get();
    if (!sun)
        return;
    bool sunInView = false;
    for (const auto& light : renderContext.List->DirectionalLights)
        sunInView |= light.ID == sun->GetID();
    if (!sunInView)
        return;

    const auto device = GPUDevice::Instance;
    const auto required = FormatSupport::Texture2D | FormatSupport::ShaderSample | FormatSupport::UnorderedAccessWriteOnly;
    if (device->GetFeatureLevel() < FeatureLevel::SM5 || !device->Limits.HasCompute ||
        !EnumHasAllFlags(device->GetFormatFeatures(PixelFormat::R32_Float).Support, required) ||
        !_shader->GPU->HasShader("CS_PlanetCloudShadowMap") || !_shader->GPU->GetCB(3))
    {
        LOG(Warning, "Planet cloud shadow maps are not supported for '{0}'.", ToString());
        _cloudShadowMapUnavailable = true;
        return;
    }

    const Vector3 center = sky ? sky->GetPosition() : GetPosition();
    const float radius = Math::Max(sky ? sky->PlanetRadius : PlanetRadius, 1.0f);
    const Vector3 camera = renderContext.View.Origin + Vector3(renderContext.View.Position) - center;
    const double altitude = camera.Length() - radius;
    if (altitude < 0.0)
        return;

    auto cache = renderContext.Buffers->GetCustomBuffer<PlanetCloudShadowMap>(TEXT("PlanetClouds.ShadowMap"), false);
    if (cache->Texture && (cache->Texture->Width() != resolution || cache->Texture->Height() != resolution))
    {
        RenderTargetPool::Release(cache->Texture);
        RenderTargetPool::Release(cache->Target);
        RenderTargetPool::Release(cache->Blend);
        cache->Texture = nullptr;
        cache->Target = nullptr;
        cache->Blend = nullptr;
        cache->TemporalActive = false;
        cache->TemporalUnavailable = false;
    }
    if (!cache->Texture)
    {
        const auto desc = GPUTextureDescription::New2D(resolution, resolution,
            PixelFormat::R32_Float, GPUTextureFlags::ShaderResource | GPUTextureFlags::UnorderedAccess);
        cache->Texture = RenderTargetPool::Get(desc);
        if (!cache->Texture)
        {
            LOG(Warning, "Cannot allocate {0}x{0} planet cloud shadow map for '{1}'.", resolution, ToString());
            _cloudShadowMapUnavailable = true;
            _cloudShadowMapFailedResolution = resolution;
            return;
        }
        RENDER_TARGET_POOL_SET_NAME(cache->Texture, "PlanetClouds.ShadowMap");
    }
    if (!TemporalCloudShadowUpdates)
    {
        RenderTargetPool::Release(cache->Target);
        RenderTargetPool::Release(cache->Blend);
        cache->Target = nullptr;
        cache->Blend = nullptr;
        cache->TemporalUnavailable = false;
    }
    else if (!cache->TemporalUnavailable && (!cache->Target || !cache->Blend))
    {
        const auto desc = GPUTextureDescription::New2D(resolution, resolution,
            PixelFormat::R32_Float, GPUTextureFlags::ShaderResource | GPUTextureFlags::UnorderedAccess);
        cache->Target = RenderTargetPool::Get(desc);
        cache->Blend = RenderTargetPool::Get(desc);
        if (!cache->Target || !cache->Blend)
        {
            LOG(Warning, "Cannot allocate temporal planet cloud shadow maps for '{0}'; updating shadows every frame.", ToString());
            RenderTargetPool::Release(cache->Target);
            RenderTargetPool::Release(cache->Blend);
            cache->Target = nullptr;
            cache->Blend = nullptr;
            cache->TemporalUnavailable = true;
        }
        else
        {
            RENDER_TARGET_POOL_SET_NAME(cache->Target, "PlanetClouds.ShadowTarget");
            RENDER_TARGET_POOL_SET_NAME(cache->Blend, "PlanetClouds.ShadowBlend");
        }
    }
    const bool temporalShadows = TemporalCloudShadowUpdates && !cache->TemporalUnavailable;

    const Float3 cameraKm = (Float3)(camera * 0.00001);
    Float3 up = cameraKm;
    up.Normalize();
    Float3 axisU = Float3::Cross(up, Math::Abs(up.Y) < 0.9f ? Float3::UnitY : Float3::UnitX);
    axisU.Normalize();
    const Float3 axisV = Float3::Cross(up, axisU);
    const float radiusKm = radius * 0.00001f;
    const float altitudeKm = (float)(altitude * 0.00001);
    const float baseKm = Math::Max(CloudBaseHeight, 0.0f) * 0.00001f;
    const float horizon = Math::Sqrt(altitudeKm * (2.0f * radiusKm + altitudeKm));
    const float cloudHorizon = Math::Sqrt(baseKm * (2.0f * radiusKm + baseKm));
    const float extent = 2.2f * (Math::Max(horizon, 16.0f) + cloudHorizon);
    const double texelSize = (double)extent / resolution;
    const Vector3 cameraKmPrecise = camera * 0.00001;
    const double u = Vector3::Dot(cameraKmPrecise, Vector3(axisU));
    const double v = Vector3::Dot(cameraKmPrecise, Vector3(axisV));
    const float offsetU = (float)(Math::Floor(u / texelSize) * texelSize - u);
    const float offsetV = (float)(Math::Floor(v / texelSize) * texelSize - v);
    const Float3 sunDirection = -sun->GetForward();

    PlanetCloudData data = {};
    data.CameraFromCenter = Float4(cameraKm, altitudeKm);
    data.Geometry = Float4(radiusKm, baseKm, Math::Max(CloudThickness, 1.0f) * 0.00001f, Math::Max(CloudScale, 1.0f) * 0.00001f);
    data.Settings = Float4(Math::Saturate(Coverage), Math::Max(Density, 0.0f), 0.0f, 0.0f);
    const float noiseType = (float)Math::Clamp((int32)NoiseType, (int32)PlanetCloudNoiseType::Value, (int32)PlanetCloudNoiseType::Perlin);
    data.Quality = Float4(0.0f, 0.0f, 0.0f, noiseType);
    data.NoiseOptions = GetCloudNoiseOptions();
    data.NoiseFractal = GetCloudNoiseFractal();
    if (!CacheCloudShapeNoise)
        _cloudShapeNoiseUnavailable = false;
    if (CacheCloudShapeNoise && !_cloudShapeNoiseUnavailable)
    {
        if (EnsureCloudShapeNoiseTexture(context))
            data.NoiseFractal.W = 1.0f;
        else
            _cloudShapeNoiseUnavailable = true;
    }
    const float shadowDistance = isnan(ShadowMaxDistance) ? 0.0f : Math::Max(ShadowMaxDistance, 0.0f);
    data.ShadowSettings = Float4((float)Math::Clamp(ShadowRaymarchSteps, 4, 16), shadowDistance * 0.00001f, 0.0f, 0.0f);
    Vector3 windDirection = CloudWindDirection;
    const double windLength = windDirection.Length();
    if (windLength > 0.0001)
        windDirection /= windLength;
    const float animationDistance = (float)Time::Draw.UnscaledTime.GetTotalSeconds() * Math::Max(CloudAnimationSpeed, 0.0f) / Math::Max(CloudScale, 1.0f);
    data.CloudAnimation = Float4(windDirection * animationDistance, animationDistance * Math::Saturate(CloudEvolution));
    const Float4 animationControls(windDirection, Math::Max(CloudAnimationSpeed, 0.0f));
    const float evolution = Math::Saturate(CloudEvolution);

    const Float3 previousU(cache->Data.MapU.X, cache->Data.MapU.Y, cache->Data.MapU.Z);
    const Float3 previousV(cache->Data.MapV.X, cache->Data.MapV.Y, cache->Data.MapV.Z);
    const Vector3 anchorDelta = cameraKmPrecise - cache->AnchorCameraKm;
    const float previousExtent = cache->Data.SunAndExtent.W;
    const bool reuse = temporalShadows && cache->TemporalActive &&
        cache->LastFrameUsed + 1 == Engine::FrameCount && !renderContext.Task->IsCameraCut &&
        cache->Version == _temporalVersion && cache->ActorId == GetID() && cache->SunId == sun->GetID() &&
        cache->Center == center && cache->Data.Geometry == data.Geometry && cache->Settings == data.Settings &&
        cache->Quality == data.Quality && cache->NoiseOptions == data.NoiseOptions && cache->NoiseFractal == data.NoiseFractal &&
        cache->ShadowSettings == data.ShadowSettings && cache->AnimationControls == animationControls && cache->Evolution == evolution &&
        previousExtent > 0.0f && Math::Abs(extent - previousExtent) <= previousExtent * 0.05f &&
        anchorDelta.Length() <= previousExtent * 0.1 &&
        Float3::Dot(up, Float3::Cross(previousU, previousV)) >= 0.9999f && Float3::Dot(cache->AnchorSunDirection, sunDirection) >= 0.99999f;

    cache->Data.CameraFromCenter = data.CameraFromCenter;
    cache->Data.Geometry = data.Geometry;
    if (reuse)
    {
        // Keep the map fixed in planet space while expressing its origin relative to the current camera.
        cache->Data.MapU.W = cache->AnchorOffset.X - (float)Vector3::Dot(anchorDelta, Vector3(previousU));
        cache->Data.MapV.W = cache->AnchorOffset.Y - (float)Vector3::Dot(anchorDelta, Vector3(previousV));
        cache->Data.SunAndExtent = Float4(sunDirection, previousExtent);
    }
    else
    {
        cache->Data.MapU = Float4(axisU, offsetU);
        cache->Data.MapV = Float4(axisV, offsetV);
        cache->Data.SunAndExtent = Float4(sunDirection, extent);
        cache->AnchorCameraKm = cameraKmPrecise;
        cache->AnchorOffset = Float2(offsetU, offsetV);
        cache->AnchorSunDirection = sunDirection;
        cache->NextUpdatePhase = 0;
        cache->ResolveTarget = false;
    }

    if (reuse && cache->ResolveTarget)
    {
        GPUTexture* previous = cache->Texture;
        cache->Texture = cache->Target;
        cache->Target = previous;
        cache->ResolveTarget = false;
    }
    else
    {
        context->ResetRenderTarget();
        context->ResetSR();
        if (reuse)
            data.RenderSize = Float4((float)cache->NextUpdatePhase, 1.0f, 0.0f, 0.0f);
        auto cloudCB = _shader->GPU->GetCB(1);
        auto shadowCB = _shader->GPU->GetCB(3);
        context->UpdateCB(cloudCB, &data);
        context->UpdateCB(shadowCB, &cache->Data);
        context->BindCB(1, cloudCB);
        context->BindCB(3, shadowCB);
        if (data.NoiseFractal.W > 0.0f)
            context->BindSR(12, _cloudShapeNoiseTexture->ViewVolume());
        if (reuse)
        {
            context->BindSR(17, cache->Texture->View());
            context->BindUA(1, cache->Target->View());
            context->BindUA(2, cache->Blend->View());
        }
        else
            context->BindUA(2, cache->Texture->View());
        const int32 groups = Math::DivideAndRoundUp(resolution, 8);
        context->Dispatch(_shader->GPU->GetCS("CS_PlanetCloudShadowMap"), groups, groups, 1);
        context->ResetUA();
        context->ResetSR();
        if (reuse)
        {
            GPUTexture* previous = cache->Texture;
            cache->Texture = cache->Blend;
            cache->Blend = previous;
            cache->NextUpdatePhase = (cache->NextUpdatePhase + 1) % 4;
            cache->ResolveTarget = true;
        }
    }
    cache->SunId = sun->GetID();
    cache->ActorId = GetID();
    cache->Center = center;
    cache->Settings = data.Settings;
    cache->Quality = data.Quality;
    cache->NoiseOptions = data.NoiseOptions;
    cache->NoiseFractal = data.NoiseFractal;
    cache->ShadowSettings = data.ShadowSettings;
    cache->AnimationControls = animationControls;
    cache->Evolution = evolution;
    cache->Version = _temporalVersion;
    cache->TemporalActive = temporalShadows;
    cache->LastFrameUsed = Engine::FrameCount;
}

void PlanetVolumetricClouds::Serialize(SerializeStream& stream, const void* otherObj)
{
    Actor::Serialize(stream, otherObj);
    SERIALIZE_GET_OTHER_OBJ(PlanetVolumetricClouds);
    SERIALIZE(PlanetRadius);
    SERIALIZE(CloudBaseHeight);
    SERIALIZE(CloudThickness);
    SERIALIZE(CloudBaseFalloff);
    SERIALIZE(CloudTopFalloff);
    SERIALIZE(CloudBoundaryErosion);
    SERIALIZE(Coverage);
    SERIALIZE(Density);
    SERIALIZE(CloudScale);
    SERIALIZE(NoiseType);
    SERIALIZE(NoiseOctaves);
    SERIALIZE(NoiseLacunarity);
    SERIALIZE(NoiseGain);
    SERIALIZE(CacheCloudShapeNoise);
    SERIALIZE(CloudEmptySpaceSkipping);
    SERIALIZE(CloudHierarchicalSkipping);
    SERIALIZE(FineCloudDetail);
    SERIALIZE(FineCloudDetailStrength);
    SERIALIZE(FineCloudDetailScale);
    SERIALIZE(CloudWindDirection);
    SERIALIZE(CloudAnimationSpeed);
    SERIALIZE(CloudEvolution);
    SERIALIZE(CloudColor);
    SERIALIZE(SunLight);
    SERIALIZE(AtmosphereColorInfluence);
    SERIALIZE(AtmosphereBrightnessInfluence);
    SERIALIZE(CloudBrightness);
    SERIALIZE(NightEmission);
    SERIALIZE(Thunderstorms);
    SERIALIZE(LightningFrequency);
    SERIALIZE(LightningIntensity);
    SERIALIZE(LightningColor);
    SERIALIZE(RaymarchSteps);
    SERIALIZE(AdaptiveCloudSteps);
    SERIALIZE(ShadowSampleFrequency);
    SERIALIZE(CloudSelfShadowReuseDistance);
    SERIALIZE(ShadowRaymarchSteps);
    SERIALIZE(ShadowMaxDistance);
    SERIALIZE(VolumetricFogContribution);
    SERIALIZE(IntegrateRadialFog);
    SERIALIZE(RenderResolutionScale);
    SERIALIZE(TemporalAccumulation);
    SERIALIZE(TemporalUpscaling);
    SERIALIZE(TemporalHistoryWeight);
    SERIALIZE(LowDiscrepancyCloudJitter);
    SERIALIZE(TemporalCloudInterlacing);
    SERIALIZE(TemporalCloudDenoising);
    SERIALIZE(InsideCloudTemporalStabilization);
    SERIALIZE(TemporalHistoryStabilization);
    SERIALIZE(TemporalHistoryStabilizationTolerance);
    SERIALIZE(TemporalHistoryRejectionEasing);
    SERIALIZE(CloudKuwahara);
    SERIALIZE(CloudKuwaharaRadius);
    SERIALIZE(CloudKuwaharaStrength);
    SERIALIZE(FilterCloudNoiseFootprint);
    SERIALIZE(FadeDistantCloudDetail);
    SERIALIZE(CoarseCloudSelfShadows);
    SERIALIZE(CoarseCloudFogDensity);
    SERIALIZE(LimitCloudDepthEdgeSteps);
    SERIALIZE(PhysicalLighting);
    SERIALIZE(MultipleScatteringStrength);
    SERIALIZE(CastCloudShadows);
    SERIALIZE(CloudShadowMapResolution);
    SERIALIZE(TemporalCloudShadowUpdates);
}

void PlanetVolumetricClouds::Deserialize(DeserializeStream& stream, ISerializeModifier* modifier)
{
    Actor::Deserialize(stream, modifier);
    DESERIALIZE(PlanetRadius);
    DESERIALIZE(CloudBaseHeight);
    DESERIALIZE(CloudThickness);
    DESERIALIZE(CloudBaseFalloff);
    DESERIALIZE(CloudTopFalloff);
    DESERIALIZE(CloudBoundaryErosion);
    DESERIALIZE(Coverage);
    DESERIALIZE(Density);
    DESERIALIZE(CloudScale);
    DESERIALIZE(NoiseType);
    DESERIALIZE(NoiseOctaves);
    DESERIALIZE(NoiseLacunarity);
    DESERIALIZE(NoiseGain);
    DESERIALIZE(CacheCloudShapeNoise);
    DESERIALIZE(CloudEmptySpaceSkipping);
    DESERIALIZE(CloudHierarchicalSkipping);
    DESERIALIZE(FineCloudDetail);
    DESERIALIZE(FineCloudDetailStrength);
    DESERIALIZE(FineCloudDetailScale);
    DESERIALIZE(CloudWindDirection);
    DESERIALIZE(CloudAnimationSpeed);
    DESERIALIZE(CloudEvolution);
    DESERIALIZE(CloudColor);
    DESERIALIZE(SunLight);
    DESERIALIZE(AtmosphereColorInfluence);
    DESERIALIZE(AtmosphereBrightnessInfluence);
    DESERIALIZE(CloudBrightness);
    DESERIALIZE(NightEmission);
    DESERIALIZE(Thunderstorms);
    DESERIALIZE(LightningFrequency);
    DESERIALIZE(LightningIntensity);
    DESERIALIZE(LightningColor);
    DESERIALIZE(RaymarchSteps);
    DESERIALIZE(AdaptiveCloudSteps);
    DESERIALIZE(ShadowSampleFrequency);
    DESERIALIZE(CloudSelfShadowReuseDistance);
    DESERIALIZE(ShadowRaymarchSteps);
    DESERIALIZE(ShadowMaxDistance);
    DESERIALIZE(VolumetricFogContribution);
    DESERIALIZE(IntegrateRadialFog);
    DESERIALIZE(RenderResolutionScale);
    DESERIALIZE(TemporalAccumulation);
    DESERIALIZE(TemporalUpscaling);
    DESERIALIZE(TemporalHistoryWeight);
    DESERIALIZE(LowDiscrepancyCloudJitter);
    DESERIALIZE(TemporalCloudInterlacing);
    DESERIALIZE(TemporalCloudDenoising);
    DESERIALIZE(InsideCloudTemporalStabilization);
    DESERIALIZE(TemporalHistoryStabilization);
    DESERIALIZE(TemporalHistoryStabilizationTolerance);
    DESERIALIZE(TemporalHistoryRejectionEasing);
    DESERIALIZE(CloudKuwahara);
    DESERIALIZE(CloudKuwaharaRadius);
    DESERIALIZE(CloudKuwaharaStrength);
    DESERIALIZE(FilterCloudNoiseFootprint);
    const auto legacyOptimization = SERIALIZE_FIND_MEMBER(stream, "OptimizeCloudRendering");
    if (legacyOptimization != stream.MemberEnd())
    {
        bool value = true;
        Serialization::Deserialize(legacyOptimization->value, value, modifier);
        SetOptimizeCloudRendering(value);
    }
    DESERIALIZE(FadeDistantCloudDetail);
    DESERIALIZE(CoarseCloudSelfShadows);
    DESERIALIZE(CoarseCloudFogDensity);
    DESERIALIZE(LimitCloudDepthEdgeSteps);
    DESERIALIZE(PhysicalLighting);
    DESERIALIZE(MultipleScatteringStrength);
    DESERIALIZE(CastCloudShadows);
    DESERIALIZE(CloudShadowMapResolution);
    DESERIALIZE(TemporalCloudShadowUpdates);
}

bool PlanetVolumetricClouds::HasContentLoaded() const
{
    return _shader && _shader->IsLoaded();
}

bool PlanetVolumetricClouds::IntersectsItself(const Ray& ray, Real& distance, Vector3& normal)
{
    return false;
}

Int2 PlanetVolumetricClouds::GetCloudRenderSize(int32 width, int32 height) const
{
    const float scale = isnan(RenderResolutionScale) ? 0.5f : Math::Clamp(RenderResolutionScale, 0.25f, 1.0f);
    return Int2(Math::Max(Math::CeilToInt(width * scale), 1), Math::Max(Math::CeilToInt(height * scale), 1));
}

int32 PlanetVolumetricClouds::GetNoiseOctaveCount() const
{
    return Math::Clamp(NoiseOctaves, 1, 12);
}

Float4 PlanetVolumetricClouds::GetCloudNoiseOptions() const
{
    const float baseFalloff = isnan(CloudBaseFalloff) ? 0.15f : Math::Clamp(CloudBaseFalloff, 0.01f, 1.0f);
    const float topFalloff = isnan(CloudTopFalloff) ? 0.3f : Math::Clamp(CloudTopFalloff, 0.01f, 1.0f);
    const float erosion = isnan(CloudBoundaryErosion) ? 0.0f : Math::Saturate(CloudBoundaryErosion);
    return Float4((float)GetNoiseOctaveCount(), baseFalloff, topFalloff, erosion);
}

Float4 PlanetVolumetricClouds::GetCloudNoiseFractal() const
{
    const float lacunarity = isnan(NoiseLacunarity) ? 2.0f : Math::Clamp(NoiseLacunarity, 1.0f, 4.0f);
    const float gain = isnan(NoiseGain) ? 0.5f : Math::Saturate(NoiseGain);
    return Float4(lacunarity, gain, 0.0f, 0.0f);
}

float PlanetVolumetricClouds::GetTemporalHistoryStabilizationTolerance() const
{
    return isnan(TemporalHistoryStabilizationTolerance) ? 3.0f : Math::Clamp(TemporalHistoryStabilizationTolerance, 1.01f, 10.0f);
}

int32 PlanetVolumetricClouds::GetCloudShadowMapResolution() const
{
    return Math::Clamp(CloudShadowMapResolution, 64, 2048);
}

bool PlanetVolumetricClouds::EnsureCloudShapeNoiseTexture(GPUContext* context)
{
    if (_cloudShapeNoiseTexture && _cloudShapeNoiseTexture->IsAllocated())
        return true;
    SAFE_DELETE_GPU_RESOURCE(_cloudShapeNoiseTexture);
    const auto device = GPUDevice::Instance;
    const auto required = FormatSupport::Texture3D | FormatSupport::ShaderSample | FormatSupport::ShaderLoad | FormatSupport::UnorderedAccessWriteOnly;
    if (device->GetFeatureLevel() < FeatureLevel::SM5 || !device->Limits.HasCompute ||
        !EnumHasAllFlags(device->GetFormatFeatures(PixelFormat::R16G16_Float).Support, required) ||
        !_shader->GPU->HasShader("CS_PlanetCloudShapeNoise"))
    {
        LOG(Warning, "Cached planet cloud shape noise is not supported for '{0}'; using procedural noise.", ToString());
        return false;
    }
    constexpr int32 resolution = 64;
    _cloudShapeNoiseTexture = device->CreateTexture(TEXT("PlanetClouds.ShapeNoise"));
    const auto desc = GPUTextureDescription::New3D(resolution, resolution, resolution, PixelFormat::R16G16_Float,
        GPUTextureFlags::ShaderResource | GPUTextureFlags::UnorderedAccess);
    if (!_cloudShapeNoiseTexture || _cloudShapeNoiseTexture->Init(desc))
    {
        LOG(Warning, "Cannot allocate planet cloud shape noise for '{0}'; using procedural noise.", ToString());
        SAFE_DELETE_GPU_RESOURCE(_cloudShapeNoiseTexture);
        return false;
    }
    context->ResetRenderTarget();
    context->ResetSR();
    context->BindUA(3, _cloudShapeNoiseTexture->ViewVolume());
    context->Dispatch(_shader->GPU->GetCS("CS_PlanetCloudShapeNoise"), resolution / 4, resolution / 4, resolution / 4);
    context->ResetUA();
    _cloudShapeNoiseTexture->SetResidentMipLevels(1);
    return true;
}

bool PlanetVolumetricClouds::EnsureCloudDetailTexture(GPUContext* context)
{
    if (_cloudDetailTexture && _cloudDetailTexture->IsAllocated())
        return true;
    SAFE_DELETE_GPU_RESOURCE(_cloudDetailTexture);
    const auto device = GPUDevice::Instance;
    const auto required = FormatSupport::Texture3D | FormatSupport::ShaderSample | FormatSupport::Mip;
    if (device->GetFeatureLevel() < FeatureLevel::SM5 ||
        device->Limits.MaximumMipLevelsCount < PlanetCloudDetailNoise::MipLevels ||
        !EnumHasAllFlags(device->GetFormatFeatures(PixelFormat::R8_UNorm).Support, required))
    {
        LOG(Warning, "Fine planet cloud detail is not supported for '{0}'.", ToString());
        return false;
    }
    _cloudDetailTexture = device->CreateTexture(TEXT("PlanetClouds.Detail"));
    const auto desc = GPUTextureDescription::New3D(PlanetCloudDetailNoise::Resolution, PlanetCloudDetailNoise::Resolution,
        PlanetCloudDetailNoise::Resolution, PlanetCloudDetailNoise::MipLevels, PixelFormat::R8_UNorm, GPUTextureFlags::ShaderResource);
    if (!_cloudDetailTexture || _cloudDetailTexture->Init(desc))
    {
        LOG(Warning, "Cannot allocate fine planet cloud detail texture for '{0}'.", ToString());
        SAFE_DELETE_GPU_RESOURCE(_cloudDetailTexture);
        return false;
    }
    Array<byte> data;
    Array<byte> next;
    PlanetCloudDetailNoise::Generate(data);
    int32 size = PlanetCloudDetailNoise::Resolution;
    for (int32 mip = 0; mip < PlanetCloudDetailNoise::MipLevels; mip++)
    {
        context->UpdateTexture(_cloudDetailTexture, 0, mip, data.Get(), size, size * size * size);
        if (mip + 1 < PlanetCloudDetailNoise::MipLevels)
        {
            PlanetCloudDetailNoise::Downsample(data, size, next);
            data.Swap(next);
            size /= 2;
        }
    }
    _cloudDetailTexture->SetResidentMipLevels(PlanetCloudDetailNoise::MipLevels);
    return true;
}

void PlanetVolumetricClouds::DrawFog(GPUContext* context, RenderContext& renderContext, GPUTextureView* output)
{
    if (Coverage <= 0.0f || Density <= 0.0f)
        return;

    const auto sky = dynamic_cast<PlanetSkyAtmosphere*>(renderContext.List->Sky);
    const Vector3 center = sky ? sky->GetPosition() : GetPosition();
    const float radius = Math::Max(sky ? sky->PlanetRadius : PlanetRadius, 1.0f);
    const Vector3 camera = renderContext.View.Origin + Vector3(renderContext.View.Position) - center;
    const DirectionalLight* sun = sky ? sky->SunLight.Get() : SunLight.Get();

    GPUTextureView* atmosphereSky = nullptr;
    if (sky && (AtmosphereColorInfluence > 0.0f || AtmosphereBrightnessInfluence > 0.0f))
    {
        atmosphereSky = GBufferPass::Instance()->RenderSkybox(renderContext, context, true);
        context->SetViewportAndScissors(renderContext.Task ? renderContext.Task->GetViewport() : renderContext.Buffers->GetViewport());
        context->ResetSR();
    }

    const Int2 size = GetCloudRenderSize(renderContext.Buffers->GetWidth(), renderContext.Buffers->GetHeight());
    const int32 width = size.X;
    const int32 height = size.Y;
    auto cloudBuffer = RenderTargetPool::Get(GPUTextureDescription::New2D(width, height, PixelFormat::R16G16B16A16_Float));
    if (!cloudBuffer)
        return;
    RENDER_TARGET_POOL_SET_NAME(cloudBuffer, "PlanetClouds");

    PlanetCloudData data;
    GBufferPass::SetInputs(renderContext.View, data.GBuffer);
    data.CameraFromCenter = Float4((Float3)(camera * 0.00001), (float)((camera.Length() - radius) * 0.00001));
    data.Geometry = Float4(radius * 0.00001f, Math::Max(CloudBaseHeight, 0.0f) * 0.00001f, Math::Max(CloudThickness, 1.0f) * 0.00001f, Math::Max(CloudScale, 1.0f) * 0.00001f);
    data.Settings = Float4(Math::Saturate(Coverage), Math::Max(Density, 0.0f), (atmosphereSky || (PhysicalLighting && sky)) ? Math::Saturate(AtmosphereColorInfluence) : 0.0f, atmosphereSky ? Math::Max(AtmosphereBrightnessInfluence, 0.0f) : 0.0f);
    data.SunDirection = Float4(sun ? -sun->GetForward() : Float3::UnitY, 0.0f);
    data.SunColor = Float4(sun ? sun->Color.ToFloat3() * sun->Color.A : Float3::One, 0.0f);
    if (PhysicalLighting)
    {
        const bool activeSun = sun && sun->IsActiveInHierarchy() && EnumHasAnyFlags(renderContext.View.Flags, ViewFlags::DirectionalLights);
        data.SunColor = Float4(activeSun ? sun->Color.ToFloat3() * (sun->Color.A * Math::Max(sun->Brightness, 0.0f)) : Float3::Zero, 0.0f);
    }
    data.AtmosphereGeometry = PhysicalLighting ? Float4(sky ? Math::Max(sky->AtmosphereHeight, 1.0f) * 0.00001f : 0.0f,
        sky ? Math::Max(sky->RayleighScaleHeight, 1.0f) * 0.00001f : 1.0f, 1.0f, sky ? 1.0f : 0.0f) : Float4::Zero;
    data.AtmosphereScattering = PhysicalLighting && sky ? Float4(sky->RayleighScattering * Math::Max(sky->ScatteringStrength, 0.0f), 0.0f) : Float4::Zero;
    data.AtmosphereScattering.W = PhysicalLighting ? (isnan(MultipleScatteringStrength) ? 1.0f : Math::Clamp(MultipleScatteringStrength, 0.0f, 2.0f)) : 0.0f;
    data.CloudColor = Float4(CloudColor.ToFloat3() * CloudColor.A, Math::Max(CloudBrightness, 0.0f));
    data.RenderSize = Float4((float)width, (float)height, 1.0f / width, 1.0f / height);
    const float noiseType = (float)Math::Clamp((int32)NoiseType, (int32)PlanetCloudNoiseType::Value, (int32)PlanetCloudNoiseType::Perlin);
    data.Quality = Float4((float)Math::Clamp(RaymarchSteps, 1, 128), (float)Math::Clamp(ShadowSampleFrequency, 1, 16), Math::Max(NightEmission, 0.0f), noiseType);
    data.NoiseOptions = GetCloudNoiseOptions();
    data.NoiseFractal = GetCloudNoiseFractal();
    data.NoiseFractal.Z = FilterCloudNoiseFootprint ? 1.0f : 0.0f;
    if (!CacheCloudShapeNoise)
        _cloudShapeNoiseUnavailable = false;
    if (CacheCloudShapeNoise && !_cloudShapeNoiseUnavailable)
    {
        if (EnsureCloudShapeNoiseTexture(context))
            data.NoiseFractal.W = 1.0f;
        else
            _cloudShapeNoiseUnavailable = true;
    }
    const float shadowMaxDistance = isnan(ShadowMaxDistance) ? 0.0f : Math::Max(ShadowMaxDistance, 0.0f);
    const float shadowReuseDistance = isnan(CloudSelfShadowReuseDistance) ? 0.0f : Math::Max(CloudSelfShadowReuseDistance, 0.0f);
    data.ShadowSettings = Float4((float)Math::Clamp(ShadowRaymarchSteps, 4, 64), shadowMaxDistance * 0.00001f, shadowReuseDistance * 0.00001f, 0.0f);
    data.Optimizations = Float4(FadeDistantCloudDetail ? 1.0f : 0.0f, CoarseCloudSelfShadows ? 1.0f : 0.0f, LimitCloudDepthEdgeSteps ? 1.0f : 0.0f, AdaptiveCloudSteps ? 1.0f : 0.0f);
    Vector3 windDirection = CloudWindDirection;
    const double windLength = windDirection.Length();
    if (windLength > 0.0001)
        windDirection /= windLength;
    const float animationDistance = (float)Time::Draw.UnscaledTime.GetTotalSeconds() * Math::Max(CloudAnimationSpeed, 0.0f) / Math::Max(CloudScale, 1.0f);
    data.CloudAnimation = Float4(windDirection * animationDistance, animationDistance * Math::Saturate(CloudEvolution));

    const float lightningFrequency = isnan(LightningFrequency) ? 0.0f : Math::Clamp(LightningFrequency, 0.0f, 60.0f);
    const float lightningIntensity = isnan(LightningIntensity) ? 0.0f : Math::Clamp(LightningIntensity, 0.0f, 100.0f);
    const bool thunderstorms = Thunderstorms && lightningFrequency > 0.0f && lightningIntensity > 0.0f;
    data.Lightning = Float4::Zero;
    data.LightningColor = Float4::Zero;
    if (thunderstorms)
    {
        const double cycles = Time::Draw.UnscaledTime.GetTotalSeconds() * (lightningFrequency / 60.0);
        const double cycle = Math::Floor(cycles);
        data.Lightning = Float4((float)((cycles - cycle) * (60.0 / lightningFrequency)),
                                (float)(cycle - Math::Floor(cycle / 4096.0) * 4096.0), lightningIntensity, 0.0f);
        data.LightningColor = Float4(LightningColor.ToFloat3() * LightningColor.A, 0.0f);
    }

    data.DetailSettings = Float4::Zero;
    data.DetailPhase = Float4::Zero;
    if (!FineCloudDetail)
        _cloudDetailUnavailable = false;
    const float detailStrength = isnan(FineCloudDetailStrength) ? 0.35f : Math::Saturate(FineCloudDetailStrength);
    if (FineCloudDetail && detailStrength > 0.0f && !_cloudDetailUnavailable)
    {
        if (EnsureCloudDetailTexture(context))
        {
            const float scale = isnan(FineCloudDetailScale) ? 100000.0f : Math::Clamp(FineCloudDetailScale, 100.0f, 100000000.0f);
            const double tileWorld = (double)scale * PlanetCloudDetailNoise::Cells;
            const Double3 windWorld = Double3(data.CloudAnimation.X, data.CloudAnimation.Y, data.CloudAnimation.Z) * (double)Math::Max(CloudScale, 1.0f);
            const Double3 phase = (Double3(camera) + windWorld) / tileWorld;
            data.DetailPhase = Float4((float)(phase.X - Math::Floor(phase.X)), (float)(phase.Y - Math::Floor(phase.Y)),
                                      (float)(phase.Z - Math::Floor(phase.Z)), 0.0f);
            data.DetailSettings = Float4(detailStrength, (float)(100000.0 / tileWorld), scale * 0.00001f, (float)(PlanetCloudDetailNoise::MipLevels - 1));
        }
        else
            _cloudDetailUnavailable = true;
    }

    GPUTexture* occupancy = nullptr;
    GPUTexture* occupancyHierarchy[3] = {};
    data.Acceleration = Float4::Zero;
    if (!CloudEmptySpaceSkipping)
        _cloudOccupancyUnavailable = false;
    if (!CloudEmptySpaceSkipping || !CloudHierarchicalSkipping)
        _cloudOccupancyHierarchyUnavailable = false;
    const bool occupancyPerlin = CloudEmptySpaceSkipping && data.Quality.W == (float)PlanetCloudNoiseType::Perlin && data.NoiseFractal.W <= 0.0f;
    if (occupancyPerlin && !_cloudOccupancyPerlinNotice)
        LOG(Warning, "Planet cloud empty-space skipping requires cached shape noise with Perlin noise for '{0}'; using normal raymarching.", ToString());
    _cloudOccupancyPerlinNotice = occupancyPerlin;
    if (CloudEmptySpaceSkipping && !occupancyPerlin && !_cloudOccupancyUnavailable)
    {
        const auto device = GPUDevice::Instance;
        const auto required = FormatSupport::Texture3D | FormatSupport::ShaderLoad | FormatSupport::UnorderedAccessWriteOnly;
        if (device->GetFeatureLevel() < FeatureLevel::SM5 || !device->Limits.HasCompute ||
            !EnumHasAllFlags(device->GetFormatFeatures(PixelFormat::R32_Float).Support, required) ||
            !_shader->GPU->HasShader("CS_PlanetCloudOccupancy"))
        {
            LOG(Warning, "Planet cloud empty-space skipping is not supported for '{0}'; using normal raymarching.", ToString());
            _cloudOccupancyUnavailable = true;
        }
        else
        {
            const auto desc = GPUTextureDescription::New3D(32, 32, 32, PixelFormat::R32_Float,
                GPUTextureFlags::ShaderResource | GPUTextureFlags::UnorderedAccess);
            occupancy = RenderTargetPool::Get(desc);
            if (occupancy)
            {
                RENDER_TARGET_POOL_SET_NAME(occupancy, "PlanetClouds.Occupancy");
                data.Acceleration.X = 1.0f;
            }
            else
                LOG(Warning, "Cannot allocate planet cloud occupancy for '{0}'; using normal raymarching.", ToString());
        }
    }
    if (occupancy && CloudHierarchicalSkipping && !_cloudOccupancyHierarchyUnavailable)
    {
        if (!_shader->GPU->HasShader("CS_PlanetCloudOccupancyReduce"))
        {
            LOG(Warning, "Planet cloud occupancy hierarchy is not supported for '{0}'; using single-level skipping.", ToString());
            _cloudOccupancyHierarchyUnavailable = true;
        }
        else
        {
            for (int32 level = 0; level < 3; level++)
            {
                const int32 size = 16 >> level;
                const auto desc = GPUTextureDescription::New3D(size, size, size, PixelFormat::R32_Float,
                    GPUTextureFlags::ShaderResource | GPUTextureFlags::UnorderedAccess);
                occupancyHierarchy[level] = RenderTargetPool::Get(desc);
                if (!occupancyHierarchy[level])
                {
                    LOG(Warning, "Cannot allocate planet cloud occupancy hierarchy for '{0}'; using single-level skipping.", ToString());
                    _cloudOccupancyHierarchyUnavailable = true;
                    break;
                }
                RENDER_TARGET_POOL_SET_NAME(occupancyHierarchy[level], "PlanetClouds.OccupancyHierarchy");
            }
            if (_cloudOccupancyHierarchyUnavailable)
            {
                for (int32 level = 0; level < 3; level++)
                {
                    RenderTargetPool::Release(occupancyHierarchy[level]);
                    occupancyHierarchy[level] = nullptr;
                }
            }
            else
                data.Acceleration.Y = 1.0f;
        }
    }

    const float historyWeight = isnan(TemporalHistoryWeight) ? 0.85f : Math::Clamp(TemporalHistoryWeight, 0.0f, 0.95f);
    const float historyStabilizationTolerance = GetTemporalHistoryStabilizationTolerance();
    const float historyRejectionEasing = isnan(TemporalHistoryRejectionEasing) ? 0.0f : Math::Saturate(TemporalHistoryRejectionEasing);
    bool temporal = TemporalAccumulation && historyWeight > 0.0f && _temporalRaymarchPipeline && _temporalResolvePipeline && renderContext.Task &&
        !renderContext.View.IsSingleFrame && !renderContext.View.IsOfflinePass;
    const int32 viewWidth = renderContext.Buffers->GetWidth();
    const int32 viewHeight = renderContext.Buffers->GetHeight();
    bool upscale = temporal && TemporalUpscaling && _temporalUpscalePipeline && (width < viewWidth || height < viewHeight);
    const auto fogRenderer = dynamic_cast<ExponentialHeightFog*>(renderContext.List->Fog.Renderer);
    const bool cloudFog = fogRenderer && GPUDevice::Instance->GetFeatureLevel() >= FeatureLevel::SM5;
    const auto& sceneFog = renderContext.List->Fog.ExponentialHeightFogData;
    const bool integratedFog = IntegrateRadialFog && cloudFog && sceneFog.RadialParameters.Y > 0.0f &&
        !renderContext.List->Fog.VolumetricFogTexture && sceneFog.FogCutoffDistance <= 0.0f;
    if (IntegrateRadialFog && !integratedFog)
    {
        if (!_integratedFogUnavailable)
            LOG(Warning, "Integrated radial cloud fog requires SM5, radial fog, no volumetric fog, and no fog cutoff for '{0}'; using foreground fog.", ToString());
        _integratedFogUnavailable = true;
    }
    else if (!IntegrateRadialFog)
        _integratedFogUnavailable = false;
    const auto shadowMap = cloudFog ? renderContext.Buffers->FindCustomBuffer<PlanetCloudShadowMap>(TEXT("PlanetClouds.ShadowMap"), false) : nullptr;
    const bool useFogShadow = cloudFog && fogRenderer->DirectionalInscatteringLight && shadowMap && shadowMap->Texture &&
        shadowMap->LastFrameUsed == Engine::FrameCount && shadowMap->SunId == fogRenderer->DirectionalInscatteringLight->GetID();
    const bool fogAtmosphere = renderContext.List->Fog.AtmosphereSky != nullptr;
    GPUTexture* metadata = nullptr;
    GPUTexture* resolved = nullptr;
    GPUTexture* resolvedMetadata = nullptr;
    PlanetCloudHistory* history = nullptr;
    if (temporal || (cloudFog && _temporalRaymarchPipeline))
    {
        metadata = RenderTargetPool::Get(GPUTextureDescription::New2D(width, height, PixelFormat::R32G32_Float));
        if (temporal)
        {
            if (upscale)
            {
                resolved = RenderTargetPool::Get(GPUTextureDescription::New2D(viewWidth, viewHeight, PixelFormat::R16G16B16A16_Float));
                resolvedMetadata = RenderTargetPool::Get(GPUTextureDescription::New2D(viewWidth, viewHeight, PixelFormat::R32G32_Float));
                if (!resolved || !resolvedMetadata)
                {
                    LOG(Warning, "Cannot allocate full-resolution planet cloud history for '{0}'; using low-resolution accumulation.", ToString());
                    RenderTargetPool::Release(resolved);
                    RenderTargetPool::Release(resolvedMetadata);
                    resolved = nullptr;
                    resolvedMetadata = nullptr;
                    upscale = false;
                }
            }
            if (!upscale)
                resolved = RenderTargetPool::Get(GPUTextureDescription::New2D(width, height, PixelFormat::R16G16B16A16_Float));
        }
        if (!metadata)
        {
            LOG(Warning, "Cannot allocate planet cloud distance target for '{0}'.", ToString());
            RenderTargetPool::Release(resolved);
            RenderTargetPool::Release(resolvedMetadata);
            resolved = nullptr;
            resolvedMetadata = nullptr;
            temporal = false;
            upscale = false;
        }
        else
        {
            RENDER_TARGET_POOL_SET_NAME(metadata, "PlanetClouds.Metadata");
            if (temporal && !resolved)
            {
                LOG(Warning, "Cannot allocate temporal planet clouds target for '{0}'.", ToString());
                temporal = false;
                upscale = false;
            }
        }
        if (temporal)
        {
            if ((TemporalHistoryDebug || TemporalHistoryStabilization || TemporalCloudInterlacing) && !resolvedMetadata)
            {
                resolvedMetadata = RenderTargetPool::Get(GPUTextureDescription::New2D(width, height, PixelFormat::R32G32_Float));
                if (!resolvedMetadata)
                    LOG(Warning, "Cannot allocate planet cloud temporal metadata target for '{0}'; history stabilization, interlaced gap reconstruction, and diagnostics are unavailable.", ToString());
            }
            RENDER_TARGET_POOL_SET_NAME(resolved, "PlanetClouds.History");
            history = renderContext.Buffers->GetCustomBuffer<PlanetCloudHistory>(TEXT("PlanetClouds.History"), false);
            const bool valid = history->Color && history->Metadata && history->LastFrameUsed + 1 == Engine::FrameCount &&
                !renderContext.Task->IsCameraCut && history->Origin == renderContext.View.PrevOrigin &&
                history->Color->Width() == (upscale ? viewWidth : width) && history->Color->Height() == (upscale ? viewHeight : height) &&
                history->Upscaled == upscale && history->SourceWidth == width && history->SourceHeight == height &&
                history->Version == _temporalVersion && history->ActorId == GetID() && history->Center == center &&
                history->Geometry == data.Geometry && history->Settings == data.Settings &&
                history->CloudColor == data.CloudColor && history->Quality == data.Quality && history->NoiseOptions == data.NoiseOptions && history->DetailSettings == data.DetailSettings &&
                history->NoiseFractal == data.NoiseFractal && history->ShadowSettings == data.ShadowSettings && history->Acceleration == data.Acceleration &&
                history->AtmosphereGeometry == data.AtmosphereGeometry && history->AtmosphereScattering == data.AtmosphereScattering &&
                history->Optimizations.X == data.Optimizations.X && history->Optimizations.Y == data.Optimizations.Y &&
                history->Optimizations.W == data.Optimizations.W && history->LowDiscrepancyJitter == LowDiscrepancyCloudJitter &&
                history->Interlacing == TemporalCloudInterlacing &&
                history->Denoising == TemporalCloudDenoising && history->InsideStabilization == InsideCloudTemporalStabilization &&
                history->HistoryStabilization == (TemporalHistoryStabilization && resolvedMetadata != nullptr) &&
                (!history->HistoryStabilization || history->HistoryStabilizationTolerance == historyStabilizationTolerance) &&
                history->IntegratedFog == integratedFog && (!integratedFog ||
                    (history->FogActorId == fogRenderer->GetID() && history->FogCenter == fogRenderer->GetPosition() &&
                     history->FogAtmosphere == fogAtmosphere && history->FogCloudShadows == useFogShadow && MatchesIntegratedCloudFog(history->Fog, sceneFog)));
            PlanetCloudTemporalData temporalData;
            Matrix::Transpose(renderContext.View.PrevViewProjection, temporalData.PrevViewProjection);
            temporalData.PrevCameraPosition = Float4(history->CameraPosition, 0.0f);
            const Float3 wind(data.CloudAnimation.X, data.CloudAnimation.Y, data.CloudAnimation.Z);
            const Float3 previousWind(history->Animation.X, history->Animation.Y, history->Animation.Z);
            temporalData.ReprojectionOffset = Float4(PlanetCloudTemporal::GetPreviousPositionOffset(
                renderContext.View.Origin, history->Origin, wind, previousWind, data.Geometry.W), InsideCloudTemporalStabilization ? 1.0f : 0.0f);
            const float evolutionWeight = Math::Saturate(1.0f - Math::Abs(data.CloudAnimation.W - history->Animation.W) * 4.0f);
            const float lightWeight = valid ? Math::Saturate(1.0f - 4.0f * ((data.SunDirection - history->SunDirection).Length() + (data.SunColor - history->SunColor).Length())) : 0.0f;
            float fogHistoryWeight = 1.0f;
            if (integratedFog && valid)
            {
                const Vector3 previousCamera = history->Origin + Vector3(history->CameraPosition);
                const Vector3 currentCamera = renderContext.View.Origin + Vector3(renderContext.View.Position);
                const float movement = (float)(currentCamera - previousCamera).Length();
                const float density = sceneFog.FogDensity * Math::Exp2(Math::Clamp(-sceneFog.FogHeightFalloff * sceneFog.RadialCameraPosition.W, -80.0f, 80.0f));
                fogHistoryWeight = Math::Exp2(-Math::Min(density * movement, 80.0f));
            }
            temporalData.Settings = Float4(historyWeight * evolutionWeight * lightWeight * fogHistoryWeight, (float)(Engine::FrameCount % 64), LowDiscrepancyCloudJitter ? 1.0f : 0.0f, TemporalCloudDenoising ? 1.0f : 0.0f);
            const Float2 jitter = upscale ? PlanetCloudTemporal::GetUpscaleJitter(Engine::FrameCount) : Float2::Zero;
            temporalData.Upscale = upscale ? Float4(jitter.X / width, jitter.Y / height, 1.0f / viewWidth, 1.0f / viewHeight) : Float4::Zero;
            temporalData.Refinement = Float4(TemporalCloudInterlacing ? 1.0f : 0.0f, historyRejectionEasing, TemporalCloudInterlacing && resolvedMetadata ? 1.0f : 0.0f, 0.0f);
            auto temporalCB = _shader->GPU->GetCB(2);
            context->UpdateCB(temporalCB, &temporalData);
            context->BindCB(2, temporalCB);
        }
        else if (metadata)
        {
            PlanetCloudTemporalData temporalData = {};
            auto temporalCB = _shader->GPU->GetCB(2);
            context->UpdateCB(temporalCB, &temporalData);
            context->BindCB(2, temporalCB);
        }
    }
    const float kuwaharaStrength = isnan(CloudKuwaharaStrength) ? 1.0f : Math::Saturate(CloudKuwaharaStrength);
    const int32 cloudWidth = upscale ? viewWidth : width;
    const int32 cloudHeight = upscale ? viewHeight : height;
    data.Kuwahara = Float4((float)Math::Clamp(CloudKuwaharaRadius, 1, 4), kuwaharaStrength, 1.0f / cloudWidth, 1.0f / cloudHeight);
    FogShaderData fogData = {};
    if (cloudFog)
    {
        GBufferPass::SetInputs(renderContext.View, fogData.GBuffer);
        fogData.ExponentialHeightFog = sceneFog;
        fogData.VolumetricFog = renderContext.List->Fog.VolumetricFogData;
        fogData.TemporalAAJitter = renderContext.View.TemporalAAJitter;
        fogData.CloudCompositeFog = Float4(1.0f, renderContext.List->Fog.VolumetricFogTexture ? 1.0f : 0.0f, metadata ? 1.0f : 0.0f, upscale ? 1.0f : 0.0f);
        if (!fogAtmosphere)
            fogData.ExponentialHeightFog.RadialParameters.Z = 0.0f;
        PlanetCloudShadowMapData shadowData = {};
        if (useFogShadow)
            shadowData = shadowMap->Data;
        auto shadowCB = _shader->GPU->GetCB(3);
        context->UpdateCB(shadowCB, &shadowData);
        context->BindCB(3, shadowCB);
    }
    fogData.CloudCompositeFog.Z = metadata ? 1.0f : 0.0f;
    fogData.CloudCompositeFog.W = upscale ? 1.0f : 0.0f;
    fogData.CloudFogDebug = Float4((float)Math::Clamp((int32)FogDebug, (int32)PlanetCloudFogDebugMode::None, (int32)PlanetCloudFogDebugMode::FogFactors), integratedFog ? 1.0f : 0.0f,
        TemporalHistoryDebug ? (temporal && resolvedMetadata ? 1.0f : 2.0f) : 0.0f,
        temporal && resolvedMetadata && TemporalHistoryStabilization ? historyStabilizationTolerance : 0.0f);
    auto fogCB = _shader->GPU->GetCB(0);
    ASSERT_LOW_LAYER(fogCB->GetSize() == sizeof(FogShaderData));
    context->UpdateCB(fogCB, &fogData);
    context->BindCB(0, fogCB);
    auto cb = _shader->GPU->GetCB(1);
    context->UpdateCB(cb, &data);
    context->BindCB(1, cb);
    context->ResetRenderTarget();
    if (occupancy)
    {
        context->ResetSR();
        if (data.NoiseFractal.W > 0.0f)
            context->BindSR(12, _cloudShapeNoiseTexture->ViewVolume());
        context->BindUA(0, occupancy->ViewVolume());
        context->Dispatch(_shader->GPU->GetCS("CS_PlanetCloudOccupancy"), 8, 8, 8);
        context->ResetUA();
        context->ResetSR();
        if (data.Acceleration.Y > 0.0f)
        {
            GPUTexture* previous = occupancy;
            for (int32 level = 0; level < 3; level++)
            {
                context->BindSR(13, previous->ViewVolume());
                context->BindUA(0, occupancyHierarchy[level]->ViewVolume());
                const int32 groups = Math::DivideAndRoundUp(16 >> level, 4);
                context->Dispatch(_shader->GPU->GetCS("CS_PlanetCloudOccupancyReduce"), groups, groups, groups);
                context->ResetUA();
                context->ResetSR();
                previous = occupancyHierarchy[level];
            }
        }
    }
    if (data.DetailSettings.X > 0.0f)
        context->BindSR(10, _cloudDetailTexture->ViewVolume());
    if (data.NoiseFractal.W > 0.0f)
        context->BindSR(12, _cloudShapeNoiseTexture->ViewVolume());
    if (occupancy)
        context->BindSR(13, occupancy->ViewVolume());
    if (data.Acceleration.Y > 0.0f)
    {
        for (int32 level = 0; level < 3; level++)
            context->BindSR(14 + level, occupancyHierarchy[level]->ViewVolume());
    }
    context->BindSR(0, renderContext.Buffers->DepthBuffer);
    context->BindSR(2, atmosphereSky);
    if (integratedFog)
    {
        context->BindSR(9, useFogShadow ? shadowMap->Texture : nullptr);
        context->BindSR(11, renderContext.List->Fog.AtmosphereSky);
    }
    context->SetViewportAndScissors((float)width, (float)height);
    if (metadata)
    {
        GPUTextureView* targets[] = { cloudBuffer->View(), metadata->View() };
        context->SetRenderTarget(nullptr, ToSpan(targets, ARRAY_COUNT(targets)));
    }
    else
        context->SetRenderTarget(cloudBuffer->View());
    context->SetState(metadata ? _temporalRaymarchPipeline : _raymarchPipeline);
    context->DrawFullscreenTriangle();

    context->ResetRenderTarget();
    if (temporal)
    {
        context->BindSR(3, cloudBuffer);
        context->BindSR(4, metadata);
        context->BindSR(5, history->Color ? history->Color : cloudBuffer);
        context->BindSR(6, history->Metadata ? history->Metadata : metadata);
        if (resolvedMetadata)
        {
            if (upscale)
                context->SetViewportAndScissors((float)viewWidth, (float)viewHeight);
            GPUTextureView* targets[] = { resolved->View(), resolvedMetadata->View() };
            context->SetRenderTarget(nullptr, ToSpan(targets, ARRAY_COUNT(targets)));
        }
        else
            context->SetRenderTarget(resolved->View());
        context->SetState(upscale ? _temporalUpscalePipeline : _temporalResolvePipeline);
        context->DrawFullscreenTriangle();
        context->ResetRenderTarget();
        context->ResetSR();
        RenderTargetPool::Release(cloudBuffer);
        RenderTargetPool::Release(history->Color);
        RenderTargetPool::Release(history->Metadata);
        if (resolvedMetadata)
        {
            RenderTargetPool::Release(metadata);
            metadata = resolvedMetadata;
        }
        history->Color = resolved;
        history->Metadata = metadata;
        history->LastFrameUsed = Engine::FrameCount;
        history->Version = _temporalVersion;
        history->ActorId = GetID();
        history->Center = center;
        history->Origin = renderContext.View.Origin;
        history->CameraPosition = renderContext.View.Position;
        history->Geometry = data.Geometry;
        history->Settings = data.Settings;
        history->SunDirection = data.SunDirection;
        history->SunColor = data.SunColor;
        history->CloudColor = data.CloudColor;
        history->Quality = data.Quality;
        history->NoiseOptions = data.NoiseOptions;
        history->NoiseFractal = data.NoiseFractal;
        history->DetailSettings = data.DetailSettings;
        history->Acceleration = data.Acceleration;
        history->Animation = data.CloudAnimation;
        history->AtmosphereGeometry = data.AtmosphereGeometry;
        history->AtmosphereScattering = data.AtmosphereScattering;
        history->ShadowSettings = data.ShadowSettings;
        history->Optimizations = data.Optimizations;
        history->LowDiscrepancyJitter = LowDiscrepancyCloudJitter;
        history->Interlacing = TemporalCloudInterlacing;
        history->Denoising = TemporalCloudDenoising;
        history->InsideStabilization = InsideCloudTemporalStabilization;
        history->HistoryStabilization = TemporalHistoryStabilization && resolvedMetadata != nullptr;
        history->HistoryStabilizationTolerance = historyStabilizationTolerance;
        history->Upscaled = upscale;
        history->SourceWidth = width;
        history->SourceHeight = height;
        history->IntegratedFog = integratedFog;
        if (integratedFog)
        {
            history->Fog = sceneFog;
            history->FogActorId = fogRenderer->GetID();
            history->FogCenter = fogRenderer->GetPosition();
            history->FogAtmosphere = fogAtmosphere;
            history->FogCloudShadows = useFogShadow;
        }
        cloudBuffer = resolved;
        context->BindSR(0, renderContext.Buffers->DepthBuffer);
        context->BindSR(2, atmosphereSky);
    }
    GPUTexture* filteredCloud = nullptr;
    GPUTexture* filteredMetadata = nullptr;
    GPUTexture* compositeCloud = cloudBuffer;
    GPUTexture* compositeMetadata = metadata;
    if (CloudKuwahara && _kuwaharaPipeline && kuwaharaStrength > 0.0f && FogDebug == PlanetCloudFogDebugMode::None && !TemporalHistoryDebug)
    {
        filteredCloud = RenderTargetPool::Get(GPUTextureDescription::New2D(cloudWidth, cloudHeight, PixelFormat::R16G16B16A16_Float));
        if (metadata)
            filteredMetadata = RenderTargetPool::Get(GPUTextureDescription::New2D(cloudWidth, cloudHeight, PixelFormat::R32G32_Float));
        if (filteredCloud && (!metadata || filteredMetadata))
        {
            RENDER_TARGET_POOL_SET_NAME(filteredCloud, "PlanetClouds.Kuwahara");
            context->ResetRenderTarget();
            context->ResetSR();
            context->BindSR(0, renderContext.Buffers->DepthBuffer);
            context->BindSR(3, cloudBuffer);
            context->BindSR(4, metadata);
            context->SetViewportAndScissors((float)cloudWidth, (float)cloudHeight);
            if (filteredMetadata)
            {
                GPUTextureView* targets[] = { filteredCloud->View(), filteredMetadata->View() };
                context->SetRenderTarget(nullptr, ToSpan(targets, ARRAY_COUNT(targets)));
            }
            else
                context->SetRenderTarget(filteredCloud->View());
            context->SetState(_kuwaharaPipeline);
            context->DrawFullscreenTriangle();
            context->ResetRenderTarget();
            context->ResetSR();
            compositeCloud = filteredCloud;
            compositeMetadata = filteredMetadata;
        }
        else
        {
            LOG(Warning, "Cannot allocate planet cloud Kuwahara targets for '{0}'; using unfiltered clouds.", ToString());
            RenderTargetPool::Release(filteredCloud);
            RenderTargetPool::Release(filteredMetadata);
            filteredCloud = nullptr;
            filteredMetadata = nullptr;
        }
    }
    context->BindSR(0, renderContext.Buffers->DepthBuffer);
    context->BindSR(2, atmosphereSky);
    context->SetViewportAndScissors(renderContext.Task ? renderContext.Task->GetViewport() : renderContext.Buffers->GetViewport());
    if (cloudFog)
    {
        context->BindSR(1, renderContext.List->Fog.VolumetricFogTexture);
        context->BindSR(11, renderContext.List->Fog.AtmosphereSky);
        context->BindSR(9, useFogShadow ? shadowMap->Texture : nullptr);
    }
    context->BindSR(3, compositeCloud);
    if (compositeMetadata)
        context->BindSR(4, compositeMetadata);
    if (data.DetailSettings.X > 0.0f)
        context->BindSR(10, _cloudDetailTexture->ViewVolume());
    if (data.NoiseFractal.W > 0.0f)
        context->BindSR(12, _cloudShapeNoiseTexture->ViewVolume());
    if (occupancy)
        context->BindSR(13, occupancy->ViewVolume());
    if (data.Acceleration.Y > 0.0f)
    {
        for (int32 level = 0; level < 3; level++)
            context->BindSR(14 + level, occupancyHierarchy[level]->ViewVolume());
    }
    context->SetRenderTarget(output);
    context->SetState(_pipeline);
    context->DrawFullscreenTriangle();
    context->ResetSR();
    for (int32 level = 0; level < 3; level++)
        RenderTargetPool::Release(occupancyHierarchy[level]);
    RenderTargetPool::Release(occupancy);
    RenderTargetPool::Release(filteredCloud);
    RenderTargetPool::Release(filteredMetadata);
    if (!temporal)
    {
        RenderTargetPool::Release(metadata);
        RenderTargetPool::Release(cloudBuffer);
    }
}

void PlanetVolumetricClouds::EndPlay()
{
    SAFE_DELETE_GPU_RESOURCE(_cloudDetailTexture);
    SAFE_DELETE_GPU_RESOURCE(_cloudShapeNoiseTexture);
    SAFE_DELETE_GPU_RESOURCE(_pipeline);
    SAFE_DELETE_GPU_RESOURCE(_raymarchPipeline);
    SAFE_DELETE_GPU_RESOURCE(_temporalRaymarchPipeline);
    SAFE_DELETE_GPU_RESOURCE(_temporalResolvePipeline);
    SAFE_DELETE_GPU_RESOURCE(_temporalUpscalePipeline);
    SAFE_DELETE_GPU_RESOURCE(_kuwaharaPipeline);
    _temporalUnavailable = false;
    _temporalUpscaleUnavailable = false;
    _cloudShadowMapUnavailable = false;
    _cloudShadowMapFailedResolution = 0;
    _cloudDetailUnavailable = false;
    _cloudShapeNoiseUnavailable = false;
    _cloudOccupancyUnavailable = false;
    _cloudOccupancyHierarchyUnavailable = false;
    _cloudOccupancyPerlinNotice = false;
    _integratedFogUnavailable = false;
    _kuwaharaUnavailable = false;
    _temporalVersion++;
    Actor::EndPlay();
}

void PlanetVolumetricClouds::OnEnable()
{
    GetSceneRendering()->AddActor(this, _sceneRenderingKey);
#if USE_EDITOR
    GetSceneRendering()->AddViewportIcon(this);
#endif
    Actor::OnEnable();
}

void PlanetVolumetricClouds::OnDisable()
{
#if USE_EDITOR
    GetSceneRendering()->RemoveViewportIcon(this);
#endif
    GetSceneRendering()->RemoveActor(this, _sceneRenderingKey);
    Actor::OnDisable();
}

void PlanetVolumetricClouds::OnTransformChanged()
{
    Actor::OnTransformChanged();
    _box = BoundingBox(_transform.Translation);
    _sphere = BoundingSphere(_transform.Translation, 0.0f);
}
