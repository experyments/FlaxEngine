// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationLocal.h"
#include "Engine/Level/Actors/QuadSphere.h"
#include "Engine/Physics/PhysicsScene.h"
#include "Engine/Threading/Threading.h"
#include <cmath>

PlanetGroundNavigationLocal::~PlanetGroundNavigationLocal()
{
    Stop();
}

bool PlanetGroundNavigationLocal::Start(PhysicsScene& scene, QuadSphereActor& planet,
    const PlanetGroundNavigationLocalSettings& settings)
{
    if (!IsInMainThread() || !scene.GetPhysicsScene() || scene.IsDuringSimulation() ||
        !scene.SupportsSceneQueries() || planet.GetPhysicsScene() != &scene ||
        settings.GridOrigin.IsNanOrInfinity() || !std::isfinite(settings.GridCellSize) || settings.GridCellSize <= 0.0 ||
        !std::isfinite(settings.GenerationRadius) || settings.GenerationRadius <= 0.0 ||
        !std::isfinite(settings.RemovalRadius) || settings.RemovalRadius < settings.GenerationRadius ||
        !std::isfinite(settings.ProbeHalfHeight) || settings.ProbeHalfHeight <= 0.0 ||
        !std::isfinite(settings.MinUpDot) || settings.MinUpDot < 0.0 || settings.MinUpDot > 1.0 ||
        !std::isfinite(settings.CaptureMargin) || settings.CaptureMargin < 0.0 ||
        settings.GroundLayerMask == 0 || settings.GeometryLayerMask == 0 ||
        (settings.GroundLayerMask & settings.GeometryLayerMask) != settings.GroundLayerMask ||
        settings.MaxShapeHits <= 0 || settings.MaxPlanningWork <= 0 || settings.MaxRegionChecks <= 0 ||
        settings.MaxStarts < 0 || settings.MaxStarts > PlanetGroundRecastBuildJobs::MaxRequests ||
        settings.MaxHierarchyVisits <= 0 || (settings.RequirePrefabReadiness && settings.MaxPrefabReadinessWork <= 0) ||
        settings.BuildBudget.MaxVertices <= 0 ||
        settings.BuildBudget.MaxIndices <= 0 || settings.BuildBudget.MaxCells <= 0 ||
        settings.BuildBudget.MaxRasterWork <= 0 ||
        (settings.UseApproximatePortals && (!std::isfinite(settings.MaxPortalSeparation) || settings.MaxPortalSeparation < 0.0)))
        return false;

    Stop();
    if (!_stream.Reset(settings.GridOrigin, settings.GridCellSize))
        return false;
    if (!_colliders.Start(_stream, scene, settings.GeometryLayerMask))
        return false;
    if (!_lifecycle.Start(_stream, settings.MaxHierarchyVisits))
    {
        _colliders.Stop();
        return false;
    }
    _scene = &scene;
    _planet = &planet;
    _planetTransform = planet.GetTransform();
    _settings = settings;
    planet.NavigationGeometryChanging.Bind<PlanetGroundNavigationLocal, &PlanetGroundNavigationLocal::OnPlanetGeometryChanging>(this);
    return true;
}

void PlanetGroundNavigationLocal::Stop()
{
    ASSERT(IsInMainThread());
    if (_planet)
        _planet->NavigationGeometryChanging.Unbind<PlanetGroundNavigationLocal, &PlanetGroundNavigationLocal::OnPlanetGeometryChanging>(this);
    _lifecycle.Stop();
    _colliders.Stop();
    _stream.InvalidateAll();
    _portalSnapshot.reset();
    _portals.Clear();
    _settings.IsGeometryReady.Unbind();
    _prefabsReady = false;
    _scene = nullptr;
    _planet = nullptr;
}

void PlanetGroundNavigationLocal::OnPlanetGeometryChanging()
{
    _prefabsReady = false;
    _stream.NotifyUnboundedChange();
}

bool PlanetGroundNavigationLocal::InvalidateAll()
{
    if (!IsInMainThread() || !_scene)
        return false;
    return _stream.InvalidateAll();
}

PlanetGroundNavigationLocalReport PlanetGroundNavigationLocal::Update(const Vector3& playerPosition, uint64 generation)
{
    using Result = PlanetGroundNavigationLocalResult;
    PlanetGroundNavigationLocalReport report;
    if (!IsInMainThread())
    {
        report.Result = Result::WrongThread;
        return report;
    }
    if (!_scene || !_planet)
    {
        report.Result = Result::NotStarted;
        return report;
    }
    if (!_scene->GetPhysicsScene() || _scene->IsDuringSimulation() || !_planet->IsActiveInHierarchy() ||
        _planet->GetPhysicsScene() != _scene)
    {
        _stream.InvalidateAll();
        report.Result = Result::SceneUnavailable;
        return report;
    }
    if (!_planet->GenerateCollision)
    {
        _stream.InvalidateAll();
        report.Result = Result::CollisionDisabled;
        return report;
    }
    const Transform transform = _planet->GetTransform();
    if (transform != _planetTransform)
    {
        _stream.InvalidateAll();
        _planetTransform = transform;
    }
    const Vector3 center = transform.Translation;
    const double radius = std::hypot(std::hypot((double)playerPosition.X - (double)center.X,
        (double)playerPosition.Y - (double)center.Y), (double)playerPosition.Z - (double)center.Z);
    const double innerRadius = radius - _settings.ProbeHalfHeight;
    const double outerRadius = radius + _settings.ProbeHalfHeight;
    if (playerPosition.IsNanOrInfinity() || center.IsNanOrInfinity() || transform.Orientation.IsNanOrInfinity() ||
        transform.Scale.IsNanOrInfinity() || transform.Scale.X == 0.0f || transform.Scale.Y == 0.0f ||
        transform.Scale.Z == 0.0f || !std::isfinite(innerRadius) ||
        !std::isfinite(outerRadius) || innerRadius <= 0.0 || outerRadius <= innerRadius)
    {
        _stream.InvalidateAll();
        report.Result = Result::InvalidInput;
        return report;
    }

    if (_settings.RequirePrefabReadiness)
    {
        report.CheckedPrefabs = true;
        Vector3 target;
        bool usesTarget = false;
        report.Prefabs = _planet->CheckPrefabNavigationReadiness(_settings.GeometryLayerMask,
            _settings.MaxPrefabReadinessWork, target, usesTarget, report.PrefabActor);
        if (report.Prefabs != QuadSpherePrefabNavigationStatus::Ready)
        {
            _prefabsReady = false;
            _stream.InvalidateAll();
            report.Result = report.Prefabs == QuadSpherePrefabNavigationStatus::Pending ? Result::PrefabPending :
                report.Prefabs == QuadSpherePrefabNavigationStatus::Unavailable ? Result::PrefabUnavailable : Result::PrefabFailed;
            return report;
        }
        _prefabTarget = target;
        _prefabTargetUsed = usesTarget;
        _prefabsReady = true;
    }

    Array<PlanetNavigationInvokerSnapshot> invokers;
    auto& invoker = invokers.AddOne();
    invoker.Position = playerPosition;
    invoker.Settings.GenerationRadius = _settings.GenerationRadius;
    invoker.Settings.RemovalRadius = _settings.RemovalRadius;
    const Function<PlanetGroundRecastPrepareResult(const PlanetGroundPatchPlan&, PlanetGroundRecastBuildRequest&)> prepare =
        [&](const PlanetGroundPatchPlan& plan, PlanetGroundRecastBuildRequest& request)
        {
            Vector3 direction;
            if (!TryGetPlanetNavigationCellCenter(_settings.GridOrigin, _settings.GridCellSize, plan.Coordinate, direction))
            {
                report.Prepare.Error = PlanetGroundRadialPrepareError::InvalidConfiguration;
                report.Prepare.Result = PlanetGroundRecastPrepareResult::Failed;
                return report.Prepare.Result;
            }
            const Function<bool(const BoundingBox&)> readiness = [&](const BoundingBox& bounds)
            {
                return (!_settings.IsGeometryReady.IsBinded() || _settings.IsGeometryReady(bounds)) &&
                    _planet->IsGroundReady(direction);
            };
            const auto preparation = PreparePlanetGroundRadialRecastBuild(_scene, center, direction, outerRadius,
                innerRadius, _settings.MinUpDot, _settings.GroundLayerMask, _settings.Patch, _settings.CaptureMargin,
                _settings.GeometryLayerMask, _settings.MaxShapeHits, readiness, request, true);
            if (preparation.Result == PlanetGroundRecastPrepareResult::Failed)
                report.Prepare = preparation;
            return preparation.Result;
        };
    report.Stream = _stream.Update(invokers, generation, _settings.MaxPlanningWork, _settings.MaxRegionChecks,
        _settings.MaxStarts, _settings.BuildBudget, prepare);
    if (report.Stream.Result != PlanetGroundRecastStreamResult::Success)
    {
        report.Result = Result::StreamFailed;
        return report;
    }
    const auto snapshot = _stream.GetSnapshot(generation);
    if (!snapshot)
    {
        report.Result = Result::StreamFailed;
        return report;
    }
    if (_portalSnapshot != snapshot)
    {
        _portalSnapshot.reset();
        _portals.Clear();
        if (_settings.UseApproximatePortals)
        {
            report.Portals = DiscoverPlanetGroundRecastApproximatePortals(_stream, snapshot, generation,
                _settings.PortalBudget, _settings.MaxPortalSeparation, _portals);
            if (report.Portals != PlanetGroundPortalDiscoveryResult::Success)
            {
                report.Result = Result::PortalFailed;
                return report;
            }
        }
        _portalSnapshot = snapshot;
    }
    return report;
}

std::shared_ptr<const PlanetGroundRecastStreamSnapshot> PlanetGroundNavigationLocal::GetSnapshot(uint64 generation) const
{
    if (!IsInMainThread() || !_scene || !_planet || !_scene->GetPhysicsScene() || _scene->IsDuringSimulation() ||
        !_planet->IsActiveInHierarchy() || !_planet->GenerateCollision || _planet->GetPhysicsScene() != _scene ||
        _planet->GetTransform() != _planetTransform ||
        (_settings.RequirePrefabReadiness && (!_prefabsReady || !_planet->IsPrefabNavigationCurrent(_prefabTarget, _prefabTargetUsed))))
        return nullptr;
    return _stream.GetSnapshot(generation);
}

bool PlanetGroundNavigationLocal::IsCurrent(const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot,
    uint64 generation) const
{
    return IsInMainThread() && _scene && _planet && _scene->GetPhysicsScene() && !_scene->IsDuringSimulation() &&
        _planet->IsActiveInHierarchy() && _planet->GenerateCollision && _planet->GetPhysicsScene() == _scene &&
        _planet->GetTransform() == _planetTransform &&
        (!_settings.RequirePrefabReadiness || (_prefabsReady && _planet->IsPrefabNavigationCurrent(_prefabTarget, _prefabTargetUsed))) &&
        _stream.IsCurrent(snapshot, generation);
}

const Array<PlanetGroundRecastPortal>* PlanetGroundNavigationLocal::GetPortals(uint64 generation) const
{
    return IsCurrent(_portalSnapshot, generation) ? &_portals : nullptr;
}
