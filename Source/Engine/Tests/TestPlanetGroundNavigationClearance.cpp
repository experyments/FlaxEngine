// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Navigation/PlanetGroundNavigationBuilder.h"
#include "Engine/Physics/Physics.h"
#include "Engine/Physics/PhysicsBackend.h"
#include "Engine/Physics/PhysicsScene.h"
#include "Engine/Threading/JobSystem.h"
#include <ThirdParty/catch2/catch.hpp>
#include <limits>

namespace
{
    PlanetGroundSample ClearanceSample(const Vector3& point, const Vector3& up)
    {
        PlanetGroundSample sample;
        sample.Status = PlanetGroundSampleStatus::Candidate;
        sample.Position = point;
        sample.Up = up;
        sample.Normal = up;
        return sample;
    }
}

TEST_CASE("Planet ground standing clearance query bounds")
{
    PlanetGroundSample sample = ClearanceSample(Vector3(110, 0, 0), Vector3::UnitX);
    BoundingBox bounds;
    REQUIRE(TryGetPlanetGroundClearanceQueryBounds(sample, 0.5, 2.0, 2.0, Vector3(50, 0, 0), bounds));
    CHECK(bounds.Minimum.X < 111.5);
    CHECK(bounds.Maximum.X > 114.5);
    CHECK(bounds.Minimum.Y < -0.5);
    CHECK(bounds.Maximum.Y > 0.5);
    CHECK(bounds.Minimum.Z < -0.5);
    CHECK(bounds.Maximum.Z > 0.5);

    sample = ClearanceSample(Vector3(0, -110, 0), -Vector3::UnitY);
    REQUIRE(TryGetPlanetGroundClearanceQueryBounds(sample, 0.5, 2.0, 2.0, Vector3::Zero, bounds));
    CHECK(bounds.Minimum.Y < -114.5);
    CHECK(bounds.Maximum.Y > -111.5);
    const BoundingBox previous = bounds;
    CHECK_FALSE(TryGetPlanetGroundClearanceQueryBounds(sample, -1.0, 2.0, 2.0, Vector3::Zero, bounds));
    CHECK_FALSE(TryGetPlanetGroundClearanceQueryBounds(sample, 0.5, 0.0, 2.0, Vector3::Zero, bounds));
    CHECK_FALSE(TryGetPlanetGroundClearanceQueryBounds(sample, 0.5, 2.0, -1.0, Vector3::Zero, bounds));
    sample.Up = Vector3::Zero;
    CHECK_FALSE(TryGetPlanetGroundClearanceQueryBounds(sample, 0.5, 2.0, 2.0, Vector3::Zero, bounds));
    sample.Up = -Vector3::UnitY;
    CHECK_FALSE(TryGetPlanetGroundClearanceQueryBounds(sample, 0.5, std::numeric_limits<double>::max(),
        std::numeric_limits<double>::max(), Vector3::Zero, bounds));
    CHECK_FALSE(TryGetPlanetGroundClearanceQueryBounds(sample, 0.5, 2.0, 2.0,
        Vector3(std::numeric_limits<Real>::quiet_NaN(), 0, 0), bounds));
    sample.Position.X = MAX_Real;
    CHECK_FALSE(TryGetPlanetGroundClearanceQueryBounds(sample, 0.5, 2.0, 2.0, Vector3::Zero, bounds));
    CHECK(bounds.Minimum == previous.Minimum);
    CHECK(bounds.Maximum == previous.Maximum);
}

TEST_CASE("Planet ground standing clearance physics")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("PlanetGroundClearanceTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    Array<PlanetGroundClearanceRequest> requests;
    PlanetGroundClearanceRequest request;
    request.Sample = ClearanceSample(Vector3(110, 0, 0), Vector3::UnitX);
    request.GeometryReady = true;
    requests.Add(request);
    Array<PlanetGroundClearanceStatus> statuses;
    int32 invalidIndex = -1;
    if (!scene->SupportsSceneQueries())
    {
        CHECK(CheckPlanetGroundClearance(scene, 0.5, 2.0, 2.0, 2, 1, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::PhysicsUnavailable);
        return;
    }

    void* ground = PhysicsBackend::CreateRigidStaticActor(nullptr, Vector3(100, 0, 0), Quaternion::Identity, scene->GetPhysicsScene());
    REQUIRE(ground);
    SCOPE_EXIT { PhysicsBackend::DestroyActor(ground); PhysicsBackend::FlushRequests(); };
    CollisionShape groundGeometry;
    groundGeometry.SetSphere(10.0f);
    JsonAsset* material = nullptr;
    void* groundShape = PhysicsBackend::CreateShape(nullptr, groundGeometry, Span<JsonAsset*>(&material, 1), true, false);
    REQUIRE(groundShape);
    SCOPE_EXIT { PhysicsBackend::DestroyShape(groundShape); };
    PhysicsBackend::SetShapeFilterMask(groundShape, 2, MAX_uint32);
    PhysicsBackend::AttachShape(groundShape, ground);
    PhysicsBackend::AddSceneActor(scene->GetPhysicsScene(), ground);
    SCOPE_EXIT { PhysicsBackend::RemoveSceneActor(scene->GetPhysicsScene(), ground, true); };
    scene->SetOrigin(Vector3(50, 0, 0));

    SECTION("clearance distinguishes obstacles, layers, and triggers")
    {
        request.Sample = ClearanceSample(Vector3(100, 10, 0), Vector3::UnitY);
        requests.Add(request);
        REQUIRE(CheckPlanetGroundClearance(scene, 0.5, 2.0, 2.0, 2, 2, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::Success);
        REQUIRE(statuses.Count() == 2);
        CHECK(statuses[0] == PlanetGroundClearanceStatus::Clear);
        CHECK(statuses[1] == PlanetGroundClearanceStatus::Clear);
        void* obstacle = PhysicsBackend::CreateRigidStaticActor(nullptr, Vector3(113, 0, 0), Quaternion::Identity, scene->GetPhysicsScene());
        REQUIRE(obstacle);
        SCOPE_EXIT { PhysicsBackend::DestroyActor(obstacle); PhysicsBackend::FlushRequests(); };
        float halfExtents[3] = { 0.25f, 0.25f, 0.25f };
        CollisionShape box;
        box.SetBox(halfExtents);
        void* obstacleShape = PhysicsBackend::CreateShape(nullptr, box, Span<JsonAsset*>(&material, 1), true, false);
        REQUIRE(obstacleShape);
        SCOPE_EXIT { PhysicsBackend::DestroyShape(obstacleShape); };
        PhysicsBackend::SetShapeFilterMask(obstacleShape, 2, MAX_uint32);
        PhysicsBackend::AttachShape(obstacleShape, obstacle);
        PhysicsBackend::AddSceneActor(scene->GetPhysicsScene(), obstacle);
        SCOPE_EXIT { PhysicsBackend::RemoveSceneActor(scene->GetPhysicsScene(), obstacle, true); };
        REQUIRE(CheckPlanetGroundClearance(scene, 0.5, 2.0, 2.0, 2, 2, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::Success);
        CHECK(statuses[0] == PlanetGroundClearanceStatus::Overlapping);
        CHECK(statuses[1] == PlanetGroundClearanceStatus::Clear);
        REQUIRE(CheckPlanetGroundClearance(scene, 0.5, 2.0, 2.0, 1, 2, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::Success);
        CHECK(statuses[0] == PlanetGroundClearanceStatus::Clear);
        PhysicsBackend::SetShapeState(obstacleShape, true, true);
        REQUIRE(CheckPlanetGroundClearance(scene, 0.5, 2.0, 2.0, 2, 2, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::Success);
        CHECK(statuses[0] == PlanetGroundClearanceStatus::Clear);
    }

    SECTION("pending and non-candidate samples remain separate")
    {
        request.GeometryReady = false;
        requests.Add(request);
        request.Sample.Status = PlanetGroundSampleStatus::PendingGeometry;
        requests.Add(request);
        request.Sample.Status = PlanetGroundSampleStatus::TooSteep;
        requests.Add(request);
        request.Sample.Status = PlanetGroundSampleStatus::NoHit;
        requests.Add(request);
        REQUIRE(CheckPlanetGroundClearance(scene, 0.5, 2.0, 2.0, 2, 5, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::Success);
        REQUIRE(statuses.Count() == 5);
        CHECK(statuses[0] == PlanetGroundClearanceStatus::Clear);
        CHECK(statuses[1] == PlanetGroundClearanceStatus::PendingGeometry);
        CHECK(statuses[2] == PlanetGroundClearanceStatus::PendingGeometry);
        CHECK(statuses[3] == PlanetGroundClearanceStatus::NotCandidate);
        CHECK(statuses[4] == PlanetGroundClearanceStatus::NotCandidate);
        CHECK(invalidIndex == -1);
    }

    SECTION("invalid requests do not replace the previous output")
    {
        statuses.Add(PlanetGroundClearanceStatus::Overlapping);
        CHECK(CheckPlanetGroundClearance(scene, 0.0, 2.0, 2.0, 2, 1, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::InvalidConfiguration);
        CHECK(invalidIndex == -1);
        requests.Add(request);
        CHECK(CheckPlanetGroundClearance(scene, 0.5, 2.0, 2.0, 2, 1, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::WorkLimitExceeded);
        requests[1].GeometryReady = false;
        requests[1].Sample.Position.X = std::numeric_limits<Real>::quiet_NaN();
        CHECK(CheckPlanetGroundClearance(scene, 0.5, 2.0, 2.0, 2, 2, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::InvalidSample);
        CHECK(invalidIndex == 1);
        requests[1] = request;
        requests[1].Sample.Status = static_cast<PlanetGroundSampleStatus>(255);
        CHECK(CheckPlanetGroundClearance(scene, 0.5, 2.0, 2.0, 2, 2, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::InvalidSample);
        CHECK(invalidIndex == 1);
        CHECK(CheckPlanetGroundClearance(nullptr, 0.5, 2.0, 2.0, 2, 2, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::InvalidScene);
        CHECK(invalidIndex == -1);
        REQUIRE(statuses.Count() == 1);
        CHECK(statuses[0] == PlanetGroundClearanceStatus::Overlapping);
    }

    SECTION("empty input clears previous output")
    {
        requests.Clear();
        statuses.Add(PlanetGroundClearanceStatus::Overlapping);
        REQUIRE(CheckPlanetGroundClearance(scene, 0.5, 2.0, 2.0, 2, 1, requests, statuses, invalidIndex) == PlanetGroundClearanceResult::Success);
        CHECK(statuses.IsEmpty());
        CHECK(invalidIndex == -1);
    }
}

TEST_CASE("Planet ground standing clearance rejects worker-thread queries")
{
    if (JobSystem::GetThreadsCount() == 0)
        return;
    Array<PlanetGroundClearanceRequest> requests;
    Array<PlanetGroundClearanceStatus> statuses;
    statuses.Add(PlanetGroundClearanceStatus::Overlapping);
    int32 invalidIndex = 99;
    PlanetGroundClearanceResult result = PlanetGroundClearanceResult::Success;
    const Function<void(int32)> job = [&](int32)
    {
        result = CheckPlanetGroundClearance(nullptr, 0.5, 2.0, 2.0, 2, 1, requests, statuses, invalidIndex);
    };
    JobSystem::Dispatch(job);
    JobSystem::Wait();
    CHECK(result == PlanetGroundClearanceResult::WrongThread);
    CHECK(invalidIndex == -1);
    REQUIRE(statuses.Count() == 1);
    CHECK(statuses[0] == PlanetGroundClearanceStatus::Overlapping);
}
