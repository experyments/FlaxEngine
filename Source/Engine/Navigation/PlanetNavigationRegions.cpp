// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetNavigationRegions.h"
#include "Engine/Core/Collections/HashSet.h"
#include <cmath>

namespace
{
    bool IsValidBounds(const BoundingBox& bounds)
    {
        return !bounds.Minimum.IsNanOrInfinity() && !bounds.Maximum.IsNanOrInfinity() &&
            bounds.Minimum.X <= bounds.Maximum.X && bounds.Minimum.Y <= bounds.Maximum.Y &&
            bounds.Minimum.Z <= bounds.Maximum.Z;
    }

    bool IntersectsSphere(const BoundingBox& bounds, const Vector3& center, double radius)
    {
        double distanceSquared = 0.0;
        for (int32 axis = 0; axis < 3; axis++)
        {
            const double value = center.Raw[axis];
            const double minimum = bounds.Minimum.Raw[axis];
            const double maximum = bounds.Maximum.Raw[axis];
            const double distance = value < minimum ? minimum - value : (value > maximum ? value - maximum : 0.0);
            const double scaledDistance = std::isfinite(distance) ? distance / radius :
                (value < minimum ? minimum / radius - value / radius : value / radius - maximum / radius);
            distanceSquared += scaledDistance * scaledDistance;
        }
        return distanceSquared <= 1.0;
    }

    bool GetCellAxisBounds(Real origin, double cellSize, int32 coordinate, Real& minimum, Real& maximum)
    {
        const double lo = (double)origin + (double)coordinate * cellSize;
        const double hi = (double)origin + ((double)coordinate + 1.0) * cellSize;
        if (!std::isfinite(lo) || !std::isfinite(hi) || lo < (double)MIN_Real || hi > (double)MAX_Real)
            return false;
        minimum = (Real)lo;
        maximum = (Real)hi;
        return minimum < maximum;
    }

    bool GetCellBounds(const Vector3& origin, double cellSize, const Int3& coordinate, BoundingBox& bounds)
    {
        for (int32 axis = 0; axis < 3; axis++)
        {
            if (!GetCellAxisBounds(origin.Raw[axis], cellSize, coordinate.Raw[axis],
                bounds.Minimum.Raw[axis], bounds.Maximum.Raw[axis]))
                return false;
        }
        return true;
    }
}

bool TryGetPlanetNavigationCellBounds(const Vector3& origin, double cellSize, const Int3& coordinate, BoundingBox& bounds)
{
    if (origin.IsNanOrInfinity() || !std::isfinite(cellSize) || cellSize <= 0.0)
        return false;
    BoundingBox result;
    if (!GetCellBounds(origin, cellSize, coordinate, result))
        return false;
    bounds = result;
    return true;
}

bool TryGetPlanetNavigationCellAtPosition(const Vector3& origin, double cellSize, const Vector3& position, Int3& coordinate)
{
    if (origin.IsNanOrInfinity() || position.IsNanOrInfinity() || !std::isfinite(cellSize) || cellSize <= 0.0)
        return false;
    Int3 result;
    for (int32 axis = 0; axis < 3; axis++)
    {
        const double estimate = std::floor(((double)position.Raw[axis] - (double)origin.Raw[axis]) / cellSize);
        if (!std::isfinite(estimate) || estimate < (double)MIN_int32 - 1.0 || estimate > (double)MAX_int32 + 1.0)
            return false;
        int64 index = (int64)estimate;
        if (index < MIN_int32)
            index = MIN_int32;
        else if (index > MAX_int32)
            index = MAX_int32;
        Real minimum, maximum;
        if (!GetCellAxisBounds(origin.Raw[axis], cellSize, (int32)index, minimum, maximum))
            return false;
        if (position.Raw[axis] < minimum)
            index--;
        else if (position.Raw[axis] >= maximum)
            index++;
        if (index < MIN_int32 || index > MAX_int32 ||
            !GetCellAxisBounds(origin.Raw[axis], cellSize, (int32)index, minimum, maximum) ||
            position.Raw[axis] < minimum || position.Raw[axis] >= maximum)
            return false;
        result.Raw[axis] = (int32)index;
    }
    coordinate = result;
    return true;
}

bool TryGetPlanetNavigationCellCenter(const Vector3& origin, double cellSize, const Int3& coordinate, Vector3& center)
{
    BoundingBox bounds;
    if (!TryGetPlanetNavigationCellBounds(origin, cellSize, coordinate, bounds))
        return false;
    Vector3 result;
    for (int32 axis = 0; axis < 3; axis++)
    {
        const double midpoint = (double)bounds.Minimum.Raw[axis] * 0.5 + (double)bounds.Maximum.Raw[axis] * 0.5;
        result.Raw[axis] = (Real)midpoint;
        if (result.Raw[axis] <= bounds.Minimum.Raw[axis] || result.Raw[axis] >= bounds.Maximum.Raw[axis])
            return false;
    }
    Int3 mapped;
    if (!TryGetPlanetNavigationCellAtPosition(origin, cellSize, result, mapped) || mapped != coordinate)
        return false;
    center = result;
    return true;
}

PlanetNavigationRegionResult PlanPlanetNavigationRegions(
    const Array<PlanetNavigationInvokerSnapshot>& invokers, const Array<PlanetNavigationRegion>& regions,
    Array<PlanetNavigationRegionAction>& actions, int32& invalidIndex)
{
    for (int32 i = 0; i < invokers.Count(); i++)
    {
        const auto& invoker = invokers[i];
        if (invoker.Settings.Enabled &&
            (invoker.Position.IsNanOrInfinity() || ValidatePlanetNavigationInvoker(invoker.Settings) != PlanetNavigationInvokerCollectionResult::Success))
        {
            invalidIndex = i;
            return PlanetNavigationRegionResult::InvalidInvoker;
        }
    }
    for (int32 i = 0; i < regions.Count(); i++)
    {
        const auto& region = regions[i];
        if (!IsValidBounds(region.Bounds) ||
            (region.Type != PlanetNavigationRegionType::Ground && region.Type != PlanetNavigationRegionType::Flying))
        {
            invalidIndex = i;
            return PlanetNavigationRegionResult::InvalidRegion;
        }
    }

    Array<PlanetNavigationRegionAction> planned;
    planned.Resize(regions.Count());
    for (int32 i = 0; i < regions.Count(); i++)
    {
        const auto& region = regions[i];
        auto action = region.Existing ? PlanetNavigationRegionAction::Remove : PlanetNavigationRegionAction::Ignore;
        for (const auto& invoker : invokers)
        {
            if (!invoker.Settings.Enabled ||
                (region.Type == PlanetNavigationRegionType::Ground ? !invoker.Settings.Ground : !invoker.Settings.Flying))
                continue;
            const double radius = region.Existing ? invoker.Settings.RemovalRadius : invoker.Settings.GenerationRadius;
            if (IntersectsSphere(region.Bounds, invoker.Position, radius))
            {
                action = region.Existing ? PlanetNavigationRegionAction::Retain : PlanetNavigationRegionAction::Generate;
                break;
            }
        }
        planned[i] = action;
    }
    actions.Swap(planned);
    return PlanetNavigationRegionResult::Success;
}

PlanetNavigationCellResult CollectPlanetNavigationCells(
    const Vector3& origin, double cellSize, int32 maxWork,
    const Array<PlanetNavigationInvokerSnapshot>& invokers, const Array<PlanetNavigationCellKey>& existingCells,
    Array<PlanetNavigationCell>& cells, int32& invalidIndex)
{
    invalidIndex = -1;
    if (origin.IsNanOrInfinity() || !std::isfinite(cellSize) || cellSize <= 0.0 ||
        maxWork <= 0 || maxWork > MAX_int32 / 2)
        return PlanetNavigationCellResult::InvalidGrid;
    for (int32 i = 0; i < invokers.Count(); i++)
    {
        const auto& invoker = invokers[i];
        if (invoker.Settings.Enabled &&
            (invoker.Position.IsNanOrInfinity() || ValidatePlanetNavigationInvoker(invoker.Settings) != PlanetNavigationInvokerCollectionResult::Success))
        {
            invalidIndex = i;
            return PlanetNavigationCellResult::InvalidInvoker;
        }
    }
    if (existingCells.Count() > maxWork)
        return PlanetNavigationCellResult::WorkLimitExceeded;

    Array<PlanetNavigationCell> result;
    HashSet<PlanetNavigationCellKey> seen;
    int64 work = existingCells.Count();
    for (int32 i = 0; i < existingCells.Count(); i++)
    {
        const auto& key = existingCells[i];
        BoundingBox bounds;
        if ((key.Type != PlanetNavigationRegionType::Ground && key.Type != PlanetNavigationRegionType::Flying) ||
            !GetCellBounds(origin, cellSize, key.Coordinate, bounds) || !seen.Add(key))
        {
            invalidIndex = i;
            return PlanetNavigationCellResult::InvalidExistingCell;
        }
        auto& cell = result.AddOne();
        cell.Key = key;
        cell.Region.Bounds = bounds;
        cell.Region.Type = key.Type;
        cell.Region.Existing = true;
    }

    for (int32 i = 0; i < invokers.Count(); i++)
    {
        const auto& invoker = invokers[i];
        if (!invoker.Settings.Enabled)
            continue;
        Int3 minCell, maxCell;
        for (int32 axis = 0; axis < 3; axis++)
        {
            const double center = (double)invoker.Position.Raw[axis] - (double)origin.Raw[axis];
            const double minimum = std::floor((center - invoker.Settings.GenerationRadius) / cellSize) - 1.0;
            const double maximum = std::floor((center + invoker.Settings.GenerationRadius) / cellSize) + 1.0;
            if (!std::isfinite(minimum) || !std::isfinite(maximum) || minimum < (double)MIN_int32 || maximum > (double)MAX_int32)
            {
                invalidIndex = i;
                return PlanetNavigationCellResult::CoordinateOutOfRange;
            }
            minCell.Raw[axis] = (int32)minimum;
            maxCell.Raw[axis] = (int32)maximum;
        }

        const int64 width = (int64)maxCell.X - minCell.X + 1;
        const int64 height = (int64)maxCell.Y - minCell.Y + 1;
        const int64 depth = (int64)maxCell.Z - minCell.Z + 1;
        const int64 remaining = maxWork - work;
        if (width > remaining || height > remaining / width || depth > remaining / (width * height))
        {
            invalidIndex = i;
            return PlanetNavigationCellResult::WorkLimitExceeded;
        }
        work += width * height * depth;
        for (int64 z = minCell.Z; z <= maxCell.Z; z++)
        {
            for (int64 y = minCell.Y; y <= maxCell.Y; y++)
            {
                for (int64 x = minCell.X; x <= maxCell.X; x++)
                {
                    const Int3 coordinate((int32)x, (int32)y, (int32)z);
                    BoundingBox bounds;
                    if (!GetCellBounds(origin, cellSize, coordinate, bounds))
                    {
                        invalidIndex = i;
                        return PlanetNavigationCellResult::CoordinateOutOfRange;
                    }
                    if (!IntersectsSphere(bounds, invoker.Position, invoker.Settings.GenerationRadius))
                        continue;
                    for (int32 mode = 0; mode < 2; mode++)
                    {
                        if (mode == 0 ? !invoker.Settings.Ground : !invoker.Settings.Flying)
                            continue;
                        PlanetNavigationCellKey key;
                        key.Coordinate = coordinate;
                        key.Type = mode == 0 ? PlanetNavigationRegionType::Ground : PlanetNavigationRegionType::Flying;
                        if (seen.Add(key))
                        {
                            auto& cell = result.AddOne();
                            cell.Key = key;
                            cell.Region.Bounds = bounds;
                            cell.Region.Type = key.Type;
                        }
                    }
                }
            }
        }
    }
    cells.Swap(result);
    return PlanetNavigationCellResult::Success;
}

bool TryGetPlanetNavigationUp(const Vector3& planetCenter, const Vector3& position, Vector3& up)
{
    if (planetCenter.IsNanOrInfinity() || position.IsNanOrInfinity())
        return false;
    const double x = (double)position.X - (double)planetCenter.X;
    const double y = (double)position.Y - (double)planetCenter.Y;
    const double z = (double)position.Z - (double)planetCenter.Z;
    const double scale = Math::Max(std::abs(x), Math::Max(std::abs(y), std::abs(z)));
    if (!std::isfinite(scale) || scale == 0.0)
        return false;
    const double sx = x / scale;
    const double sy = y / scale;
    const double sz = z / scale;
    const double length = std::sqrt(sx * sx + sy * sy + sz * sz);
    up = Vector3((Real)(sx / length), (Real)(sy / length), (Real)(sz / length));
    return true;
}
