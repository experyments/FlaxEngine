// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigationColliderObserver.h"
#include "PlanetGroundNavigationLifecycle.h"
#include "PlanetGroundNavigationRecastPortals.h"
#include "PlanetGroundNavigationRecastPrepare.h"
#include "Engine/Core/Math/Transform.h"
#include "Engine/Level/Actors/QuadSphere.h"

class PhysicsScene;

/// <summary>Configuration for player-centered ground navigation over installed collision.</summary>
struct PlanetGroundNavigationLocalSettings
{
    Vector3 GridOrigin = Vector3::Zero;
    double GridCellSize = 0.0;
    double GenerationRadius = 0.0;
    double RemovalRadius = 0.0;
    /// <summary>Radial probe extends this far above and below the player's distance from the planet center.</summary>
    double ProbeHalfHeight = 0.0;
    double MinUpDot = 0.0;
    double CaptureMargin = 0.0;
    uint32 GroundLayerMask = 0;
    uint32 GeometryLayerMask = 0;
    int32 MaxShapeHits = 0;
    int32 MaxPlanningWork = 0;
    int64 MaxRegionChecks = 0;
    int32 MaxStarts = 0;
    int32 MaxHierarchyVisits = 0;
    PlanetGroundRecastSettings Patch;
    PlanetGroundRecastBatchBudget BuildBudget;
    /// <summary>Wait for currently camera-streamed quad-sphere prefab placement and collision.</summary>
    bool RequirePrefabReadiness = true;
    /// <summary>Maximum prefab entries, candidates and hierarchy actors inspected per update.</summary>
    int32 MaxPrefabReadinessWork = 100000;
    /// <summary>Optional full-volume readiness check for streamed collision, called for probe and capture bounds.</summary>
    /// <remarks>
    /// If unbound, navigation uses currently installed collision only. If bound, return false while any
    /// relevant geometry in the world-space bounds is unavailable. Call InvalidateAll before readiness
    /// can change for previously built volumes. The callback and everything it captures must remain
    /// valid until Stop, run on the main thread, and must not mutate the scene or this coordinator.
    /// </remarks>
    Function<bool(const BoundingBox&)> IsGeometryReady;
    /// <summary>Enables unverified cross-patch connections; movement must validate them against physics.</summary>
    bool UseApproximatePortals = false;
    PlanetGroundPortalDiscoveryBudget PortalBudget;
    double MaxPortalSeparation = 0.0;
};

enum class PlanetGroundNavigationLocalResult : uint8
{
    Success,
    WrongThread,
    NotStarted,
    InvalidInput,
    SceneUnavailable,
    CollisionDisabled,
    PrefabPending,
    PrefabUnavailable,
    PrefabFailed,
    StreamFailed,
    PortalFailed,
};

struct PlanetGroundNavigationLocalReport
{
    PlanetGroundNavigationLocalResult Result = PlanetGroundNavigationLocalResult::Success;
    PlanetGroundRecastStreamReport Stream;
    PlanetGroundRadialPrepareReport Prepare;
    PlanetGroundPortalDiscoveryResult Portals = PlanetGroundPortalDiscoveryResult::Success;
    bool CheckedPrefabs = false;
    QuadSpherePrefabNavigationStatus Prefabs = QuadSpherePrefabNavigationStatus::Unavailable;
    /// <summary>Collider actor that prevented prefab readiness, or Guid::Empty when not applicable.</summary>
    Guid PrefabActor = Guid::Empty;
};

/// <summary>Streams radial ground patches near one player using currently installed collision.</summary>
/// <remarks>
/// Main thread only, outside scene mutation and physics simulation. The planet and physics scene must
/// outlive this object; call Stop before either is destroyed. Start observes quad-sphere terrain commits,
/// teardown and owned prefab spawn/despawn, and installs the existing collider and lifecycle observers.
/// Their headers describe changes they cannot observe: call InvalidateAll before each such geometry or
/// readiness change and discard paths already in use. Planet transform changes
/// are checked on Update and by IsCurrent. The caller supplies a non-reused generation covering any
/// other scene, gravity, settings or readiness changes, and passes it consistently to all consumers.
///
/// By default Update waits for currently camera-streamed quad-sphere prefab placement and supported
/// collision. This check is global to the current camera-streamed prefab set, not just nearby cells;
/// it does not certify camera coverage of the navigation volume or prefab positions outside that set.
/// The center direction of each scheduling cell must have an installed quad-sphere collider. Without
/// IsGeometryReady, the coordinator captures only currently installed collision; this directional
/// check does not certify the whole probe or capture volume. A supplied readiness callback can gate
/// both volumes but must itself certify all relevant terrain and prefab collision. Later loads and
/// readiness changes must invalidate affected navigation. Never treat paths as collision-free: validate
/// movement and handle missing geometry. GroundLayerMask must select the planet surface, not prefabs or
/// other planets. GeometryLayerMask includes all currently installed obstacles. Supported collider types,
/// capture limitations, patch overlap and route endpoint caveats apply as documented by the lower APIs.
///
/// Approximate portals are disabled unless explicitly enabled. They are not certified against walls,
/// ledges or different floors. Without them, routes are confined to individual patches. All paths and
/// portals are tied to the exact snapshot and must be discarded when IsCurrent returns false. Resetting
/// or destroying this object cancels builds without waiting; finish workers before engine shutdown.
/// </remarks>
class FLAXENGINE_API PlanetGroundNavigationLocal
{
public:
    PlanetGroundNavigationLocal() = default;
    ~PlanetGroundNavigationLocal();
    PlanetGroundNavigationLocal(const PlanetGroundNavigationLocal&) = delete;
    PlanetGroundNavigationLocal& operator=(const PlanetGroundNavigationLocal&) = delete;

    /// <summary>Configures a fixed grid and starts observing the scene.</summary>
    /// <returns>False for invalid basic settings, scene, planet, thread, or observer setup.</returns>
    /// <remarks>Detailed patch and portal settings are validated during Update and reported there.</remarks>
    bool Start(PhysicsScene& scene, QuadSphereActor& planet, const PlanetGroundNavigationLocalSettings& settings);
    void Stop();
    bool InvalidateAll();

    /// <summary>Updates patches and, if enabled, approximate portals for the current snapshot.</summary>
    PlanetGroundNavigationLocalReport Update(const Vector3& playerPosition, uint64 generation);

    std::shared_ptr<const PlanetGroundRecastStreamSnapshot> GetSnapshot(uint64 generation) const;
    bool IsCurrent(const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot, uint64 generation) const;
    /// <summary>Returns portals only for a current snapshot after a successful Update.</summary>
    /// <remarks>The returned array is owned by this object; do not retain it across Update, Stop or destruction.</remarks>
    const Array<PlanetGroundRecastPortal>* GetPortals(uint64 generation) const;
    PlanetGroundRecastStream& GetStream() { return _stream; }

private:
    void OnPlanetGeometryChanging();

    PlanetGroundRecastStream _stream;
    PlanetGroundNavigationColliderObserver _colliders;
    PlanetGroundNavigationLifecycle _lifecycle;
    PhysicsScene* _scene = nullptr;
    QuadSphereActor* _planet = nullptr;
    Transform _planetTransform = Transform::Identity;
    PlanetGroundNavigationLocalSettings _settings;
    std::shared_ptr<const PlanetGroundRecastStreamSnapshot> _portalSnapshot;
    Array<PlanetGroundRecastPortal> _portals;
    Vector3 _prefabTarget = Vector3::Zero;
    bool _prefabTargetUsed = false;
    bool _prefabsReady = false;
};
