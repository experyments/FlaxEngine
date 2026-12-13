// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Graphics/GPUDevice.h"
#include "Engine/Graphics/Materials/IMaterial.h"
#include "Engine/Graphics/RenderContext.h"
#include "Engine/Renderer/Lighting/AmbientOcclusionDepth.h"
#include "Engine/Renderer/RenderList.h"
#include <ThirdParty/catch2/catch.hpp>

namespace
{
    class BatchTestMaterial : public IMaterial
    {
        MaterialInfo _info{};

    public:
        const MaterialInfo& GetInfo() const override { return _info; }
        GPUShader* GetShader() const override { return nullptr; }
        bool IsReady() const override { return true; }
        void Bind(BindParameters&) override {}
        bool CanUseInstancing(const RenderContext&, InstancingHandler& handler) const override
        {
            handler.GetHash = nullptr;
            handler.CanBatch = [](const DrawCall&, const DrawCall&, DrawPass) { return true; };
            return true;
        }
    };
}

TEST_CASE("Ambient occlusion depth format preserves near-plane precision")
{
    CHECK(AmbientOcclusionDepth::SelectFormat(10.0f, 40000.0f) == PixelFormat::R16_Float);
    CHECK(AmbientOcclusionDepth::SelectFormat(10.0f, 163840.0f) == PixelFormat::R16_Float);
    CHECK(AmbientOcclusionDepth::SelectFormat(10.0f, 163841.0f) == PixelFormat::R32_Float);
    CHECK(AmbientOcclusionDepth::SelectFormat(10.0f, 10000000.0f) == PixelFormat::R32_Float);
    CHECK(AmbientOcclusionDepth::SelectFormat(1.0f, 80000.0f) == PixelFormat::R32_Float);
}

TEST_CASE("Render list preserves large foliage batch offsets")
{
    REQUIRE(GPUDevice::Instance);
    auto* list = RenderList::GetFromPool();
    REQUIRE(list);
    SCOPE_EXIT { RenderList::ReturnToPool(list); };

    list->DrawCalls.Add(DrawCall());
    BatchedDrawCall first(list);
    first.Instances.Resize(65533);
    Platform::MemoryClear(first.Instances.Get(), first.Instances.Count() * sizeof(ShaderObjectData));
    first.Instances.Last().Raw[0].X = 11.0f;
    list->BatchedDrawCalls.Add(MoveTemp(first));

    BatchedDrawCall second(list);
    second.Instances.Resize(2);
    Platform::MemoryClear(second.Instances.Get(), second.Instances.Count() * sizeof(ShaderObjectData));
    second.Instances[0].Raw[0].X = 22.0f;
    list->BatchedDrawCalls.Add(MoveTemp(second));

    BatchedDrawCall third(list);
    third.Instances.Resize(2);
    Platform::MemoryClear(third.Instances.Get(), third.Instances.Count() * sizeof(ShaderObjectData));
    third.Instances[0].Raw[0].X = 33.0f;
    third.Instances[1].Raw[0].X = 44.0f;
    list->BatchedDrawCalls.Add(MoveTemp(third));

    list->BuildObjectsBuffer();
    CHECK(list->BatchedDrawCalls[0].ObjectsStartIndex == 1);
    CHECK(list->BatchedDrawCalls[1].ObjectsStartIndex == 65534);
    CHECK(list->BatchedDrawCalls[2].ObjectsStartIndex == 65536);
    REQUIRE(list->ObjectBuffer.Data.Count() == 65538 * sizeof(ShaderObjectData));
    auto* objects = (const ShaderObjectData*)list->ObjectBuffer.Data.Get();
    CHECK(objects[65533].Raw[0].X == 11.0f);
    CHECK(objects[list->BatchedDrawCalls[1].ObjectsStartIndex].Raw[0].X == 22.0f);
    CHECK(objects[list->BatchedDrawCalls[2].ObjectsStartIndex].Raw[0].X == 33.0f);
    CHECK(objects[list->BatchedDrawCalls[2].ObjectsStartIndex + 1].Raw[0].X == 44.0f);

    list->BatchedDrawCalls[0].Instances.Resize(65531);
    list->BuildObjectsBuffer();
    CHECK(list->BatchedDrawCalls[1].ObjectsStartIndex == 65532);
    CHECK(list->BatchedDrawCalls[2].ObjectsStartIndex == 65534);
    objects = (const ShaderObjectData*)list->ObjectBuffer.Data.Get();
    CHECK(objects[list->BatchedDrawCalls[1].ObjectsStartIndex].Raw[0].X == 22.0f);
    CHECK(objects[list->BatchedDrawCalls[2].ObjectsStartIndex].Raw[0].X == 33.0f);
    CHECK(objects[list->BatchedDrawCalls[2].ObjectsStartIndex + 1].Raw[0].X == 44.0f);
}

TEST_CASE("Render list sorts large draw call batches without wrapping")
{
    REQUIRE(GPUDevice::Instance);
    auto* list = RenderList::GetFromPool();
    REQUIRE(list);
    SCOPE_EXIT { RenderList::ReturnToPool(list); };

    BatchTestMaterial material;
    DrawCall draw;
    draw.Material = &material;
    draw.InstanceCount = 1;
    DrawCallsList draws;
    for (int32 i = 0; i < 65537; i++)
    {
        if (i == 65536)
        {
            draw.SortKey = 1;
            draw.StencilValue = 1;
        }
        draws.Indices.Add(list->DrawCalls.Add(draw));
    }

    RenderContext context;
    list->SortDrawCalls(context, false, draws, list->DrawCalls);
    REQUIRE(draws.Batches.Count() == 2);
    CHECK(draws.Batches[0].StartIndex == 0);
    CHECK(draws.Batches[0].BatchSize == 65536);
    CHECK(draws.Batches[0].InstanceCount == 65536);
    CHECK(draws.Batches[1].StartIndex == 65536);
    CHECK(draws.Batches[1].BatchSize == 1);
    CHECK(draws.Batches[1].InstanceCount == 1);
}
