// Copyright (c) Wojciech Figat. All rights reserved.

#pragma once

#include "Engine/Core/Collections/Array.h"
#include "Engine/Core/Math/BoundingBox.h"
#include "Engine/Core/Math/Vector3.h"

class PhysicsScene;

/// <summary>One world-space ray origin and its maximum inward distance.</summary>
struct PlanetGroundProbe
{
    Vector3 Origin = Vector3::Zero;
    float MaxDistance = 0.0f;
    /// <summary>Whether the caller certifies that all relevant geometry along this ray is present.</summary>
    bool GeometryReady = false;
};

/// <summary>Orthonormal frame at the center of a ground probe patch.</summary>
struct PlanetGroundPatchFrame
{
    Vector3 Up = Vector3::Zero;
    Vector3 Right = Vector3::Zero;
    Vector3 Forward = Vector3::Zero;
};

/// <summary>Creates a deterministic gravity-relative frame from a nonzero world-space up vector.</summary>
/// <remarks>
/// The vector is normalized; it need not already be unit length. Right uses the least-aligned world
/// axis and Forward is cross(Up, Right), matching CreatePlanetGroundProbePatch. Frame is unchanged
/// when up is non-finite or zero. The caller supplies the appropriate local gravity direction and
/// must account for its variation over the patch.
/// </remarks>
FLAXENGINE_API bool TryCreatePlanetGroundPatchFrame(const Vector3& up, PlanetGroundPatchFrame& frame);

enum class PlanetGroundPatchResult : uint8
{
    Success,
    InvalidConfiguration,
    WorkLimitExceeded,
    Unrepresentable,
};

/// <summary>Creates a square grid of ray origins on a tangent plane around an anchor.</summary>
/// <remarks>
/// anchor is a world-space ray origin, not a surface point; choose it outside geometry and above the
/// surfaces to sample. sideCount must be positive and odd, spacing finite and at least the smallest
/// normal Real, and rayDistance a finite normal float that ends before the planet center. The
/// sideCount squared probes must fit maxProbes and int32. Probes are ordered by row then column;
/// index = row * sideCount + column, increasing along Forward and Right respectively. The middle
/// probe is at anchor. All probes start with GeometryReady false. The caller must certify each ray's
/// complete geometry before sampling and obey SamplePlanetGround's scene and physics constraints.
///
/// The plane is tangent at anchor and each ray points to the planet center, so spacing on the surface
/// differs from plane spacing. Frames are selected deterministically from the least-aligned world axis;
/// orientation can change between patches. This does not tile or stitch a planet, guarantee surface
/// coverage, or build traversable navigation. The caller handles overlapping patches and invalidates
/// layouts after planet or geometry changes. Safe to run on a worker with unchanged inputs and separate
/// outputs. On failure probes and frame are unchanged; precision loss or an invalid generated ray
/// reports Unrepresentable instead of returning overlapping or partial probes.
/// </remarks>
FLAXENGINE_API PlanetGroundPatchResult CreatePlanetGroundProbePatch(const Vector3& planetCenter,
    const Vector3& anchor, int32 sideCount, double spacing, float rayDistance, int32 maxProbes,
    Array<PlanetGroundProbe>& probes, PlanetGroundPatchFrame& frame);

enum class PlanetGroundSampleStatus : uint8
{
    PendingGeometry,
    NoHit,
    TooSteep,
    Candidate,
};

/// <summary>A point sample, not a walkable polygon or a guarantee of agent clearance.</summary>
struct PlanetGroundSample
{
    PlanetGroundSampleStatus Status = PlanetGroundSampleStatus::PendingGeometry;
    /// <summary>World-space hit and unit vectors, valid only for Candidate and TooSteep.</summary>
    Vector3 Position = Vector3::Zero;
    Vector3 Normal = Vector3::Zero;
    Vector3 Up = Vector3::Zero;
};

enum class PlanetGroundBuildResult : uint8
{
    Success,
    WrongThread,
    InvalidScene,
    PhysicsUnavailable,
    InvalidConfiguration,
    WorkLimitExceeded,
    InvalidProbe,
    PhysicsQueryFailed,
    InvalidHit,
};

/// <summary>Samples potential ground surfaces using rays directed toward a planet center.</summary>
/// <remarks>
/// Main thread only, outside physics simulation, with no concurrent changes to the scene or inputs.
/// maxProbes is positive and bounds the total number of inputs, including pending geometry. Rays must
/// start outside colliders, have finite normal-float lengths, and end strictly before the planet center.
/// Their scene-relative segments must fit conservatively within the physics float coordinate range.
/// minUpDot is the minimum normal dot radial up in [0,1] (cosine of maximum permitted slope). The
/// direction comes from each origin; slope is measured against radial up at the actual hit. Triggers
/// are ignored and layerMask must include every relevant obstacle and support surface.
///
/// GeometryReady must certify the entire ray, including physics floating-point rounding and streamed
/// terrain and prefab geometry. A missing or unloaded collider must not be reported as a miss. The
/// nearest hit is the only one considered: overlapping floors need separately positioned probes,
/// and an overhang can hide geometry below it. A ray beginning inside a collider is not reliable.
/// Candidate means only that the closest hit meets the slope threshold. Neither a Candidate nor a
/// NoHit proves that an agent fits, that an area is connected, or that traversal is safe. A future
/// ground builder must validate footprint, headroom, steps, edges, dynamic changes and streaming.
/// This does not build a mesh, stitch regions, schedule jobs or retain collider pointers. Results are
/// in input order, including PendingGeometry entries. On failure samples is unchanged and invalidIndex
/// identifies the failing probe when applicable; otherwise it is -1. Empty input is permitted.
/// </remarks>
FLAXENGINE_API PlanetGroundBuildResult SamplePlanetGround(
    PhysicsScene* scene, const Vector3& planetCenter, double minUpDot, uint32 layerMask, int32 maxProbes,
    const Array<PlanetGroundProbe>& probes, Array<PlanetGroundSample>& samples, int32& invalidIndex);

/// <summary>One surface sample and readiness for its standing-clearance physics query.</summary>
struct PlanetGroundClearanceRequest
{
    PlanetGroundSample Sample;
    bool GeometryReady = false;
};

enum class PlanetGroundClearanceStatus : uint8
{
    PendingGeometry,
    NotCandidate,
    Overlapping,
    Clear,
};

enum class PlanetGroundClearanceResult : uint8
{
    Success,
    WrongThread,
    InvalidScene,
    PhysicsUnavailable,
    InvalidConfiguration,
    WorkLimitExceeded,
    InvalidSample,
};

/// <summary>Gets conservative world bounds of the actual padded standing-clearance query.</summary>
/// <remarks>
/// sample must be a valid Candidate. radius and height must be finite and positive; footGap must be
/// finite and nonnegative. The cylinder starts footGap above the sample and extends height along the
/// normalized sample up vector. Its horizontal radius is radius. The axis-aligned query box encloses
/// that cylinder, including conservative physics float padding, but may be substantially larger.
/// sceneOrigin must match the physics origin used for the query. Bounds are unchanged on failure.
/// </remarks>
FLAXENGINE_API bool TryGetPlanetGroundClearanceQueryBounds(const PlanetGroundSample& sample,
    double radius, double height, double footGap, const Vector3& sceneOrigin, BoundingBox& bounds);

/// <summary>Checks an enclosing standing-clearance box for each ready candidate sample.</summary>
/// <remarks>
/// Main thread only, outside simulation, with no concurrent scene or input changes. GeometryReady
/// certifies the entire padded query bounds returned by TryGetPlanetGroundClearanceQueryBounds; it
/// must include streamed terrain and prefab colliders. Triggers are ignored and layerMask must include
/// all relevant obstacles. Results follow input order. Pending samples or candidates with unready
/// clearance geometry remain PendingGeometry; NoHit and TooSteep report NotCandidate.
///
/// Clear means only that the enclosing box has no collider overlap. The box may overlap the support
/// surface even for a physically valid agent, especially on curved or tilted terrain; Overlapping is
/// therefore conservative, not proof the agent cannot stand. A positive footGap avoids some support
/// contacts but leaves an unchecked gap. This does not certify support, that gap, slope across the
/// footprint, inaccessible solid interiors, movement between points, or dynamic changes; a Clear
/// result alone must never promote a node or link to Clear. The caller must validate these separately.
/// Physics triangle meshes represent surfaces, not reliable solid interiors. Results become stale on
/// any relevant scene, readiness, origin, planet, or agent-configuration change. maxSamples bounds all
/// requests including pending ones. On failure statuses is unchanged and invalidIndex identifies an
/// invalid sample when applicable, otherwise -1. Empty input is permitted.
/// </remarks>
FLAXENGINE_API PlanetGroundClearanceResult CheckPlanetGroundClearance(PhysicsScene* scene,
    double radius, double height, double footGap, uint32 layerMask, int32 maxSamples,
    const Array<PlanetGroundClearanceRequest>& requests, Array<PlanetGroundClearanceStatus>& statuses, int32& invalidIndex);

/// <summary>Two surface samples and one fixed body-up direction for a straight movement.</summary>
struct PlanetGroundLinkClearanceRequest
{
    PlanetGroundSample Start;
    PlanetGroundSample End;
    Vector3 BodyUp = Vector3::Zero;
    /// <summary>Whether all relevant geometry in the full padded link query box is present.</summary>
    bool GeometryReady = false;
};

/// <summary>Gets conservative bounds of a fixed-orientation straight-link clearance query.</summary>
/// <remarks>
/// Both samples must be valid Candidates and BodyUp must be a finite unit vector. The standing
/// cylinder described by radius, height and footGap translates linearly from Start.Position to
/// End.Position while retaining the normalized BodyUp direction. One world-axis-aligned box encloses
/// that entire sweep and includes physics float padding. This may be much larger than the swept body.
/// sceneOrigin must match the physics origin used by the query. Bounds
/// remain unchanged on failure. GeometryReady is not inspected by this bounds-only helper.
/// </remarks>
FLAXENGINE_API bool TryGetPlanetGroundLinkClearanceQueryBounds(const PlanetGroundLinkClearanceRequest& request,
    double radius, double height, double footGap, const Vector3& sceneOrigin, BoundingBox& bounds);

/// <summary>Checks an enclosing box for each fixed-orientation straight ground movement.</summary>
/// <remarks>
/// Main thread only, outside simulation, with no concurrent scene or input changes. GeometryReady
/// must certify the entire padded query box returned by TryGetPlanetGroundLinkClearanceQueryBounds,
/// including streamed terrain and prefab colliders. Triggers are ignored and layerMask must include
/// all relevant obstacles. Results follow input order. Unknown sample status values are invalid;
/// otherwise a pending endpoint reports PendingGeometry, and a NoHit or TooSteep endpoint reports
/// NotCandidate. A valid candidate pair with unready link geometry reports PendingGeometry.
///
/// Clear means only that the enclosing box has no reported collider overlap. The box can intersect
/// terrain or other colliders even when the real body could pass, so Overlapping is conservative.
/// Clear covers only the modeled straight translation at constant BodyUp; it does not cover rotating
/// with local gravity, curved motion, the foot gap, support, steps, ledges, inaccessible solid
/// interiors, or endpoint movements outside the sampled positions. Physics triangle meshes represent
/// surfaces, not reliable solid interiors. Neither result automatically changes graph states. The
/// caller must validate all other conditions for both directions before certifying a link and must
/// invalidate results when scene geometry, readiness, origin, planet or agent configuration changes.
/// maxLinks is positive and bounds all inputs, including pending ones. On failure statuses remains
/// unchanged and invalidIndex identifies an invalid request when applicable, otherwise -1.
/// Empty input is permitted.
/// </remarks>
FLAXENGINE_API PlanetGroundClearanceResult CheckPlanetGroundLinkClearance(PhysicsScene* scene,
    double radius, double height, double footGap, uint32 layerMask, int32 maxLinks,
    const Array<PlanetGroundLinkClearanceRequest>& requests, Array<PlanetGroundClearanceStatus>& statuses, int32& invalidIndex);
