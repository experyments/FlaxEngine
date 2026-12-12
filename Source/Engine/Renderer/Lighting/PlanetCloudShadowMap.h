// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Core/Math/Vector2.h"
#include "Engine/Graphics/RenderBuffers.h"
#include "Engine/Graphics/RenderTargetPool.h"
#include "Engine/Renderer/Config.h"

GPU_CB_STRUCT(PlanetCloudShadowMapData {
    Float4 CameraFromCenter;
    Float4 Geometry;
    Float4 MapU;
    Float4 MapV;
    Float4 SunAndExtent;
    });

class PlanetCloudShadowMap : public RenderBuffers::CustomBuffer
{
public:
    GPUTexture* Texture = nullptr;
    GPUTexture* Target = nullptr;
    GPUTexture* Blend = nullptr;
    PlanetCloudShadowMapData Data = {};
    Guid SunId;
    Guid ActorId;
    Vector3 Center = Vector3::Zero;
    Vector3 AnchorCameraKm = Vector3::Zero;
    Float2 AnchorOffset = Float2::Zero;
    Float3 AnchorSunDirection = Float3::Zero;
    Float4 Settings = Float4::Zero;
    Float4 Quality = Float4::Zero;
    Float4 NoiseOptions = Float4::Zero;
    Float4 NoiseFractal = Float4::Zero;
    Float4 ShadowSettings = Float4::Zero;
    Float4 AnimationControls = Float4::Zero;
    float Evolution = 0.0f;
    uint32 NextUpdatePhase = 0;
    uint32 Version = 0;
    bool TemporalActive = false;
    bool TemporalUnavailable = false;
    bool ResolveTarget = false;

    ~PlanetCloudShadowMap()
    {
        RenderTargetPool::Release(Texture);
        RenderTargetPool::Release(Target);
        RenderTargetPool::Release(Blend);
    }
};
