// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationBuilder.h"
#include "PlanetNavigationRegions.h"
#include "Engine/Core/Types/Span.h"
#include "Engine/Physics/PhysicsScene.h"
#include "Engine/Threading/Threading.h"
#include <cmath>
#include <limits>

namespace
{
    bool RayEndsBeforeCenter(const Vector3& origin, const Vector3& center, float distance)
    {
        const double x = (double)origin.X - (double)center.X;
        const double y = (double)origin.Y - (double)center.Y;
        const double z = (double)origin.Z - (double)center.Z;
        const double scale = Math::Max(std::abs(x), Math::Max(std::abs(y), std::abs(z)));
        if (!std::isfinite(scale) || scale == 0.0)
            return false;
        const double sx = x / scale;
        const double sy = y / scale;
        const double sz = z / scale;
        return (double)distance / scale < std::sqrt(sx * sx + sy * sy + sz * sz);
    }

    bool RayFitsPhysicsRange(const Vector3& origin, const Vector3& sceneOrigin, float distance)
    {
        const Vector3 local = origin - sceneOrigin;
        if (local.IsNanOrInfinity())
            return false;
        for (int32 axis = 0; axis < 3; axis++)
        {
            const double value = local.Raw[axis];
            if (std::abs(value) > MAX_float || std::abs((double)(float)value) + distance >= MAX_float)
                return false;
        }
        return true;
    }

    bool CreateFrameFromNormalizedUp(const Vector3& up, PlanetGroundPatchFrame& frame)
    {
        PlanetGroundPatchFrame result;
        result.Up = up;
        const double ax = std::abs((double)up.X);
        const double ay = std::abs((double)up.Y);
        const double az = std::abs((double)up.Z);
        const Vector3 reference = ax <= ay && ax <= az ? Vector3::UnitX : (ay <= az ? Vector3::UnitY : Vector3::UnitZ);
        if (!TryGetPlanetNavigationUp(Vector3::Zero, Vector3::Cross(reference, up), result.Right) ||
            !TryGetPlanetNavigationUp(Vector3::Zero, Vector3::Cross(up, result.Right), result.Forward))
            return false;
        frame = result;
        return true;
    }
}

bool TryCreatePlanetGroundPatchFrame(const Vector3& up, PlanetGroundPatchFrame& frame)
{
    Vector3 normalizedUp;
    if (!TryGetPlanetNavigationUp(Vector3::Zero, up, normalizedUp))
        return false;
    return CreateFrameFromNormalizedUp(normalizedUp, frame);
}

PlanetGroundPatchResult CreatePlanetGroundProbePatch(const Vector3& planetCenter, const Vector3& anchor,
    int32 sideCount, double spacing, float rayDistance, int32 maxProbes,
    Array<PlanetGroundProbe>& probes, PlanetGroundPatchFrame& frame)
{
    PlanetGroundPatchFrame nextFrame;
    if (sideCount <= 0 || sideCount % 2 == 0 || maxProbes <= 0 ||
        !std::isfinite(spacing) || spacing < (double)std::numeric_limits<Real>::min() ||
        !std::isfinite(rayDistance) || rayDistance < std::numeric_limits<float>::min() ||
        !TryGetPlanetNavigationUp(planetCenter, anchor, nextFrame.Up) ||
        !RayEndsBeforeCenter(anchor, planetCenter, rayDistance))
        return PlanetGroundPatchResult::InvalidConfiguration;
    const int64 count = (int64)sideCount * sideCount;
    if (count > maxProbes || count > MAX_int32)
        return PlanetGroundPatchResult::WorkLimitExceeded;

    if (!CreateFrameFromNormalizedUp(nextFrame.Up, nextFrame))
        return PlanetGroundPatchResult::Unrepresentable;

    Array<PlanetGroundProbe> result;
    const int32 middle = sideCount / 2;
    for (int32 row = 0; row < sideCount; row++)
    {
        const double v = ((double)row - middle) * spacing;
        for (int32 column = 0; column < sideCount; column++)
        {
            const double u = ((double)column - middle) * spacing;
            Vector3 position;
            for (int32 axis = 0; axis < 3; axis++)
            {
                const double value = (double)anchor.Raw[axis] + u * (double)nextFrame.Right.Raw[axis] +
                    v * (double)nextFrame.Forward.Raw[axis];
                if (!std::isfinite(value) || value < (double)MIN_Real || value > (double)MAX_Real)
                    return PlanetGroundPatchResult::Unrepresentable;
                position.Raw[axis] = (Real)value;
            }
            const double dx = (double)position.X - (double)anchor.X;
            const double dy = (double)position.Y - (double)anchor.Y;
            const double dz = (double)position.Z - (double)anchor.Z;
            const double actualU = dx * (double)nextFrame.Right.X + dy * (double)nextFrame.Right.Y + dz * (double)nextFrame.Right.Z;
            const double actualV = dx * (double)nextFrame.Forward.X + dy * (double)nextFrame.Forward.Y + dz * (double)nextFrame.Forward.Z;
            // Less than half a spacing of projection error keeps distinct grid indices distinct.
            if (!std::isfinite(actualU) || !std::isfinite(actualV) ||
                std::abs(actualU - u) > spacing * 0.25 || std::abs(actualV - v) > spacing * 0.25 ||
                !RayEndsBeforeCenter(position, planetCenter, rayDistance))
                return PlanetGroundPatchResult::Unrepresentable;
            auto& probe = result.AddOne();
            probe.Origin = position;
            probe.MaxDistance = rayDistance;
        }
    }
    probes.Swap(result);
    frame = nextFrame;
    return PlanetGroundPatchResult::Success;
}

PlanetGroundBuildResult SamplePlanetGround(PhysicsScene* scene, const Vector3& planetCenter,
    double minUpDot, uint32 layerMask, int32 maxProbes, const Array<PlanetGroundProbe>& probes,
    Array<PlanetGroundSample>& samples, int32& invalidIndex)
{
    invalidIndex = -1;
    if (!IsInMainThread())
        return PlanetGroundBuildResult::WrongThread;
    if (!scene || !scene->GetPhysicsScene() || scene->IsDuringSimulation() || scene->GetOrigin().IsNanOrInfinity())
        return PlanetGroundBuildResult::InvalidScene;
    if (!scene->SupportsSceneQueries())
        return PlanetGroundBuildResult::PhysicsUnavailable;
    if (planetCenter.IsNanOrInfinity() || !std::isfinite(minUpDot) || minUpDot < 0.0 || minUpDot > 1.0 || maxProbes <= 0)
        return PlanetGroundBuildResult::InvalidConfiguration;
    if (probes.Count() > maxProbes)
        return PlanetGroundBuildResult::WorkLimitExceeded;

    Array<PlanetGroundSample> result;
    result.Resize(probes.Count());
    Array<PhysicsBatchRayCast> rays;
    Array<int32> indices;
    for (int32 i = 0; i < probes.Count(); i++)
    {
        const auto& probe = probes[i];
        Vector3 up;
        if (!std::isfinite(probe.MaxDistance) || probe.MaxDistance < std::numeric_limits<float>::min() ||
            !TryGetPlanetNavigationUp(planetCenter, probe.Origin, up) ||
            !RayEndsBeforeCenter(probe.Origin, planetCenter, probe.MaxDistance) ||
            !RayFitsPhysicsRange(probe.Origin, scene->GetOrigin(), probe.MaxDistance))
        {
            invalidIndex = i;
            return PlanetGroundBuildResult::InvalidProbe;
        }
        if (!probe.GeometryReady)
            continue;
        auto& ray = rays.AddOne();
        ray.Origin = probe.Origin;
        ray.Direction = -up;
        ray.MaxDistance = probe.MaxDistance;
        ray.LayerMask = layerMask;
        ray.HitTriggers = false;
        indices.Add(i);
    }

    Array<PhysicsBatchQueryResult> hits;
    hits.Resize(rays.Count());
    if (!scene->RayCastBatch(Span<const PhysicsBatchRayCast>(rays.Get(), rays.Count()),
        Span<PhysicsBatchQueryResult>(hits.Get(), hits.Count())))
        return PlanetGroundBuildResult::PhysicsQueryFailed;
    for (int32 i = 0; i < hits.Count(); i++)
    {
        const int32 index = indices[i];
        const auto& hit = hits[i];
        auto& sample = result[index];
        if (hit.Status == PhysicsBatchQueryStatus::InvalidInput)
        {
            invalidIndex = index;
            return PlanetGroundBuildResult::InvalidProbe;
        }
        if (hit.Status == PhysicsBatchQueryStatus::Miss)
        {
            sample.Status = PlanetGroundSampleStatus::NoHit;
            continue;
        }
        Vector3 normal, up;
        if (hit.Status != PhysicsBatchQueryStatus::Hit || !std::isfinite(hit.Hit.Distance) ||
            hit.Hit.Distance <= 0.0f || hit.Hit.Distance > rays[i].MaxDistance ||
            !TryGetPlanetNavigationUp(Vector3::Zero, hit.Hit.Normal, normal) ||
            !TryGetPlanetNavigationUp(planetCenter, hit.Hit.Point, up))
        {
            invalidIndex = index;
            return PlanetGroundBuildResult::InvalidHit;
        }
        sample.Position = hit.Hit.Point;
        sample.Normal = normal;
        sample.Up = up;
        sample.Status = (double)Vector3::Dot(normal, up) >= minUpDot
            ? PlanetGroundSampleStatus::Candidate : PlanetGroundSampleStatus::TooSteep;
    }
    samples.Swap(result);
    return PlanetGroundBuildResult::Success;
}
