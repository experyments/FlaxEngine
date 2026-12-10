// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationRecastPrepare.h"
#include "PlanetFlyingNavigationBuilder.h"
#include "PlanetNavigationRegions.h"
#include "Engine/Physics/PhysicsScene.h"
#include "Engine/Threading/Threading.h"
#include <cmath>
#include <limits>

PlanetGroundRecastPrepareReport PreparePlanetGroundRecastBuild(PhysicsScene* scene,
    const Vector3& anchor, const Vector3& up, const PlanetGroundRecastSettings& settings, double margin,
    uint32 layerMask, int32 maxShapeHits, const Function<bool(const BoundingBox&)>& isGeometryReady,
    PlanetGroundRecastBuildRequest& request, bool clipTriangleMeshes)
{
    PlanetGroundRecastPrepareReport report;
    if (!IsInMainThread())
    {
        report.Error = PlanetGroundRecastPrepareError::WrongThread;
        return report;
    }
    PlanetGroundPatchFrame frame;
    if (!TryCreatePlanetGroundPatchFrame(up, frame))
    {
        report.Error = PlanetGroundRecastPrepareError::InvalidUp;
        return report;
    }
    if (maxShapeHits <= 0 || settings.MaxVertices <= 0 || settings.MaxTriangles <= 0 ||
        settings.MaxTriangles > MAX_int32 / 3)
    {
        report.Error = PlanetGroundRecastPrepareError::InvalidLimits;
        return report;
    }
    BoundingBox bounds;
    PlanetGroundCollisionGeometry geometry;
    report.Capture = CapturePlanetGroundRecastGeometry(scene, anchor, frame, settings, margin, layerMask,
        maxShapeHits, settings.MaxVertices, settings.MaxTriangles * 3, isGeometryReady, bounds, geometry, clipTriangleMeshes);
    if (report.Capture.Result != PlanetGroundRecastCaptureResult::Success)
    {
        if (report.Capture.Geometry.Result == PlanetGroundGeometryCaptureResult::CollectionFailed &&
            report.Capture.Geometry.CollectionResult == PlanetGroundGeometryCollectionResult::PendingGeometry)
            report.Result = PlanetGroundRecastPrepareResult::Pending;
        else
            report.Error = PlanetGroundRecastPrepareError::CaptureFailed;
        return report;
    }
    request.Frame = frame;
    request.Settings = settings;
    request.DependencyBounds = bounds;
    request.Geometry.Origin = geometry.Origin;
    request.Geometry.Vertices.Swap(geometry.Vertices);
    request.Geometry.Indices.Swap(geometry.Indices);
    report.Result = PlanetGroundRecastPrepareResult::Ready;
    return report;
}

PlanetGroundRadialPrepareReport PreparePlanetGroundRadialRecastBuild(PhysicsScene* scene,
    const Vector3& planetCenter, const Vector3& directionPosition, double outerRadius, double innerRadius,
    double minUpDot, uint32 groundLayerMask, const PlanetGroundRecastSettings& settings, double margin,
    uint32 layerMask, int32 maxShapeHits, const Function<bool(const BoundingBox&)>& isGeometryReady,
    PlanetGroundRecastBuildRequest& request, bool clipTriangleMeshes)
{
    PlanetGroundRadialPrepareReport report;
    if (!IsInMainThread())
    {
        report.Error = PlanetGroundRadialPrepareError::WrongThread;
        return report;
    }
    if (!scene || !scene->GetPhysicsScene() || scene->IsDuringSimulation() || scene->GetOrigin().IsNanOrInfinity())
    {
        report.Error = PlanetGroundRadialPrepareError::InvalidScene;
        return report;
    }
    if (!scene->SupportsSceneQueries())
    {
        report.Error = PlanetGroundRadialPrepareError::ProbeFailed;
        report.Probe = PlanetGroundBuildResult::PhysicsUnavailable;
        return report;
    }
    Vector3 up;
    const double length = outerRadius - innerRadius;
    if (!std::isfinite(outerRadius) || !std::isfinite(innerRadius) || innerRadius <= 0.0 ||
        !std::isfinite(length) || length < std::numeric_limits<float>::min() || length > MAX_float ||
        !std::isfinite(minUpDot) || minUpDot < 0.0 || minUpDot > 1.0 || !isGeometryReady.IsBinded() ||
        !TryGetPlanetNavigationUp(planetCenter, directionPosition, up))
    {
        report.Error = PlanetGroundRadialPrepareError::InvalidConfiguration;
        return report;
    }
    PlanetGroundProbe probe;
    probe.MaxDistance = (float)length;
    for (int32 axis = 0; axis < 3; axis++)
    {
        const double value = (double)planetCenter.Raw[axis] + outerRadius * (double)up.Raw[axis];
        if (!std::isfinite(value) || value <= (double)MIN_Real || value >= (double)MAX_Real)
        {
            report.Error = PlanetGroundRadialPrepareError::InvalidConfiguration;
            return report;
        }
        probe.Origin.Raw[axis] = (Real)value;
    }
    if (!TryGetPlanetNavigationUp(planetCenter, probe.Origin, up))
    {
        report.Error = PlanetGroundRadialPrepareError::InvalidConfiguration;
        return report;
    }

    const Vector3 local = probe.Origin - scene->GetOrigin();
    BoundingBox rayBounds;
    for (int32 axis = 0; axis < 3; axis++)
    {
        const double start = (double)probe.Origin.Raw[axis];
        const double end = start - (double)up.Raw[axis] * (double)probe.MaxDistance;
        const double padding = 64.0 * std::numeric_limits<float>::epsilon() *
                (std::abs((double)local.Raw[axis]) + (double)probe.MaxDistance + 1.0) +
            64.0 * std::numeric_limits<double>::epsilon() *
                (std::abs(start) + std::abs((double)scene->GetOrigin().Raw[axis]) + (double)probe.MaxDistance + 1.0);
        const double low = Math::Min(start, end) - padding;
        const double high = Math::Max(start, end) + padding;
        if (!std::isfinite(low) || !std::isfinite(high) || low <= (double)MIN_Real || high >= (double)MAX_Real)
        {
            report.Error = PlanetGroundRadialPrepareError::InvalidProbeBounds;
            return report;
        }
        rayBounds.Minimum.Raw[axis] = std::nextafter((Real)low, -std::numeric_limits<Real>::infinity());
        rayBounds.Maximum.Raw[axis] = std::nextafter((Real)high, std::numeric_limits<Real>::infinity());
    }
    BoundingBox probeBounds;
    if (!TryGetPlanetFlyingQueryBounds(rayBounds, scene->GetOrigin(), 0.0, probeBounds))
    {
        report.Error = PlanetGroundRadialPrepareError::InvalidProbeBounds;
        return report;
    }
    if (!isGeometryReady(probeBounds))
    {
        report.Result = PlanetGroundRecastPrepareResult::Pending;
        return report;
    }
    probe.GeometryReady = true;
    Array<PlanetGroundProbe> probes;
    probes.Add(probe);
    Array<PlanetGroundSample> samples;
    int32 invalidIndex;
    report.Probe = SamplePlanetGround(scene, planetCenter, minUpDot, groundLayerMask, 1, probes, samples, invalidIndex);
    if (report.Probe != PlanetGroundBuildResult::Success)
    {
        report.Error = PlanetGroundRadialPrepareError::ProbeFailed;
        return report;
    }
    if (samples.Count() != 1 || (samples[0].Status != PlanetGroundSampleStatus::Candidate &&
        samples[0].Status != PlanetGroundSampleStatus::TooSteep && samples[0].Status != PlanetGroundSampleStatus::NoHit))
    {
        report.Probe = PlanetGroundBuildResult::PhysicsQueryFailed;
        report.Error = PlanetGroundRadialPrepareError::ProbeFailed;
        return report;
    }
    if (samples[0].Status != PlanetGroundSampleStatus::Candidate)
    {
        report.Error = samples[0].Status == PlanetGroundSampleStatus::TooSteep
            ? PlanetGroundRadialPrepareError::GroundTooSteep : PlanetGroundRadialPrepareError::NoGround;
        return report;
    }
    report.Capture = PreparePlanetGroundRecastBuild(scene, samples[0].Position, samples[0].Up, settings,
        margin, layerMask, maxShapeHits, isGeometryReady, request, clipTriangleMeshes);
    report.Result = report.Capture.Result;
    if (report.Result == PlanetGroundRecastPrepareResult::Failed)
    {
        report.Error = PlanetGroundRadialPrepareError::CaptureFailed;
        return report;
    }
    if (report.Result == PlanetGroundRecastPrepareResult::Ready)
    {
        for (int32 axis = 0; axis < 3; axis++)
        {
            request.DependencyBounds.Minimum.Raw[axis] = Math::Min(request.DependencyBounds.Minimum.Raw[axis], probeBounds.Minimum.Raw[axis]);
            request.DependencyBounds.Maximum.Raw[axis] = Math::Max(request.DependencyBounds.Maximum.Raw[axis], probeBounds.Maximum.Raw[axis]);
        }
    }
    return report;
}
