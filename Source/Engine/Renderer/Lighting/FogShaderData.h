// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Renderer/Config.h"

GPU_CB_STRUCT(FogShaderData {
    ShaderGBufferData GBuffer;
    ShaderExponentialHeightFogData ExponentialHeightFog;
    ShaderVolumetricFogData VolumetricFog;
    Float4 TemporalAAJitter;
    Float4 CloudCompositeFog;
    Float4 CloudFogDebug;
    });
