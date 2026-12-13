// Copyright (c) Wojciech Figat. All rights reserved.

#include "ParticleEmitterGraph.CPU.h"
#include "Engine/Core/Collections/Sorting.h"
#include "Engine/Content/Assets/Model.h"
#include "Engine/Renderer/RenderList.h"
#include "Engine/Graphics/RenderContext.h"
#include "Engine/Particles/ParticleEffect.h"
#include "Engine/Engine/Time.h"
#include "Engine/Profiler/ProfilerCPU.h"
#include "Engine/Debug/DebugDraw.h"

ThreadLocal<ParticleEmitterGraphCPUContext*> ParticleEmitterGraphCPUExecutor::Context;

namespace
{
    bool SortRibbonParticles(const int32& a, const int32& b, ParticleBufferCPUDataAccessor<float>* data)
    {
        return data->Get(a) < data->Get(b);
    }

    enum class OriginGraphStage { Spawn, Init, Update, Render };

    bool IsSupportedOriginModule(OriginGraphStage stage, uint16 id, bool gpu)
    {
        switch (stage)
        {
        case OriginGraphStage::Spawn:
            return id >= 100 && id <= 103;
        case OriginGraphStage::Init:
            return id == 201 || (id >= 202 && id <= 211) || id == 213 || id == 214 || (id >= 250 && id <= 263);
        case OriginGraphStage::Update:
            return (id >= 300 && id <= 301) || (id >= 303 && id <= 310) ||
                (id >= 330 && id <= 333) || (gpu && id == 334) || (id >= 350 && id <= 363);
        case OriginGraphStage::Render:
            return id >= 400 && id <= 405;
        }
        return false;
    }

    uint32 GetOriginPositionInputs(OriginGraphStage stage, uint16 id)
    {
        if (stage == OriginGraphStage::Init)
        {
            if (id == 209)
                return (1u << 0) | (1u << 1);
            if ((id >= 202 && id <= 211) || id == 214 || id == 250)
                return 1u << 0;
        }
        if (stage == OriginGraphStage::Update)
        {
            if ((id >= 305 && id <= 307) || id == 350)
                return 1u << 0;
            if (id >= 330 && id <= 333)
                return 1u << 5;
        }
        return 0;
    }

    bool IsOriginInvariantLeaf(const ParticleEmitterGraphCPUNode& node)
    {
        switch (node.GroupID)
        {
        case 2:
            return (node.TypeID >= 1 && node.TypeID <= 12) || (node.TypeID >= 15 && node.TypeID <= 18);
        case 6:
            return node.TypeID == 1 || node.TypeID == 2;
        case 7:
            return node.TypeID == 8;
        case 14:
            return (node.TypeID >= 102 && node.TypeID <= 112) || (node.TypeID >= 201 && node.TypeID <= 203) ||
                (node.TypeID >= 205 && node.TypeID <= 211) || node.TypeID == 301 || node.TypeID == 302;
        default:
            return false;
        }
    }

    enum class OriginValueKind { Unsupported, Invariant, Position };

    OriginValueKind ClassifyOriginValue(const GraphBox* output, int32& budget, bool& malformed, bool allowParticleData, bool supportsWorldDirection)
    {
        if (!output || !output->Parent)
        {
            malformed = true;
            return OriginValueKind::Unsupported;
        }
        if (--budget < 0)
            return OriginValueKind::Unsupported;

        const auto node = output->GetParent<ParticleEmitterGraphCPUNode>();
        bool negated;
        if (supportsWorldDirection && TryGetNormalizedEffectPosition<ParticleEmitterGraphCPUNode>(output, negated))
            return OriginValueKind::Invariant;
        if (!allowParticleData && node->GroupID == 14 && ((node->TypeID >= 102 && node->TypeID <= 112) || node->TypeID == 302))
            return OriginValueKind::Unsupported;
        if (node->Type == GRAPH_NODE_MAKE_TYPE(14, 200))
            return output->ID == 0 ? OriginValueKind::Position : OriginValueKind::Unsupported;
        if (IsOriginInvariantLeaf(*node))
            return OriginValueKind::Invariant;
        if (node->Type == GRAPH_NODE_MAKE_TYPE(7, 10) && output->ID == 1)
        {
            if (node->Values.IsEmpty())
            {
                malformed = true;
                return OriginValueKind::Unsupported;
            }
            const int32 count = (int32)node->Values[0];
            if (count < 0 || count > (node->Values.Count() - 1) / 2)
            {
                malformed = true;
                return OriginValueKind::Unsupported;
            }
            const auto time = node->TryGetBox(0);
            if (!time)
            {
                malformed = true;
                return OriginValueKind::Unsupported;
            }
            if (!time->HasConnection())
                return OriginValueKind::Invariant;
            if (time->Connections.Count() != 1 || !time->Connections[0] || !time->Connections[0]->Parent)
            {
                malformed = true;
                return OriginValueKind::Unsupported;
            }
            return ClassifyOriginValue(time->Connections[0], budget, malformed, allowParticleData, supportsWorldDirection) == OriginValueKind::Invariant
                ? OriginValueKind::Invariant : OriginValueKind::Unsupported;
        }
        if (node->GroupID == 14 && node->TypeID >= 213 && node->TypeID <= 216 && output->ID == 0)
        {
            if (node->Values.Count() < 2)
            {
                malformed = true;
                return OriginValueKind::Unsupported;
            }
            for (int32 id = 1; id <= 2; id++)
            {
                const auto input = node->TryGetBox(id);
                if (!input)
                    continue;
                if (input->Parent != node || (input->HasConnection() &&
                    (input->Connections.Count() != 1 || !input->Connections[0] || !input->Connections[0]->Parent)))
                {
                    malformed = true;
                    return OriginValueKind::Unsupported;
                }
                if (input->HasConnection() && ClassifyOriginValue(input->Connections[0], budget, malformed, allowParticleData, supportsWorldDirection) != OriginValueKind::Invariant)
                    return OriginValueKind::Unsupported;
            }
            return OriginValueKind::Invariant;
        }
        if (node->GroupID != 3 || (node->TypeID != 1 && node->TypeID != 2 && node->TypeID != 3 && node->TypeID != 5) || output->ID != 2)
            return OriginValueKind::Unsupported;

        const auto a = node->TryGetBox(0);
        const auto b = node->TryGetBox(1);
        if (!a || !b || a->Parent != node || b->Parent != node || node->Values.Count() < 2)
        {
            malformed = true;
            return OriginValueKind::Unsupported;
        }
        OriginValueKind inputs[2] = { OriginValueKind::Invariant, OriginValueKind::Invariant };
        const GraphBox* boxes[2] = { a, b };
        for (int32 i = 0; i < 2; i++)
        {
            const auto box = boxes[i];
            if (!box->HasConnection())
                continue;
            if (box->Connections.Count() != 1 || !box->Connections[0] || !box->Connections[0]->Parent)
            {
                malformed = true;
                return OriginValueKind::Unsupported;
            }
            inputs[i] = ClassifyOriginValue(box->Connections[0], budget, malformed, allowParticleData, supportsWorldDirection);
            if (inputs[i] == OriginValueKind::Unsupported)
                return OriginValueKind::Unsupported;
        }
        if (inputs[0] == OriginValueKind::Invariant && inputs[1] == OriginValueKind::Invariant)
            return OriginValueKind::Invariant;
        // The CPU math executor casts the right operand to the left operand's type.
        if ((node->TypeID == 1 || node->TypeID == 2) && inputs[0] == OriginValueKind::Position && inputs[1] == OriginValueKind::Invariant)
            return OriginValueKind::Position;
        return OriginValueKind::Unsupported;
    }

    ParticleOriginGraphValidation CheckOriginModules(OriginGraphStage stage, Span<ParticleEmitterGraphCPUNode*> modules,
                                                     bool& hasPositionInitializer, bool requireConnectedPositions, bool supportsWorldDirection)
    {
        ParticleOriginGraphValidation result;
        if (modules.Length() < 0 || (modules.Length() != 0 && !modules.Get()))
        {
            result.Issue = ParticleOriginGraphIssue::MalformedGraph;
            return result;
        }
        for (int32 i = 0; i < modules.Length(); i++)
        {
            const auto node = modules[i];
            if (!node)
            {
                result.Issue = ParticleOriginGraphIssue::MalformedGraph;
                return result;
            }
            result.NodeId = node->ID;
            result.BoxId = -1;
            if (node->GroupID != 15 || !IsSupportedOriginModule(stage, node->TypeID, requireConnectedPositions))
            {
                result.Issue = ParticleOriginGraphIssue::UnsupportedModule;
                return result;
            }
            if (stage == OriginGraphStage::Render && node->TypeID == 402)
            {
                if (node->Values.Count() <= 2)
                {
                    result.Issue = ParticleOriginGraphIssue::MalformedGraph;
                    return result;
                }
                const auto sortMode = (ParticleSortMode)node->Values[2].AsInt;
                if (sortMode != ParticleSortMode::None && sortMode != ParticleSortMode::ViewDepth && sortMode != ParticleSortMode::ViewDistance)
                {
                    result.Issue = ParticleOriginGraphIssue::UnsupportedModule;
                    return result;
                }
            }
            const uint32 positionInputs = GetOriginPositionInputs(stage, node->TypeID);
            if (stage == OriginGraphStage::Init && positionInputs != 0)
                hasPositionInitializer = true;
            for (int32 id = 0; id < 32; id++)
            {
                if ((positionInputs & (1u << id)) != 0 && !node->TryGetBox(id))
                {
                    result.Issue = ParticleOriginGraphIssue::MissingPositionInput;
                    result.BoxId = id;
                    return result;
                }
                if (requireConnectedPositions && (positionInputs & (1u << id)) != 0 && !node->TryGetBox(id)->HasConnection())
                {
                    result.Issue = ParticleOriginGraphIssue::UnsupportedPositionDefault;
                    result.BoxId = id;
                    return result;
                }
            }
            for (int32 boxIndex = 0; boxIndex < node->Boxes.Count(); boxIndex++)
            {
                const auto& box = node->Boxes[boxIndex];
                if (box.Parent != node || !box.HasConnection())
                    continue;
                result.BoxId = box.ID;
                if (box.Connections.Count() != 1 || !box.Connections[0] || !box.Connections[0]->Parent)
                {
                    result.Issue = ParticleOriginGraphIssue::MalformedGraph;
                    return result;
                }
                int32 budget = PARTICLE_EMITTER_MAX_CALL_STACK;
                bool malformed = false;
                const auto valueKind = ClassifyOriginValue(box.Connections[0], budget, malformed, stage != OriginGraphStage::Spawn, supportsWorldDirection);
                if (malformed)
                {
                    result.Issue = ParticleOriginGraphIssue::MalformedGraph;
                    return result;
                }
                if (box.ID < 32 && (positionInputs & (1u << box.ID)) != 0)
                {
                    if (valueKind != OriginValueKind::Position)
                    {
                        result.Issue = ParticleOriginGraphIssue::UnsupportedPositionInput;
                        return result;
                    }
                }
                else if (valueKind != OriginValueKind::Invariant)
                {
                    result.Issue = ParticleOriginGraphIssue::UnsupportedValueInput;
                    return result;
                }
            }
        }
        return ParticleOriginGraphValidation();
    }
}

ParticleOriginGraphValidation ValidateParticleOriginGraphCPU(ParticlesSimulationSpace space, Span<ParticleEmitterGraphCPUNode*> spawn,
                                                               Span<ParticleEmitterGraphCPUNode*> init, Span<ParticleEmitterGraphCPUNode*> update,
                                                               Span<ParticleEmitterGraphCPUNode*> render, bool requireConnectedPositions, bool supportsWorldDirection)
{
    ParticleOriginGraphValidation result;
    if (space != ParticlesSimulationSpace::World)
    {
        result.Issue = ParticleOriginGraphIssue::NotWorldSpace;
        return result;
    }
    bool hasPositionInitializer = false;
    result = CheckOriginModules(OriginGraphStage::Spawn, spawn, hasPositionInitializer, requireConnectedPositions, supportsWorldDirection);
    if (result.Issue != ParticleOriginGraphIssue::None)
        return result;
    result = CheckOriginModules(OriginGraphStage::Init, init, hasPositionInitializer, requireConnectedPositions, supportsWorldDirection);
    if (result.Issue != ParticleOriginGraphIssue::None)
        return result;
    result = CheckOriginModules(OriginGraphStage::Update, update, hasPositionInitializer, requireConnectedPositions, supportsWorldDirection);
    if (result.Issue != ParticleOriginGraphIssue::None)
        return result;
    result = CheckOriginModules(OriginGraphStage::Render, render, hasPositionInitializer, requireConnectedPositions, supportsWorldDirection);
    if (result.Issue != ParticleOriginGraphIssue::None)
        return result;
    if (!hasPositionInitializer)
        result.Issue = ParticleOriginGraphIssue::MissingPositionInitializer;
    return result;
}

ParticleOriginGraphValidation ParticleEmitterGraphCPU::ValidateOriginRelativeCPU() const
{
    return ValidateParticleOriginGraphCPU(SimulationSpace,
        Span<ParticleEmitterGraphCPUNode*>(SpawnModules.Get(), SpawnModules.Count()),
        Span<ParticleEmitterGraphCPUNode*>(InitModules.Get(), InitModules.Count()),
        Span<ParticleEmitterGraphCPUNode*>(UpdateModules.Get(), UpdateModules.Count()),
        Span<ParticleEmitterGraphCPUNode*>(RenderModules.Get(), RenderModules.Count()));
}

ParticleOriginGraphValidation ParticleEmitterGraphCPU::ValidateOriginRelativeGPU(bool supportsWorldDirection) const
{
    return ValidateParticleOriginGraphCPU(SimulationSpace,
        Span<ParticleEmitterGraphCPUNode*>(SpawnModules.Get(), SpawnModules.Count()),
        Span<ParticleEmitterGraphCPUNode*>(InitModules.Get(), InitModules.Count()),
        Span<ParticleEmitterGraphCPUNode*>(UpdateModules.Get(), UpdateModules.Count()),
        Span<ParticleEmitterGraphCPUNode*>(RenderModules.Get(), RenderModules.Count()), true, supportsWorldDirection);
}

void ParticleEmitterGraphCPUExecutor::ProcessGroupMath(Box* box, Node* node, Value& value)
{
    const auto& context = *Context.Get();
    bool negated;
    if (context.Emitter->SimulationSpace == ParticlesSimulationSpace::World && context.Data->SimulationOrigin.IsInitialized() &&
        TryGetNormalizedEffectPosition<Node>(box, negated))
    {
        Float3 direction;
        if (!ParticleSimulationOrigin::TryGetWorldDirection(Double3(context.Effect->GetPosition()), true, direction))
        {
            OnError(node, box, TEXT("Cannot compute a world direction from a non-finite effect position."));
            value = Value::Zero;
            return;
        }
        value = negated ? -direction : direction;
        return;
    }
    VisjectExecutor::ProcessGroupMath(box, node, value);
}

void ParticleEmitterGraphCPU::CreateDefault()
{
    // Create node
    const auto rootNode = &Nodes.AddOne();
    rootNode->ID = 1;
    rootNode->Type = PARTICLE_EMITTER_ROOT_NODE_TYPE;
    rootNode->Values.Resize(6);
    rootNode->Values[0] = 1000; // Capacity
    rootNode->Values[1] = (int32)ParticlesSimulationMode::Default; // Simulation Mode
    rootNode->Values[2] = (int32)ParticlesSimulationSpace::Local; // Simulation Space
    rootNode->Values[3] = true; // Enable Pooling
    rootNode->Values[4] = Variant(BoundingBox(Vector3(-1000.0f), Vector3(1000.0f))); // Custom Bounds
    rootNode->Values[5] = true; // Use Auto Bounds

    // Mark as root
    Root = rootNode;
}

bool ParticleEmitterGraphCPU::Load(ReadStream* stream, bool loadMeta)
{
    if (Base::Load(stream, loadMeta))
        return true;

    // Assign the offset in the sorted indices buffer to the rendering modules
    uint32 lastSortModuleSortedIndicesOffset = 0xFFFFFFFF;
    uint32 sortedIndicesOffset = 0;
    for (int32 i = 0; i < RenderModules.Count(); i++)
    {
        const auto module = RenderModules[i];
        module->SortedIndicesOffset = lastSortModuleSortedIndicesOffset;

        // Older render modules enabled Forward before opaque particles had a GBuffer pass.
        const int32 drawModesIndex = module->TypeID == 400 ? 3 : (module->TypeID == 403 ? 4 : (module->TypeID == 404 ? 6 : -1));
        if (drawModesIndex >= 0 && module->Values.Count() == drawModesIndex + 1)
        {
            const auto drawModes = (DrawPass)module->Values[drawModesIndex].AsInt;
            if (EnumHasAnyFlags(drawModes, DrawPass::Forward))
                module->Values[drawModesIndex] = (int32)(drawModes | DrawPass::GBuffer);
        }

        if (module->TypeID == 402 && (ParticleSortMode)module->Values[2].AsInt != ParticleSortMode::None)
        {
            // Allocate sorted indices buffer space for sorting modules
            lastSortModuleSortedIndicesOffset = sortedIndicesOffset;
            module->SortedIndicesOffset = sortedIndicesOffset;
            sortedIndicesOffset += Capacity * sizeof(int32);
        }
    }

    // Assign ribbon modules offset in the sorted ribbon particles indices buffer
    int32 ribbonOrderOffset = 0;
    for (int32 i = 0; i < RibbonRenderingModules.Count(); i++)
    {
        const auto module = RibbonRenderingModules[i];
        module->RibbonOrderOffset = ribbonOrderOffset;
        ribbonOrderOffset += Capacity;
    }

    // Initialize default particle data
    _defaultParticleData.Resize(Layout.Size);
    for (int32 i = 0; i < Layout.Attributes.Count(); i++)
    {
        const auto& attr = Layout.Attributes[i];
        switch (attr.ValueType)
        {
#define SETUP_ATTR(type, valueType, getter) \
        case ParticleAttribute::ValueTypes::valueType: \
            *(type*)(_defaultParticleData.Get() + attr.Offset) = AttributesDefaults[i].getter; \
            break
        SETUP_ATTR(float, Float, AsFloat);
        SETUP_ATTR(Float2, Float2, AsFloat2());
        SETUP_ATTR(Float3, Float3, AsFloat3());
        SETUP_ATTR(Float4, Float4, AsFloat4());
        SETUP_ATTR(int32, Int, AsInt);
        SETUP_ATTR(uint32, Uint, AsUint);
#undef SETUP_ATTR
        default: ;
        }
    }

    return false;
}

void ParticleEmitterGraphCPU::InitializeNode(Node* node)
{
    // Skip if already initialized
    if (node->Used)
        return;

    Base::InitializeNode(node);

    switch (node->Type)
    {
    // Position (spiral)
    case GRAPH_NODE_MAKE_TYPE(15, 214):
        node->CustomDataOffset = CustomDataSize;
        CustomDataSize += sizeof(float);
        break;
    }
}

ParticleEmitterGraphCPUExecutor::ParticleEmitterGraphCPUExecutor(ParticleEmitterGraphCPU& graph)
    : _graph(graph)
{
    _perGroupProcessCall[3] = (ProcessBoxHandler)&ParticleEmitterGraphCPUExecutor::ProcessGroupMath;
    _perGroupProcessCall[5] = (ProcessBoxHandler)&ParticleEmitterGraphCPUExecutor::ProcessGroupTextures;
    _perGroupProcessCall[6] = (ProcessBoxHandler)&ParticleEmitterGraphCPUExecutor::ProcessGroupParameters;
    _perGroupProcessCall[7] = (ProcessBoxHandler)&ParticleEmitterGraphCPUExecutor::ProcessGroupTools;
    _perGroupProcessCall[14] = (ProcessBoxHandler)&ParticleEmitterGraphCPUExecutor::ProcessGroupParticles;
    _perGroupProcessCall[16] = (ProcessBoxHandler)&ParticleEmitterGraphCPUExecutor::ProcessGroupFunction;
}

void ParticleEmitterGraphCPUExecutor::Init(ParticleEmitter* emitter, ParticleEffect* effect, ParticleEmitterInstance& data, float dt)
{
    auto& contextPtr = Context.Get();
    if (!contextPtr)
        contextPtr = New<ParticleEmitterGraphCPUContext>();
    auto& context = *contextPtr;
    context.GraphStack.Clear();
    context.GraphStack.Push(&_graph);
    context.Data = &data;
    context.Emitter = emitter;
    context.Effect = effect;
    context.DeltaTime = dt;
    context.ParticleIndex = 0;
    context.ViewTask = effect->GetRenderTask();
    context.CallStackSize = 0;
    context.Functions.Clear();
    for (int32 i = 0; i < PARTICLE_ATTRIBUTES_MAX_COUNT; i++)
        context.AttributesRemappingTable[i] = i;
}

bool ParticleEmitterGraphCPUExecutor::ComputeBounds(ParticleEmitter* emitter, ParticleEffect* effect, ParticleEmitterInstance& data, BoundingBox& result)
{
    // CPU particles bounds calculation
    if (emitter->SimulationMode == ParticlesSimulationMode::CPU &&
        emitter->UseAutoBounds &&
        data.Version == _graph.Version &&
        data.Buffer &&
        data.Buffer->CPU.Count != 0 &&
        _graph._attrPosition != -1)
    {
        const int32 count = data.Buffer->CPU.Count;
        byte* bufferPtr = data.Buffer->CPU.Buffer.Get();
        auto layout = data.Buffer->Layout;
        const int32 stride = data.Buffer->Stride;

        // Build sphere bounds out of all living particles positions
        byte* positionPtr = bufferPtr + layout->Attributes[_graph._attrPosition].Offset;
#if 0
        BoundingSphere sphere(*((Float3*)positionPtr), 0.0f);
        for (int32 particleIndex = 0; particleIndex < count; particleIndex++)
        {
            BoundingSphere::Merge(sphere, *((Float3*)positionPtr), &sphere);
            positionPtr += stride;
        }
#endif
#if 0
        BoundingSphere sphere;
        {
            // Find the center of all points
            Vector3 center = Vector3::Zero;
            for (int32 i = 0; i < count; i++)
            {
                Vector3::Add(*((Float3*)positionPtr), center, &center);
                positionPtr += stride;
            }
            center /= static_cast<float>(count);

            // Find the radius of the sphere
            float radius = 0.0f;
            positionPtr = bufferPtr + layout->Attributes[_attrPosition].Offset;
            for (int32 i = 0; i < count; i++)
            {
                // We are doing a relative distance comparison to find the maximum distance from the center of our sphere
                const float distance = Float3::DistanceSquared(center, *(Float3*)positionPtr);
                positionPtr += stride;

                if (distance > radius)
                    radius = distance;
            }
            radius = Math::Sqrt(radius);

            // Construct the sphere
            sphere.Center = center;
            sphere.Radius = radius;
        }
#endif
#if 1
        BoundingSphere sphere;
        {
            BoundingBox box = BoundingBox::Empty;
            for (int32 particleIndex = 0; particleIndex < count; particleIndex++)
            {
                Float3 position = *(Float3*)positionPtr;
#if ENABLE_ASSERTION
                if (!position.IsNanOrInfinity())
#endif
                {
                    Vector3::Min(box.Minimum, position, box.Minimum);
                    Vector3::Max(box.Maximum, position, box.Maximum);
                }
                positionPtr += stride;
            }
            BoundingSphere::FromBox(box, sphere);
#if ENABLE_ASSERTION
            if (isnan(sphere.Radius) || isinf(sphere.Radius) || sphere.Center.IsNanOrInfinity())
            {
                // Handle issues with data
                sphere.Center = _graph.SimulationSpace == ParticlesSimulationSpace::Local || data.SimulationOrigin.IsInitialized()
                    ? Vector3::Zero : effect->GetPosition();
                sphere.Radius = 1000000000.0f;
            }
#endif
        }
#endif
        CHECK_RETURN(!isnan(sphere.Radius) && !isinf(sphere.Radius) && !sphere.Center.IsNanOrInfinity(), false);

        // Expand sphere based on the render modules rules (sprite or mesh size)
        for (int32 moduleIndex = 0; moduleIndex < emitter->Graph.RenderModules.Count(); moduleIndex++)
        {
            const auto module = emitter->Graph.RenderModules[moduleIndex];
            switch (module->TypeID)
            {
            // Sprite Rendering
            case 400:
            {
                if (_graph._attrSpriteSize != -1)
                {
                    // Find the maximum local bounds of the particle sprite
                    Vector2 maxSpriteSize = Vector2::Zero;
                    byte* spriteSize = bufferPtr + layout->Attributes[_graph._attrSpriteSize].Offset;
                    for (int32 i = 0; i < count; i++)
                    {
                        Vector2::Max(*((Vector2*)spriteSize), maxSpriteSize, maxSpriteSize);
                        spriteSize += stride;
                    }
                    CHECK_RETURN(!maxSpriteSize.IsNanOrInfinity(), false);

                    // Enlarge the emitter bounds sphere
                    sphere.Radius += maxSpriteSize.MaxValue();
                }
                break;
            }
            // Light Rendering
            case 401:
            {
                // Prepare graph data
                Init(emitter, effect, data);
                auto& context = *Context.Get();

                // Find the maximum radius of the particle light
                float maxRadius = 0.0f;
                for (int32 particleIndex = 0; particleIndex < count; particleIndex++)
                {
                    context.ParticleIndex = particleIndex;
                    const float radius = (float)GetValue(module->GetBox(1), 3);
                    if (radius > maxRadius)
                        maxRadius = radius;
                }
                CHECK_RETURN(!isnan(maxRadius) && !isinf(maxRadius), false);

                // Enlarge the emitter bounds sphere
                sphere.Radius += maxRadius;

                break;
            }
            // Model Rendering
            case 403:
            {
                const auto modelAsset = (Model*)module->Assets[0].Get();
                if (!modelAsset ||
                    !modelAsset->IsLoaded() ||
                    !modelAsset->CanBeRendered())
                    break;

                if (_graph._attrScale != -1)
                {
                    // Find the maximum local bounds of the particle model
                    Float3 maxScale = Float3::Zero;
                    byte* scale = bufferPtr + layout->Attributes[_graph._attrScale].Offset;
                    for (int32 i = 0; i < count; i++)
                    {
                        Float3::Max(*((Float3*)scale), maxScale, maxScale);
                        scale += stride;
                    }

                    // Enlarge the emitter bounds sphere
                    BoundingBox box = modelAsset->GetBox();
                    BoundingSphere bounds;
                    BoundingSphere::FromBox(box, bounds);
                    sphere.Radius += maxScale.MaxValue() * bounds.Radius;
                }
                break;
            }
            // Ribbon Rendering
            case 404:
            {
                if (_graph._attrRibbonWidth != -1)
                {
                    // Find the maximum ribbon width of the particle
                    float maxRibbonWidth = 0.0f;
                    byte* ribbonWidth = bufferPtr + layout->Attributes[_graph._attrRibbonWidth].Offset;
                    for (int32 i = 0; i < count; i++)
                    {
                        maxRibbonWidth = Math::Max(*((float*)ribbonWidth), maxRibbonWidth);
                        ribbonWidth += stride;
                    }
                    CHECK_RETURN(!isnan(maxRibbonWidth) && !isinf(maxRibbonWidth), false);

                    // Enlarge the emitter bounds sphere
                    sphere.Radius += maxRibbonWidth * 0.5f;
                }
                break;
            }
            // Volumetric Fog Rendering
            case 405:
            {
                // Find the maximum radius of the particle
                float maxRadius = 0.0f;
                if (_graph._attrRadius != -1)
                {
                    byte* radius = bufferPtr + layout->Attributes[_graph._attrRadius].Offset;
                    for (int32 i = 0; i < count; i++)
                    {
                        maxRadius = Math::Max(*((float*)radius), maxRadius);
                        radius += stride;
                    }
                    CHECK_RETURN(!isnan(maxRadius) && !isinf(maxRadius), false);
                }
                else
                {
                    maxRadius = 100.0f;
                }

                // Enlarge the emitter bounds sphere
                sphere.Radius += maxRadius;
            }
            break;
            }
        }

        // Convert sphere into bounding box
        if (emitter->SimulationSpace == ParticlesSimulationSpace::World && data.SimulationOrigin.IsInitialized())
        {
            sphere.Center += Vector3(data.SimulationOrigin.GetOrigin());
            CHECK_RETURN(!sphere.Center.IsNanOrInfinity(), false);
        }
        BoundingBox::FromSphere(sphere, result);
        return true;
    }

    if (emitter->SimulationSpace == ParticlesSimulationSpace::Local)
    {
        result = emitter->CustomBounds;
    }
    else
    {
        Matrix world;
        effect->GetLocalToWorldMatrix(world);
        if (data.SimulationOrigin.IsInitialized())
            world.SetTranslation(Float3::Zero);
        BoundingBox::Transform(emitter->CustomBounds, world, result);
        if (data.SimulationOrigin.IsInitialized())
        {
            result.Minimum += effect->GetPosition();
            result.Maximum += effect->GetPosition();
        }
    }
    return true;
}

void ParticleEmitterGraphCPUExecutor::Draw(ParticleEmitter* emitter, ParticleEffect* effect, ParticleEmitterInstance& data, RenderContext& renderContext, Matrix& transform)
{
    if (!emitter->IsUsingLights ||
        _graph._attrPosition == -1 ||
        data.Version != _graph.Version)
        return;

    // Prepare particles buffer access
    auto buffer = data.Buffer;
    byte* positionPtr = buffer->CPU.Buffer.Get() + buffer->Layout->Attributes[_graph._attrPosition].Offset;
    const int32 count = buffer->CPU.Count;
    const int32 stride = buffer->Stride;

    // Prepare graph data
    Init(emitter, effect, data);
    auto& context = *Context.Get();

    // Draw lights
    for (int32 moduleIndex = 0; moduleIndex < emitter->Graph.LightModules.Count(); moduleIndex++)
    {
        const auto module = emitter->Graph.LightModules[moduleIndex];
        ASSERT(module->TypeID == 401);

        RenderPointLightData lightData;
        lightData.MinRoughness = 0.04f;
        lightData.ShadowsDistance = 2000.0f;
        lightData.ShadowsStrength = 0.0f;
        lightData.ShadowsUpdateRate = 1.0f;
        lightData.ShadowsUpdateRateAtDistance = 0.5f;
        lightData.Direction = Float3::Forward;
        lightData.ShadowsFadeDistance = 50.0f;
        lightData.ShadowsNormalOffsetScale = 10.0f;
        lightData.ShadowsDepthBias = 0.5f;
        lightData.ShadowsSharpness = 1.0f;
        lightData.UseInverseSquaredFalloff = false;
        lightData.VolumetricScatteringIntensity = 1.0f;

        for (int32 particleIndex = 0; particleIndex < count; particleIndex++)
        {
            context.ParticleIndex = particleIndex;

            const Vector4 color = (Vector4)GetValue(module->GetBox(0), 2);
            const float radius = (float)GetValue(module->GetBox(1), 3);
            const float fallOffExponent = (float)GetValue(module->GetBox(2), 4);

            lightData.Color = Float3(color) * color.W;
            lightData.Radius = radius;
            lightData.FallOffExponent = fallOffExponent;

            Float3::Transform(*(Float3*)positionPtr, transform, lightData.Position);

            renderContext.List->PointLights.Add(lightData);

            positionPtr += stride;
        }
    }
}

#if USE_EDITOR

void ParticleEmitterGraphCPUExecutor::DrawDebug(ParticleEmitter* emitter, ParticleEffect* effect, ParticleEmitterInstance& data)
{
    // Prepare graph data
    Init(emitter, effect, data);
    Transform transform = emitter->SimulationSpace == ParticlesSimulationSpace::Local ? effect->GetTransform() : Transform::Identity;
    if (emitter->SimulationSpace == ParticlesSimulationSpace::World && data.SimulationOrigin.IsInitialized())
        transform = Transform(Vector3(data.SimulationOrigin.GetOrigin()));

    // Draw modules
    for (auto module : emitter->Graph.SpawnModules)
        DebugDrawModule(module, transform);
    for (auto module : emitter->Graph.InitModules)
        DebugDrawModule(module, transform);
    for (auto module : emitter->Graph.UpdateModules)
        DebugDrawModule(module, transform);
}

#endif

void ParticleEmitterGraphCPUExecutor::Update(ParticleEmitter* emitter, ParticleEffect* effect, ParticleEmitterInstance& data, float dt, bool canSpawn)
{
    // Prepare data
    Init(emitter, effect, data, dt);
    auto& context = Context.Get();
    auto& cpu = data.Buffer->CPU;

    // Update particles
    if (cpu.Count > 0)
    {
        PROFILE_CPU_NAMED("Update");
        for (int32 i = 0; i < _graph.UpdateModules.Count(); i++)
        {
            ProcessModule(_graph.UpdateModules[i], 0, cpu.Count);
        }
    }

    // Dead particles removal
    if (_graph._attrAge != -1 && _graph._attrLifetime != -1)
    {
        PROFILE_CPU_NAMED("Age kill");
        byte* agePtr = cpu.Buffer.Get() + data.Buffer->Layout->Attributes[_graph._attrAge].Offset;
        byte* lifetimePtr = cpu.Buffer.Get() + data.Buffer->Layout->Attributes[_graph._attrLifetime].Offset;
        for (int32 particleIndex = 0; particleIndex < cpu.Count; particleIndex++)
        {
            if (*(float*)agePtr >= *(float*)lifetimePtr)
            {
                cpu.Count--;
                Platform::MemoryCopy(data.Buffer->GetParticleCPU(particleIndex), data.Buffer->GetParticleCPU(cpu.Count), data.Buffer->Stride);
                particleIndex--;
            }
            else
            {
                agePtr += data.Buffer->Stride;
                lifetimePtr += data.Buffer->Stride;
            }
        }
    }

#if BUILD_DEBUG && 0
    // Debug validation for NANs in data
    if (_graph._attrPosition != -1)
    {
        byte* positionPtr = cpu.Buffer.Get() + data.Buffer->Layout->Attributes[_graph._attrPosition].Offset;
        for (int32 particleIndex = 0; particleIndex < cpu.Count; particleIndex++)
        {
            Float3 pos = *((Float3*)positionPtr);
            ASSERT(!pos.IsNanOrInfinity());
            positionPtr += data.Buffer->Stride;
        }
    }
#endif

    // Euler integration
    if (_graph._attrPosition != -1 && _graph._attrVelocity != -1)
    {
        PROFILE_CPU_NAMED("Euler Integration");
        byte* positionPtr = cpu.Buffer.Get() + data.Buffer->Layout->Attributes[_graph._attrPosition].Offset;
        byte* velocityPtr = cpu.Buffer.Get() + data.Buffer->Layout->Attributes[_graph._attrVelocity].Offset;
        for (int32 particleIndex = 0; particleIndex < cpu.Count; particleIndex++)
        {
            *((Float3*)positionPtr) += *((Float3*)velocityPtr) * dt;
            positionPtr += data.Buffer->Stride;
            velocityPtr += data.Buffer->Stride;
        }
    }

    // Angular Euler Integration
    if (_graph._attrRotation != -1 && _graph._attrAngularVelocity != -1)
    {
        PROFILE_CPU_NAMED("Angular Euler Integration");
        byte* rotationPtr = cpu.Buffer.Get() + data.Buffer->Layout->Attributes[_graph._attrRotation].Offset;
        byte* angularVelocityPtr = cpu.Buffer.Get() + data.Buffer->Layout->Attributes[_graph._attrAngularVelocity].Offset;
        for (int32 particleIndex = 0; particleIndex < cpu.Count; particleIndex++)
        {
            *((Float3*)rotationPtr) += *((Float3*)angularVelocityPtr) * dt;
            rotationPtr += data.Buffer->Stride;
            angularVelocityPtr += data.Buffer->Stride;
        }
    }

    // Spawn particles
    int32 spawnCount = data.CustomSpawnCount;
    data.CustomSpawnCount = 0;
    if (canSpawn)
    {
        PROFILE_CPU_NAMED("Spawn");
        for (int32 i = 0; i < _graph.SpawnModules.Count(); i++)
        {
            spawnCount += ProcessSpawnModule(i);
        }

        const int32 countBefore = data.Buffer->CPU.Count;
        const int32 countAfter = Math::Min(data.Buffer->CPU.Count + spawnCount, data.Buffer->Capacity);
        spawnCount = countAfter - countBefore;
        if (spawnCount != 0)
        {
            PROFILE_CPU_NAMED("Init");

            // Spawn particles
            data.Buffer->CPU.Count = countAfter;

            // Initialize particles data
            //Platform::MemoryClear(data.Buffer->GetParticleCPU(countBefore), spawnCount * data.Buffer->Stride);
            for (int32 i = 0; i < spawnCount; i++)
                Platform::MemoryCopy(data.Buffer->GetParticleCPU(countBefore + i), _graph._defaultParticleData.Get(), data.Buffer->Stride);

            // Initialize particles
            for (int32 i = 0; i < _graph.InitModules.Count(); i++)
            {
                ProcessModule(_graph.InitModules[i], countBefore, countAfter);
            }
        }
    }

    if (_graph.RibbonRenderingModules.HasItems())
    {
        // Sort ribbon particles
        PROFILE_CPU_NAMED("Ribbon");
        if (cpu.RibbonOrder.IsEmpty())
        {
            cpu.RibbonOrder.Resize(_graph.RibbonRenderingModules.Count() * data.Buffer->Capacity);
        }
        ASSERT(cpu.RibbonOrder.Count() == _graph.RibbonRenderingModules.Count() * data.Buffer->Capacity);
        for (int32 i = 0; i < _graph.RibbonRenderingModules.Count(); i++)
        {
            const auto module = _graph.RibbonRenderingModules[i];
            ParticleBufferCPUDataAccessor<float> sortKeyData(data.Buffer, emitter->Graph.Layout.GetAttributeOffset(module->Attributes[1]));
            int32* ribbonOrderData = cpu.RibbonOrder.Get() + module->RibbonOrderOffset;

            for (int32 j = 0; j < cpu.Count; j++)
            {
                ribbonOrderData[j] = j;
            }

            if (sortKeyData.IsValid() && data.Buffer->CPU.Count == cpu.Count)
            {
                Sorting::SortArray(ribbonOrderData, cpu.Count, SortRibbonParticles, &sortKeyData);
            }
        }
    }
}

int32 ParticleEmitterGraphCPUExecutor::UpdateSpawn(ParticleEmitter* emitter, ParticleEffect* effect, ParticleEmitterInstance& data, float dt)
{
    PROFILE_CPU_NAMED("Spawn");

    // Prepare data
    Init(emitter, effect, data, dt);

    // Spawn particles
    int32 spawnCount = data.CustomSpawnCount;
    data.CustomSpawnCount = 0;
    for (int32 i = 0; i < _graph.SpawnModules.Count(); i++)
    {
        spawnCount += ProcessSpawnModule(i);
    }

    return spawnCount;
}

VisjectExecutor::Value ParticleEmitterGraphCPUExecutor::eatBox(Node* caller, Box* box)
{
    // Check if graph is looped or is too deep
    auto& context = *Context.Get();
    if (context.CallStackSize >= PARTICLE_EMITTER_MAX_CALL_STACK)
    {
        OnError(caller, box, TEXT("Graph is looped or too deep!"));
        return Value::Zero;
    }
#if !BUILD_RELEASE
    if (box == nullptr)
    {
        OnError(caller, box, TEXT("Null graph box!"));
        return Value::Zero;
    }
#endif

    // Add to the calling stack
    context.CallStack[context.CallStackSize++] = caller;

    // Call per group custom processing event
    Value value;
    const auto parentNode = box->GetParent<Node>();
    const ProcessBoxHandler func = _perGroupProcessCall[parentNode->GroupID];
    (this->*func)(box, parentNode, value);

    // Remove from the calling stack
    context.CallStackSize--;

    return value;
}

VisjectExecutor::Graph* ParticleEmitterGraphCPUExecutor::GetCurrentGraph() const
{
    auto& context = *Context.Get();
    return (Graph*)context.GraphStack.Peek();
}
