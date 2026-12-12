// Copyright (c) Wojciech Figat. All rights reserved.

#include "ParticlesSimulation.h"
#include "ParticleSystem.h"
#include "ParticleEmitter.h"
#include "Particles.h"
#include "ParticlesData.h"
#include "Engine/Graphics/GPUBuffer.h"
#include "Engine/Graphics/GPUDevice.h"

namespace
{
    bool TryParticleOffset(const Double3& value, Float3& result)
    {
        if (value.IsNanOrInfinity() || Math::Abs(value.X) > MAX_float || Math::Abs(value.Y) > MAX_float || Math::Abs(value.Z) > MAX_float)
            return false;
        result = Float3(value);
        return !result.IsNanOrInfinity();
    }

    bool IsValidRebaseBuffer(const ParticleBuffer& buffer, int32 positionOffset)
    {
        return buffer.Mode == ParticlesSimulationMode::CPU && buffer.CPU.Count >= 0 && buffer.Capacity >= buffer.CPU.Count &&
            buffer.Stride >= (int32)sizeof(Float3) && positionOffset >= 0 && positionOffset <= buffer.Stride - (int32)sizeof(Float3) &&
            (int64)buffer.CPU.Count * buffer.Stride <= buffer.CPU.Buffer.Count();
    }

    bool IsValidRebaseDistance(double value)
    {
        return value >= 0.0 && !isnan(value) && !isinf(value);
    }
}

bool ParticleSimulationOrigin::TryGetWorldDirection(const Double3& worldPosition, bool preserveSmallMagnitude, Float3& direction)
{
    if (worldPosition.IsNanOrInfinity())
        return false;
    const double scale = Math::Max(Math::Abs(worldPosition.X), Math::Max(Math::Abs(worldPosition.Y), Math::Abs(worldPosition.Z)));
    if (scale == 0.0)
    {
        direction = Float3::Zero;
        return true;
    }
    const Double3 scaled = worldPosition / scale;
    const double length = Math::Sqrt(scaled.X * scaled.X + scaled.Y * scaled.Y + scaled.Z * scaled.Z);
    direction = preserveSmallMagnitude && scale < ZeroTolerance / length
        ? Float3(worldPosition) : Float3(scaled / length);
    return true;
}

bool ParticleSimulationOrigin::Initialize(const Double3& origin)
{
    if (_initialized || origin.IsNanOrInfinity())
        return false;
    _origin = origin;
    _initialized = true;
    return true;
}

void ParticleSimulationOrigin::Clear()
{
    _origin = Double3::Zero;
    _initialized = false;
}

bool ParticleSimulationOrigin::TryGetRelativePosition(const Double3& worldPosition, Float3& relativePosition) const
{
    if (!_initialized || worldPosition.IsNanOrInfinity())
        return false;
    return TryParticleOffset(worldPosition - _origin, relativePosition);
}

bool ParticleSimulationOrigin::TryGetRelativePosition(const Double3& worldOrigin, const Float3& worldOffset, Float3& relativePosition) const
{
    if (!_initialized || worldOrigin.IsNanOrInfinity() || worldOffset.IsNanOrInfinity())
        return false;
    return TryParticleOffset((worldOrigin - _origin) + Double3(worldOffset), relativePosition);
}

bool ParticleSimulationOrigin::TryGetViewTranslation(const Double3& viewOrigin, Float3& translation) const
{
    if (!_initialized || viewOrigin.IsNanOrInfinity())
        return false;
    return TryParticleOffset(_origin - viewOrigin, translation);
}

bool ParticleSimulationOrigin::TryGetViewPosition(const Float3& relativePosition, const Double3& viewOrigin, Float3& viewPosition) const
{
    if (!_initialized || relativePosition.IsNanOrInfinity() || viewOrigin.IsNanOrInfinity())
        return false;
    return TryParticleOffset((_origin - viewOrigin) + Double3(relativePosition), viewPosition);
}

bool ParticleSimulationOrigin::TryRebaseCPU(ParticleBuffer& buffer, int32 positionOffset, const Double3& newOrigin, double maxPositionError)
{
    if (!_initialized || newOrigin.IsNanOrInfinity() || !IsValidRebaseDistance(maxPositionError) || !IsValidRebaseBuffer(buffer, positionOffset))
        return false;

    const Double3 offset = _origin - newOrigin;
    if (offset.IsNanOrInfinity())
        return false;
    Array<Float3> rebasedPositions;
    rebasedPositions.Resize(buffer.CPU.Count);
    for (int32 i = 0; i < buffer.CPU.Count; i++)
    {
        Float3 position;
        Platform::MemoryCopy(&position, buffer.GetParticleCPU(i) + positionOffset, sizeof(position));
        if (!TryParticleOffset(Double3(position) + offset, rebasedPositions[i]))
            return false;
        // Compare in the old frame so a huge offset cannot hide the original position during addition.
        const Double3 error = (Double3(rebasedPositions[i]) - offset) - Double3(position);
        if (error.IsNanOrInfinity() || Math::Abs(error.X) > maxPositionError || Math::Abs(error.Y) > maxPositionError || Math::Abs(error.Z) > maxPositionError)
            return false;
    }
    for (int32 i = 0; i < buffer.CPU.Count; i++)
    {
        byte* address = buffer.GetParticleCPU(i) + positionOffset;
        Platform::MemoryCopy(address, &rebasedPositions[i], sizeof(Float3));
    }
    _origin = newOrigin;
    return true;
}

bool ParticleSimulationOrigin::TryMaintainCPU(ParticleBuffer& buffer, int32 positionOffset, const Double3& targetOrigin,
                                              double rebaseDistance, double maxPositionError, bool& rebased)
{
    if (!_initialized || targetOrigin.IsNanOrInfinity() || !IsValidRebaseDistance(rebaseDistance) ||
        !IsValidRebaseDistance(maxPositionError) || !IsValidRebaseBuffer(buffer, positionOffset))
        return false;
    const Double3 movement = targetOrigin - _origin;
    if (movement.IsNanOrInfinity())
        return false;
    if (Math::Abs(movement.X) <= rebaseDistance && Math::Abs(movement.Y) <= rebaseDistance && Math::Abs(movement.Z) <= rebaseDistance)
    {
        rebased = false;
        return true;
    }
    if (!TryRebaseCPU(buffer, positionOffset, targetOrigin, maxPositionError))
        return false;
    rebased = true;
    return true;
}

bool ParticleSimulationOrigin::TryPlanGPURebase(const Double3& targetOrigin, double rebaseDistance, double maxMovement,
                                                ParticleSimulationOrigin& planned, Float3& positionOffset) const
{
    if (!_initialized || targetOrigin.IsNanOrInfinity() || !IsValidRebaseDistance(rebaseDistance) ||
        !IsValidRebaseDistance(maxMovement) || maxMovement < rebaseDistance)
        return false;
    const Double3 movement = targetOrigin - _origin;
    if (movement.IsNanOrInfinity() || Math::Abs(movement.X) > maxMovement ||
        Math::Abs(movement.Y) > maxMovement || Math::Abs(movement.Z) > maxMovement)
        return false;
    ParticleSimulationOrigin next = *this;
    Float3 offset = Float3::Zero;
    if (Math::Abs(movement.X) > rebaseDistance || Math::Abs(movement.Y) > rebaseDistance || Math::Abs(movement.Z) > rebaseDistance)
    {
        next._origin = _origin + Double3(Float3(movement));
        const Double3 exactOffset = _origin - next._origin;
        if (!TryParticleOffset(exactOffset, offset) || Double3(offset) != exactOffset)
            return false;
    }
    planned = next;
    positionOffset = offset;
    return true;
}

bool ParticleSimulationOrigin::TryRebaseEmptyGPU(const ParticleBuffer& buffer, const Double3& newOrigin)
{
    if (!_initialized || newOrigin.IsNanOrInfinity() || buffer.Mode != ParticlesSimulationMode::GPU || buffer.Capacity < 0)
        return false;
    if (!buffer.GPU.PendingClear && buffer.GPU.ParticlesCountMax != 0)
        return false;
    _origin = newOrigin;
    return true;
}

bool ParticleSimulationOrigin::TryMaintainGPUWhenEmpty(const ParticleBuffer& buffer, const Double3& targetOrigin,
                                                       double rebaseDistance, bool& rebased)
{
    if (!_initialized || targetOrigin.IsNanOrInfinity() || !IsValidRebaseDistance(rebaseDistance) ||
        buffer.Mode != ParticlesSimulationMode::GPU || buffer.Capacity < 0)
        return false;
    const Double3 movement = targetOrigin - _origin;
    if (Math::Abs(movement.X) <= rebaseDistance && Math::Abs(movement.Y) <= rebaseDistance && Math::Abs(movement.Z) <= rebaseDistance)
    {
        rebased = false;
        return true;
    }
    if (!TryRebaseEmptyGPU(buffer, targetOrigin))
        return false;
    rebased = true;
    return true;
}

ParticleEmitterInstance::ParticleEmitterInstance()
{
}

ParticleEmitterInstance::~ParticleEmitterInstance()
{
    if (Buffer)
    {
        Particles::RecycleParticleBuffer(Buffer);
    }
}

void ParticleEmitterInstance::ClearState()
{
    Version = 0;
    Time = 0;
    SpawnModulesData.Clear();
    CustomData.Clear();
    CustomSpawnCount = 0;
    SimulationOrigin.Clear();
    OriginGraphValidated = false;
    OriginGraphRejected = false;
    OriginRebaseWarning = false;
    OriginInvalidPositionWarning = false;
#if COMPILE_WITH_GPU_PARTICLES
    GPU.DeltaTime = 0.0f;
    GPU.SpawnCount = 0;
#endif
    if (Buffer)
    {
        Particles::RecycleParticleBuffer(Buffer);
        Buffer = nullptr;
    }
}

void ParticleEmitterInstance::Sync(ParticleSystemInstance& systemInstance, ParticleSystem* system, int32 emitterIndex)
{
    auto emitter = system->Emitters[emitterIndex].Get();

    // Sync instance version
    if (Version != emitter->Graph.Version)
    {
        ClearState();
        Version = emitter->Graph.Version;
        systemInstance.ParametersVersion++;

        // Synchronize parameters
        ParticleSystem::EmitterParameterOverrideKey key;
        key.First = emitterIndex;
        Parameters.Resize(emitter->Graph.Parameters.Count(), false);
        for (int32 i = 0; i < emitter->Graph.Parameters.Count(); i++)
        {
            auto& e = emitter->Graph.Parameters.At(i);
            key.Second = e.Identifier;
            if (!system->EmittersParametersOverrides.TryGet(key, Parameters[i]))
                Parameters[i] = e.Value;
        }

        if (SpawnModulesData.Count() != emitter->Graph.SpawnModules.Count())
        {
            SpawnModulesData.Resize(emitter->Graph.SpawnModules.Count(), false);
            SpawnerData data;
            data.SpawnCounter = 0;
            data.NextSpawnTime = 0;
            SpawnModulesData.SetAll(data);
        }
        if (CustomData.Count() != emitter->Graph.CustomDataSize)
        {
            CustomData.Resize(emitter->Graph.CustomDataSize, false);
            Platform::MemoryClear(CustomData.Get(), CustomData.Count());
        }
    }

    // Sync buffer version
    if (Buffer && Buffer->Version != Version)
    {
        Particles::RecycleParticleBuffer(Buffer);
        Buffer = nullptr;
        SimulationOrigin.Clear();
    }
}

ParticleSystemInstance::~ParticleSystemInstance()
{
    SAFE_DELETE_GPU_RESOURCE(GPUParticlesCountReadback);
}

int32 ParticleSystemInstance::GetParticlesCount() const
{
    int32 result = 0;

    // CPU particles
    for (const auto& emitter : Emitters)
    {
        if (emitter.Buffer && emitter.Buffer->Mode == ParticlesSimulationMode::CPU)
        {
            result += emitter.Buffer->CPU.Count;
        }
    }

    // GPU particles
    if (GPUParticlesCountReadback && GPUParticlesCountReadback->IsAllocated())
    {
        auto data = static_cast<uint32*>(GPUParticlesCountReadback->Map(GPUResourceMapMode::Read));
        if (data)
        {
            for (const auto& emitter : Emitters)
            {
                if (emitter.Buffer && emitter.Buffer->Mode == ParticlesSimulationMode::GPU && emitter.Buffer->GPU.HasValidCount)
                {
                    result += *data;
                }
                ++data;
            }
            GPUParticlesCountReadback->Unmap();
        }
    }
    else if (Emitters.HasItems())
    {
        // Initialize readback buffer (next GPU particles simulation update will copy the particle counters)
        if (!GPUParticlesCountReadback)
            GPUParticlesCountReadback = GPUDevice::Instance->CreateBuffer(TEXT("GPUParticlesCountReadback"));
        const auto desc = GPUBufferDescription::Buffer(Emitters.Count() * sizeof(uint32), GPUBufferFlags::None, PixelFormat::Unknown, nullptr, sizeof(uint32), GPUResourceUsage::StagingReadback);
        if (GPUParticlesCountReadback->Init(desc))
        {
            LOG(Error, "Failed to create GPU particles count readback buffer.");
        }
    }

    return result;
}

void ParticleSystemInstance::ClearState()
{
    Version = 0;
    Time = 0;
    LastUpdateTime = -1;
    Emitters.Resize(0);
    if (GPUParticlesCountReadback)
        GPUParticlesCountReadback->ReleaseGPU();
}

void ParticleSystemInstance::Sync(ParticleSystem* system)
{
    // Prepare instance data
    if (Version != system->Version)
    {
        ClearState();
        Version = system->Version;
        ParametersVersion++;
        Emitters.Resize(system->Emitters.Count(), false);
        if (GPUParticlesCountReadback)
            GPUParticlesCountReadback->ReleaseGPU();
    }
    CHECK(Emitters.Count() == system->Emitters.Count());
}

bool ParticleSystemInstance::ContainsEmitter(ParticleEmitter* emitter) const
{
    for (int32 i = 0; i < Emitters.Count(); i++)
    {
        if (Emitters[i].Buffer && Emitters[i].Buffer->Emitter == emitter)
            return true;
    }
    return false;
}
