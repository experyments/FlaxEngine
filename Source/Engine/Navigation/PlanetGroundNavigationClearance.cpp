// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationBuilder.h"
#include "PlanetFlyingNavigationBuilder.h"
#include "PlanetNavigationPhysics.h"
#include "PlanetNavigationRegions.h"
#include "Engine/Physics/PhysicsScene.h"
#include "Engine/Threading/Threading.h"
#include <cmath>
#include <limits>

namespace
{
    bool ValidClearanceDimensions(double radius, double height, double footGap)
    {
        return std::isfinite(radius) && radius > 0.0 && std::isfinite(height) && height > 0.0 &&
            std::isfinite(footGap) && footGap >= 0.0 && std::isfinite(footGap + height);
    }

    bool GetStandingBounds(const PlanetGroundSample& sample, const Vector3& bodyUp,
        double radius, double height, double footGap, BoundingBox& bounds)
    {
        if (sample.Status != PlanetGroundSampleStatus::Candidate || sample.Position.IsNanOrInfinity() ||
            sample.Normal.IsNanOrInfinity() || !sample.Normal.IsNormalized() || sample.Up.IsNanOrInfinity() ||
            !sample.Up.IsNormalized() || bodyUp.IsNanOrInfinity() || !bodyUp.IsNormalized() ||
            !ValidClearanceDimensions(radius, height, footGap))
            return false;
        Vector3 up;
        if (!TryGetPlanetNavigationUp(Vector3::Zero, bodyUp, up))
            return false;
        const double infinity = std::numeric_limits<double>::infinity();
        const double end = footGap + height;
        const double endLow = std::nextafter(end, -infinity);
        const double endHigh = std::nextafter(end, infinity);
        if (!std::isfinite(endHigh))
            return false;
        for (int32 axis = 0; axis < 3; axis++)
        {
            const double direction = up.Raw[axis];
            const double start = direction * footGap;
            const double endMin = direction * (direction < 0.0 ? endHigh : endLow);
            const double endMax = direction * (direction < 0.0 ? endLow : endHigh);
            if (!std::isfinite(start) || !std::isfinite(endMin) || !std::isfinite(endMax))
                return false;
            const double loOffset = Math::Min(std::nextafter(start, -infinity), std::nextafter(endMin, -infinity));
            const double hiOffset = Math::Max(std::nextafter(start, infinity), std::nextafter(endMax, infinity));
            const double loBase = (double)sample.Position.Raw[axis] + loOffset;
            const double hiBase = (double)sample.Position.Raw[axis] + hiOffset;
            if (!std::isfinite(loOffset) || !std::isfinite(hiOffset) || !std::isfinite(loBase) || !std::isfinite(hiBase))
                return false;
            const double loExpanded = std::nextafter(loBase, -infinity);
            const double hiExpanded = std::nextafter(hiBase, infinity);
            if (!std::isfinite(loExpanded) || !std::isfinite(hiExpanded))
                return false;
            const double lo = std::nextafter(loExpanded - radius, -infinity);
            const double hi = std::nextafter(hiExpanded + radius, infinity);
            if (!std::isfinite(lo) || !std::isfinite(hi) || lo < (double)MIN_Real || hi > (double)MAX_Real)
                return false;
            const Real minimum = std::nextafter((Real)lo, -std::numeric_limits<Real>::infinity());
            const Real maximum = std::nextafter((Real)hi, std::numeric_limits<Real>::infinity());
            if (!std::isfinite(minimum) || !std::isfinite(maximum) || minimum >= maximum)
                return false;
            bounds.Minimum.Raw[axis] = minimum;
            bounds.Maximum.Raw[axis] = maximum;
        }
        return true;
    }

    bool GetLinkBounds(const PlanetGroundLinkClearanceRequest& request, double radius, double height,
        double footGap, BoundingBox& bounds)
    {
        BoundingBox start, end;
        if (!GetStandingBounds(request.Start, request.BodyUp, radius, height, footGap, start) ||
            !GetStandingBounds(request.End, request.BodyUp, radius, height, footGap, end))
            return false;
        for (int32 axis = 0; axis < 3; axis++)
        {
            bounds.Minimum.Raw[axis] = Math::Min(start.Minimum.Raw[axis], end.Minimum.Raw[axis]);
            bounds.Maximum.Raw[axis] = Math::Max(start.Maximum.Raw[axis], end.Maximum.Raw[axis]);
        }
        return true;
    }

    bool ValidGroundSampleStatus(PlanetGroundSampleStatus status)
    {
        return status == PlanetGroundSampleStatus::PendingGeometry || status == PlanetGroundSampleStatus::NoHit ||
            status == PlanetGroundSampleStatus::TooSteep || status == PlanetGroundSampleStatus::Candidate;
    }

    PlanetGroundClearanceResult ValidateClearanceQuery(PhysicsScene* scene, double radius, double height,
        double footGap, int32 count, int32 maxCount)
    {
        if (!IsInMainThread())
            return PlanetGroundClearanceResult::WrongThread;
        if (!scene || !scene->GetPhysicsScene() || scene->IsDuringSimulation() || scene->GetOrigin().IsNanOrInfinity())
            return PlanetGroundClearanceResult::InvalidScene;
        if (!scene->SupportsSceneQueries())
            return PlanetGroundClearanceResult::PhysicsUnavailable;
        if (!ValidClearanceDimensions(radius, height, footGap) || maxCount <= 0)
            return PlanetGroundClearanceResult::InvalidConfiguration;
        if (count > maxCount)
            return PlanetGroundClearanceResult::WorkLimitExceeded;
        return PlanetGroundClearanceResult::Success;
    }
}

bool TryGetPlanetGroundClearanceQueryBounds(const PlanetGroundSample& sample, double radius, double height,
    double footGap, const Vector3& sceneOrigin, BoundingBox& bounds)
{
    BoundingBox standing;
    if (!GetStandingBounds(sample, sample.Up, radius, height, footGap, standing))
        return false;
    return TryGetPlanetFlyingQueryBounds(standing, sceneOrigin, 0.0, bounds);
}

PlanetGroundClearanceResult CheckPlanetGroundClearance(PhysicsScene* scene, double radius, double height,
    double footGap, uint32 layerMask, int32 maxSamples, const Array<PlanetGroundClearanceRequest>& requests,
    Array<PlanetGroundClearanceStatus>& statuses, int32& invalidIndex)
{
    invalidIndex = -1;
    const auto validation = ValidateClearanceQuery(scene, radius, height, footGap, requests.Count(), maxSamples);
    if (validation != PlanetGroundClearanceResult::Success)
        return validation;

    Array<PlanetGroundClearanceStatus> result;
    for (int32 i = 0; i < requests.Count(); i++)
    {
        const auto& request = requests[i];
        const auto status = request.Sample.Status;
        if (status == PlanetGroundSampleStatus::PendingGeometry)
        {
            result.Add(PlanetGroundClearanceStatus::PendingGeometry);
            continue;
        }
        if (status == PlanetGroundSampleStatus::NoHit || status == PlanetGroundSampleStatus::TooSteep)
        {
            result.Add(PlanetGroundClearanceStatus::NotCandidate);
            continue;
        }
        BoundingBox standing;
        Vector3 center, halfExtents;
        if (!GetStandingBounds(request.Sample, request.Sample.Up, radius, height, footGap, standing) ||
            !PlanetNavigationPhysics::GetQueryBox(standing, scene->GetOrigin(), 0.0, center, halfExtents))
        {
            invalidIndex = i;
            return PlanetGroundClearanceResult::InvalidSample;
        }
        if (!request.GeometryReady)
        {
            result.Add(PlanetGroundClearanceStatus::PendingGeometry);
            continue;
        }
        result.Add(scene->CheckBox(center, halfExtents, Quaternion::Identity, layerMask, false)
            ? PlanetGroundClearanceStatus::Overlapping : PlanetGroundClearanceStatus::Clear);
    }
    statuses.Swap(result);
    return PlanetGroundClearanceResult::Success;
}

bool TryGetPlanetGroundLinkClearanceQueryBounds(const PlanetGroundLinkClearanceRequest& request,
    double radius, double height, double footGap, const Vector3& sceneOrigin, BoundingBox& bounds)
{
    BoundingBox link;
    if (!GetLinkBounds(request, radius, height, footGap, link))
        return false;
    return TryGetPlanetFlyingQueryBounds(link, sceneOrigin, 0.0, bounds);
}

PlanetGroundClearanceResult CheckPlanetGroundLinkClearance(PhysicsScene* scene, double radius, double height,
    double footGap, uint32 layerMask, int32 maxLinks, const Array<PlanetGroundLinkClearanceRequest>& requests,
    Array<PlanetGroundClearanceStatus>& statuses, int32& invalidIndex)
{
    invalidIndex = -1;
    const auto validation = ValidateClearanceQuery(scene, radius, height, footGap, requests.Count(), maxLinks);
    if (validation != PlanetGroundClearanceResult::Success)
        return validation;

    Array<PlanetGroundClearanceStatus> result;
    for (int32 i = 0; i < requests.Count(); i++)
    {
        const auto& request = requests[i];
        const auto start = request.Start.Status;
        const auto end = request.End.Status;
        if (!ValidGroundSampleStatus(start) || !ValidGroundSampleStatus(end))
        {
            invalidIndex = i;
            return PlanetGroundClearanceResult::InvalidSample;
        }
        if (start == PlanetGroundSampleStatus::PendingGeometry || end == PlanetGroundSampleStatus::PendingGeometry)
        {
            result.Add(PlanetGroundClearanceStatus::PendingGeometry);
            continue;
        }
        if (start != PlanetGroundSampleStatus::Candidate || end != PlanetGroundSampleStatus::Candidate)
        {
            result.Add(PlanetGroundClearanceStatus::NotCandidate);
            continue;
        }
        BoundingBox link;
        Vector3 center, halfExtents;
        if (!GetLinkBounds(request, radius, height, footGap, link) ||
            !PlanetNavigationPhysics::GetQueryBox(link, scene->GetOrigin(), 0.0, center, halfExtents))
        {
            invalidIndex = i;
            return PlanetGroundClearanceResult::InvalidSample;
        }
        if (!request.GeometryReady)
        {
            result.Add(PlanetGroundClearanceStatus::PendingGeometry);
            continue;
        }
        result.Add(scene->CheckBox(center, halfExtents, Quaternion::Identity, layerMask, false)
            ? PlanetGroundClearanceStatus::Overlapping : PlanetGroundClearanceStatus::Clear);
    }
    statuses.Swap(result);
    return PlanetGroundClearanceResult::Success;
}
