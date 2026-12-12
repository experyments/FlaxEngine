// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Core/Math/Vector3.h"
#include "Engine/Visject/GraphParameter.h"

class ParticleSystemInstance;
class ParticleBuffer;
class ParticleSystem;
class ParticleEmitter;
class GPUBuffer;

/// <summary>
/// Reference frame for world-oriented particle positions stored as float offsets. The origin is independent of the
/// emitter rotation and any render view. Subtract the origin in double precision before converting positions to floats.
/// </summary>
class FLAXENGINE_API ParticleSimulationOrigin
{
    Double3 _origin = Double3::Zero;
    bool _initialized = false;

public:
    bool IsInitialized() const { return _initialized; }
    const Double3& GetOrigin() const { return _origin; }

    /// <summary>Computes a world-origin direction without overflowing at large coordinates. Returns false for non-finite input.</summary>
    static bool TryGetWorldDirection(const Double3& worldPosition, bool preserveSmallMagnitude, Float3& direction);

    /// <summary>Initializes an empty simulation frame. Returns false if already initialized or the origin is invalid.</summary>
    bool Initialize(const Double3& origin);

    /// <summary>Clears the frame after its particle buffer has been discarded.</summary>
    void Clear();

    /// <summary>Converts a world position to a float offset, failing if the frame or result is invalid.</summary>
    bool TryGetRelativePosition(const Double3& worldPosition, Float3& relativePosition) const;

    /// <summary>Converts a position represented as a world origin and float offset without first adding them in world space.</summary>
    bool TryGetRelativePosition(const Double3& worldOrigin, const Float3& worldOffset, Float3& relativePosition) const;

    /// <summary>Computes the float translation from this frame to a view origin using double-precision subtraction.</summary>
    bool TryGetViewTranslation(const Double3& viewOrigin, Float3& translation) const;

    /// <summary>Converts a simulation-frame position to a view-relative position before rounding to float.</summary>
    bool TryGetViewPosition(const Float3& relativePosition, const Double3& viewOrigin, Float3& viewPosition) const;

    /// <summary>
    /// Rebases live CPU particle positions without modifying the buffer on failure. The caller must exclusively own the buffer
    /// and supply the byte offset of its Float3 position attribute. Rejects any rebase whose per-axis position error exceeds
    /// maxPositionError (in world units). GPU buffers and other position-valued attributes require separate handling.
    /// </summary>
    bool TryRebaseCPU(ParticleBuffer& buffer, int32 positionOffset, const Double3& newOrigin, double maxPositionError);

    /// <summary>
    /// Moves the frame to targetOrigin only when its per-axis distance exceeds rebaseDistance. Both distances are in world
    /// units. On success, rebased indicates whether the frame changed; on failure the frame, buffer, and output are unchanged.
    /// The caller must exclusively own the CPU buffer and handle all other position-valued simulation state.
    /// </summary>
    bool TryMaintainCPU(ParticleBuffer& buffer, int32 positionOffset, const Double3& targetOrigin, double rebaseDistance,
                        double maxPositionError, bool& rebased);

    /// <summary>
    /// Moves a GPU simulation frame without touching particle data, only when the buffer is pending clear or its
    /// conservative live-particle upper bound is zero. The caller must exclusively own the emitter state and ensure
    /// no other position-valued state needs conversion. Returns false without changing the frame on failure.
    /// </summary>
    bool TryRebaseEmptyGPU(const ParticleBuffer& buffer, const Double3& newOrigin);

    /// <summary>
    /// Moves an empty GPU frame only when targetOrigin exceeds the per-axis rebaseDistance. On failure the frame and
    /// rebased output remain unchanged. A nonzero particle-count upper bound can prevent rebasing even after particles die.
    /// </summary>
    bool TryMaintainGPUWhenEmpty(const ParticleBuffer& buffer, const Double3& targetOrigin, double rebaseDistance, bool& rebased);

    /// <summary>
    /// Plans a live GPU rebase without modifying this frame. The returned offset translates old-frame positions into
    /// the planned frame. The caller must commit the planned frame only after dispatching the matching buffer update.
    /// This does not validate individual GPU particle positions or guarantee a particular rounding error.
    /// </summary>
    bool TryPlanGPURebase(const Double3& targetOrigin, double rebaseDistance, double maxMovement,
                          ParticleSimulationOrigin& planned, Float3& positionOffset) const;
};

/// <summary>
/// Particle system parameter.
/// </summary>
/// <seealso cref="GraphParameter" />
class FLAXENGINE_API ParticleSystemParameter : public GraphParameter
{
public:
    ParticleSystemParameter()
        : GraphParameter(SpawnParams(Guid::New(), TypeInitializer))
    {
    }
};

/// <summary>
/// The particle emitter simulation graph instance data storage. Required to update the particles.
/// </summary>
class FLAXENGINE_API ParticleEmitterInstance
{
public:
    struct SpawnerData
    {
        /// <summary>
        /// The particles spawning counter fractional parts (used to maintain stable spawn rate over time).
        /// </summary>
        float SpawnCounter;

        /// <summary>
        /// The custom data for spawn modules (time of the next spawning).
        /// </summary>
        float NextSpawnTime;
    };

public:
    /// <summary>
    /// The instance data version number. Used to sync the Particle Emitter Graph data with the instance state. Handles Particle Emitter reloads to enure data is valid.
    /// </summary>
    uint32 Version = 0;

    /// <summary>
    /// The total simulation time.
    /// </summary>
    float Time;

    /// <summary>
    /// The graph parameters collection (instanced, override the default values).
    /// </summary>
    Array<Variant> Parameters;

    /// <summary>
    /// The particles spawning modules data (one instance per module).
    /// </summary>
    Array<SpawnerData> SpawnModulesData;

    /// <summary>
    /// Custom per-node data (eg. position on spiral module for arc progress tracking)
    /// </summary>
    Array<byte> CustomData;

    /// <summary>
    /// The external amount of the particles to spawn.
    /// </summary>
    int32 CustomSpawnCount = 0;

    /// <summary>
    /// Internal reference frame for origin-relative world-space simulation. An initialized frame means world-space particle
    /// positions are offsets from this origin, while directions remain world-oriented. CPU module position defaults are
    /// absolute world positions; GPU position inputs must be connected. Connected position expressions produce offsets in
    /// this frame. Position-valued parameters and custom attributes require special handling when rebasing.
    /// </summary>
    ParticleSimulationOrigin SimulationOrigin;

    bool OriginGraphValidated = false;
    bool OriginGraphRejected = false;
    bool OriginRebaseWarning = false;
    bool OriginInvalidPositionWarning = false;

    struct
    {
        /// <summary>
        /// The accumulated delta time for the GPU simulation update.
        /// </summary>
        float DeltaTime;

        /// <summary>
        /// The accumulated amount of the particles to spawn.
        /// </summary>
        int32 SpawnCount;
    } GPU;

    /// <summary>
    /// The buffer for the particles simulation.
    /// </summary>
    ParticleBuffer* Buffer = nullptr;

public:
    /// <summary>
    /// Initializes a new instance of the <see cref="ParticleEmitterInstance"/> class.
    /// </summary>
    ParticleEmitterInstance();

    /// <summary>
    /// Finalizes an instance of the <see cref="ParticleEmitterInstance"/> class.
    /// </summary>
    ~ParticleEmitterInstance();

    /// <summary>
    /// Clears this container state data.
    /// </summary>
    void ClearState();

    /// <summary>
    /// Synchronizes the instance data with the specified emitter from the given system.
    /// </summary>
    /// <param name="systemInstance">The system instance data.</param>
    /// <param name="system">The system.</param>
    /// <param name="emitterIndex">The emitter index (in the particle system).</param>
    void Sync(ParticleSystemInstance& systemInstance, ParticleSystem* system, int32 emitterIndex);
};

/// <summary>
/// The particle system simulation graph instance data storage. Required to update the particles.
/// </summary>
class FLAXENGINE_API ParticleSystemInstance
{
public:
    /// <summary>
    /// The instance data version number. Used to sync the Particle System data with the instance state. Handles Particle System reloads to enure data is valid.
    /// </summary>
    uint32 Version = 0;

    /// <summary>
    /// The parameters version number. Incremented every time the instance data gets synchronized with system or emitter when it ahs been modified.
    /// </summary>
    uint32 ParametersVersion = 0;

    /// <summary>
    /// The total system playback time.
    /// </summary>
    float Time;

    /// <summary>
    /// The last game time when particle system was updated. Value -1 indicates no previous updates.
    /// </summary>
    double LastUpdateTime = -1.0;

    /// <summary>Computes elapsed simulation time without rounding absolute timestamps to float first.</summary>
    float GetUpdateDeltaTime(double currentTime, float fallbackDeltaTime) const
    {
        return LastUpdateTime > 0.0 && currentTime > LastUpdateTime
            ? (float)(currentTime - LastUpdateTime) : fallbackDeltaTime;
    }

    /// <summary>
    /// The particle system emitters data (one per emitter instance).
    /// </summary>
    Array<ParticleEmitterInstance> Emitters;

    /// <summary>
    /// The GPU staging readback buffer used to copy the GPU particles count from the GPU buffers and read them on a CPU.
    /// </summary>
    mutable GPUBuffer* GPUParticlesCountReadback = nullptr;

public:
    /// <summary>
    /// Finalizes an instance of the <see cref="ParticleSystemInstance"/> class.
    /// </summary>
    ~ParticleSystemInstance();

    /// <summary>
    /// Gets the particles count (total). GPU particles count is read with one frame delay (due to GPU execution).
    /// </summary>
    /// <returns>The particles amount.</returns>
    int32 GetParticlesCount() const;

    /// <summary>
    /// Clears this container state data.
    /// </summary>
    void ClearState();

    /// <summary>
    /// Synchronizes the instance data with the specified system.
    /// </summary>
    /// <param name="system">The system.</param>
    void Sync(ParticleSystem* system);

    /// <summary>
    /// Determines whether the specified emitter is used by this instance.
    /// </summary>
    /// <param name="emitter">The emitter.</param>
    /// <returns><c>true</c> if the specified emitter is used; otherwise, <c>false</c>.</returns>
    bool ContainsEmitter(ParticleEmitter* emitter) const;
};
