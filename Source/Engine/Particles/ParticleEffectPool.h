// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Level/Actor.h"
#include "Engine/Core/Collections/Dictionary.h"

class ParticleEffect;
class ParticleSystem;

/// <summary>
/// Scene-owned pool of particle effect actors, grouped by particle system asset.
/// </summary>
/// <remarks>
/// Spawned effects are non-looping and return when their system timeline stops. Paused and looping
/// effects must be stopped or returned explicitly. Effects remain children of the pool; moving the
/// pool moves them. Callers must not reparent or destroy effects, change their particle system or
/// other actor state, or add children or scripts. Do not use an effect after returning it or after it
/// stops automatically. Pool operations must be performed on the game thread. Expired effects are
/// destroyed gradually, except when the pool leaves play and its owned effects are cleaned up together.
/// </remarks>
API_CLASS(Attributes="ActorContextMenu(\"New/Visuals/Particle Effect Pool\"), ActorToolbox(\"Visuals\")")
class FLAXENGINE_API ParticleEffectPool : public Actor
{
    DECLARE_SCENE_OBJECT(ParticleEffectPool);

    struct Entry;
    Dictionary<Guid, Entry*> _available;
    Dictionary<Guid, Entry*> _checkedOut;
    Array<Entry*> _active;
    Entry* _idleFirst = nullptr;
    Entry* _idleLast = nullptr;
    Entry* _cleanupFirst = nullptr;
    Entry* _cleanupLast = nullptr;
    uint64 _cleanupFrame = MAX_uint64;
    int32 _destroyedThisFrame = 0;
    float _idleTimeout = 10.0f;
    int32 _maxCleanupPerFrame = 10;
    bool _running = false;

public:
    /// <summary>
    /// Gets the first active pool in a playing scene, or null if none is available. If multiple pools
    /// are active, the next registered pool becomes the instance when the current one is disabled.
    /// </summary>
    API_PROPERTY(Attributes="NoSerialize, HideInEditor") static ParticleEffectPool* GetInstance();

    /// <summary>
    /// Maximum unscaled real time in seconds an effect can remain idle. Zero expires it immediately.
    /// Changes also apply to effects already in the pool.
    /// </summary>
    API_PROPERTY(Attributes="EditorDisplay(\"Particle Effect Pool\"), DefaultValue(10.0f), Limit(0)") float GetIdleTimeout() const { return _idleTimeout; }
    API_PROPERTY() void SetIdleTimeout(float value);

    /// <summary>
    /// Maximum number of queued effects this pool schedules for destruction per rendered frame.
    /// </summary>
    API_PROPERTY(Attributes="EditorDisplay(\"Particle Effect Pool\"), DefaultValue(10), Limit(1)") int32 GetMaxCleanupPerFrame() const { return _maxCleanupPerFrame; }
    API_PROPERTY() void SetMaxCleanupPerFrame(int32 value);

    /// <summary>
    /// Plays a particle system at a world-space transform, reusing an inactive effect when possible.
    /// Creating a new effect waits for the system asset to load. Effects that cannot advance, such as
    /// those waiting on emitters, require an explicit return.
    /// </summary>
    /// <param name="system">The particle system asset.</param>
    /// <param name="transform">The world-space effect transform.</param>
    /// <returns>The borrowed effect, or null if spawning fails.</returns>
    API_FUNCTION() ParticleEffect* SpawnEffect(ParticleSystem* system, const Transform& transform);

    /// <summary>
    /// Plays a particle system at a world-space position.
    /// </summary>
    /// <param name="system">The particle system asset.</param>
    /// <param name="position">The world-space effect position.</param>
    /// <returns>The borrowed effect, or null if spawning fails.</returns>
    API_FUNCTION() ParticleEffect* SpawnEffect(ParticleSystem* system, const Vector3& position);

    /// <summary>
    /// Requests that a borrowed effect be stopped and returned on the next pool update.
    /// The caller must not use the effect after requesting its return.
    /// </summary>
    /// <param name="effect">An effect borrowed from this pool.</param>
    /// <returns>True if the return was requested, false if the effect is not checked out or was already returned.</returns>
    API_FUNCTION() bool Return(ParticleEffect* effect);

    void Serialize(SerializeStream& stream, const void* otherObj) override;
    void Deserialize(DeserializeStream& stream, ISerializeModifier* modifier) override;
    void OnBeginPlay() override;
    void OnEndPlay() override;
    void OnEnable() override;
    void OnDisable() override;

private:
    void UpdatePool();
    void RemoveIdle(Entry* entry);
    void EnqueueCleanup(Entry* entry);
    void ExpireIdleEffects();
    void CleanupExpiredEffects();
};
