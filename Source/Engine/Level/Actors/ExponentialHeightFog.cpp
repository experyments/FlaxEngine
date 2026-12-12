// Copyright (c) Wojciech Figat. All rights reserved.

#include "ExponentialHeightFog.h"
#include "DirectionalLight.h"
#include "Sky.h"
#include "Engine/Core/Math/Color.h"
#include "Engine/Content/Content.h"
#include "Engine/Graphics/GPUContext.h"
#include "Engine/Graphics/GPUDevice.h"
#include "Engine/Renderer/RenderList.h"
#include "Engine/Serialization/Serialization.h"
#include "Engine/Graphics/RenderView.h"
#include "Engine/Graphics/RenderContext.h"
#include "Engine/Graphics/RenderTask.h"
#include "Engine/Graphics/RenderBuffers.h"
#include "Engine/Graphics/Shaders/GPUConstantBuffer.h"
#include "Engine/Renderer/GBufferPass.h"
#include "Engine/Renderer/Lighting/PlanetCloudShadowMap.h"
#include "Engine/Renderer/Lighting/FogShaderData.h"
#include "Engine/Engine/Engine.h"
#include "Engine/Level/Scene/SceneRendering.h"

ExponentialHeightFog::ExponentialHeightFog(const SpawnParams& params)
    : Actor(params)
{
    _drawNoCulling = 1;
    _drawCategory = SceneRendering::PreRender;

    // Load shader
    _shader = Content::LoadAsyncInternal<Shader>(TEXT("Shaders/Lighting/Fog"));
    if (_shader == nullptr)
    {
        LOG(Fatal, "Cannot load fog shader.");
    }
#if COMPILE_WITH_DEV_ENV
    _shader.Get()->Reloading.Bind<ExponentialHeightFog, &ExponentialHeightFog::OnShaderReloading>(this);
#endif
}

void ExponentialHeightFog::Draw(RenderContextBatch& renderContextBatch)
{
    const RenderContext& renderContext = renderContextBatch.GetMainContext();
    if (EnumHasAnyFlags(renderContext.View.Flags, ViewFlags::Fog)
        && EnumHasAnyFlags(renderContext.View.Pass, DrawPass::GBuffer)
        && _shader
        && _shader->IsLoaded()
        && renderContext.View.IsPerspectiveProjection())
    {
        if (_psFog.States[0] == nullptr)
            _psFog.CreatePipelineStates();
        if (!_psFog.States[0]->IsValid())
        {
            GPUPipelineState::Description psDesc = GPUPipelineState::Description::DefaultFullscreenTriangle;
            psDesc.DepthWriteEnable = false;
            psDesc.BlendMode.BlendEnable = true;
            psDesc.BlendMode.SrcBlend = BlendingMode::Blend::One;
            psDesc.BlendMode.DestBlend = BlendingMode::Blend::SrcAlpha;
            psDesc.BlendMode.BlendOp = BlendingMode::Operation::Add;
            psDesc.BlendMode.SrcBlendAlpha = BlendingMode::Blend::One;
            psDesc.BlendMode.DestBlendAlpha = BlendingMode::Blend::Zero;
            psDesc.BlendMode.BlendOpAlpha = BlendingMode::Operation::Add;
            psDesc.BlendMode.RenderTargetWriteMask = BlendingMode::ColorWrite::RGB;
            if (_psFog.Create(psDesc, _shader->GPU, "PS_Fog"))
            {
                LOG(Warning, "Cannot create graphics pipeline state object for '{0}'.", ToString());
                return;
            }
        }

        // Register for Fog Pass
        renderContext.List->Fog.Init(renderContext.View, this);
    }
}

void ExponentialHeightFog::Serialize(SerializeStream& stream, const void* otherObj)
{
    // Base
    Actor::Serialize(stream, otherObj);

    SERIALIZE_GET_OTHER_OBJ(ExponentialHeightFog);

    SERIALIZE(FogDensity);
    SERIALIZE(FogHeightFalloff);
    SERIALIZE(FogInscatteringColor);
    SERIALIZE(FogMaxOpacity);
    SERIALIZE(StartDistance);
    SERIALIZE(FogCutoffDistance);

    SERIALIZE(DirectionalInscatteringLight);
    SERIALIZE(DirectionalInscatteringExponent);
    SERIALIZE(DirectionalInscatteringStartDistance);
    SERIALIZE(DirectionalInscatteringColor);

    SERIALIZE(VolumetricFogEnable);
    SERIALIZE(VolumetricFogScatteringDistribution);
    SERIALIZE(VolumetricFogAlbedo);
    SERIALIZE(VolumetricFogEmissive);
    SERIALIZE(VolumetricFogExtinctionScale);
    SERIALIZE(VolumetricFogDistance);
}

void ExponentialHeightFog::Deserialize(DeserializeStream& stream, ISerializeModifier* modifier)
{
    // Base
    Actor::Deserialize(stream, modifier);

    DESERIALIZE(FogDensity);
    DESERIALIZE(FogHeightFalloff);
    DESERIALIZE(FogInscatteringColor);
    DESERIALIZE(FogMaxOpacity);
    DESERIALIZE(StartDistance);
    DESERIALIZE(FogCutoffDistance);

    DESERIALIZE(DirectionalInscatteringLight);
    DESERIALIZE(DirectionalInscatteringExponent);
    DESERIALIZE(DirectionalInscatteringStartDistance);
    DESERIALIZE(DirectionalInscatteringColor);

    DESERIALIZE(VolumetricFogEnable);
    DESERIALIZE(VolumetricFogScatteringDistribution);
    DESERIALIZE(VolumetricFogAlbedo);
    DESERIALIZE(VolumetricFogEmissive);
    DESERIALIZE(VolumetricFogExtinctionScale);
    DESERIALIZE(VolumetricFogDistance);
}

bool ExponentialHeightFog::HasContentLoaded() const
{
    return _shader && _shader->IsLoaded();
}

bool ExponentialHeightFog::IntersectsItself(const Ray& ray, Real& distance, Vector3& normal)
{
    return false;
}

void ExponentialHeightFog::GetVolumetricFogOptions(const RenderView& view, VolumetricFogOptions& result) const
{
    const float height = (float)(GetPosition().Y - view.Origin.Y);
    const float density = FogDensity / 1000.0f;
    const float heightFalloff = FogHeightFalloff / 1000.0f;

    result.Enable = VolumetricFogEnable;
    result.ScatteringDistribution = VolumetricFogScatteringDistribution;
    result.Albedo = VolumetricFogAlbedo * FogInscatteringColor;
    result.Emissive = VolumetricFogEmissive * (1.0f / 100.0f);
    result.ExtinctionScale = VolumetricFogExtinctionScale;
    result.Distance = VolumetricFogDistance;
    result.FogParameters = Float4(density, height, heightFalloff, 0.0f);
    result.RadialCameraPosition = Float4::Zero;
    result.RadialParameters = Float4::Zero;
}

void ExponentialHeightFog::GetExponentialHeightFogData(const RenderView& view, ShaderExponentialHeightFogData& result) const
{
    const float height = (float)(GetPosition().Y - view.Origin.Y);
    const float density = FogDensity / 1000.0f;
    const float heightFalloff = FogHeightFalloff / 1000.0f;
    const float viewHeight = view.Position.Y;
    const bool useDirectionalLightInscattering = DirectionalInscatteringLight != nullptr;

    result.FogInscatteringColor = FogInscatteringColor.ToFloat3();
    result.FogMinOpacity = 1.0f - FogMaxOpacity;
    result.FogDensity = density;
    result.FogHeight = height;
    result.FogHeightFalloff = heightFalloff;
    result.FogAtViewPosition = density * Math::Pow(2.0f, Math::Clamp(-heightFalloff * (viewHeight - height), -125.f, 126.f));
    result.StartDistance = StartDistance;
    result.FogMinOpacity = 1.0f - FogMaxOpacity;
    result.FogCutoffDistance = FogCutoffDistance >= 0 ? FogCutoffDistance : view.Far + FogCutoffDistance;
    if (useDirectionalLightInscattering)
    {
        result.InscatteringLightDirection = -DirectionalInscatteringLight->GetForward();
        result.DirectionalInscatteringColor = DirectionalInscatteringColor.ToFloat3();
        result.DirectionalInscatteringExponent = Math::Clamp(DirectionalInscatteringExponent, 0.000001f, 1000.0f);
        result.DirectionalInscatteringStartDistance = Math::Min(DirectionalInscatteringStartDistance, view.Far - 1.0f);
    }
    else
    {
        result.InscatteringLightDirection = Float3::Zero;
        result.DirectionalInscatteringColor = Float3::Zero;
        result.DirectionalInscatteringExponent = 4.0f;
        result.DirectionalInscatteringStartDistance = 0.0f;
    }
    result.ApplyDirectionalInscattering = useDirectionalLightInscattering ? 1.0f : 0.0f;
    result.VolumetricFogMaxDistance = VolumetricFogDistance;
    result.RadialCameraPosition = Float4::Zero;
    result.RadialParameters = Float4::Zero;
    result.RadialOptions = Float4::Zero;
}

RadialExponentialHeightFog::RadialExponentialHeightFog(const SpawnParams& params)
    : ExponentialHeightFog(params)
{
}

void RadialExponentialHeightFog::Serialize(SerializeStream& stream, const void* otherObj)
{
    ExponentialHeightFog::Serialize(stream, otherObj);
    SERIALIZE_GET_OTHER_OBJ(RadialExponentialHeightFog);
    SERIALIZE(Radius);
    SERIALIZE(AtmosphereColorInfluence);
    SERIALIZE(AtmosphereColorFromSurface);
    SERIALIZE(IntegrationSteps);
}

void RadialExponentialHeightFog::Deserialize(DeserializeStream& stream, ISerializeModifier* modifier)
{
    ExponentialHeightFog::Deserialize(stream, modifier);
    DESERIALIZE(Radius);
    DESERIALIZE(AtmosphereColorInfluence);
    DESERIALIZE(AtmosphereColorFromSurface);
    DESERIALIZE(IntegrationSteps);
}

void RadialExponentialHeightFog::GetVolumetricFogOptions(const RenderView& view, VolumetricFogOptions& result) const
{
    ExponentialHeightFog::GetVolumetricFogOptions(view, result);
    const Vector3 cameraFromCenter = view.Origin + Vector3(view.Position) - GetPosition();
    const float radius = Math::Max(Radius, 1.0f);
    result.RadialCameraPosition = Float4((Float3)cameraFromCenter, (float)(cameraFromCenter.Length() - radius));
    result.RadialParameters = Float4(radius, 1.0f, 0.0f, AtmosphereColorFromSurface ? 1.0f : 0.0f);
}

void RadialExponentialHeightFog::GetExponentialHeightFogData(const RenderView& view, ShaderExponentialHeightFogData& result) const
{
    ExponentialHeightFog::GetExponentialHeightFogData(view, result);
    const Vector3 cameraFromCenter = view.Origin + Vector3(view.Position) - GetPosition();
    const float radius = Math::Max(Radius, 1.0f);
    result.RadialCameraPosition = Float4((Float3)cameraFromCenter, (float)(cameraFromCenter.Length() - radius));
    result.RadialParameters = Float4(radius, 1.0f, Math::Saturate(AtmosphereColorInfluence), AtmosphereColorFromSurface ? 1.0f : 0.0f);
    result.RadialOptions = Float4((float)Math::Clamp(IntegrationSteps, 4, 64), 0.0f, 0.0f, 0.0f);
}

void ExponentialHeightFog::DrawFog(GPUContext* context, RenderContext& renderContext, GPUTextureView* output)
{
    PROFILE_GPU_CPU("Exponential Height Fog");
    auto volumetricFogTexture = renderContext.List->Fog.VolumetricFogTexture;
    bool useVolumetricFog = volumetricFogTexture != nullptr;

    // Capture can change the viewport and GPU bindings, so do it before setting up the fog pass.
    GPUTextureView* atmosphereSky = nullptr;
    const auto& fogData = renderContext.List->Fog.ExponentialHeightFogData;
    const auto sky = dynamic_cast<PlanetSkyAtmosphere*>(renderContext.List->Sky);
    if (fogData.RadialParameters.Y > 0.0f && fogData.RadialParameters.Z > 0.0f && sky)
    {
        Vector3 capturePosition;
        const Vector3 cameraFromCenter = renderContext.View.Origin + Vector3(renderContext.View.Position) - sky->GetPosition();
        const bool captureAtSurface = fogData.RadialParameters.W > 0.0f && cameraFromCenter.LengthSquared() > 0.000001;
        if (captureAtSurface)
            capturePosition = sky->GetPosition() + Vector3::Normalize(cameraFromCenter) * (Math::Max(sky->PlanetRadius, 1.0f) * 1.000001f);
        atmosphereSky = GBufferPass::Instance()->RenderSkybox(renderContext, context, true, captureAtSurface ? &capturePosition : nullptr);
        context->SetViewportAndScissors(renderContext.Task ? renderContext.Task->GetViewport() : renderContext.Buffers->GetViewport());
    }
    renderContext.List->Fog.AtmosphereSky = atmosphereSky;

    // Setup shader inputs
    FogShaderData data;
    GBufferPass::SetInputs(renderContext.View, data.GBuffer);
    data.ExponentialHeightFog = renderContext.List->Fog.ExponentialHeightFogData;
    if (!atmosphereSky)
        data.ExponentialHeightFog.RadialParameters.Z = 0.0f;
    data.VolumetricFog = renderContext.List->Fog.VolumetricFogData;
    data.TemporalAAJitter = renderContext.View.TemporalAAJitter;
    data.CloudCompositeFog = Float4::Zero;
    data.CloudFogDebug = Float4::Zero;
    auto cb = _shader->GPU->GetCB(0);
    ASSERT_LOW_LAYER(cb->GetSize() == sizeof(FogShaderData));
    context->UpdateCB(cb, &data);
    context->BindCB(0, cb);
    context->BindSR(0, renderContext.Buffers->DepthBuffer);
    context->BindSR(1, volumetricFogTexture);
    context->BindSR(2, atmosphereSky);

    const auto cloudShadow = renderContext.Buffers->FindCustomBuffer<PlanetCloudShadowMap>(TEXT("PlanetClouds.ShadowMap"), false);
    if (GPUDevice::Instance->GetFeatureLevel() >= FeatureLevel::SM5)
    {
        PlanetCloudShadowMapData shadowData = {};
        const bool useCloudShadow = data.ExponentialHeightFog.RadialParameters.Y > 0.0f && DirectionalInscatteringLight &&
            cloudShadow && cloudShadow->Texture && cloudShadow->LastFrameUsed == Engine::FrameCount && cloudShadow->SunId == DirectionalInscatteringLight->GetID();
        if (useCloudShadow)
            shadowData = cloudShadow->Data;
        auto shadowCB = _shader->GPU->GetCB(3);
        context->UpdateCB(shadowCB, &shadowData);
        context->BindCB(3, shadowCB);
        context->BindSR(9, useCloudShadow ? cloudShadow->Texture : nullptr);
    }

    // TODO: instead of rendering fullscreen triangle, draw quad transformed at the fog start distance (also it could use early depth discard)
    // TODO: or use DepthBounds to limit the fog rendering to the distance range

    // Draw fog
    const int32 psIndex = (useVolumetricFog ? 1 : 0);
    context->SetState(_psFog.Get(psIndex));
    context->SetRenderTarget(output);
    context->DrawFullscreenTriangle();
}

void ExponentialHeightFog::OnEnable()
{
    GetSceneRendering()->AddActor(this, _sceneRenderingKey);
#if USE_EDITOR
    GetSceneRendering()->AddViewportIcon(this);
#endif

    // Base
    Actor::OnEnable();
}

void ExponentialHeightFog::OnDisable()
{
#if USE_EDITOR
    GetSceneRendering()->RemoveViewportIcon(this);
#endif
    GetSceneRendering()->RemoveActor(this, _sceneRenderingKey);

    // Base
    Actor::OnDisable();
}

void ExponentialHeightFog::OnTransformChanged()
{
    // Base
    Actor::OnTransformChanged();

    _box = BoundingBox(_transform.Translation);
    _sphere = BoundingSphere(_transform.Translation, 0.0f);
}
