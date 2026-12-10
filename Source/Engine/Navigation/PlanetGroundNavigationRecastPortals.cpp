// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationRecastPortals.h"
#include "Engine/Core/Collections/Dictionary.h"
#include "Engine/Threading/Threading.h"
#include <cmath>

namespace
{
    double PortalDistance(const Vector3& a, const Vector3& b)
    {
        return std::hypot(std::hypot((double)a.X - (double)b.X, (double)a.Y - (double)b.Y), (double)a.Z - (double)b.Z);
    }
}

static PlanetGroundPortalDiscoveryResult DiscoverPortals(const PlanetGroundRecastStream& stream,
    const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot, uint64 generation,
    const PlanetGroundPortalDiscoveryBudget& budget,
    const Function<PlanetGroundPortalCertification(const PlanetGroundRecastPortal&, const Vector3&, const Vector3&, double)>& certify,
    Array<PlanetGroundRecastPortal>& portals, bool projectedEndpoints, double maxSeparation)
{
    using Result = PlanetGroundPortalDiscoveryResult;
    if (!IsInMainThread())
        return Result::WrongThread;
    if (!stream.IsCurrent(snapshot, generation))
        return Result::StaleSnapshot;
    if (!certify.IsBinded() || budget.NearestExtents.IsNanOrInfinity() || budget.NearestExtents.X <= 0 ||
        budget.NearestExtents.Y <= 0 || budget.NearestExtents.Z <= 0 ||
        !std::isfinite(budget.PortalTolerance) || budget.PortalTolerance < 0 ||
        !std::isfinite(budget.SampleSpacing) || budget.SampleSpacing <= 0 || budget.MaxPatches <= 0 ||
        budget.MaxNeighborChecks <= 0 || budget.MaxSamples <= 0 || budget.MaxProjections <= 0 || budget.MaxPortals <= 0 ||
        budget.MaxPortalsPerPair <= 0 || (projectedEndpoints && (!std::isfinite(maxSeparation) || maxSeparation < 0)))
        return Result::InvalidInput;
    if (snapshot->Patches.Count() > budget.MaxPatches)
        return Result::WorkLimitExceeded;

    Dictionary<Int3, int32> indices;
    Array<BoundingBox> bounds;
    bounds.Resize(snapshot->Patches.Count());
    for (int32 i = 0; i < snapshot->Patches.Count(); i++)
    {
        const auto& patch = snapshot->Patches[i];
        if (indices.ContainsKey(patch.Coordinate))
            return Result::InvalidInput;
        if (!patch.Patch.TryGetSearchBounds(bounds[i]))
            return Result::PatchUnavailable;
        indices.Add(patch.Coordinate, i);
    }

    int64 checks = 0, samples = 0, projections = 0;
    Array<PlanetGroundRecastPortal> result;
    for (int32 i = 0; i < snapshot->Patches.Count(); i++)
    {
        const auto& first = snapshot->Patches[i];
        for (int32 dx = -1; dx <= 1; dx++)
        for (int32 dy = -1; dy <= 1; dy++)
        for (int32 dz = -1; dz <= 1; dz++)
        {
            if (dx == 0 && dy == 0 && dz == 0)
                continue;
            if (checks == budget.MaxNeighborChecks)
                return Result::WorkLimitExceeded;
            checks++;
            const int64 x = (int64)first.Coordinate.X + dx;
            const int64 y = (int64)first.Coordinate.Y + dy;
            const int64 z = (int64)first.Coordinate.Z + dz;
            if (x < MIN_int32 || x > MAX_int32 || y < MIN_int32 || y > MAX_int32 || z < MIN_int32 || z > MAX_int32)
                continue;
            int32 j;
            if (!indices.TryGet(Int3((int32)x, (int32)y, (int32)z), j) || j <= i)
                continue;
            const auto& second = snapshot->Patches[j];
            double low[3], span[3];
            int64 divisions[3];
            bool overlaps = true;
            for (int32 axis = 0; axis < 3; axis++)
            {
                low[axis] = Math::Max((double)bounds[i].Minimum.Raw[axis], (double)bounds[j].Minimum.Raw[axis]);
                const double high = Math::Min((double)bounds[i].Maximum.Raw[axis], (double)bounds[j].Maximum.Raw[axis]);
                if (low[axis] > high)
                {
                    overlaps = false;
                    break;
                }
                span[axis] = high - low[axis];
            }
            if (!overlaps)
                continue;
            for (int32 axis = 0; axis < 3; axis++)
            {
                const double count = std::ceil(span[axis] / budget.SampleSpacing);
                if (!std::isfinite(count) || count >= (double)MAX_int64 || count > (double)budget.MaxSamples)
                    return Result::WorkLimitExceeded;
                divisions[axis] = count < 1.0 ? 1 : (int64)count;
            }
            const int64 remaining = budget.MaxSamples - samples;
            if (divisions[0] > remaining / divisions[1] || divisions[0] * divisions[1] > remaining / divisions[2])
                return Result::WorkLimitExceeded;
            int32 accepted = 0;
            for (int64 a = 0; a < divisions[0] && accepted < budget.MaxPortalsPerPair; a++)
            for (int64 b = 0; b < divisions[1] && accepted < budget.MaxPortalsPerPair; b++)
            for (int64 c = 0; c < divisions[2] && accepted < budget.MaxPortalsPerPair; c++)
            {
                const int64 cell[3] = { a, b, c };
                Vector3 point;
                for (int32 axis = 0; axis < 3; axis++)
                    point.Raw[axis] = (Real)(low[axis] + span[axis] * ((double)cell[axis] + 0.5) / (double)divisions[axis]);
                if (point.IsNanOrInfinity())
                    return Result::QueryFailed;
                samples++;
                Vector3 firstProjection, secondProjection;
                if (projections == budget.MaxProjections)
                    return Result::WorkLimitExceeded;
                projections++;
                const auto firstResult = first.Patch.ProjectPoint(point, budget.NearestExtents, firstProjection);
                if (firstResult == PlanetGroundRecastProjectionResult::OutsideBounds || firstResult == PlanetGroundRecastProjectionResult::NotFound)
                    continue;
                if (firstResult == PlanetGroundRecastProjectionResult::InvalidInput)
                    return Result::InvalidInput;
                if (firstResult != PlanetGroundRecastProjectionResult::Success)
                    return Result::QueryFailed;
                if (projections == budget.MaxProjections)
                    return Result::WorkLimitExceeded;
                projections++;
                const auto secondResult = second.Patch.ProjectPoint(projectedEndpoints ? firstProjection : point,
                    budget.NearestExtents, secondProjection);
                if (secondResult == PlanetGroundRecastProjectionResult::OutsideBounds || secondResult == PlanetGroundRecastProjectionResult::NotFound)
                    continue;
                if (secondResult == PlanetGroundRecastProjectionResult::InvalidInput)
                    return Result::InvalidInput;
                if (secondResult != PlanetGroundRecastProjectionResult::Success)
                    return Result::QueryFailed;
                if (!projectedEndpoints && (PortalDistance(point, firstProjection) > budget.PortalTolerance ||
                    PortalDistance(point, secondProjection) > budget.PortalTolerance))
                    continue;
                if (projectedEndpoints && PortalDistance(firstProjection, secondProjection) > maxSeparation)
                    continue;
                PlanetGroundRecastPortal portal;
                portal.FromPatch = first.Coordinate;
                portal.ToPatch = second.Coordinate;
                portal.From = projectedEndpoints ? firstProjection : point;
                portal.To = projectedEndpoints ? secondProjection : point;
                const auto certification = certify(portal, firstProjection, secondProjection, budget.PortalTolerance);
                if (certification == PlanetGroundPortalCertification::Pending)
                    return Result::Pending;
                if (certification == PlanetGroundPortalCertification::Reject)
                    continue;
                if (certification != PlanetGroundPortalCertification::Forward && certification != PlanetGroundPortalCertification::Reverse &&
                    certification != PlanetGroundPortalCertification::Bidirectional)
                    return Result::InvalidInput;
                if (result.Count() == budget.MaxPortals)
                    return Result::WorkLimitExceeded;
                if (certification == PlanetGroundPortalCertification::Reverse)
                {
                    portal.FromPatch = second.Coordinate;
                    portal.ToPatch = first.Coordinate;
                    const Vector3 oldFrom = portal.From;
                    portal.From = portal.To;
                    portal.To = oldFrom;
                }
                portal.Bidirectional = certification == PlanetGroundPortalCertification::Bidirectional;
                result.Add(portal);
                accepted++;
            }
        }
    }
    if (!stream.IsCurrent(snapshot, generation))
        return Result::StaleSnapshot;
    portals.Swap(result);
    return Result::Success;
}

PlanetGroundPortalDiscoveryResult DiscoverPlanetGroundRecastPortals(const PlanetGroundRecastStream& stream,
    const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot, uint64 generation,
    const PlanetGroundPortalDiscoveryBudget& budget,
    const Function<PlanetGroundPortalCertification(const PlanetGroundRecastPortal&, const Vector3&, const Vector3&, double)>& certify,
    Array<PlanetGroundRecastPortal>& portals)
{
    return DiscoverPortals(stream, snapshot, generation, budget, certify, portals, false, 0.0);
}

PlanetGroundPortalDiscoveryResult DiscoverPlanetGroundRecastApproximatePortals(const PlanetGroundRecastStream& stream,
    const std::shared_ptr<const PlanetGroundRecastStreamSnapshot>& snapshot, uint64 generation,
    const PlanetGroundPortalDiscoveryBudget& budget, double maxProjectionSeparation,
    Array<PlanetGroundRecastPortal>& portals)
{
    const Function<PlanetGroundPortalCertification(const PlanetGroundRecastPortal&, const Vector3&, const Vector3&, double)> accept =
        [](const PlanetGroundRecastPortal&, const Vector3&, const Vector3&, double)
        {
            return PlanetGroundPortalCertification::Bidirectional;
        };
    return DiscoverPortals(stream, snapshot, generation, budget, accept, portals, true, maxProjectionSeparation);
}
