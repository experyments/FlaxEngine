// Copyright (c) Wojciech Figat. All rights reserved.

#include "ParticleEffectPool.h"
#include "ParticleEffect.h"
#include "ParticleSystem.h"
#include "Engine/Debug/Exceptions/ArgumentNullException.h"
#include "Engine/Debug/Exceptions/ArgumentOutOfRangeException.h"
#include "Engine/Debug/Exceptions/InvalidOperationException.h"
#include "Engine/Engine/Engine.h"
#include "Engine/Platform/Platform.h"
#include "Engine/Scripting/Scripting.h"
#include "Engine/Scripting/ScriptingObjectReference.h"
#include "Engine/Serialization/Serialization.h"
#include <cmath>

namespace
{
    Array<ParticleEffectPool*> ActivePools;
}

struct ParticleEffectPool::Entry
{
    ScriptingObjectReference<ParticleEffect> Effect;
    ScriptingObjectReference<ParticleSystem> System;
    Guid EffectId;
    Guid SystemId;
    double ReturnedAt = 0.0;
    bool ReturnRequested = false;
    Entry* PreviousIdle = nullptr;
    Entry* NextIdle = nullptr;
    Entry* PreviousSystem = nullptr;
    Entry* NextSystem = nullptr;
    Entry* NextCleanup = nullptr;

    Entry(ParticleEffect* effect, ParticleSystem* system)
        : Effect(effect)
        , System(system)
        , EffectId(effect->GetID())
        , SystemId(system->GetID())
    {
    }
};

ParticleEffectPool::ParticleEffectPool(const SpawnParams& params)
    : Actor(params)
{
}

ParticleEffectPool* ParticleEffectPool::GetInstance()
{
    return ActivePools.HasItems() ? ActivePools[0] : nullptr;
}

void ParticleEffectPool::SetIdleTimeout(float value)
{
    if (!std::isfinite(value) || value < 0.0f)
    {
        Log::ArgumentOutOfRangeException(TEXT("IdleTimeout"), TEXT("Idle timeout must be finite and nonnegative."));
        return;
    }
    _idleTimeout = value;
}

void ParticleEffectPool::SetMaxCleanupPerFrame(int32 value)
{
    if (value < 1)
    {
        Log::ArgumentOutOfRangeException(TEXT("MaxCleanupPerFrame"), TEXT("The cleanup limit must be at least one."));
        return;
    }
    _maxCleanupPerFrame = value;
}

ParticleEffect* ParticleEffectPool::SpawnEffect(ParticleSystem* system, const Vector3& position)
{
    return SpawnEffect(system, Transform(position));
}

ParticleEffect* ParticleEffectPool::SpawnEffect(ParticleSystem* system, const Transform& transform)
{
    if (!system)
    {
        Log::ArgumentNullException(TEXT("Particle effect pool requires a particle system."));
        return nullptr;
    }
    if (!_running || !IsActiveInHierarchy())
    {
        Log::InvalidOperationException(TEXT("The particle effect pool must be active in a playing scene."));
        return nullptr;
    }

    ExpireIdleEffects();
    Entry* entry = nullptr;
    while (Entry** available = _available.TryGet(system->GetID()))
    {
        Entry* candidate = *available;
        RemoveIdle(candidate);
        ParticleEffect* effect = candidate->Effect.Get();
        if (effect && effect->GetParent() == this && candidate->System.Get() == system && effect->ParticleSystem.Get() == system)
        {
            entry = candidate;
            break;
        }
        if (effect)
        {
            LOG(Warning, "A pooled particle effect was modified or reparented while inactive.");
            if (effect->GetParent() == this)
            {
                EnqueueCleanup(candidate);
                continue;
            }
        }
        Delete(candidate);
    }

    if (!entry)
    {
        ParticleEffect* effect = system->Spawn(this, transform, false);
        if (!effect)
        {
            LOG(Error, "Failed to spawn a pooled particle effect.");
            return nullptr;
        }
        entry = New<Entry>(effect, system);
    }

    ParticleEffect* effect = entry->Effect.Get();
    effect->Stop();
    effect->ResetParameters();
    effect->PlayOnStart = false;
    effect->IsLooping = false;
    effect->CanSpawn = true;
    effect->UpdateMode = ParticleEffect::SimulationUpdateMode::Realtime;
    effect->FixedTimestep = 1.0f / 60.0f;
    effect->SimulationSpeed = 1.0f;
    effect->UseTimeScale = true;
    effect->UpdateWhenOffscreen = true;
    effect->DrawModes = DrawPass::Default;
    effect->SortOrder = 0;
    effect->CustomViewRenderTask = nullptr;
    effect->SetTransform(transform);
    effect->SetIsActive(true);
    effect->Play();

    entry->ReturnRequested = false;
    _active.Add(entry);
    _checkedOut.Add(entry->EffectId, entry);
    return effect;
}

bool ParticleEffectPool::Return(ParticleEffect* effect)
{
    if (!effect)
        return false;
    Entry** found = _checkedOut.TryGet(effect->GetID());
    if (!found || (*found)->ReturnRequested)
        return false;
    (*found)->ReturnRequested = true;
    return true;
}

void ParticleEffectPool::UpdatePool()
{
    for (int32 i = _active.Count() - 1; i >= 0; i--)
    {
        Entry* entry = _active[i];
        ParticleEffect* effect = entry->Effect.Get();
        ParticleSystem* system = entry->System.Get();
        if (!effect || effect->GetParent() != this || !system || effect->ParticleSystem.Get() != system)
        {
            LOG(Warning, "A checked-out particle effect or its particle system was destroyed or modified.");
            _checkedOut.Remove(entry->EffectId);
            _active.RemoveAt(i);
            if (effect && effect->GetParent() == this)
            {
                effect->Stop();
                effect->SetIsActive(false);
                EnqueueCleanup(entry);
            }
            else
                Delete(entry);
            continue;
        }
        if (!entry->ReturnRequested && !effect->GetIsStopped())
            continue;

        _checkedOut.Remove(entry->EffectId);
        _active.RemoveAt(i);
        effect->ResetParameters();
        effect->Stop();
        effect->SetIsActive(false);
        entry->ReturnedAt = Platform::GetTimeSeconds();
        entry->PreviousIdle = _idleLast;
        entry->NextIdle = nullptr;
        if (_idleLast)
            _idleLast->NextIdle = entry;
        else
            _idleFirst = entry;
        _idleLast = entry;

        Entry** head = _available.TryGet(entry->SystemId);
        entry->PreviousSystem = nullptr;
        entry->NextSystem = head ? *head : nullptr;
        if (entry->NextSystem)
            entry->NextSystem->PreviousSystem = entry;
        _available[entry->SystemId] = entry;
    }

    ExpireIdleEffects();
    CleanupExpiredEffects();
}

void ParticleEffectPool::RemoveIdle(Entry* entry)
{
    if (entry->PreviousIdle)
        entry->PreviousIdle->NextIdle = entry->NextIdle;
    else
        _idleFirst = entry->NextIdle;
    if (entry->NextIdle)
        entry->NextIdle->PreviousIdle = entry->PreviousIdle;
    else
        _idleLast = entry->PreviousIdle;

    if (entry->PreviousSystem)
        entry->PreviousSystem->NextSystem = entry->NextSystem;
    else if (entry->NextSystem)
        _available[entry->SystemId] = entry->NextSystem;
    else
        _available.Remove(entry->SystemId);
    if (entry->NextSystem)
        entry->NextSystem->PreviousSystem = entry->PreviousSystem;
    entry->PreviousIdle = entry->NextIdle = nullptr;
    entry->PreviousSystem = entry->NextSystem = nullptr;
}

void ParticleEffectPool::EnqueueCleanup(Entry* entry)
{
    entry->NextCleanup = nullptr;
    if (_cleanupLast)
        _cleanupLast->NextCleanup = entry;
    else
        _cleanupFirst = entry;
    _cleanupLast = entry;
}

void ParticleEffectPool::ExpireIdleEffects()
{
    const double now = Platform::GetTimeSeconds();
    while (_idleFirst && now - _idleFirst->ReturnedAt >= _idleTimeout)
    {
        Entry* entry = _idleFirst;
        RemoveIdle(entry);
        EnqueueCleanup(entry);
    }
}

void ParticleEffectPool::CleanupExpiredEffects()
{
    if (_cleanupFrame != Engine::FrameCount)
    {
        _cleanupFrame = Engine::FrameCount;
        _destroyedThisFrame = 0;
    }
    while (_cleanupFirst && _destroyedThisFrame < _maxCleanupPerFrame)
    {
        Entry* entry = _cleanupFirst;
        _cleanupFirst = entry->NextCleanup;
        if (!_cleanupFirst)
            _cleanupLast = nullptr;
        ParticleEffect* effect = entry->Effect.Get();
        if (effect && effect->GetParent() == this)
        {
            effect->DeleteObject();
            _destroyedThisFrame++;
        }
        Delete(entry);
    }
}

void ParticleEffectPool::Serialize(SerializeStream& stream, const void* otherObj)
{
    Actor::Serialize(stream, otherObj);
    SERIALIZE_GET_OTHER_OBJ(ParticleEffectPool);
    SERIALIZE_MEMBER(IdleTimeout, _idleTimeout);
    SERIALIZE_MEMBER(MaxCleanupPerFrame, _maxCleanupPerFrame);
}

void ParticleEffectPool::Deserialize(DeserializeStream& stream, ISerializeModifier* modifier)
{
    Actor::Deserialize(stream, modifier);
    float idleTimeout = _idleTimeout;
    int32 maxCleanupPerFrame = _maxCleanupPerFrame;
    DESERIALIZE_MEMBER(IdleTimeout, idleTimeout);
    DESERIALIZE_MEMBER(MaxCleanupPerFrame, maxCleanupPerFrame);
    SetIdleTimeout(idleTimeout);
    SetMaxCleanupPerFrame(maxCleanupPerFrame);
}

void ParticleEffectPool::OnBeginPlay()
{
    Actor::OnBeginPlay();
    _running = true;
    Scripting::Update.Bind<ParticleEffectPool, &ParticleEffectPool::UpdatePool>(this);
}

void ParticleEffectPool::OnEndPlay()
{
    Scripting::Update.Unbind<ParticleEffectPool, &ParticleEffectPool::UpdatePool>(this);
    _running = false;
    for (Entry* entry : _active)
    {
        ParticleEffect* effect = entry->Effect.Get();
        if (effect && effect->GetParent() == this)
            effect->DeleteObject();
        Delete(entry);
    }
    _active.Clear();
    _checkedOut.Clear();
    while (_idleFirst)
    {
        Entry* entry = _idleFirst;
        RemoveIdle(entry);
        ParticleEffect* effect = entry->Effect.Get();
        if (effect && effect->GetParent() == this)
            effect->DeleteObject();
        Delete(entry);
    }
    while (_cleanupFirst)
    {
        Entry* entry = _cleanupFirst;
        _cleanupFirst = entry->NextCleanup;
        ParticleEffect* effect = entry->Effect.Get();
        if (effect && effect->GetParent() == this)
            effect->DeleteObject();
        Delete(entry);
    }
    _cleanupLast = nullptr;
    _cleanupFrame = MAX_uint64;
    _destroyedThisFrame = 0;
    Actor::OnEndPlay();
}

void ParticleEffectPool::OnEnable()
{
    if (_running)
    {
        if (ActivePools.HasItems())
            LOG(Warning, "Multiple particle effect pools are active; the first active pool remains the singleton instance.");
        ActivePools.Add(this);
    }
    Actor::OnEnable();
}

void ParticleEffectPool::OnDisable()
{
    ActivePools.RemoveKeepOrder(this);
    Actor::OnDisable();
}
