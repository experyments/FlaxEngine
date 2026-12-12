// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Particles/ParticlesData.h"
#include "Engine/Particles/ParticlesSimulation.h"
#include "Engine/Particles/ParticleEffect.h"
#include "Engine/Core/ScopeExit.h"
#include "Engine/Serialization/ISerializeModifier.h"
#include "Engine/Serialization/JsonWriters.h"
#include <ThirdParty/catch2/catch.hpp>
#include <cstddef>
#include <limits>

TEST_CASE("Particle simulation origin relative coordinates")
{
    ParticleSimulationOrigin origin;
    Float3 relative(7.0f, 8.0f, 9.0f);
    CHECK_FALSE(origin.TryGetRelativePosition(Double3::Zero, relative));
    CHECK(relative == Float3(7.0f, 8.0f, 9.0f));
    CHECK_FALSE(origin.Initialize(Double3(std::numeric_limits<double>::quiet_NaN(), 0, 0)));
    CHECK_FALSE(origin.IsInitialized());
    const Double3 anchor(60000000.0, -90000000.0, 1000000000.0);
    REQUIRE(origin.Initialize(anchor));
    CHECK_FALSE(origin.Initialize(Double3::Zero));
    REQUIRE(origin.TryGetRelativePosition(anchor + Double3(0.25, -0.5, 1.5), relative));
    CHECK(relative == Float3(0.25f, -0.5f, 1.5f));
    CHECK_FALSE(origin.TryGetRelativePosition(Double3(std::numeric_limits<double>::infinity(), 0, 0), relative));
    CHECK_FALSE(origin.TryGetRelativePosition(Double3(std::numeric_limits<double>::max(), 0, 0), relative));
    CHECK(origin.GetOrigin() == anchor);
    Float3 viewTranslation;
    REQUIRE(origin.TryGetViewTranslation(anchor + Double3(4.125, -2.0, 16.0), viewTranslation));
    CHECK(viewTranslation == Float3(-4.125f, 2.0f, -16.0f));
    CHECK_FALSE(origin.TryGetViewTranslation(Double3(std::numeric_limits<double>::infinity(), 0, 0), viewTranslation));
    CHECK_FALSE(origin.TryGetViewTranslation(Double3(std::numeric_limits<double>::max(), 0, 0), viewTranslation));
    origin.Clear();
    CHECK_FALSE(origin.IsInitialized());
    CHECK_FALSE(origin.TryGetViewTranslation(Double3::Zero, viewTranslation));
    REQUIRE(origin.Initialize(Double3::Zero));
}

TEST_CASE("Particle simulation keeps elapsed time precise at long runtimes")
{
    ParticleSystemInstance instance;
    const float fallback = 0.02f;
    CHECK(instance.GetUpdateDeltaTime(10.0, fallback) == fallback);
    instance.LastUpdateTime = 86400.0;
    CHECK(instance.GetUpdateDeltaTime(86400.0 + 1.0 / 60.0, fallback) == Approx(1.0 / 60.0).margin(1.0e-8));
    CHECK(instance.GetUpdateDeltaTime(86400.0, fallback) == fallback);
    CHECK(instance.GetUpdateDeltaTime(86399.0, fallback) == fallback);
    instance.LastUpdateTime = 0.0;
    CHECK(instance.GetUpdateDeltaTime(1.0 / 60.0, fallback) == fallback);
}

TEST_CASE("Particle world directions preserve large and small position semantics")
{
    Float3 direction(7, 8, 9);
    REQUIRE(ParticleSimulationOrigin::TryGetWorldDirection(Double3(3.0e200, -4.0e200, 0), false, direction));
    CHECK(direction.X == Approx(0.6f));
    CHECK(direction.Y == Approx(-0.8f));
    CHECK(direction.Z == 0.0f);
    REQUIRE(ParticleSimulationOrigin::TryGetWorldDirection(Double3::Zero, false, direction));
    CHECK(direction == Float3::Zero);
    REQUIRE(ParticleSimulationOrigin::TryGetWorldDirection(Double3(3.0e-8, 4.0e-8, 0), true, direction));
    CHECK(direction.X == Approx(3.0e-8f));
    CHECK(direction.Y == Approx(4.0e-8f));
    REQUIRE(ParticleSimulationOrigin::TryGetWorldDirection(Double3(3.0e-8, 4.0e-8, 0), false, direction));
    CHECK(direction.X == Approx(0.6f));
    CHECK(direction.Y == Approx(0.8f));
    const Float3 previous = direction;
    CHECK_FALSE(ParticleSimulationOrigin::TryGetWorldDirection(Double3(std::numeric_limits<double>::infinity(), 0, 0), false, direction));
    CHECK(direction == previous);
}

TEST_CASE("Particle simulation CPU rebase preserves world positions and other attributes")
{
    struct Particle
    {
        float Age;
        Float3 Position;
        Float3 Velocity;
    };
    Particle particles[2] = {
        { 1.0f, Float3(1.25f, -2.0f, 3.5f), Float3(4.0f, 5.0f, 6.0f) },
        { 2.0f, Float3(-4.5f, 6.0f, 8.25f), Float3(-1.0f, 2.0f, -3.0f) },
    };
    ParticleBuffer buffer;
    buffer.Mode = ParticlesSimulationMode::CPU;
    buffer.Capacity = 2;
    buffer.Stride = sizeof(Particle);
    buffer.CPU.Count = 2;
    buffer.CPU.Buffer.Resize(sizeof(particles));
    Platform::MemoryCopy(buffer.CPU.Buffer.Get(), particles, sizeof(particles));
    ParticleSimulationOrigin origin;
    const Double3 oldOrigin(60000000.0, -90000000.0, 1000000000.0);
    const Double3 newOrigin = oldOrigin + Double3(16.0, -32.0, 64.0);
    const Double3 viewOrigin = oldOrigin + Double3(100.25, 50.5, -25.0);
    REQUIRE(origin.Initialize(oldOrigin));
    Float3 oldTranslation;
    REQUIRE(origin.TryGetViewTranslation(viewOrigin, oldTranslation));
    Float3 oldViewPositions[2];
    for (int32 i = 0; i < 2; i++)
        REQUIRE(origin.TryGetViewPosition(particles[i].Position, viewOrigin, oldViewPositions[i]));
    REQUIRE(origin.TryRebaseCPU(buffer, (int32)offsetof(Particle, Position), newOrigin, 0.0));
    CHECK(origin.GetOrigin() == newOrigin);
    Float3 newTranslation;
    REQUIRE(origin.TryGetViewTranslation(viewOrigin, newTranslation));
    for (int32 i = 0; i < 2; i++)
    {
        Particle result;
        Platform::MemoryCopy(&result, buffer.GetParticleCPU(i), sizeof(result));
        CHECK(newOrigin + Double3(result.Position) == oldOrigin + Double3(particles[i].Position));
        CHECK(result.Position + newTranslation == particles[i].Position + oldTranslation);
        Float3 newViewPosition;
        REQUIRE(origin.TryGetViewPosition(result.Position, viewOrigin, newViewPosition));
        CHECK(newViewPosition == oldViewPositions[i]);
        CHECK(result.Age == particles[i].Age);
        CHECK(result.Velocity == particles[i].Velocity);
    }
    REQUIRE(origin.TryRebaseCPU(buffer, (int32)offsetof(Particle, Position), oldOrigin, 0.0));
    Particle restored;
    Platform::MemoryCopy(&restored, buffer.GetParticleCPU(0), sizeof(restored));
    CHECK(restored.Position == particles[0].Position);
}

TEST_CASE("Particle simulation positions convert to independent view frames")
{
    ParticleSimulationOrigin origin;
    const Double3 anchor(60000000.0, -90000000.0, 1000000000.0);
    const Float3 particle(1.25f, -2.0f, 3.5f);
    Float3 result(7.0f, 8.0f, 9.0f);
    CHECK_FALSE(origin.TryGetViewPosition(particle, anchor, result));
    CHECK(result == Float3(7.0f, 8.0f, 9.0f));
    REQUIRE(origin.Initialize(anchor));

    const Double3 currentView = anchor + Double3(0.5, 1.0, -4.0);
    const Double3 previousView = anchor + Double3(-3.0, 0.25, 2.0);
    REQUIRE(origin.TryGetViewPosition(particle, currentView, result));
    CHECK(result == Float3(0.75f, -3.0f, 7.5f));
    REQUIRE(origin.TryGetViewPosition(particle, previousView, result));
    CHECK(result == Float3(4.25f, -2.25f, 1.5f));
    Float3 inPlace = particle;
    REQUIRE(origin.TryGetViewPosition(inPlace, previousView, inPlace));
    CHECK(inPlace == Float3(4.25f, -2.25f, 1.5f));

    Float3 cameraPosition;
    REQUIRE(origin.TryGetRelativePosition(currentView, Float3(0.125f, -0.5f, 2.0f), cameraPosition));
    CHECK(cameraPosition == Float3(0.625f, 0.5f, -2.0f));
    CHECK_FALSE(origin.TryGetViewPosition(Float3(std::numeric_limits<float>::quiet_NaN(), 0, 0), currentView, result));
    CHECK_FALSE(origin.TryGetViewPosition(particle, Double3(std::numeric_limits<double>::max(), 0, 0), result));
}

TEST_CASE("Particle simulation keeps sub-unit view offsets at very large origins")
{
    ParticleSimulationOrigin origin;
    const Double3 anchor(1.0e16, -1.0e16, 1.0e16);
    REQUIRE(origin.Initialize(anchor));
    Float3 result;
    REQUIRE(origin.TryGetRelativePosition(anchor + Double3(4.0, -4.0, 8.0), Float3(0.25f, -0.5f, 0.125f), result));
    CHECK(result == Float3(4.25f, -4.5f, 8.125f));
    REQUIRE(origin.TryGetViewPosition(Float3(4.25f, -4.5f, 8.125f), anchor + Double3(4.0, -4.0, 8.0), result));
    CHECK(result == Float3(0.25f, -0.5f, 0.125f));
    CHECK_FALSE(origin.TryGetRelativePosition(anchor, Float3(std::numeric_limits<float>::infinity(), 0, 0), result));
}

TEST_CASE("Particle simulation fixed world centers remain stable across rebases")
{
    ParticleBuffer buffer;
    buffer.Mode = ParticlesSimulationMode::CPU;
    buffer.Capacity = 1;
    buffer.Stride = sizeof(Float3);
    buffer.CPU.Count = 1;
    buffer.CPU.Buffer.Resize(sizeof(Float3));
    const Float3 position(7.5f, 20.0f, -21.0f);
    Platform::MemoryCopy(buffer.CPU.Buffer.Get(), &position, sizeof(position));

    ParticleSimulationOrigin origin;
    const Double3 anchor(60000000.0, 0.0, 0.0);
    const Double3 worldCenter(60000008.0, 16.0, -24.0);
    REQUIRE(origin.Initialize(anchor));
    Float3 centerBefore;
    REQUIRE(origin.TryGetRelativePosition(worldCenter, centerBefore));
    CHECK(position - centerBefore == Float3(-0.5f, 4.0f, 3.0f));

    REQUIRE(origin.TryRebaseCPU(buffer, 0, anchor + Double3(16.0, -4.0, 8.0), 0.0));
    Float3 centerAfter, positionAfter;
    REQUIRE(origin.TryGetRelativePosition(worldCenter, centerAfter));
    Platform::MemoryCopy(&positionAfter, buffer.CPU.Buffer.Get(), sizeof(positionAfter));
    CHECK(positionAfter - centerAfter == position - centerBefore);
}

TEST_CASE("Particle simulation frame maintenance respects its distance threshold")
{
    ParticleBuffer buffer;
    buffer.Mode = ParticlesSimulationMode::CPU;
    buffer.Capacity = 1;
    buffer.Stride = sizeof(Float3);
    buffer.CPU.Count = 1;
    buffer.CPU.Buffer.Resize(sizeof(Float3));
    const Float3 position(1.25f, -2.0f, 3.5f);
    Platform::MemoryCopy(buffer.CPU.Buffer.Get(), &position, sizeof(position));

    ParticleSimulationOrigin origin;
    const Double3 anchor(60000000.0, -90000000.0, 1000000000.0);
    REQUIRE(origin.Initialize(anchor));
    bool rebased = true;
    REQUIRE(origin.TryMaintainCPU(buffer, 0, anchor + Double3(10.0, -10.0, 9.0), 10.0, 0.0, rebased));
    CHECK_FALSE(rebased);
    CHECK(origin.GetOrigin() == anchor);
    Float3 result;
    Platform::MemoryCopy(&result, buffer.CPU.Buffer.Get(), sizeof(result));
    CHECK(result == position);

    const Double3 target = anchor + Double3(10.25, -10.0, 9.0);
    REQUIRE(origin.TryMaintainCPU(buffer, 0, target, 10.0, 0.0, rebased));
    CHECK(rebased);
    CHECK(origin.GetOrigin() == target);
    Platform::MemoryCopy(&result, buffer.CPU.Buffer.Get(), sizeof(result));
    CHECK(target + Double3(result) == anchor + Double3(position));

    rebased = true;
    CHECK_FALSE(origin.TryMaintainCPU(buffer, 0, target, -1.0, 0.0, rebased));
    CHECK(rebased);
    CHECK_FALSE(origin.TryMaintainCPU(buffer, 0, target, 10.0, std::numeric_limits<double>::quiet_NaN(), rebased));
    CHECK(rebased);
    CHECK(origin.GetOrigin() == target);
}

TEST_CASE("Particle simulation rejects rebases exceeding the position error limit")
{
    ParticleBuffer buffer;
    buffer.Mode = ParticlesSimulationMode::CPU;
    buffer.Capacity = 2;
    buffer.Stride = sizeof(Float3);
    buffer.CPU.Count = 2;
    buffer.CPU.Buffer.Resize(2 * sizeof(Float3));
    const Float3 positions[2] = { Float3(8.0f, 0, 0), Float3(1.25f, 0, 0) };
    Platform::MemoryCopy(buffer.CPU.Buffer.Get(), positions, sizeof(positions));

    ParticleSimulationOrigin origin;
    const Double3 anchor(60000000.0, 0, 0);
    const Double3 target = anchor + Double3(67108864.0, 0, 0);
    REQUIRE(origin.Initialize(anchor));
    bool rebased = false;
    CHECK_FALSE(origin.TryMaintainCPU(buffer, 0, target, 10.0, 1.0, rebased));
    CHECK_FALSE(rebased);
    CHECK(origin.GetOrigin() == anchor);
    for (int32 i = 0; i < 2; i++)
    {
        Float3 result;
        Platform::MemoryCopy(&result, buffer.GetParticleCPU(i), sizeof(result));
        CHECK(result == positions[i]);
    }
    CHECK_FALSE(origin.TryMaintainCPU(buffer, 0, anchor + Double3(1152921504606846976.0, 0, 0), 10.0, 1.0, rebased));
    CHECK_FALSE(rebased);
    CHECK(origin.GetOrigin() == anchor);

    REQUIRE(origin.TryMaintainCPU(buffer, 0, target, 10.0, 1.25, rebased));
    CHECK(rebased);
    CHECK(origin.GetOrigin() == target);
    Float3 result;
    Platform::MemoryCopy(&result, buffer.GetParticleCPU(1), sizeof(result));
    CHECK((target.X - anchor.X) + (double)result.X == 0.0);
}

TEST_CASE("Particle simulation can rebase an empty CPU buffer")
{
    ParticleBuffer buffer;
    buffer.Mode = ParticlesSimulationMode::CPU;
    buffer.Capacity = 1;
    buffer.Stride = sizeof(Float3);
    buffer.CPU.Count = 0;
    ParticleSimulationOrigin origin;
    REQUIRE(origin.Initialize(Double3::Zero));
    bool rebased = false;
    REQUIRE(origin.TryMaintainCPU(buffer, 0, Double3(100.0, 0, 0), 10.0, 0.0, rebased));
    CHECK(rebased);
    CHECK(origin.GetOrigin() == Double3(100.0, 0, 0));
}

TEST_CASE("Particle simulation moves GPU origins only for logically empty buffers")
{
    ParticleBuffer buffer;
    buffer.Mode = ParticlesSimulationMode::GPU;
    buffer.Capacity = 8;
    buffer.GPU.PendingClear = false;
    buffer.GPU.ParticlesCountMax = 1;
    ParticleSimulationOrigin origin;
    const Double3 initial(60000000.0, -90000000.0, 1000000000.0);
    const Double3 target = initial + Double3(20000.25, 0, 0);
    CHECK_FALSE(origin.TryRebaseEmptyGPU(buffer, target));
    REQUIRE(origin.Initialize(initial));
    CHECK_FALSE(origin.TryRebaseEmptyGPU(buffer, target));
    CHECK(origin.GetOrigin() == initial);

    buffer.GPU.ParticlesCountMax = 0;
    CHECK_FALSE(origin.TryRebaseEmptyGPU(buffer, Double3(std::numeric_limits<double>::infinity(), 0, 0)));
    CHECK(origin.GetOrigin() == initial);
    REQUIRE(origin.TryRebaseEmptyGPU(buffer, target));
    CHECK(origin.GetOrigin() == target);

    buffer.GPU.PendingClear = true;
    buffer.GPU.ParticlesCountMax = 8;
    REQUIRE(origin.TryRebaseEmptyGPU(buffer, initial));
    CHECK(origin.GetOrigin() == initial);
    const Double3 distant(1.0e100, 0, 0);
    REQUIRE(origin.TryRebaseEmptyGPU(buffer, distant));
    Float3 relative;
    REQUIRE(origin.TryGetRelativePosition(distant, relative));
    CHECK(relative == Float3::Zero);
    buffer.Mode = ParticlesSimulationMode::CPU;
    CHECK_FALSE(origin.TryRebaseEmptyGPU(buffer, target));
    CHECK(origin.GetOrigin() == distant);
}

TEST_CASE("Particle simulation GPU maintenance respects the empty-buffer threshold")
{
    ParticleBuffer buffer;
    buffer.Mode = ParticlesSimulationMode::GPU;
    buffer.Capacity = 8;
    buffer.GPU.PendingClear = false;
    buffer.GPU.ParticlesCountMax = 1;
    ParticleSimulationOrigin origin;
    const Double3 initial(60000000.0, -90000000.0, 1000000000.0);
    REQUIRE(origin.Initialize(initial));
    bool rebased = true;
    REQUIRE(origin.TryMaintainGPUWhenEmpty(buffer, initial + Double3(16384.0, -16384.0, 0), 16384.0, rebased));
    CHECK_FALSE(rebased);
    CHECK(origin.GetOrigin() == initial);
    rebased = true;
    const Double3 target = initial + Double3(16384.25, 0, 0);
    CHECK_FALSE(origin.TryMaintainGPUWhenEmpty(buffer, target, 16384.0, rebased));
    CHECK(rebased);
    CHECK(origin.GetOrigin() == initial);
    buffer.GPU.PendingClear = true;
    REQUIRE(origin.TryMaintainGPUWhenEmpty(buffer, target, 16384.0, rebased));
    CHECK(rebased);
    CHECK(origin.GetOrigin() == target);
    CHECK_FALSE(origin.TryMaintainGPUWhenEmpty(buffer, initial, -1.0, rebased));
    CHECK(origin.GetOrigin() == target);
}

TEST_CASE("Particle simulation plans live GPU rebases without changing the source frame")
{
    ParticleSimulationOrigin source;
    const Double3 initial(60000000.0, -90000000.0, 1000000000.0);
    REQUIRE(source.Initialize(initial));
    ParticleSimulationOrigin planned;
    Float3 offset(1, 2, 3);
    REQUIRE(source.TryPlanGPURebase(initial + Double3(16384.0, 0, 0), 16384.0, 32768.0, planned, offset));
    CHECK(planned.GetOrigin() == initial);
    CHECK(offset == Float3::Zero);

    const Double3 target = initial + Double3(16384.25, -2.0, 8.0);
    REQUIRE(source.TryPlanGPURebase(target, 16384.0, 32768.0, planned, offset));
    CHECK(source.GetOrigin() == initial);
    CHECK(planned.GetOrigin() == target);
    CHECK(offset == Float3(-16384.25f, 2.0f, -8.0f));
    const Float3 oldParticle(4.25f, 1.5f, -3.0f);
    const Float3 rebasedParticle = oldParticle + offset;
    CHECK(initial + Double3(oldParticle) == planned.GetOrigin() + Double3(rebasedParticle));
    const Double3 previousView = initial + Double3(8.0, -4.0, 2.0);
    Float3 previousTranslation, plannedTranslation;
    REQUIRE(source.TryGetViewTranslation(previousView, previousTranslation));
    REQUIRE(planned.TryGetViewTranslation(previousView, plannedTranslation));
    CHECK(oldParticle + previousTranslation == rebasedParticle + plannedTranslation);
    Float3 spawnPosition;
    REQUIRE(planned.TryGetRelativePosition(target, spawnPosition));
    CHECK(spawnPosition == Float3::Zero);

    const Double3 committedOrigin = planned.GetOrigin();
    const Float3 committedOffset = offset;
    CHECK_FALSE(source.TryPlanGPURebase(initial + Double3(32768.25, 0, 0), 16384.0, 32768.0, planned, offset));
    CHECK(planned.GetOrigin() == committedOrigin);
    CHECK(offset == committedOffset);
    CHECK_FALSE(source.TryPlanGPURebase(initial, 16384.0, 100.0, planned, offset));
    CHECK_FALSE(source.TryPlanGPURebase(Double3(std::numeric_limits<double>::infinity(), 0, 0), 16384.0, 32768.0, planned, offset));
    CHECK(planned.GetOrigin() == committedOrigin);
    CHECK(offset == committedOffset);
}

TEST_CASE("Particle simulation GPU plan uses the exact float frame shift")
{
    ParticleSimulationOrigin source, planned;
    const Double3 initial(60000000.0, -90000000.0, 1000000000.0);
    REQUIRE(source.Initialize(initial));
    const Double3 target = initial + Double3(16384.123456, -0.123456, 0);
    Float3 offset;
    REQUIRE(source.TryPlanGPURebase(target, 16384.0, 32768.0, planned, offset));
    CHECK(planned.GetOrigin() - initial == -Double3(offset));
    Float3 relativeTarget;
    REQUIRE(planned.TryGetRelativePosition(target, relativeTarget));
    CHECK(Math::Abs(relativeTarget.X) < 0.001f);
    CHECK(Math::Abs(relativeTarget.Y) < 0.001f);
}

TEST_CASE("Particle simulation rebase policy handles a large teleport without losing particles")
{
    ParticleBuffer buffer;
    buffer.Mode = ParticlesSimulationMode::CPU;
    buffer.Capacity = 1;
    buffer.Stride = sizeof(Float3);
    buffer.CPU.Count = 1;
    buffer.CPU.Buffer.Resize(sizeof(Float3));
    const Float3 position(0.25f, 0.0f, 0.0f);
    Platform::MemoryCopy(buffer.CPU.Buffer.Get(), &position, sizeof(position));
    ParticleSimulationOrigin origin;
    const Double3 anchor(60000000.0, 0, 0);
    REQUIRE(origin.Initialize(anchor));
    bool rebased = false;
    REQUIRE(origin.TryMaintainCPU(buffer, 0, anchor + Double3(16384.0, 0, 0), 16384.0, 0.001, rebased));
    CHECK_FALSE(rebased);
    REQUIRE(origin.TryMaintainCPU(buffer, 0, anchor + Double3(16384.25, 0, 0), 16384.0, 0.001, rebased));
    CHECK(rebased);
    const Double3 previousOrigin = origin.GetOrigin();
    CHECK_FALSE(origin.TryMaintainCPU(buffer, 0, anchor + Double3(1000000000.0, 0, 0), 16384.0, 0.001, rebased));
    CHECK(origin.GetOrigin() == previousOrigin);
    Float3 result;
    Platform::MemoryCopy(&result, buffer.GetParticleCPU(0), sizeof(result));
    CHECK(previousOrigin + Double3(result) == anchor + Double3(position));
    buffer.CPU.Count = 0;
    REQUIRE(origin.TryMaintainCPU(buffer, 0, anchor + Double3(1000000000.0, 0, 0), 16384.0, 0.001, rebased));
    CHECK(rebased);
}

TEST_CASE("Particle simulation CPU rebase rejects invalid data atomically")
{
    ParticleBuffer buffer;
    buffer.Mode = ParticlesSimulationMode::CPU;
    buffer.Capacity = 2;
    buffer.Stride = sizeof(Float3);
    buffer.CPU.Count = 2;
    buffer.CPU.Buffer.Resize(2 * sizeof(Float3));
    const Float3 positions[2] = { Float3(1, 2, 3), Float3(std::numeric_limits<float>::quiet_NaN(), 0, 0) };
    Platform::MemoryCopy(buffer.CPU.Buffer.Get(), positions, sizeof(positions));
    ParticleSimulationOrigin origin;
    REQUIRE(origin.Initialize(Double3(1000000000.0, 0, 0)));
    const Double3 originalOrigin = origin.GetOrigin();
    CHECK_FALSE(origin.TryRebaseCPU(buffer, 0, originalOrigin + Double3(1, 0, 0), 0.01));
    CHECK(origin.GetOrigin() == originalOrigin);
    Float3 first;
    Platform::MemoryCopy(&first, buffer.GetParticleCPU(0), sizeof(first));
    CHECK(first == positions[0]);
    CHECK_FALSE(origin.TryRebaseCPU(buffer, 1, originalOrigin, 0.01));
    buffer.CPU.Count = 3;
    CHECK_FALSE(origin.TryRebaseCPU(buffer, 0, originalOrigin, 0.01));
    buffer.CPU.Count = 0;
    buffer.Mode = ParticlesSimulationMode::GPU;
    CHECK_FALSE(origin.TryRebaseCPU(buffer, 0, originalOrigin, 0.01));
    CHECK(origin.GetOrigin() == originalOrigin);
}

TEST_CASE("Particle emitter reset clears its simulation origin")
{
    ParticleEmitterInstance emitter;
    REQUIRE(emitter.SimulationOrigin.Initialize(Double3(60000000.0, 0, 0)));
    emitter.OriginGraphValidated = true;
    emitter.OriginGraphRejected = true;
    emitter.OriginRebaseWarning = true;
    emitter.OriginInvalidPositionWarning = true;
    emitter.ClearState();
    CHECK_FALSE(emitter.SimulationOrigin.IsInitialized());
    CHECK_FALSE(emitter.OriginGraphValidated);
    CHECK_FALSE(emitter.OriginGraphRejected);
    CHECK_FALSE(emitter.OriginRebaseWarning);
    CHECK_FALSE(emitter.OriginInvalidPositionWarning);
}

TEST_CASE("Particle effect large-world simulation defaults on, persists and resets state")
{
    auto* effect = ScriptingObject::NewObject<ParticleEffect>();
    auto* restored = ScriptingObject::NewObject<ParticleEffect>();
    REQUIRE(effect);
    REQUIRE(restored);
    SCOPE_EXIT { effect->DeleteObject(); restored->DeleteObject(); };

    CHECK(effect->GetUseLargeWorldSimulation());
    ISerializeModifier modifier;
    ISerializable::SerializeDocument legacy;
    legacy.Parse("{}");
    REQUIRE_FALSE(legacy.HasParseError());
    effect->Deserialize(legacy, &modifier);
    CHECK(effect->GetUseLargeWorldSimulation());

    effect->SetUseLargeWorldSimulation(false);
    CHECK_FALSE(effect->GetUseLargeWorldSimulation());

    effect->Instance.Emitters.Resize(1, false);
    REQUIRE(effect->Instance.Emitters[0].SimulationOrigin.Initialize(Double3(60000000.0, 0, 0)));
    effect->SetUseLargeWorldSimulation(true);
    CHECK(effect->GetUseLargeWorldSimulation());
    CHECK(effect->Instance.Emitters.IsEmpty());

    effect->Instance.Emitters.Resize(1, false);
    REQUIRE(effect->Instance.Emitters[0].SimulationOrigin.Initialize(Double3(60000000.0, 0, 0)));
    effect->SetUseLargeWorldSimulation(true);
    REQUIRE(effect->Instance.Emitters.Count() == 1);
    CHECK(effect->Instance.Emitters[0].SimulationOrigin.IsInitialized());

    rapidjson_flax::StringBuffer buffer;
    CompactJsonWriter writer(buffer);
    writer.StartObject();
    effect->Serialize(writer, nullptr);
    writer.EndObject();
    ISerializable::SerializeDocument data;
    data.Parse(buffer.GetString(), buffer.GetSize());
    REQUIRE_FALSE(data.HasParseError());
    restored->Deserialize(data, &modifier);
    CHECK(restored->GetUseLargeWorldSimulation());
    effect->SetUseLargeWorldSimulation(false);
    CHECK_FALSE(effect->GetUseLargeWorldSimulation());
    CHECK(effect->Instance.Emitters.IsEmpty());

    rapidjson_flax::StringBuffer disabledBuffer;
    CompactJsonWriter disabledWriter(disabledBuffer);
    disabledWriter.StartObject();
    effect->Serialize(disabledWriter, nullptr);
    disabledWriter.EndObject();
    ISerializable::SerializeDocument disabledData;
    disabledData.Parse(disabledBuffer.GetString(), disabledBuffer.GetSize());
    REQUIRE_FALSE(disabledData.HasParseError());
    restored->Deserialize(disabledData, &modifier);
    CHECK_FALSE(restored->GetUseLargeWorldSimulation());
}
