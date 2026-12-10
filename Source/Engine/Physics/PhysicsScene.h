// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Core/Math/Vector3.h"
#include "Engine/Core/Math/Quaternion.h"
#include "Engine/Core/Math/BoundingBox.h"
#include "Engine/Core/Types/Span.h"
#include "Engine/Scripting/ScriptingObject.h"
#include "Types.h"

struct ActionData;
struct RayCastHit;
class PhysicsSettings;
class PhysicsColliderActor;
class Joint;
class Collider;
class CollisionData;
#if WITH_VEHICLE
class WheeledVehicle;
#endif

/// <summary>Outcome of a bounded native box overlap query.</summary>
enum class PhysicsBoundedOverlapResult : uint8
{
    Success,
    WrongThread,
    InvalidScene,
    UnsupportedBackend,
    InvalidInput,
    BudgetExceeded,
};

enum class PhysicsShapeCaptureResult : uint8
{
    Success,
    WrongThread,
    InvalidScene,
    InvalidInput,
    UnsupportedBackend,
    UnsupportedShape,
    GeometryUnavailable,
    WorkLimitExceeded,
    InvalidGeometry,
};

/// <summary>Outcome of an installed-shape world-bounds query.</summary>
enum class PhysicsShapeBoundsResult : uint8
{
    Success,
    WrongThread,
    InvalidScene,
    InvalidInput,
    UnsupportedBackend,
    ShapeUnavailable,
    InvalidBounds,
};

/// <summary>One transient native shape and its associated actor, which may be null.</summary>
struct PhysicsShapeOverlapHit
{
    void* Shape = nullptr;
    PhysicsColliderActor* Actor = nullptr;
};

/// <summary>
/// Physical simulation scene.
/// </summary>
API_CLASS() class FLAXENGINE_API PhysicsScene : public ScriptingObject
{
    DECLARE_SCRIPTING_TYPE(PhysicsScene);
private:
    String _name;
    bool _autoSimulation = true;
    bool _isDuringSimulation = false;
    Vector3 _origin = Vector3::Zero;
    void* _scene = nullptr;

public:
    ~PhysicsScene();

    /// <summary>Native notifications on the calling thread around simulation and origin changes.</summary>
    /// <remarks>
    /// Subscribers must not mutate this scene or subscriptions from these callbacks. The simulation
    /// interval includes result collection and its callbacks. OriginChanging runs before the shift.
    /// Unsubscribe before destroying the subscriber or the scene.
    /// </remarks>
    Delegate<> SimulationStarting;
    Delegate<> SimulationFinished;
    Delegate<> OriginChanging;

    /// <summary>
    /// Gets the name of the scene.
    /// </summary>
    API_PROPERTY() String GetName() const;

    /// <summary>
    /// Gets the native physics system scene object.
    /// </summary>
    FORCE_INLINE void* GetPhysicsScene() const
    {
        return _scene;
    }

    /// <summary>Whether this build provides a physics backend capable of scene queries.</summary>
    /// <remarks>Custom physics backends are expected to implement scene queries. This does not indicate whether a particular scene is initialized.</remarks>
    bool SupportsSceneQueries() const;

    /// <summary>
    /// Gets the automatic simulation feature that perform physics simulation after on fixed update by auto, otherwise user should do it.
    /// </summary>
    API_PROPERTY() bool GetAutoSimulation() const;

    /// <summary>
    /// Sets the automatic simulation feature that perform physics simulation after on fixed update by auto, otherwise user should do it.
    /// </summary>
    API_PROPERTY() void SetAutoSimulation(bool value);

    /// <summary>
    /// Gets the current gravity force.
    /// </summary>
    API_PROPERTY() Vector3 GetGravity() const;

    /// <summary>
    /// Sets the current gravity force.
    /// </summary>
    API_PROPERTY() void SetGravity(const Vector3& value);

    /// <summary>
    /// Gets the CCD feature enable flag.
    /// </summary>
    API_PROPERTY() bool GetEnableCCD() const;

    /// <summary>
    /// Sets the CCD feature enable flag.
    /// </summary>
    API_PROPERTY() void SetEnableCCD(bool value);

    /// <summary>
    /// Gets the minimum relative velocity required for an object to bounce.
    /// </summary>
    API_PROPERTY() float GetBounceThresholdVelocity();

    /// <summary>
    /// Sets the minimum relative velocity required for an object to bounce.
    /// </summary>
    API_PROPERTY() void SetBounceThresholdVelocity(float value);

    /// <summary>
    /// Gets the current scene origin that defines the center of the simulation (in world). Can be used to run physics simulation relative to the camera.
    /// </summary>
    API_PROPERTY() FORCE_INLINE Vector3 GetOrigin() const
    {
        return _origin;
    }

    /// <summary>
    /// Sets the current scene origin that defines the center of the simulation (in world). Can be used to run physics simulation relative to the camera.
    /// </summary>
    API_PROPERTY() void SetOrigin(const Vector3& value);

#if COMPILE_WITH_PROFILER
    /// <summary>
    /// Gets the physics simulation statistics for the scene.
    /// </summary>
    API_PROPERTY() PhysicsStatistics GetStatistics() const;
#endif

public:
    /// <summary>
    /// Initializes the scene.
    /// </summary>
    /// <param name="name">The name.</param>
    /// <param name="settings">The physics settings.</param>
    /// <returns>True if failed, otherwise false.</returns>
    bool Init(const StringView& name, const PhysicsSettings& settings);

    /// <summary>
    /// Called during main engine loop to start physic simulation. Use CollectResults after.
    /// </summary>
    /// <param name="dt">The delta time (in seconds).</param>
    API_FUNCTION() void Simulate(float dt);

    /// <summary>
    /// Checks if physical simulation is running.
    /// </summary>
    API_PROPERTY() bool IsDuringSimulation() const;

    /// <summary>
    /// Called to collect physic simulation results and apply them as well as fire collision events.
    /// </summary>
    API_FUNCTION() void CollectResults();

public:
    /// <summary>Gets padded world-space bounds of an installed native shape.</summary>
    /// <remarks>
    /// Main thread only, outside simulation, with no concurrent scene or asset mutation. The transient
    /// shape pointer must remain valid during this call. Bounds reflect the installed actor and shape
    /// poses, including collider offsets and mesh scale, not Actor bounds. Non-PhysX backends are
    /// unsupported. Output is unchanged on failure; callers must treat failures as unknown bounds.
    /// </remarks>
    PhysicsShapeBoundsResult TryGetShapeBounds(void* shape, BoundingBox& bounds) const;

    // EnTT projectile integration (native C++; the engine does not own or modify the registry):
    // - During a fixed step, gather motion from the registry into reusable query and entt::entity arrays.
    //   Append an entity only when appending its query, so results[i] belongs to entities[i].
    // - Use the projectile's world position at the start of the step as Origin/Center and its proposed
    //   displacement as the sweep.
    //   For finite, positive distance = displacement.Length(), use Direction = displacement / distance and
    //   MaxDistance = (float)distance. Reject distances outside float range before casting. Handle zero motion
    //   separately (for example, with an overlap query); do not normalize a zero vector.
    // - Run on the main thread in FixedUpdate before automatic simulation starts, or in LateFixedUpdate after
    //   results are collected. Do not mutate the physics scene concurrently; manual simulation needs the same rule.
    // - Process results only if the batch call succeeded. For each index, verify the entity is still valid and
    //   still has the required components, then handle Hit, Miss and InvalidInput separately. Defer registry
    //   structural changes until it is safe to apply them; do not retain hit pointers past object lifetimes.
    // - These are closest-hit queries against the current scene state, not relative-motion CCD for moving targets.
    //   LayerMask and HitTriggers filter candidates, but there is no ignored-actor parameter. Ignoring the shooter
    //   only after a hit can hide a target behind it; use suitable layers or implement a query filter instead.
    /// <summary>
    /// Executes native raycasts synchronously, writing one closest-hit result per input in the same order.
    /// </summary>
    /// <remarks>
    /// Call on the main thread outside simulation. The caller must prevent concurrent scene changes and keep
    /// hit objects alive while using the results. Positions and distances must be finite, scene-relative
    /// positions representable as floats, distances positive, and directions normalized. Invalid queries are
    /// reported per result. Inputs and results must not overlap. This does not schedule jobs or synchronize
    /// other physics scene access.
    /// </remarks>
    /// <param name="queries">The queries.</param>
    /// <param name="results">Caller-owned output with exactly the same length as queries.</param>
    /// <returns>True if the batch was processed; false on a scene, thread, simulation, or span error (results unchanged).</returns>
    bool RayCastBatch(Span<const PhysicsBatchRayCast> queries, Span<PhysicsBatchQueryResult> results);

    // Sphere batch call sketch after gathering one query and entity per moving projectile. Here queries is
    // Array<PhysicsBatchSphereCast>, results is Array<PhysicsBatchQueryResult>, and scene is a PhysicsScene*:
    //   results.Resize(queries.Count());
    //   const bool processed = scene->SphereCastBatch(
    //       Span<const PhysicsBatchSphereCast>(queries.Get(), queries.Count()),
    //       Span<PhysicsBatchQueryResult>(results.Get(), results.Count()));
    // On failure, handle the batch error without consuming results or advancing the gathered projectiles.
    // Set Center, Direction, Radius, MaxDistance, LayerMask and HitTriggers for each query. On a hit, Distance
    // is the sphere center's travel distance; Point is a surface contact and may be undefined for initial overlap.
    // For point projectiles, use PhysicsBatchRayCast and RayCastBatch with the same mapping and result handling.
    /// <summary>
    /// Executes native sphere sweeps synchronously, writing one closest-hit result per input in the same order.
    /// </summary>
    /// <remarks>
    /// The same threading, lifetime, span and input requirements as RayCastBatch apply; radius must also be
    /// finite and positive. Initial overlaps follow the behavior of SphereCast; their hit position may be undefined.
    /// </remarks>
    /// <param name="queries">The queries.</param>
    /// <param name="results">Caller-owned output with exactly the same length as queries.</param>
    /// <returns>True if the batch was processed; false on a scene, thread, simulation, or span error (results unchanged).</returns>
    bool SphereCastBatch(Span<const PhysicsBatchSphereCast> queries, Span<PhysicsBatchQueryResult> results);

    /// <summary>Collects all matching physics shapes in an axis-aligned box, up to a caller-supplied limit.</summary>
    /// <remarks>
    /// Main thread only, outside simulation, with no concurrent scene changes. maxHits must be positive
    /// and bounds shape hits, not unique actors; one actor may appear multiple times. A shape with no
    /// associated PhysicsColliderActor is returned as null. On Success results is replaced, including
    /// with an empty array when nothing overlaps. On any failure results is unchanged; BudgetExceeded
    /// means at least one additional matching shape exists, not that the returned subset is complete.
    /// The caller must keep returned actors alive and must not retain them across scene changes.
    /// The limit bounds stored hits, not the physics broad-phase traversal or total query time.
    ///
    /// This reports only shapes currently present in physics, not unloaded or uncooked geometry or
    /// solid interiors represented by triangle surfaces. PhysX is supported; other backends return
    /// UnsupportedBackend. Filtering follows OverlapBox, including trigger and layer behavior.
    /// </remarks>
    PhysicsBoundedOverlapResult OverlapBoxBounded(const Vector3& center, const Vector3& halfExtents,
        int32 maxHits, Array<PhysicsColliderActor*, HeapAllocation>& results,
        uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>Collects the native shape and actor for each bounded box overlap hit.</summary>
    /// <remarks>
    /// Has the same limits, threading and failure behavior as OverlapBoxBounded. Both pointers are
    /// transient and must remain live when used; shape pointers must not be sent to workers or retained
    /// across scene changes. Results can contain multiple shapes associated with the same actor.
    /// </remarks>
    PhysicsBoundedOverlapResult OverlapBoxShapesBounded(const Vector3& center, const Vector3& halfExtents,
        int32 maxHits, Array<PhysicsShapeOverlapHit>& results, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>Copies an installed box or mesh shape to origin-relative world-axis triangles.</summary>
    /// <remarks>
    /// Main thread only, outside simulation, with no concurrent scene or asset changes. shape must be
    /// a live native shape attached to this scene for the entire call. For a mesh, expectedMesh must
    /// be its loaded CollisionData and must still match the installed physics mesh; for a box it must
    /// be null. Other shapes and non-PhysX backends are unsupported. Vertices are float offsets from
    /// origin, not absolute world positions. The actual physics pose and scale are used, including
    /// collider center, rigid-body attachment and reflected triangle meshes. Float rounding remains;
    /// consumers must account for its effects and for their own rasterization tolerances.
    ///
    /// maxVertices and maxIndices are positive and bound extraction before the mesh is copied.
    /// On failure both outputs are unchanged. This does not certify streaming completeness, walkability,
    /// solid interiors, or future scene state. Do not retain native shape pointers across scene changes.
    /// </remarks>
    PhysicsShapeCaptureResult CaptureShapeTriangles(void* shape, const CollisionData* expectedMesh,
        const Vector3& origin, int32 maxVertices, int32 maxIndices,
        Array<Float3>& vertices, Array<int32>& indices);

    /// <summary>Copies installed triangles touching a physics-space box, or the whole non-triangle shape.</summary>
    /// <remarks>
    /// Has the threading, lifetime, identity and output guarantees of CaptureShapeTriangles. For a
    /// triangle mesh, PhysX selects touching faces; each selected face is copied whole, with shared
    /// vertices deduplicated. center and halfExtents describe a world-axis box and must be representable
    /// in scene-relative physics floats. Selection and vertex conversion are approximate. Include a
    /// conservative margin for query, rasterization, agent clearance and floating-point errors, and
    /// certify readiness for the full selected box. This is not a solid-interior or coverage test.
    /// On non-triangle shapes this uses the existing whole-shape extraction. maxIndices also limits
    /// the temporary face list. Exceeding either output budget fails without changing the outputs.
    /// </remarks>
    PhysicsShapeCaptureResult CaptureShapeTrianglesWithinBox(void* shape, const CollisionData* expectedMesh,
        const Vector3& center, const Vector3& halfExtents, const Vector3& origin,
        int32 maxVertices, int32 maxIndices, Array<Float3>& vertices, Array<int32>& indices);

    /// <summary>
    /// Performs a line between two points in the scene.
    /// </summary>
    /// <param name="start">The start position of the line.</param>
    /// <param name="end">The end position of the line.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if ray hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool LineCast(const Vector3& start, const Vector3& end, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a line between two points in the scene.
    /// </summary>
    /// <param name="start">The start position of the line.</param>
    /// <param name="end">The end position of the line.</param>
    /// <param name="hitInfo">The result hit information. Valid only when method returns true.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if ray hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool LineCast(const Vector3& start, const Vector3& end, API_PARAM(Out) RayCastHit& hitInfo, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    // <summary>
    /// Performs a line between two points in the scene, returns all hit points info.
    /// </summary>
    /// <param name="start">The origin of the ray.</param>
    /// <param name="end">The normalized direction of the ray.</param>
    /// <param name="results">The result hits. Valid only when method returns true.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if ray hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool LineCastAll(const Vector3& start, const Vector3& end, API_PARAM(Out) Array<RayCastHit, HeapAllocation>& results, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a raycast against objects in the scene.
    /// </summary>
    /// <param name="origin">The origin of the ray.</param>
    /// <param name="direction">The normalized direction of the ray.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if ray hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool RayCast(const Vector3& origin, const Vector3& direction, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a raycast against objects in the scene, returns results in a RayCastHit structure.
    /// </summary>
    /// <param name="origin">The origin of the ray.</param>
    /// <param name="direction">The normalized direction of the ray.</param>
    /// <param name="hitInfo">The result hit information. Valid only when method returns true.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if ray hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool RayCast(const Vector3& origin, const Vector3& direction, API_PARAM(Out) RayCastHit& hitInfo, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a raycast against objects in the scene, returns results in a RayCastHit structure.
    /// </summary>
    /// <param name="origin">The origin of the ray.</param>
    /// <param name="direction">The normalized direction of the ray.</param>
    /// <param name="results">The result hits. Valid only when method returns true.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if ray hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool RayCastAll(const Vector3& origin, const Vector3& direction, API_PARAM(Out) Array<RayCastHit, HeapAllocation>& results, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a sweep test against objects in the scene using a box geometry.
    /// </summary>
    /// <param name="center">The box center.</param>
    /// <param name="halfExtents">The half size of the box in each direction.</param>
    /// <param name="direction">The normalized direction in which cast a box.</param>
    /// <param name="rotation">The box rotation.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if box hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool BoxCast(const Vector3& center, const Vector3& halfExtents, const Vector3& direction, const Quaternion& rotation = Quaternion::Identity, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a sweep test against objects in the scene using a box geometry.
    /// </summary>
    /// <param name="center">The box center.</param>
    /// <param name="halfExtents">The half size of the box in each direction.</param>
    /// <param name="direction">The normalized direction in which cast a box.</param>
    /// <param name="hitInfo">The result hit information. Valid only when method returns true.</param>
    /// <param name="rotation">The box rotation.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if box hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool BoxCast(const Vector3& center, const Vector3& halfExtents, const Vector3& direction, API_PARAM(Out) RayCastHit& hitInfo, const Quaternion& rotation = Quaternion::Identity, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a sweep test against objects in the scene using a box geometry.
    /// </summary>
    /// <param name="center">The box center.</param>
    /// <param name="halfExtents">The half size of the box in each direction.</param>
    /// <param name="direction">The normalized direction in which cast a box.</param>
    /// <param name="results">The result hits. Valid only when method returns true.</param>
    /// <param name="rotation">The box rotation.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if box hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool BoxCastAll(const Vector3& center, const Vector3& halfExtents, const Vector3& direction, API_PARAM(Out) Array<RayCastHit, HeapAllocation>& results, const Quaternion& rotation = Quaternion::Identity, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a sweep test against objects in the scene using a sphere geometry.
    /// </summary>
    /// <param name="center">The sphere center.</param>
    /// <param name="radius">The radius of the sphere.</param>
    /// <param name="direction">The normalized direction in which cast a sphere.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if sphere hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool SphereCast(const Vector3& center, float radius, const Vector3& direction, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a sweep test against objects in the scene using a sphere geometry.
    /// </summary>
    /// <param name="center">The sphere center.</param>
    /// <param name="radius">The radius of the sphere.</param>
    /// <param name="direction">The normalized direction in which cast a sphere.</param>
    /// <param name="hitInfo">The result hit information. Valid only when method returns true.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if sphere hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool SphereCast(const Vector3& center, float radius, const Vector3& direction, API_PARAM(Out) RayCastHit& hitInfo, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a sweep test against objects in the scene using a sphere geometry.
    /// </summary>
    /// <param name="center">The sphere center.</param>
    /// <param name="radius">The radius of the sphere.</param>
    /// <param name="direction">The normalized direction in which cast a sphere.</param>
    /// <param name="results">The result hits. Valid only when method returns true.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if sphere hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool SphereCastAll(const Vector3& center, float radius, const Vector3& direction, API_PARAM(Out) Array<RayCastHit, HeapAllocation>& results, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a sweep test against objects in the scene using a capsule geometry.
    /// </summary>
    /// <param name="center">The capsule center.</param>
    /// <param name="radius">The radius of the capsule.</param>
    /// <param name="height">The height of the capsule, excluding the top and bottom spheres.</param>
    /// <param name="direction">The normalized direction in which cast a capsule.</param>
    /// <param name="rotation">The capsule rotation.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if capsule hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool CapsuleCast(const Vector3& center, float radius, float height, const Vector3& direction, const Quaternion& rotation = Quaternion::Identity, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a sweep test against objects in the scene using a capsule geometry.
    /// </summary>
    /// <param name="center">The capsule center.</param>
    /// <param name="radius">The radius of the capsule.</param>
    /// <param name="height">The height of the capsule, excluding the top and bottom spheres.</param>
    /// <param name="direction">The normalized direction in which cast a capsule.</param>
    /// <param name="hitInfo">The result hit information. Valid only when method returns true.</param>
    /// <param name="rotation">The capsule rotation.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if capsule hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool CapsuleCast(const Vector3& center, float radius, float height, const Vector3& direction, API_PARAM(Out) RayCastHit& hitInfo, const Quaternion& rotation = Quaternion::Identity, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a sweep test against objects in the scene using a capsule geometry.
    /// </summary>
    /// <param name="center">The capsule center.</param>
    /// <param name="radius">The radius of the capsule.</param>
    /// <param name="height">The height of the capsule, excluding the top and bottom spheres.</param>
    /// <param name="direction">The normalized direction in which cast a capsule.</param>
    /// <param name="results">The result hits. Valid only when method returns true.</param>
    /// <param name="rotation">The capsule rotation.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if capsule hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool CapsuleCastAll(const Vector3& center, float radius, float height, const Vector3& direction, API_PARAM(Out) Array<RayCastHit, HeapAllocation>& results, const Quaternion& rotation = Quaternion::Identity, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a sweep test against objects in the scene using a convex mesh.
    /// </summary>
    /// <param name="center">The convex mesh center.</param>
    /// <param name="convexMesh">Collision data of the convex mesh.</param>
    /// <param name="scale">The scale of the convex mesh.</param>
    /// <param name="direction">The normalized direction in which cast a convex mesh.</param>
    /// <param name="rotation">The convex mesh rotation.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if convex mesh hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool ConvexCast(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, const Vector3& direction, const Quaternion& rotation = Quaternion::Identity, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a sweep test against objects in the scene using a convex mesh.
    /// </summary>
    /// <param name="center">The convex mesh center.</param>
    /// <param name="convexMesh">Collision data of the convex mesh.</param>
    /// <param name="scale">The scale of the convex mesh.</param>
    /// <param name="direction">The normalized direction in which cast a convex mesh.</param>
    /// <param name="hitInfo">The result hit information. Valid only when method returns true.</param>
    /// <param name="rotation">The convex mesh rotation.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if convex mesh hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool ConvexCast(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, const Vector3& direction, API_PARAM(Out) RayCastHit& hitInfo, const Quaternion& rotation = Quaternion::Identity, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Performs a sweep test against objects in the scene using a convex mesh.
    /// </summary>
    /// <param name="center">The convex mesh center.</param>
    /// <param name="convexMesh">Collision data of the convex mesh.</param>
    /// <param name="scale">The scale of the convex mesh.</param>
    /// <param name="direction">The normalized direction in which cast a convex mesh.</param>
    /// <param name="results">The result hits. Valid only when method returns true.</param>
    /// <param name="rotation">The convex mesh rotation.</param>
    /// <param name="maxDistance">The maximum distance the ray should check for collisions.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if convex mesh hits a matching object, otherwise false.</returns>
    API_FUNCTION() bool ConvexCastAll(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, const Vector3& direction, API_PARAM(Out) Array<RayCastHit, HeapAllocation>& results, const Quaternion& rotation = Quaternion::Identity, float maxDistance = MAX_float, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Checks whether the given box overlaps with other colliders or not.
    /// </summary>
    /// <param name="center">The box center.</param>
    /// <param name="halfExtents">The half size of the box in each direction.</param>
    /// <param name="rotation">The box rotation.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if box overlaps any matching object, otherwise false.</returns>
    API_FUNCTION() bool CheckBox(const Vector3& center, const Vector3& halfExtents, const Quaternion& rotation = Quaternion::Identity, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Checks whether the given sphere overlaps with other colliders or not.
    /// </summary>
    /// <param name="center">The sphere center.</param>
    /// <param name="radius">The radius of the sphere.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if sphere overlaps any matching object, otherwise false.</returns>
    API_FUNCTION() bool CheckSphere(const Vector3& center, float radius, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Checks whether the given capsule overlaps with other colliders or not.
    /// </summary>
    /// <param name="center">The capsule center.</param>
    /// <param name="radius">The radius of the capsule.</param>
    /// <param name="height">The height of the capsule, excluding the top and bottom spheres.</param>
    /// <param name="rotation">The capsule rotation.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if capsule overlaps any matching object, otherwise false.</returns>
    API_FUNCTION() bool CheckCapsule(const Vector3& center, float radius, float height, const Quaternion& rotation = Quaternion::Identity, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Checks whether the given convex mesh overlaps with other colliders or not.
    /// </summary>
    /// <param name="center">The convex mesh center.</param>
    /// <param name="convexMesh">Collision data of the convex mesh.</param>
    /// <param name="scale">The scale of the convex mesh.</param>
    /// <param name="rotation">The convex mesh rotation.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if convex mesh overlaps any matching object, otherwise false.</returns>
    API_FUNCTION() bool CheckConvex(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, const Quaternion& rotation = Quaternion::Identity, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Finds all colliders touching or inside the given box.
    /// </summary>
    /// <param name="center">The box center.</param>
    /// <param name="halfExtents">The half size of the box in each direction.</param>
    /// <param name="rotation">The box rotation.</param>
    /// <param name="results">The result colliders that overlap with the given box. Valid only when method returns true.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if box overlaps any matching object, otherwise false.</returns>
    API_FUNCTION() bool OverlapBox(const Vector3& center, const Vector3& halfExtents, API_PARAM(Out) Array<Collider*, HeapAllocation>& results, const Quaternion& rotation = Quaternion::Identity, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Finds all colliders touching or inside the given sphere.
    /// </summary>
    /// <param name="center">The sphere center.</param>
    /// <param name="radius">The radius of the sphere.</param>
    /// <param name="results">The result colliders that overlap with the given sphere. Valid only when method returns true.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if sphere overlaps any matching object, otherwise false.</returns>
    API_FUNCTION() bool OverlapSphere(const Vector3& center, float radius, API_PARAM(Out) Array<Collider*, HeapAllocation>& results, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Finds all colliders touching or inside the given capsule.
    /// </summary>
    /// <param name="center">The capsule center.</param>
    /// <param name="radius">The radius of the capsule.</param>
    /// <param name="height">The height of the capsule, excluding the top and bottom spheres.</param>
    /// <param name="results">The result colliders that overlap with the given capsule. Valid only when method returns true.</param>
    /// <param name="rotation">The capsule rotation.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if capsule overlaps any matching object, otherwise false.</returns>
    API_FUNCTION() bool OverlapCapsule(const Vector3& center, float radius, float height, API_PARAM(Out) Array<Collider*, HeapAllocation>& results, const Quaternion& rotation = Quaternion::Identity, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Finds all colliders touching or inside the given convex mesh.
    /// </summary>
    /// <param name="center">The convex mesh center.</param>
    /// <param name="convexMesh">Collision data of the convex mesh.</param>
    /// <param name="scale">The scale of the convex mesh.</param>
    /// <param name="results">The result colliders that overlap with the given convex mesh. Valid only when method returns true.</param>
    /// <param name="rotation">The convex mesh rotation.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if convex mesh overlaps any matching object, otherwise false.</returns>
    API_FUNCTION() bool OverlapConvex(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, API_PARAM(Out) Array<Collider*, HeapAllocation>& results, const Quaternion& rotation = Quaternion::Identity, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Finds all colliders touching or inside the given box.
    /// </summary>
    /// <param name="center">The box center.</param>
    /// <param name="halfExtents">The half size of the box in each direction.</param>
    /// <param name="rotation">The box rotation.</param>
    /// <param name="results">The result colliders that overlap with the given box. Valid only when method returns true.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if box overlaps any matching object, otherwise false.</returns>
    API_FUNCTION() bool OverlapBox(const Vector3& center, const Vector3& halfExtents, API_PARAM(Out) Array<PhysicsColliderActor*, HeapAllocation>& results, const Quaternion& rotation = Quaternion::Identity, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Finds all colliders touching or inside the given sphere.
    /// </summary>
    /// <param name="center">The sphere center.</param>
    /// <param name="radius">The radius of the sphere.</param>
    /// <param name="results">The result colliders that overlap with the given sphere. Valid only when method returns true.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if sphere overlaps any matching object, otherwise false.</returns>
    API_FUNCTION() bool OverlapSphere(const Vector3& center, float radius, API_PARAM(Out) Array<PhysicsColliderActor*, HeapAllocation>& results, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Finds all colliders touching or inside the given capsule.
    /// </summary>
    /// <param name="center">The capsule center.</param>
    /// <param name="radius">The radius of the capsule.</param>
    /// <param name="height">The height of the capsule, excluding the top and bottom spheres.</param>
    /// <param name="results">The result colliders that overlap with the given capsule. Valid only when method returns true.</param>
    /// <param name="rotation">The capsule rotation.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if capsule overlaps any matching object, otherwise false.</returns>
    API_FUNCTION() bool OverlapCapsule(const Vector3& center, float radius, float height, API_PARAM(Out) Array<PhysicsColliderActor*, HeapAllocation>& results, const Quaternion& rotation = Quaternion::Identity, uint32 layerMask = MAX_uint32, bool hitTriggers = true);

    /// <summary>
    /// Finds all colliders touching or inside the given convex mesh.
    /// </summary>
    /// <param name="center">The convex mesh center.</param>
    /// <param name="convexMesh">Collision data of the convex mesh.</param>
    /// <param name="scale">The scale of the convex mesh.</param>
    /// <param name="results">The result colliders that overlap with the given convex mesh. Valid only when method returns true.</param>
    /// <param name="rotation">The convex mesh rotation.</param>
    /// <param name="layerMask">The layer mask used to filter the results.</param>
    /// <param name="hitTriggers">If set to <c>true</c> triggers will be hit, otherwise will skip them.</param>
    /// <returns>True if convex mesh overlaps any matching object, otherwise false.</returns>
    API_FUNCTION() bool OverlapConvex(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, API_PARAM(Out) Array<PhysicsColliderActor*, HeapAllocation>& results, const Quaternion& rotation = Quaternion::Identity, uint32 layerMask = MAX_uint32, bool hitTriggers = true);
};
