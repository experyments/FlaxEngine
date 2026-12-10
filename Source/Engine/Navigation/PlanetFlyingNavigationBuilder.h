// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "PlanetFlyingNavigation.h"
#include "Engine/Core/Math/BoundingBox.h"

class PhysicsScene;

/// <summary>One flying grid cell to classify.</summary>
struct PlanetFlyingCellRequest
{
    Int3 Coordinate = Int3(0, 0, 0);
    /// <summary>Whether all relevant geometry is present for the clearance-expanded cell.</summary>
    bool GeometryReady = false;
};

enum class PlanetFlyingBuildResult : uint8
{
    Success,
    WrongThread,
    PhysicsUnavailable,
    InvalidScene,
    InvalidGrid,
    InvalidClearance,
    InvalidCell,
    DuplicateCell,
};

/// <summary>Computes a conservative world-space bound for the physics overlap used to classify a cell.</summary>
/// <remarks>sceneOrigin must match the physics origin used for classification. On failure result is unchanged.</remarks>
FLAXENGINE_API bool TryGetPlanetFlyingQueryBounds(const BoundingBox& cellBounds, const Vector3& sceneOrigin,
    double clearance, BoundingBox& result);

/// <summary>Classifies flying cells against colliders in one physics scene.</summary>
/// <remarks>
/// Call on the main thread outside physics simulation, with no concurrent scene or input changes.
/// Only GeometryReady requests are returned, in input order; others stay unavailable to queries.
/// The caller must certify that all geometry, including streamed terrain and prefabs, is installed
/// throughout each actual padded physics query box, obtainable with TryGetPlanetFlyingQueryBounds.
/// Physics queries cannot detect missing geometry. Collision
/// layers must include every obstacle. Triangle meshes are surfaces, not solid interiors: the caller
/// must exclude inaccessible interiors and other areas that a box overlap cannot classify reliably.
/// Dynamic obstacle movement, scene changes, or streaming invalidate affected results and paths.
/// Boxes are expanded in all axes by clearance (ship bounding-sphere radius plus safety margin),
/// conservatively blocking narrow passages. All cells in one snapshot must use the same grid and
/// clearance. Trigger colliders are ignored. This is a synchronous, per-cell physics query; the
/// caller should batch work over frames and publish only complete, current classifications. Workers
/// can subsequently query a stable PlanetFlyingNavigation snapshot. This does not schedule jobs.
/// On error output is unchanged and invalidIndex identifies an invalid or duplicate request, or -1
/// for a global error. On success invalidIndex is -1. Empty input is permitted.
/// </remarks>
FLAXENGINE_API PlanetFlyingBuildResult ClassifyPlanetFlyingCells(
    PhysicsScene* scene, const Vector3& gridOrigin, double cellSize, double clearance, uint32 layerMask,
    const Array<PlanetFlyingCellRequest>& requests, Array<PlanetFlyingCell>& output, int32& invalidIndex);
