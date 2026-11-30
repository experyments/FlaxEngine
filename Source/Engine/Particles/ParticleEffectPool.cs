// Copyright (c) Wojciech Figat. All rights reserved.

namespace FlaxEngine
{
    partial class ParticleEffectPool
    {
        /// <summary>
        /// Plays a particle system at a world-space transform using the native pool.
        /// </summary>
        /// <param name="system">The particle system asset.</param>
        /// <param name="transform">The world-space effect transform.</param>
        /// <returns>The borrowed effect, or null if spawning fails.</returns>
        public ParticleEffect Spawn(ParticleSystem system, Transform transform)
        {
            return SpawnEffect(system, transform);
        }

        /// <summary>
        /// Plays a particle system at a world-space position using the native pool.
        /// </summary>
        /// <param name="system">The particle system asset.</param>
        /// <param name="position">The world-space effect position.</param>
        /// <returns>The borrowed effect, or null if spawning fails.</returns>
        public ParticleEffect Spawn(ParticleSystem system, Vector3 position)
        {
            return SpawnEffect(system, position);
        }
    }
}
