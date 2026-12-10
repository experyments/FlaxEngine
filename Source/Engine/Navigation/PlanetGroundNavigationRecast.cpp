// Copyright (c) Wojciech Figat. All rights reserved.

#include "PlanetGroundNavigationRecast.h"
#include "PlanetFlyingNavigationBuilder.h"
#include "Engine/Core/ScopeExit.h"
#include "Engine/Threading/Threading.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
    bool IsFrameValid(const PlanetGroundPatchFrame& frame)
    {
        return !frame.Up.IsNanOrInfinity() && !frame.Right.IsNanOrInfinity() && !frame.Forward.IsNanOrInfinity() &&
            frame.Up.IsNormalized() && frame.Right.IsNormalized() && frame.Forward.IsNormalized() &&
            std::abs((double)Vector3::Dot(frame.Up, frame.Right)) < 0.0001 &&
            std::abs((double)Vector3::Dot(frame.Up, frame.Forward)) < 0.0001 &&
            std::abs((double)Vector3::Dot(frame.Right, frame.Forward)) < 0.0001 &&
            Vector3::Dot(Vector3::Cross(frame.Up, frame.Right), frame.Forward) > 0.9999;
    }
}

bool TryGetPlanetGroundRecastCaptureBounds(const Vector3& origin, const PlanetGroundPatchFrame& frame,
    const PlanetGroundRecastSettings& settings, double margin, BoundingBox& bounds)
{
    if (origin.IsNanOrInfinity() || !IsFrameValid(frame) || settings.Minimum.IsNanOrInfinity() ||
        !std::isfinite(margin) || margin < 0.0 || settings.Width <= 0 || settings.Width > 65534 ||
        settings.Depth <= 0 || settings.Depth > 65534 || settings.HeightVoxels <= 0 || settings.HeightVoxels >= 8191 ||
        !std::isfinite(settings.CellSize) || settings.CellSize < 0.0001f ||
        !std::isfinite(settings.CellHeight) || settings.CellHeight < 0.0001f)
        return false;

    const double sizes[3] = { settings.CellSize, settings.CellHeight, settings.CellSize };
    const int32 dimensions[3] = { settings.Width, settings.HeightVoxels, settings.Depth };
    double localMinimum[3], localMaximum[3];
    for (int32 axis = 0; axis < 3; axis++)
    {
        const float minimum = settings.Minimum.Raw[axis];
        const double end = (double)minimum + sizes[axis] * dimensions[axis];
        if (!std::isfinite(end) || std::abs((double)minimum) > 1.0e8 || std::abs(end) > 1.0e8)
            return false;
        const float maximum = (float)end;
        if (minimum + (float)sizes[axis] <= minimum || maximum - (float)sizes[axis] >= maximum ||
            std::abs(((double)maximum - minimum) / sizes[axis] - dimensions[axis]) > 0.01)
            return false;
        localMinimum[axis] = std::nextafter(minimum, -std::numeric_limits<float>::infinity());
        localMaximum[axis] = std::nextafter(maximum, std::numeric_limits<float>::infinity());
    }

    const double r[3] = { (double)frame.Right.X, (double)frame.Right.Y, (double)frame.Right.Z };
    const double u[3] = { (double)frame.Up.X, (double)frame.Up.Y, (double)frame.Up.Z };
    const double f[3] = { -(double)frame.Forward.X, -(double)frame.Forward.Y, -(double)frame.Forward.Z };
    double columns[3][3];
    for (int32 axis = 0; axis < 3; axis++)
    {
        const int32 a = (axis + 1) % 3, b = (axis + 2) % 3;
        columns[0][axis] = u[a] * f[b] - u[b] * f[a];
        columns[1][axis] = f[a] * r[b] - f[b] * r[a];
        columns[2][axis] = r[a] * u[b] - r[b] * u[a];
    }
    const double determinant = r[0] * columns[0][0] + r[1] * columns[0][1] + r[2] * columns[0][2];
    if (!std::isfinite(determinant) || determinant <= 0.999)
        return false;

    BoundingBox result;
    for (int32 axis = 0; axis < 3; axis++)
    {
        double low = (double)origin.Raw[axis], high = low;
        double magnitude = std::abs(low) + margin;
        for (int32 i = 0; i < 3; i++)
        {
            const double coefficient = columns[i][axis] / determinant;
            const double a = coefficient * localMinimum[i];
            const double b = coefficient * localMaximum[i];
            low += std::min(a, b);
            high += std::max(a, b);
            magnitude += std::max(std::abs(a), std::abs(b));
        }
        const double rounding = magnitude * std::numeric_limits<double>::epsilon() * 64.0;
        low -= margin + rounding;
        high += margin + rounding;
        if (!std::isfinite(low) || !std::isfinite(high) || low <= (double)MIN_Real || high >= (double)MAX_Real)
            return false;
        const Real lo = std::nextafter((Real)low, -std::numeric_limits<Real>::infinity());
        const Real hi = std::nextafter((Real)high, std::numeric_limits<Real>::infinity());
        if (!std::isfinite(lo) || !std::isfinite(hi) || lo >= hi)
            return false;
        result.Minimum.Raw[axis] = lo;
        result.Maximum.Raw[axis] = hi;
    }
    bounds = result;
    return true;
}

PlanetGroundRecastCaptureReport CapturePlanetGroundRecastGeometry(PhysicsScene* scene, const Vector3& origin,
    const PlanetGroundPatchFrame& frame, const PlanetGroundRecastSettings& settings, double margin,
    uint32 layerMask, int32 maxShapeHits, int32 maxVertices, int32 maxIndices,
    const Function<bool(const BoundingBox&)>& isGeometryReady, BoundingBox& bounds, PlanetGroundCollisionGeometry& geometry,
    bool clipTriangleMeshes)
{
    PlanetGroundRecastCaptureReport report;
    if (!IsInMainThread() || !scene || !scene->GetPhysicsScene() || scene->IsDuringSimulation())
    {
        report.Result = PlanetGroundRecastCaptureResult::CaptureFailed;
        report.Geometry.Result = PlanetGroundGeometryCaptureResult::CollectionFailed;
        report.Geometry.CollectionResult = !IsInMainThread() ? PlanetGroundGeometryCollectionResult::WrongThread : PlanetGroundGeometryCollectionResult::InvalidScene;
        return report;
    }
    BoundingBox captureBounds;
    if (!TryGetPlanetGroundRecastCaptureBounds(origin, frame, settings, margin, captureBounds))
    {
        report.Result = PlanetGroundRecastCaptureResult::InvalidBounds;
        return report;
    }
    BoundingBox queryBounds;
    if (!TryGetPlanetFlyingQueryBounds(captureBounds, scene->GetOrigin(), 0.0, queryBounds))
    {
        report.Result = PlanetGroundRecastCaptureResult::InvalidBounds;
        return report;
    }
    report.Geometry = CapturePlanetGroundCollisionGeometry(scene, captureBounds, origin, layerMask, maxShapeHits,
        maxVertices, maxIndices, isGeometryReady, geometry, clipTriangleMeshes);
    if (report.Geometry.Result != PlanetGroundGeometryCaptureResult::Success)
    {
        report.Result = PlanetGroundRecastCaptureResult::CaptureFailed;
        return report;
    }
    bounds = queryBounds;
    return report;
}

#if COMPILE_WITH_NAV_MESH_BUILDER
#include <ThirdParty/recastnavigation/Recast.h>
#include <ThirdParty/recastnavigation/DetourAlloc.h>
#include <ThirdParty/recastnavigation/DetourNavMesh.h>
#include <ThirdParty/recastnavigation/DetourNavMeshBuilder.h>
#include <ThirdParty/recastnavigation/DetourNavMeshQuery.h>
#include <ThirdParty/recastnavigation/DetourStatus.h>

namespace
{
    class GroundRecastContext : public rcContext
    {
    public:
        bool HasError = false;

    protected:
        void doLog(const rcLogCategory category, const char*, const int) override
        {
            if (category == RC_LOG_ERROR)
                HasError = true;
        }
    };

    bool IsCancelled(const std::atomic<bool>* cancelled)
    {
        return cancelled && cancelled->load(std::memory_order_relaxed);
    }

    bool ToLocal(const Vector3& offset, const PlanetGroundPatchFrame& frame, Float3& result)
    {
        const Vector3 axes[3] = { frame.Right, frame.Up, -frame.Forward };
        for (int32 axis = 0; axis < 3; axis++)
        {
            const double value = (double)offset.X * (double)axes[axis].X +
                (double)offset.Y * (double)axes[axis].Y + (double)offset.Z * (double)axes[axis].Z;
            if (!std::isfinite(value) || std::abs(value) > 1.0e8)
                return false;
            result.Raw[axis] = (float)value;
        }
        return true;
    }

    bool ToWorld(const Float3& local, const Vector3& origin, const PlanetGroundPatchFrame& frame, Vector3& result)
    {
        for (int32 axis = 0; axis < 3; axis++)
        {
            const double value = (double)origin.Raw[axis] + (double)local.X * (double)frame.Right.Raw[axis] +
                (double)local.Y * (double)frame.Up.Raw[axis] - (double)local.Z * (double)frame.Forward.Raw[axis];
            if (!std::isfinite(value) || value < (double)MIN_Real || value > (double)MAX_Real)
                return false;
            result.Raw[axis] = (Real)value;
        }
        return true;
    }

    bool ValidTriangle(const Float3& a, const Float3& b, const Float3& c)
    {
        // Recast computes its normal and its squared length in float.
        const float ax = b.X - a.X, ay = b.Y - a.Y, az = b.Z - a.Z;
        const float bx = c.X - a.X, by = c.Y - a.Y, bz = c.Z - a.Z;
        const float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
        const float lengthSquared = nx * nx + ny * ny + nz * nz;
        return std::isfinite(lengthSquared) && lengthSquared >= std::numeric_limits<float>::min();
    }
}

struct PlanetGroundRecastPatch::Data
{
    dtNavMesh* Mesh = nullptr;
    Vector3 Origin;
    PlanetGroundPatchFrame Frame;
    Float3 Minimum;
    Float3 Maximum;
    BoundingBox SearchBounds;
    bool HasSearchBounds = false;
    int32 PolygonCount = 0;

    ~Data()
    {
        dtFreeNavMesh(Mesh);
    }
};

PlanetGroundRecastBuildResult PlanetGroundRecastPatch::Build(const PlanetGroundCollisionGeometry& geometry,
    const PlanetGroundPatchFrame& frame, const PlanetGroundRecastSettings& settings, const std::atomic<bool>* cancelled)
{
    using Result = PlanetGroundRecastBuildResult;
    if (IsCancelled(cancelled))
        return Result::Cancelled;
    if (geometry.Origin.IsNanOrInfinity() || !IsFrameValid(frame) || settings.Minimum.IsNanOrInfinity() ||
        settings.Width <= 0 || settings.Width > 65534 || settings.Depth <= 0 || settings.Depth > 65534 ||
        settings.HeightVoxels <= 0 || settings.HeightVoxels >= RC_SPAN_MAX_HEIGHT ||
        !std::isfinite(settings.CellSize) || settings.CellSize < 0.0001f ||
        !std::isfinite(settings.CellHeight) || settings.CellHeight < 0.0001f ||
        !std::isfinite(settings.AgentHeight) || settings.AgentHeight <= 0 ||
        !std::isfinite(settings.AgentRadius) || settings.AgentRadius < 0 ||
        !std::isfinite(settings.MaxClimb) || settings.MaxClimb < 0 ||
        !std::isfinite(settings.MaxSlopeDegrees) || settings.MaxSlopeDegrees <= 0 || settings.MaxSlopeDegrees >= 90 ||
        settings.MaxCells <= 0 || settings.MaxVertices <= 0 || settings.MaxTriangles <= 0 ||
        settings.MaxRasterWork <= 0 || settings.MaxRasterWork > 0xffffff)
        return Result::InvalidConfiguration;

    const double heightVoxels = std::ceil((double)settings.AgentHeight / settings.CellHeight);
    const double radiusVoxels = std::ceil((double)settings.AgentRadius / settings.CellSize);
    const double climbVoxels = std::floor((double)settings.MaxClimb / settings.CellHeight);
    if (heightVoxels < 3 || heightVoxels > 255 || radiusVoxels > 127 || climbVoxels > 255)
        return Result::InvalidConfiguration;
    const int32 walkableHeight = (int32)heightVoxels;
    const int32 walkableRadius = (int32)radiusVoxels;
    const int32 walkableClimb = (int32)climbVoxels;
    const int64 cellCount = (int64)settings.Width * settings.Depth;
    if (cellCount > settings.MaxCells || cellCount > MAX_int32)
        return Result::WorkLimitExceeded;

    const float minimum[3] = { settings.Minimum.X, settings.Minimum.Y, settings.Minimum.Z };
    const float size[3] = { settings.CellSize, settings.CellHeight, settings.CellSize };
    const int32 dimensions[3] = { settings.Width, settings.HeightVoxels, settings.Depth };
    float maximum[3];
    for (int32 axis = 0; axis < 3; axis++)
    {
        const double end = (double)minimum[axis] + (double)size[axis] * dimensions[axis];
        if (!std::isfinite(end) || std::abs((double)minimum[axis]) > 1.0e8 || std::abs(end) > 1.0e8)
            return Result::InvalidConfiguration;
        maximum[axis] = (float)end;
        if (minimum[axis] + size[axis] <= minimum[axis] || maximum[axis] - size[axis] >= maximum[axis] ||
            std::abs(((double)maximum[axis] - minimum[axis]) / size[axis] - dimensions[axis]) > 0.01)
            return Result::InvalidConfiguration;
    }
    if (geometry.Indices.Count() % 3 != 0 || geometry.Vertices.Count() > MAX_int32 / 3)
        return Result::InvalidGeometry;
    const int32 triangleCount = geometry.Indices.Count() / 3;
    if (geometry.Vertices.Count() > settings.MaxVertices || triangleCount > settings.MaxTriangles)
        return Result::WorkLimitExceeded;
    if (triangleCount == 0)
        return Result::NoWalkableSurface;

    Array<Float3> vertices;
    vertices.Resize(geometry.Vertices.Count());
    for (int32 i = 0; i < vertices.Count(); i++)
    {
        if (IsCancelled(cancelled))
            return Result::Cancelled;
        const Float3& vertex = geometry.Vertices[i];
        if (vertex.IsNanOrInfinity() || !ToLocal(Vector3(vertex.X, vertex.Y, vertex.Z), frame, vertices[i]))
            return Result::InvalidGeometry;
        for (int32 axis = 0; axis < 3; axis++)
        {
            // Rasterization converts unclipped triangle bounds to signed integers.
            if (std::abs(((double)vertices[i].Raw[axis] - minimum[axis]) / size[axis]) > 1.0e8)
                return Result::InvalidGeometry;
        }
    }

    int64 rasterWork = 0;
    for (int32 i = 0; i < triangleCount; i++)
    {
        if (IsCancelled(cancelled))
            return Result::Cancelled;
        const int32 ia = geometry.Indices[i * 3], ib = geometry.Indices[i * 3 + 1], ic = geometry.Indices[i * 3 + 2];
        if (ia < 0 || ib < 0 || ic < 0 || ia >= vertices.Count() || ib >= vertices.Count() || ic >= vertices.Count())
            return Result::InvalidGeometry;
        const Float3& a = vertices[ia];
        const Float3& b = vertices[ib];
        const Float3& c = vertices[ic];
        if (!ValidTriangle(a, b, c))
            return Result::InvalidGeometry;
        float low[3], high[3];
        bool overlaps = true;
        for (int32 axis = 0; axis < 3; axis++)
        {
            low[axis] = std::min(a.Raw[axis], std::min(b.Raw[axis], c.Raw[axis]));
            high[axis] = std::max(a.Raw[axis], std::max(b.Raw[axis], c.Raw[axis]));
            overlaps = overlaps && low[axis] <= maximum[axis] && high[axis] >= minimum[axis];
        }
        if (!overlaps)
            continue;
        const int64 x0 = std::max<int64>(-1, (int64)std::floor(((double)low[0] - minimum[0]) / size[0]) - 1);
        const int64 x1 = std::min<int64>(settings.Width - 1, (int64)std::floor(((double)high[0] - minimum[0]) / size[0]) + 1);
        const int64 z0 = std::max<int64>(-1, (int64)std::floor(((double)low[2] - minimum[2]) / size[2]) - 1);
        const int64 z1 = std::min<int64>(settings.Depth - 1, (int64)std::floor(((double)high[2] - minimum[2]) / size[2]) + 1);
        rasterWork += (x1 - x0 + 1) * (z1 - z0 + 1);
        if (rasterWork > settings.MaxRasterWork)
            return Result::WorkLimitExceeded;
    }

    GroundRecastContext context;
    rcHeightfield* heightfield = rcAllocHeightfield();
    if (!heightfield)
        return Result::RecastFailed;
    SCOPE_EXIT{ rcFreeHeightField(heightfield); };
    if (!rcCreateHeightfield(&context, *heightfield, settings.Width, settings.Depth, minimum, maximum, settings.CellSize, settings.CellHeight))
        return Result::RecastFailed;

    static_assert(sizeof(Float3) == sizeof(float) * 3, "Recast requires packed vertices");
    Array<uint8> areas;
    areas.Resize(triangleCount);
    for (int32 i = 0; i < triangleCount; i++)
        areas[i] = RC_NULL_AREA;
    rcMarkWalkableTriangles(&context, settings.MaxSlopeDegrees, (const float*)vertices.Get(), vertices.Count(),
        geometry.Indices.Get(), triangleCount, areas.Get());
    for (int32 i = 0; i < triangleCount; i++)
    {
        if (IsCancelled(cancelled))
            return Result::Cancelled;
        const int32* indices = geometry.Indices.Get() + i * 3;
        if (!rcRasterizeTriangle(&context, vertices[indices[0]].Raw, vertices[indices[1]].Raw,
            vertices[indices[2]].Raw, areas[i], *heightfield, walkableClimb))
            return Result::RecastFailed;
    }
    if (IsCancelled(cancelled))
        return Result::Cancelled;
    rcFilterLowHangingWalkableObstacles(&context, walkableClimb, *heightfield);
    rcFilterLedgeSpans(&context, walkableHeight, walkableClimb, *heightfield);
    rcFilterWalkableLowHeightSpans(&context, walkableHeight, *heightfield);
    int32 walkableSpans = 0;
    for (int32 cell = 0; cell < cellCount; cell++)
    {
        int32 layers = 0;
        for (rcSpan* span = heightfield->spans[cell]; span; span = span->next)
        {
            if ((int32)span->smax + walkableHeight > settings.HeightVoxels)
                span->area = RC_NULL_AREA;
            if (span->area != RC_NULL_AREA)
            {
                if (++layers > RC_NOT_CONNECTED)
                    return Result::TooManyLayers;
                walkableSpans++;
            }
        }
    }
    if (walkableSpans == 0)
        return Result::NoWalkableSurface;
    if (IsCancelled(cancelled))
        return Result::Cancelled;
    rcCompactHeightfield* compact = rcAllocCompactHeightfield();
    if (!compact)
        return Result::RecastFailed;
    SCOPE_EXIT{ rcFreeCompactHeightfield(compact); };
    if (!rcBuildCompactHeightfield(&context, walkableHeight, walkableClimb, *heightfield, *compact) || context.HasError)
        return Result::RecastFailed;
    if (compact->spanCount == 0)
        return Result::NoWalkableSurface;
    if (IsCancelled(cancelled))
        return Result::Cancelled;
    if (!rcErodeWalkableArea(&context, walkableRadius, *compact) ||
        !rcBuildDistanceField(&context, *compact) || !rcBuildRegions(&context, *compact, 0, 0, 0) || context.HasError)
        return Result::RecastFailed;
    if (IsCancelled(cancelled))
        return Result::Cancelled;
    rcContourSet* contours = rcAllocContourSet();
    if (!contours)
        return Result::RecastFailed;
    SCOPE_EXIT{ rcFreeContourSet(contours); };
    if (!rcBuildContours(&context, *compact, 0.0f, 0, *contours) || context.HasError)
        return Result::RecastFailed;
    if (contours->nconts == 0)
        return Result::NoWalkableSurface;
    if (IsCancelled(cancelled))
        return Result::Cancelled;
    rcPolyMesh* polyMesh = rcAllocPolyMesh();
    if (!polyMesh)
        return Result::RecastFailed;
    SCOPE_EXIT{ rcFreePolyMesh(polyMesh); };
    if (!rcBuildPolyMesh(&context, *contours, DT_VERTS_PER_POLYGON, *polyMesh) || context.HasError)
        return Result::RecastFailed;
    if (polyMesh->npolys == 0)
        return Result::NoWalkableSurface;
    for (int32 i = 0; i < polyMesh->npolys; i++)
        polyMesh->flags[i] = 1;
    if (IsCancelled(cancelled))
        return Result::Cancelled;
    rcPolyMeshDetail* detail = rcAllocPolyMeshDetail();
    if (!detail)
        return Result::RecastFailed;
    SCOPE_EXIT{ rcFreePolyMeshDetail(detail); };
    if (!rcBuildPolyMeshDetail(&context, *polyMesh, *compact, 0.0f, 0.0f, *detail) || context.HasError)
        return Result::RecastFailed;
    if (IsCancelled(cancelled))
        return Result::Cancelled;

    // Detour quantizes all BV-tree axes in cell-size units into 16 bits.
    for (int32 axis = 0; axis < 3; axis++)
    {
        const double extent = ((double)polyMesh->bmax[axis] - polyMesh->bmin[axis]) / settings.CellSize;
        if (!std::isfinite(extent) || extent <= 0.0 || extent > 65530.0)
            return Result::WorkLimitExceeded;
    }
    for (int32 i = 0; i < detail->nverts; i++)
    {
        for (int32 axis = 0; axis < 3; axis++)
        {
            const double coordinate = ((double)detail->verts[i * 3 + axis] - polyMesh->bmin[axis]) / settings.CellSize;
            if (!std::isfinite(coordinate) || std::abs(coordinate) > 65530.0)
                return Result::WorkLimitExceeded;
        }
    }
    const int64 dataSizeBound = sizeof(dtMeshHeader) + 128 + (int64)polyMesh->nverts * 3 * sizeof(float) +
        (int64)polyMesh->npolys * (sizeof(dtPoly) + 18 * sizeof(dtLink) + sizeof(dtPolyDetail) + 2 * sizeof(dtBVNode)) +
        (int64)detail->nverts * 3 * sizeof(float) + (int64)detail->ntris * 4;
    if (dataSizeBound > MAX_int32)
        return Result::WorkLimitExceeded;

    dtNavMeshCreateParams params = {};
    params.verts = polyMesh->verts;
    params.vertCount = polyMesh->nverts;
    params.polys = polyMesh->polys;
    params.polyFlags = polyMesh->flags;
    params.polyAreas = polyMesh->areas;
    params.polyCount = polyMesh->npolys;
    params.nvp = polyMesh->nvp;
    params.detailMeshes = detail->meshes;
    params.detailVerts = detail->verts;
    params.detailVertsCount = detail->nverts;
    params.detailTris = detail->tris;
    params.detailTriCount = detail->ntris;
    params.walkableHeight = (float)walkableHeight * settings.CellHeight;
    params.walkableRadius = (float)walkableRadius * settings.CellSize;
    params.walkableClimb = (float)walkableClimb * settings.CellHeight;
    rcVcopy(params.bmin, polyMesh->bmin);
    rcVcopy(params.bmax, polyMesh->bmax);
    params.cs = settings.CellSize;
    params.ch = settings.CellHeight;
    params.buildBvTree = true;
    unsigned char* navData = nullptr;
    int navDataSize = 0;
    if (!dtCreateNavMeshData(&params, &navData, &navDataSize))
        return Result::DetourFailed;
    SCOPE_EXIT{ dtFree(navData); };
    if (IsCancelled(cancelled))
        return Result::Cancelled;
    auto next = std::make_shared<Data>();
    next->Mesh = dtAllocNavMesh();
    if (!next->Mesh || dtStatusFailed(next->Mesh->init(navData, navDataSize, DT_TILE_FREE_DATA)))
        return Result::DetourFailed;
    navData = nullptr;
    next->Origin = geometry.Origin;
    next->Frame = frame;
    next->Minimum = settings.Minimum;
    next->Maximum = Float3(maximum[0], maximum[1], maximum[2]);
    next->HasSearchBounds = TryGetPlanetGroundRecastCaptureBounds(geometry.Origin, frame, settings, 0.0, next->SearchBounds);
    next->PolygonCount = polyMesh->npolys;
    if (IsCancelled(cancelled))
        return Result::Cancelled;
    _data = next;
    return Result::Success;
}

bool PlanetGroundRecastPatch::TryGetSearchBounds(BoundingBox& bounds) const
{
    if (!_data || !_data->HasSearchBounds)
        return false;
    bounds = _data->SearchBounds;
    return true;
}

PlanetGroundRecastProjectionResult PlanetGroundRecastPatch::ProjectPoint(const Vector3& point,
    const Float3& nearestExtents, Vector3& projected) const
{
    using Result = PlanetGroundRecastProjectionResult;
    if (!_data)
        return Result::PatchUnavailable;
    if (point.IsNanOrInfinity() || nearestExtents.IsNanOrInfinity())
        return Result::InvalidInput;
    Float3 local;
    if (!ToLocal(point - _data->Origin, _data->Frame, local))
        return Result::OutsideBounds;
    for (int32 axis = 0; axis < 3; axis++)
    {
        if (nearestExtents.Raw[axis] <= 0 || nearestExtents.Raw[axis] > _data->Maximum.Raw[axis] - _data->Minimum.Raw[axis])
            return Result::InvalidInput;
    }
    for (int32 axis = 0; axis < 3; axis++)
    {
        if (local.Raw[axis] < _data->Minimum.Raw[axis] || local.Raw[axis] > _data->Maximum.Raw[axis])
            return Result::OutsideBounds;
    }
    dtNavMeshQuery* query = dtAllocNavMeshQuery();
    if (!query)
        return Result::QueryFailed;
    SCOPE_EXIT{ dtFreeNavMeshQuery(query); };
    if (dtStatusFailed(query->init(_data->Mesh, 4)))
        return Result::QueryFailed;
    dtQueryFilter filter;
    dtPolyRef reference = 0;
    float nearest[3];
    if (dtStatusFailed(query->findNearestPoly(local.Raw, nearestExtents.Raw, &filter, &reference, nearest)))
        return Result::QueryFailed;
    if (!reference)
        return Result::NotFound;
    Vector3 result;
    if (!ToWorld(Float3(nearest[0], nearest[1], nearest[2]), _data->Origin, _data->Frame, result))
        return Result::QueryFailed;
    projected = result;
    return Result::Success;
}

PlanetGroundRecastPathResult PlanetGroundRecastPatch::FindPath(const Vector3& start, const Vector3& goal,
    const Float3& nearestExtents, int32 maxSearchNodes, int32 maxPolygons, int32 maxPoints, Array<Vector3>& points) const
{
    using Result = PlanetGroundRecastPathResult;
    if (!_data)
        return Result::PatchUnavailable;
    if (start.IsNanOrInfinity() || goal.IsNanOrInfinity() || nearestExtents.IsNanOrInfinity() ||
        maxSearchNodes < 4 || maxSearchNodes > 65535 || maxPolygons <= 0 || maxPoints <= 0 || maxPoints > MAX_int32 / 3)
        return Result::InvalidInput;
    Float3 localStart, localGoal;
    if (!ToLocal(start - _data->Origin, _data->Frame, localStart) || !ToLocal(goal - _data->Origin, _data->Frame, localGoal))
        return Result::InvalidInput;
    for (int32 axis = 0; axis < 3; axis++)
    {
        if (nearestExtents.Raw[axis] <= 0 || nearestExtents.Raw[axis] > _data->Maximum.Raw[axis] - _data->Minimum.Raw[axis] ||
            localStart.Raw[axis] < _data->Minimum.Raw[axis] || localStart.Raw[axis] > _data->Maximum.Raw[axis] ||
            localGoal.Raw[axis] < _data->Minimum.Raw[axis] || localGoal.Raw[axis] > _data->Maximum.Raw[axis])
            return Result::InvalidInput;
    }
    dtNavMeshQuery* query = dtAllocNavMeshQuery();
    if (!query)
        return Result::QueryFailed;
    SCOPE_EXIT{ dtFreeNavMeshQuery(query); };
    if (dtStatusFailed(query->init(_data->Mesh, maxSearchNodes)))
        return Result::QueryFailed;
    dtQueryFilter filter;
    dtPolyRef startRef = 0, goalRef = 0;
    float nearestStart[3], nearestGoal[3];
    if (dtStatusFailed(query->findNearestPoly(localStart.Raw, nearestExtents.Raw, &filter, &startRef, nearestStart)))
        return Result::QueryFailed;
    if (!startRef)
        return Result::StartNotFound;
    if (dtStatusFailed(query->findNearestPoly(localGoal.Raw, nearestExtents.Raw, &filter, &goalRef, nearestGoal)))
        return Result::QueryFailed;
    if (!goalRef)
        return Result::GoalNotFound;
    Array<dtPolyRef> polygons;
    polygons.Resize(std::min(maxPolygons, _data->PolygonCount));
    int polygonCount = 0;
    dtStatus status = query->findPath(startRef, goalRef, nearestStart, nearestGoal, &filter,
        polygons.Get(), &polygonCount, polygons.Count());
    if (dtStatusDetail(status, DT_OUT_OF_NODES) || dtStatusDetail(status, DT_BUFFER_TOO_SMALL))
        return Result::BudgetExceeded;
    if (dtStatusFailed(status))
        return Result::QueryFailed;
    if (dtStatusDetail(status, DT_PARTIAL_RESULT) || polygonCount == 0 || polygons[polygonCount - 1] != goalRef)
        return Result::NoPath;
    Array<Float3> corners;
    corners.Resize(maxPoints);
    int cornerCount = 0;
    status = query->findStraightPath(nearestStart, nearestGoal, polygons.Get(), polygonCount,
        (float*)corners.Get(), nullptr, nullptr, &cornerCount, corners.Count(), DT_STRAIGHTPATH_ALL_CROSSINGS);
    if (dtStatusDetail(status, DT_BUFFER_TOO_SMALL))
        return Result::BudgetExceeded;
    if (dtStatusFailed(status) || dtStatusDetail(status, DT_PARTIAL_RESULT) || cornerCount == 0)
        return Result::QueryFailed;
    Array<Vector3> result;
    result.Resize(cornerCount);
    for (int32 i = 0; i < cornerCount; i++)
        if (!ToWorld(corners[i], _data->Origin, _data->Frame, result[i]))
            return Result::QueryFailed;
    points.Swap(result);
    return Result::Success;
}

#else

bool PlanetGroundRecastPatch::TryGetSearchBounds(BoundingBox& bounds) const
{
    return false;
}

PlanetGroundRecastProjectionResult PlanetGroundRecastPatch::ProjectPoint(const Vector3& point,
    const Float3& nearestExtents, Vector3& projected) const
{
    return PlanetGroundRecastProjectionResult::PatchUnavailable;
}

PlanetGroundRecastBuildResult PlanetGroundRecastPatch::Build(const PlanetGroundCollisionGeometry& geometry,
    const PlanetGroundPatchFrame& frame, const PlanetGroundRecastSettings& settings, const std::atomic<bool>* cancelled)
{
    return PlanetGroundRecastBuildResult::Unsupported;
}

PlanetGroundRecastPathResult PlanetGroundRecastPatch::FindPath(const Vector3& start, const Vector3& goal,
    const Float3& nearestExtents, int32 maxSearchNodes, int32 maxPolygons, int32 maxPoints, Array<Vector3>& points) const
{
    return PlanetGroundRecastPathResult::PatchUnavailable;
}

#endif
