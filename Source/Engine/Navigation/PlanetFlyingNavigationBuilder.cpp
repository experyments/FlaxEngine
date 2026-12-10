// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetFlyingNavigationBuilder.h"
#include "PlanetNavigationPhysics.h"
#include "PlanetNavigationRegions.h"
#include "Engine/Core/Collections/HashSet.h"
#include "Engine/Physics/PhysicsScene.h"
#include "Engine/Threading/Threading.h"
#include <cmath>
#include <limits>

bool TryGetPlanetFlyingQueryBounds(const BoundingBox& cellBounds, const Vector3& sceneOrigin,
    double clearance, BoundingBox& result)
{
    if (cellBounds.Minimum.IsNanOrInfinity() || cellBounds.Maximum.IsNanOrInfinity() ||
        sceneOrigin.IsNanOrInfinity() || !std::isfinite(clearance) || clearance < 0.0 ||
        cellBounds.Minimum.X >= cellBounds.Maximum.X || cellBounds.Minimum.Y >= cellBounds.Maximum.Y ||
        cellBounds.Minimum.Z >= cellBounds.Maximum.Z)
        return false;
    Vector3 center, halfExtents;
    if (!PlanetNavigationPhysics::GetQueryBox(cellBounds, sceneOrigin, clearance, center, halfExtents))
        return false;
    const Vector3 localCenter = center - sceneOrigin;
    BoundingBox bounds;
    for (int32 axis = 0; axis < 3; axis++)
    {
        const double local = (float)localCenter.Raw[axis];
        const double half = (float)halfExtents.Raw[axis];
        const float localMin = std::nextafter((float)(local - half), -std::numeric_limits<float>::infinity());
        const float localMax = std::nextafter((float)(local + half), std::numeric_limits<float>::infinity());
        const double minimum = (double)sceneOrigin.Raw[axis] + (double)localMin;
        const double maximum = (double)sceneOrigin.Raw[axis] + (double)localMax;
        if (!std::isfinite(minimum) || !std::isfinite(maximum))
        {
            bounds.Minimum.Raw[axis] = MIN_Real;
            bounds.Maximum.Raw[axis] = MAX_Real;
            continue;
        }
        const Real lo = (Real)Math::Max((double)MIN_Real, Math::Min((double)MAX_Real, minimum));
        const Real hi = (Real)Math::Max((double)MIN_Real, Math::Min((double)MAX_Real, maximum));
        const Real expandedLo = std::nextafter(lo, -std::numeric_limits<Real>::infinity());
        const Real expandedHi = std::nextafter(hi, std::numeric_limits<Real>::infinity());
        bounds.Minimum.Raw[axis] = std::isfinite(expandedLo) ? expandedLo : (Real)MIN_Real;
        bounds.Maximum.Raw[axis] = std::isfinite(expandedHi) ? expandedHi : (Real)MAX_Real;
    }
    result = bounds;
    return true;
}

PlanetFlyingBuildResult ClassifyPlanetFlyingCells(
    PhysicsScene* scene, const Vector3& gridOrigin, double cellSize, double clearance, uint32 layerMask,
    const Array<PlanetFlyingCellRequest>& requests, Array<PlanetFlyingCell>& output, int32& invalidIndex)
{
    invalidIndex = -1;
    if (!IsInMainThread())
        return PlanetFlyingBuildResult::WrongThread;
    if (!scene || !scene->GetPhysicsScene() || scene->IsDuringSimulation() || scene->GetOrigin().IsNanOrInfinity())
        return PlanetFlyingBuildResult::InvalidScene;
    if (!scene->SupportsSceneQueries())
        return PlanetFlyingBuildResult::PhysicsUnavailable;
    if (gridOrigin.IsNanOrInfinity() || !std::isfinite(cellSize) || cellSize <= 0.0)
        return PlanetFlyingBuildResult::InvalidGrid;
    if (!std::isfinite(clearance) || clearance < 0.0)
        return PlanetFlyingBuildResult::InvalidClearance;

    HashSet<Int3> seen;
    Array<PlanetFlyingCell> classified;
    for (int32 i = 0; i < requests.Count(); i++)
    {
        const auto& request = requests[i];
        if (!seen.Add(request.Coordinate))
        {
            invalidIndex = i;
            return PlanetFlyingBuildResult::DuplicateCell;
        }
        BoundingBox bounds;
        Vector3 center, halfExtents;
        if (!TryGetPlanetNavigationCellBounds(gridOrigin, cellSize, request.Coordinate, bounds) ||
            !PlanetNavigationPhysics::GetQueryBox(bounds, scene->GetOrigin(), clearance, center, halfExtents))
        {
            invalidIndex = i;
            return PlanetFlyingBuildResult::InvalidCell;
        }
        if (!request.GeometryReady)
            continue;
        auto& cell = classified.AddOne();
        cell.Coordinate = request.Coordinate;
        cell.State = scene->CheckBox(center, halfExtents, Quaternion::Identity, layerMask, false)
            ? PlanetFlyingCellState::Blocked : PlanetFlyingCellState::Clear;
    }
    output.Swap(classified);
    return PlanetFlyingBuildResult::Success;
}
