# Planet ground navigation with EnTT

The engine does not own the registry or update it from worker threads. Include EnTT in the game and
include `Engine\Navigation\PlanetNavigationInvoker.h` and
`Engine\Navigation\PlanetGroundNavigationEntities.h` for the native integration. For one player,
also include `Engine\Navigation\PlanetGroundNavigationLocal.h`. All stream and entity-job control
calls must run on the main thread at a scene synchronization point, outside physics simulation and
scene mutations.

## Player-local navigation

`PlanetGroundNavigationLocal` owns a stream and installs the collider and level lifecycle observers.
Fill `PlanetGroundNavigationLocalSettings`, then call `Start(scene, planet, settings)` before creating
`PlanetGroundNavigationEntityJobs<entt::registry> jobs(registry, local.GetStream())`. Choose a fixed
grid, generation and removal radii, radial probe half-height, collision masks, patch settings and
positive work budgets for the scale of your planet and agents. `GroundLayerMask` must select the planet
surface without selecting nearer prefabs or other planets; `GeometryLayerMask` must include ground and
all relevant obstacles. Use a probe half-height large enough for terrain elevation changes near the
player. `Patch` defines the Recast agent size, voxel resolution, local bounds and per-build limits;
its bounds must provide sufficient overlap between neighboring anchors.

At a safe scene point each update, call `local.Update(playerWorldPosition, generation)`. Inspect its
result and nested stream and preparation reports; a successful update can still have pending cells or
an in-flight build. Cells whose center direction has no installed quad-sphere collider remain pending.
By default, the coordinator also waits for quad-sphere-owned prefab placement in the camera-streamed
set, single-instance placement, and installed non-trigger prefab collision on the geometry mask.
It checks static box and mesh colliders, including mesh collision asset readiness, with the work
limit in `MaxPrefabReadinessWork`. This is a conservative check across the **entire camera-streamed
prefab set**, so distant pending work may delay local navigation. Call the local update after the
quad sphere's streaming update and after updating the camera position. A camera move can make an old
local snapshot temporarily unavailable until streaming and the next local update settle.

Inspect `report.Prefabs` when `report.CheckedPrefabs` is true. `PrefabPending` means wait and retry;
`PrefabUnavailable` can indicate a missing camera or inactive runtime; `PrefabFailed` requires
handling the detailed placement, collision, unsupported-collider, or work-limit status. A suppressed
spawn is treated as deliberately absent. `report.PrefabActor` identifies an affected collider when
available; the quad-sphere log may provide placement failure details. Dynamic prefab colliders on the
geometry mask are reported as unsupported; put moving objects on an excluded layer and handle them
with avoidance and physics. Set `RequirePrefabReadiness = false` only if you deliberately
want the earlier installed-collision-only behavior. Quad-sphere prefab streaming uses the main camera
and each entry's spawn distance, not the navigation player or generation radius. Ensure those settings
cover the area you need; out-of-range prefabs, foliage, neighboring terrain readiness, arbitrary scene
objects and future changes are **not** certified by the prefab check.

To wait for an authoritative full-volume streaming source as well, set `settings.IsGeometryReady`
before `Start` to a callback accepting a world-space bounding
box and returning true only when all relevant collision in that volume is installed. It is called for
both the radial probe and geometry capture volumes; false leaves the cell pending. The game must keep
the callback and its captured state alive until `Stop`, and call `local.InvalidateAll()` before changing
readiness for previously built volumes. An unbound callback adds no full-volume readiness certification;
the prefab check still applies unless disabled. This hook does not itself implement whole-volume terrain,
foliage or other scene readiness.

Later collision changes need to invalidate navigation. Quad-sphere terrain commits, teardown and owned prefab spawn/despawn immediately invalidate the
local stream before their changes, conservatively rebuilding the whole local area. The built-in
observers handle their documented events, but not every possible physics,
readiness, scene, or custom change: call `local.InvalidateAll()` before unobserved changes and discard
active paths. Keep the scene and planet alive until `Stop` and destruction. The generation must change
before any other untracked change and must not be reused while old results exist. Moving the planet
invalidates local snapshots; querying a snapshot before the next update also detects its changed transform.

Portals are disabled by default, so routes are confined to single patches. Setting
`UseApproximatePortals` opts into unverified connections across patches. Configure `PortalBudget` and
`MaxPortalSeparation`, and use the same nearest extents and compatible tolerance in the route budget.
These links can cross walls or ledges; validate movement against current physics and replan if blocked.
Neither this mode nor the Recast mesh certifies complete loaded-volume coverage or collision-free movement.
The lower-level certified portal API remains available when the game can certify seams.

After a successful update with ready patches, obtain `local.GetSnapshot(generation)` and
`local.GetPortals(generation)`, and pass both to `jobs.Tick` with route budgets and a maximum batch size.
Inspect `Take` and, if `SubmitAttempted`, `Submit`. If the local update fails or has no usable snapshot,
continue polling an outstanding batch with `jobs.TryTake(generation)` and handle its result; don't submit
using old portals. Check `local.IsCurrent(agent.Snapshot, generation)` before accepting or following a
completed path. Poll cancellation before destroying the bridge or explicitly reset running components.

## Lower-level invokers and streaming

Attach `PlanetNavigationInvoker` to the entities around which navigation should be generated. Set
positive `GenerationRadius` and `RemovalRadius` (at least the generation radius), and enable Ground.
For multiple invokers or a custom preparation policy, each update call `CollectPlanetNavigationInvokers`, passing the registry and a callback that copies
the entity's **world-space** position from the game's transform. Handle collection errors before using
the snapshots. The overload taking an explicit component type and a settings callback also supports a
game-defined invoker. Feed the resulting snapshots to `PlanetGroundRecastStream::Update`.

Configure a fixed grid using `PlanetGroundRecastStream::Reset`, and provide positive planning and
batch limits. The stream's preparation callback must select a surface anchor and supply geometry and
agent settings. `PreparePlanetGroundRadialRecastBuild` can probe a radial surface and capture its
geometry. Its readiness callback must certify the entire bounds it receives, including collision
patches and prefabs; `QuadSphereActor::IsGroundReady` checks only one direction and is not sufficient.
The player-local mode above checks the current camera-streamed prefab set and can use a caller-supplied
full-volume readiness callback, but does not automatically certify complete volume coverage.
Do not treat currently installed colliders or a successful physics overlap as proof that all streamed
geometry is present. Handle pending and failed preparation separately, including the detailed prepare
report. Scheduling cells do not guarantee surface coverage; choose anchors and patch overlap explicitly.

Observe relevant scene changes and invalidate affected stream data before those changes. The optional
`PlanetGroundNavigationColliderObserver` and `PlanetGroundNavigationLifecycle` cover only the events
described in their headers. Use a non-reused generation for all other changes, including changes to
readiness, scene, grid, planet frame, or agent settings. Discard paths and portals whenever the snapshot
is no longer current. Ground geometry capture supports the collider types documented in
`PlanetGroundNavigationGeometry.h` and reports unsupported geometry as an error.

## Requests and results

Create one `PlanetGroundNavigationEntityJobs<entt::registry>` for each registry, stream, agent
configuration and portal set, and attach `PlanetGroundNavigationAgent` to each requesting entity.
The registry and stream must outlive the job bridge. Queue a request with world-space endpoints:

```cpp
registry.emplace<PlanetGroundNavigationAgent>(entity); // Once per agent.
const auto queued = jobs.Queue(entity, worldPosition, worldGoal, maxProjectionDistance);
// Handle every result other than PlanetGroundEntityRequestResult::Queued.
```

`Queue` assigns an ID and replaces a previous request; `Cancel(entity)` cancels one entity without
cancelling the entire batch. Automatic endpoint selection searches only the endpoint cell and its
neighbors and does not guarantee the correct floor. For explicit patch keys, populate `Request` and
set the state to Pending manually instead. Manually assigned IDs must never be reused for the same
entity while an older result may exist, even if its component was removed and re-added. Do not mix
manual IDs and bridge-assigned IDs while a batch can be in flight, or mutate a running request while
retaining its ID.

Once the stream has a current snapshot, discover portals for that exact snapshot, then submit pending
requests with `PlanetGroundNavigationEntityJobs::Submit`. Supply the route and batch budgets and the
maximum number of requests explicitly, and handle its returned status; a failed submission leaves
requests pending. Requests are selected in unspecified registry order; continuously requeued requests
may starve others. `TryTake(generation)`
polls the batch. Ready results are written to matching, still-live entities; stale or cancelled batches
requeue matching requests. Poll a cancelled batch until it is consumed before destroying the bridge,
or reset running components yourself. An entity in `Completed` state may still contain a failed route:
check `Result` and, before using `Points`, check `stream.IsCurrent(agent.Snapshot, generation)`.
Destroy or finish all navigation workers before engine and job-system shutdown.

## Goals and targets

For a game-scheduled goal workflow, include `Engine\Navigation\PlanetGroundNavigationGoals.h` and
attach a `PlanetGroundNavigationGoal` alongside the agent. Set its `MaxEndpointProjectionDistance`
and `RepathDistance` for your game. Then, at your chosen update rate:

```cpp
// getWorldPosition has signature bool(entity, Vector3&) and reads your game's transform.
const auto set = SetPlanetGroundNavigationGoalFromTarget(registry, entity, playerEntity, getWorldPosition);
// Handle a non-Updated result before continuing; disable and cancel the old goal if appropriate.
const auto update = UpdatePlanetGroundNavigationGoal(jobs, entity, worldPosition, local, generation);
// Handle update.Result and, when update.RequestAttempted is true, update.Request.
```

Use `SetPlanetGroundNavigationGoal` instead when you already have a world-space destination. The
target helper samples the target once; call it again when you want to track the player. A failed
sample leaves the previous goal unchanged. If the target disappears, set `goal.Enabled = false` and
call `UpdatePlanetGroundNavigationGoal` to cancel the old request before movement. Removing the goal
component does not cancel it. `UpdatePlanetGroundNavigationGoal` must use the same local stream as
the job bridge; the overload without `local` is for lower-level stream users.

The update queues an idle goal, a goal moved beyond `RepathDistance` from the last requested position,
a changed projection distance, or a stale completed route. `Waiting` means the request is pending or
running; `Ready` means a successful, current route is available. `PathFailed` is not retried every
frame: inspect the agent's route result and choose a retry policy. Set `goal.Replan = true` to request
a retry or refresh the start position after the agent has moved; it is cleared only when queueing
succeeds. The target update and goal update do not submit or poll batches: continue to call
`jobs.Tick` (or `Submit` and `TryTake`) and handle their reports. Sampling too frequently with a
small repath distance may continually replace in-flight work, so choose an appropriate interval.

## Following a path

Include `Engine\Navigation\PlanetGroundNavigationMovement.h` and add a `PlanetGroundPathFollower`
component alongside each `PlanetGroundNavigationAgent`. After updating navigation and consuming route
jobs, call the following once per entity from your own movement system:

```cpp
auto& agent = registry.get<PlanetGroundNavigationAgent>(entity);
auto& follower = registry.get<PlanetGroundPathFollower>(entity);
Vector3 desiredVelocity;
const auto result = MoveAlongPlanetGroundPath(agent, follower, local, generation,
	worldPosition, speed, deltaSeconds, waypointTolerance, desiredVelocity);
// Store desiredVelocity in your game's steering component and handle result.
```

`Moving` supplies a world-space desired velocity; `Arrived`, `StalePath`, `NoSuccessfulPath` and
the error results supply zero. A zero speed also produces zero velocity. Requeue a route when it
becomes stale or when your game decides to replan. The follower resets its waypoint progress for a
new request or snapshot; after arrival, request another path if the entity is displaced. Do not edit
the completed agent's points in place. The lower-level stream overload is available when not using
`PlanetGroundNavigationLocal`.

This system does **not** move entities or check physics. Run your own avoidance and collision-aware
movement afterward, and discard the velocity if the path becomes stale before it is applied. Arrival
uses 3D distance; choose a small tolerance because skipping a waypoint can cut corners. Large frame
steps are capped at the next waypoint, and changing the output during avoidance may invalidate that
cap. Paths and approximate portals are not guarantees of collision-free movement.

`DiscoverPlanetGroundRecastPortals` needs an independent seam-certification callback. The explicitly
approximate portal API is not collision-certified; use physics-aware movement if opting into it. Neither
portal discovery nor route finding provides obstacle avoidance, safe endpoint transitions, or guaranteed
coverage. See the route and portal headers for their budgets and limitations.
