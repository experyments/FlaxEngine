// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetGroundNavigationRecastRoute.h"
#include "Engine/Core/Collections/Dictionary.h"

struct PlanetGroundRecastIndexedPortal
{
    int32 FromPatch = -1;
    int32 ToPatch = -1;
    Vector3 From = Vector3::Zero;
    Vector3 To = Vector3::Zero;
    double Distance = 0.0;
    bool Bidirectional = false;
};

struct PlanetGroundRecastRouteIndex
{
    Dictionary<Int3, int32> PatchIndices;
    Array<PlanetGroundRecastIndexedPortal> Portals;
    Array<Array<int32>> PatchEndpoints;
    PlanetGroundRecastRouteResult SnapshotResult = PlanetGroundRecastRouteResult::Success;
    PlanetGroundRecastRouteResult PortalResult = PlanetGroundRecastRouteResult::Success;
};

void BuildPlanetGroundRecastRouteIndex(const PlanetGroundRecastStreamSnapshot& snapshot,
    const Array<PlanetGroundRecastPortal>& portals, const std::atomic<bool>* cancelled,
    PlanetGroundRecastRouteIndex& index);

PlanetGroundRecastRouteResult FindPlanetGroundRecastIndexedRoute(const PlanetGroundRecastStreamSnapshot& snapshot,
    const PlanetGroundRecastRouteIndex& index, const Int3& startPatch, const Vector3& start,
    const Int3& goalPatch, const Vector3& goal, const PlanetGroundRecastRouteBudget& budget,
    Array<Vector3>& points, const std::atomic<bool>* cancelled);
