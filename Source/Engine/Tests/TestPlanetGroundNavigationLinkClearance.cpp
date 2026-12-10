// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Navigation/PlanetGroundNavigation.h"
#include "Engine/Physics/Physics.h"
#include "Engine/Physics/PhysicsBackend.h"
#include "Engine/Physics/PhysicsScene.h"
#include "Engine/Threading/JobSystem.h"
#include <ThirdParty/catch2/catch.hpp>
#include <limits>

namespace
{
    PlanetGroundSample LinkClearanceSample(const Vector3& point, const Vector3& up)
    {
        PlanetGroundSample sample;
        sample.Status = PlanetGroundSampleStatus::Candidate;
        sample.Position = point;
        sample.Up = up;
        sample.Normal = up;
        return sample;
    }

    PlanetGroundLinkClearanceRequest MakeLinkClearanceRequest()
    {
        PlanetGroundLinkClearanceRequest request;
        request.Start = LinkClearanceSample(Vector3(110, -3, 0), Vector3::UnitX);
        request.End = LinkClearanceSample(Vector3(110, 3, 0), Vector3::UnitX);
        request.BodyUp = Vector3::UnitX;
        request.GeometryReady = true;
        return request;
    }
}

TEST_CASE("Planet ground link clearance query bounds")
{
    auto request = MakeLinkClearanceRequest();
    BoundingBox bounds;
    REQUIRE(TryGetPlanetGroundLinkClearanceQueryBounds(request, 0.5, 2.0, 2.0, Vector3(50, 0, 0), bounds));
    CHECK(bounds.Minimum.X < 111.5);
    CHECK(bounds.Maximum.X > 114.5);
    CHECK(bounds.Minimum.Y < -3.5);
    CHECK(bounds.Maximum.Y > 3.5);
    CHECK(bounds.Minimum.Z < -0.5);
    CHECK(bounds.Maximum.Z > 0.5);
    const BoundingBox previous = bounds;
    request.BodyUp = Vector3::Zero;
    CHECK_FALSE(TryGetPlanetGroundLinkClearanceQueryBounds(request, 0.5, 2.0, 2.0, Vector3::Zero, bounds));
    request = MakeLinkClearanceRequest();
    request.End.Status = PlanetGroundSampleStatus::NoHit;
    CHECK_FALSE(TryGetPlanetGroundLinkClearanceQueryBounds(request, 0.5, 2.0, 2.0, Vector3::Zero, bounds));
    request = MakeLinkClearanceRequest();
    request.Start.Position.X = MAX_Real;
    CHECK_FALSE(TryGetPlanetGroundLinkClearanceQueryBounds(request, 0.5, 2.0, 2.0, Vector3::Zero, bounds));
    CHECK(bounds.Minimum == previous.Minimum);
    CHECK(bounds.Maximum == previous.Maximum);

    request.Start = LinkClearanceSample(Vector3(-3, -110, 0), -Vector3::UnitY);
    request.End = LinkClearanceSample(Vector3(3, -110, 0), -Vector3::UnitY);
    request.BodyUp = -Vector3::UnitY;
    REQUIRE(TryGetPlanetGroundLinkClearanceQueryBounds(request, 0.5, 2.0, 2.0, Vector3::Zero, bounds));
    CHECK(bounds.Minimum.X < -3.5);
    CHECK(bounds.Maximum.X > 3.5);
    CHECK(bounds.Minimum.Y < -114.5);
    CHECK(bounds.Maximum.Y > -111.5);

    request.Start = LinkClearanceSample(Vector3(10, 20, 0), Vector3::UnitY);
    request.End = LinkClearanceSample(Vector3(12, 23, 0), Vector3::UnitY);
    request.BodyUp = Vector3((Real)0.6, (Real)0.8, 0);
    REQUIRE(TryGetPlanetGroundLinkClearanceQueryBounds(request, 0.5, 2.0, 2.0, Vector3::Zero, bounds));
    CHECK(bounds.Minimum.X < 10.71);
    CHECK(bounds.Maximum.X > 14.89);
    CHECK(bounds.Minimum.Y < 21.11);
    CHECK(bounds.Maximum.Y > 26.69);
    const BoundingBox oblique = bounds;
    auto start = request.Start;
    request.Start = request.End;
    request.End = start;
    REQUIRE(TryGetPlanetGroundLinkClearanceQueryBounds(request, 0.5, 2.0, 2.0, Vector3::Zero, bounds));
    CHECK(bounds.Minimum == oblique.Minimum);
    CHECK(bounds.Maximum == oblique.Maximum);
    CHECK_FALSE(TryGetPlanetGroundLinkClearanceQueryBounds(request, 0.5, 2.0, 2.0,
        Vector3(std::numeric_limits<Real>::quiet_NaN(), 0, 0), bounds));
    CHECK(bounds.Minimum == oblique.Minimum);
    CHECK(bounds.Maximum == oblique.Maximum);
}

TEST_CASE("Planet ground link clearance detects intermediate obstacles")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("PlanetGroundLinkClearanceTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    Array<PlanetGroundLinkClearanceRequest> requests;
    requests.Add(MakeLinkClearanceRequest());
    Array<PlanetGroundClearanceStatus> statuses;
    int32 invalidIndex = -1;
    if (!scene->SupportsSceneQueries())
    {
        CHECK(CheckPlanetGroundLinkClearance(scene, 0.5, 2.0, 2.0, 2, 1, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::PhysicsUnavailable);
        return;
    }
    scene->SetOrigin(Vector3(50, 0, 0));
    void* obstacle = PhysicsBackend::CreateRigidStaticActor(nullptr, Vector3(113, 0, 0), Quaternion::Identity, scene->GetPhysicsScene());
    REQUIRE(obstacle);
    SCOPE_EXIT { PhysicsBackend::DestroyActor(obstacle); PhysicsBackend::FlushRequests(); };
    float halfExtents[3] = { 0.25f, 0.25f, 0.25f };
    CollisionShape geometry;
    geometry.SetBox(halfExtents);
    JsonAsset* material = nullptr;
    void* shape = PhysicsBackend::CreateShape(nullptr, geometry, Span<JsonAsset*>(&material, 1), true, false);
    REQUIRE(shape);
    SCOPE_EXIT { PhysicsBackend::DestroyShape(shape); };
    PhysicsBackend::SetShapeFilterMask(shape, 2, MAX_uint32);
    PhysicsBackend::AttachShape(shape, obstacle);
    PhysicsBackend::AddSceneActor(scene->GetPhysicsScene(), obstacle);
    SCOPE_EXIT { PhysicsBackend::RemoveSceneActor(scene->GetPhysicsScene(), obstacle, true); };

    Array<PlanetGroundClearanceRequest> endpoints;
    PlanetGroundClearanceRequest endpoint;
    endpoint.Sample = requests[0].Start;
    endpoint.GeometryReady = true;
    endpoints.Add(endpoint);
    endpoint.Sample = requests[0].End;
    endpoints.Add(endpoint);
    REQUIRE(CheckPlanetGroundClearance(scene, 0.5, 2.0, 2.0, 2, 2, endpoints, statuses, invalidIndex) == PlanetGroundClearanceResult::Success);
    REQUIRE(statuses.Count() == 2);
    CHECK(statuses[0] == PlanetGroundClearanceStatus::Clear);
    CHECK(statuses[1] == PlanetGroundClearanceStatus::Clear);
    REQUIRE(CheckPlanetGroundLinkClearance(scene, 0.5, 2.0, 2.0, 2, 1, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::Success);
    REQUIRE(statuses.Count() == 1);
    CHECK(statuses[0] == PlanetGroundClearanceStatus::Overlapping);
    auto start = requests[0].Start;
    requests[0].Start = requests[0].End;
    requests[0].End = start;
    REQUIRE(CheckPlanetGroundLinkClearance(scene, 0.5, 2.0, 2.0, 2, 1, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::Success);
    CHECK(statuses[0] == PlanetGroundClearanceStatus::Overlapping);
    REQUIRE(CheckPlanetGroundLinkClearance(scene, 0.5, 2.0, 2.0, 1, 1, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::Success);
    CHECK(statuses[0] == PlanetGroundClearanceStatus::Clear);
    PhysicsBackend::SetShapeState(shape, true, true);
    REQUIRE(CheckPlanetGroundLinkClearance(scene, 0.5, 2.0, 2.0, 2, 1, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::Success);
    CHECK(statuses[0] == PlanetGroundClearanceStatus::Clear);

    Array<PlanetGroundNode> nodes;
    nodes.Resize(9);
    nodes[0].Sample = requests[0].Start;
    nodes[0].State = PlanetGroundTraversalState::Clear;
    nodes[1].Sample = requests[0].End;
    nodes[1].State = PlanetGroundTraversalState::Clear;
    PlanetGroundNavigation navigation;
    REQUIRE(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
    Array<int32> path;
    CHECK(navigation.FindPath(0, 1, 9, path) == PlanetGroundPathResult::DataUnavailable);
}

TEST_CASE("Planet ground link clearance handles pending and invalid inputs")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("PlanetGroundLinkClearanceValidationTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    if (!scene->SupportsSceneQueries())
        return;
    Array<PlanetGroundLinkClearanceRequest> requests;
    auto request = MakeLinkClearanceRequest();
    request.GeometryReady = false;
    requests.Add(request);
    request.End.Status = PlanetGroundSampleStatus::PendingGeometry;
    requests.Add(request);
    request.End.Status = PlanetGroundSampleStatus::NoHit;
    requests.Add(request);
    request.End.Status = PlanetGroundSampleStatus::TooSteep;
    requests.Add(request);
    Array<PlanetGroundClearanceStatus> statuses;
    int32 invalidIndex = -1;
    REQUIRE(CheckPlanetGroundLinkClearance(scene, 0.5, 2.0, 2.0, 2, 4, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::Success);
    REQUIRE(statuses.Count() == 4);
    CHECK(statuses[0] == PlanetGroundClearanceStatus::PendingGeometry);
    CHECK(statuses[1] == PlanetGroundClearanceStatus::PendingGeometry);
    CHECK(statuses[2] == PlanetGroundClearanceStatus::NotCandidate);
    CHECK(statuses[3] == PlanetGroundClearanceStatus::NotCandidate);
    CHECK(invalidIndex == -1);
    CHECK(CheckPlanetGroundLinkClearance(scene, 0.0, 2.0, 2.0, 2, 4, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::InvalidConfiguration);
    CHECK(CheckPlanetGroundLinkClearance(scene, 0.5, 2.0, 2.0, 2, 3, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::WorkLimitExceeded);
    requests[1] = MakeLinkClearanceRequest();
    requests[1].GeometryReady = false;
    requests[1].BodyUp = Vector3::Zero;
    CHECK(CheckPlanetGroundLinkClearance(scene, 0.5, 2.0, 2.0, 2, 4, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::InvalidSample);
    CHECK(invalidIndex == 1);
    requests[1] = MakeLinkClearanceRequest();
    requests[1].Start.Status = PlanetGroundSampleStatus::PendingGeometry;
    requests[1].End.Status = static_cast<PlanetGroundSampleStatus>(255);
    CHECK(CheckPlanetGroundLinkClearance(scene, 0.5, 2.0, 2.0, 2, 4, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::InvalidSample);
    CHECK(invalidIndex == 1);
    CHECK(CheckPlanetGroundLinkClearance(nullptr, 0.5, 2.0, 2.0, 2, 4, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::InvalidScene);
    CHECK(invalidIndex == -1);
    REQUIRE(statuses.Count() == 4);
    CHECK(statuses[0] == PlanetGroundClearanceStatus::PendingGeometry);
    CHECK(statuses[3] == PlanetGroundClearanceStatus::NotCandidate);
    requests.Clear();
    REQUIRE(CheckPlanetGroundLinkClearance(scene, 0.5, 2.0, 2.0, 2, 1, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::Success);
    CHECK(statuses.IsEmpty());
}

TEST_CASE("Planet ground link clearance rejects worker-thread queries")
{
    if (JobSystem::GetThreadsCount() == 0)
        return;
    Array<PlanetGroundLinkClearanceRequest> requests;
    Array<PlanetGroundClearanceStatus> statuses;
    statuses.Add(PlanetGroundClearanceStatus::Overlapping);
    int32 invalidIndex = 99;
    PlanetGroundClearanceResult result = PlanetGroundClearanceResult::Success;
    const Function<void(int32)> job = [&](int32)
    {
        result = CheckPlanetGroundLinkClearance(nullptr, 0.5, 2.0, 2.0, 2, 1, requests, statuses, invalidIndex);
    };
    JobSystem::Dispatch(job);
    JobSystem::Wait();
    CHECK(result == PlanetGroundClearanceResult::WrongThread);
    CHECK(invalidIndex == -1);
    REQUIRE(statuses.Count() == 1);
    CHECK(statuses[0] == PlanetGroundClearanceStatus::Overlapping);
}
