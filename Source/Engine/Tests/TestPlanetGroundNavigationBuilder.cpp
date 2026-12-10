// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Core/ScopeExit.h"
#include "Engine/Navigation/PlanetGroundNavigationBuilder.h"
#include "Engine/Navigation/PlanetGroundNavigation.h"
#include "Engine/Physics/Physics.h"
#include "Engine/Physics/PhysicsBackend.h"
#include "Engine/Physics/PhysicsScene.h"
#include "Engine/Threading/JobSystem.h"
#include <ThirdParty/catch2/catch.hpp>
#include <limits>

TEST_CASE("Planet ground navigation samples radial physics surfaces")
{
    auto* scene = Physics::FindOrCreateScene(TEXT("PlanetGroundNavigationTests"));
    REQUIRE(scene);
    SCOPE_EXIT { Physics::DeleteScene(scene); };
    scene->SetAutoSimulation(false);
    Array<PlanetGroundProbe> probes;
    PlanetGroundProbe probe;
    probe.Origin = Vector3(125, 0, 0);
    probe.MaxDistance = 50.0f;
    probe.GeometryReady = true;
    probes.Add(probe);
    Array<PlanetGroundSample> samples;
    int32 invalidIndex = -1;

    if (!scene->SupportsSceneQueries())
    {
        CHECK(SamplePlanetGround(scene, Vector3::Zero, 0.9, 2, 10, probes, samples, invalidIndex) == PlanetGroundBuildResult::PhysicsUnavailable);
        return;
    }

    void* actor = PhysicsBackend::CreateRigidStaticActor(nullptr, Vector3(100, 0, 0), Quaternion::Identity, scene->GetPhysicsScene());
    REQUIRE(actor);
    SCOPE_EXIT { PhysicsBackend::DestroyActor(actor); PhysicsBackend::FlushRequests(); };
    CollisionShape geometry;
    geometry.SetSphere(10.0f);
    JsonAsset* material = nullptr;
    void* shape = PhysicsBackend::CreateShape(nullptr, geometry, Span<JsonAsset*>(&material, 1), true, false);
    REQUIRE(shape);
    SCOPE_EXIT { PhysicsBackend::DestroyShape(shape); };
    PhysicsBackend::SetShapeFilterMask(shape, 2, MAX_uint32);
    PhysicsBackend::AttachShape(shape, actor);
    PhysicsBackend::AddSceneActor(scene->GetPhysicsScene(), actor);
    SCOPE_EXIT { PhysicsBackend::RemoveSceneActor(scene->GetPhysicsScene(), actor, true); };
    scene->SetOrigin(Vector3(50, 0, 0));

    SECTION("reports candidates in world coordinates relative to the planet center")
    {
        REQUIRE(SamplePlanetGround(scene, Vector3::Zero, 0.9, 2, 10, probes, samples, invalidIndex) == PlanetGroundBuildResult::Success);
        REQUIRE(samples.Count() == 1);
        CHECK(invalidIndex == -1);
        CHECK(samples[0].Status == PlanetGroundSampleStatus::Candidate);
        CHECK(samples[0].Position.X == Approx(110.0).margin(0.001));
        CHECK(samples[0].Position.Y == Approx(0.0).margin(0.001));
        CHECK(samples[0].Normal.X == Approx(1.0).margin(0.001));
        CHECK(samples[0].Up.X == Approx(1.0).margin(0.001));

        probes[0].Origin = Vector3(100, 25, 0);
        REQUIRE(SamplePlanetGround(scene, Vector3(100, -100, 0), 0.9, 2, 10, probes, samples, invalidIndex) == PlanetGroundBuildResult::Success);
        REQUIRE(samples.Count() == 1);
        CHECK(samples[0].Status == PlanetGroundSampleStatus::Candidate);
        CHECK(samples[0].Position.X == Approx(100.0).margin(0.001));
        CHECK(samples[0].Position.Y == Approx(10.0).margin(0.001));
        CHECK(samples[0].Normal.Y == Approx(1.0).margin(0.001));
        CHECK(samples[0].Up.Y == Approx(1.0).margin(0.001));
    }

    SECTION("uses hit slope relative to radial up")
    {
        probes[0].Origin = Vector3(120, 5, 0);
        REQUIRE(SamplePlanetGround(scene, Vector3::Zero, 0.99, 2, 10, probes, samples, invalidIndex) == PlanetGroundBuildResult::Success);
        REQUIRE(samples.Count() == 1);
        CHECK(samples[0].Status == PlanetGroundSampleStatus::TooSteep);
        CHECK(Vector3::Dot(samples[0].Normal, samples[0].Up) < 0.99);
        REQUIRE(SamplePlanetGround(scene, Vector3::Zero, 0.5, 2, 10, probes, samples, invalidIndex) == PlanetGroundBuildResult::Success);
        CHECK(samples[0].Status == PlanetGroundSampleStatus::Candidate);
        CHECK(Vector3::Dot(samples[0].Normal, samples[0].Up) > 0.5);
    }

    SECTION("separate ray origins sample elevated structures and ignore triggers")
    {
        void* platform = PhysicsBackend::CreateRigidStaticActor(nullptr, Vector3(115, 0, 0), Quaternion::Identity, scene->GetPhysicsScene());
        REQUIRE(platform);
        SCOPE_EXIT { PhysicsBackend::DestroyActor(platform); PhysicsBackend::FlushRequests(); };
        float halfExtents[3] = { 1.0f, 5.0f, 5.0f };
        CollisionShape box;
        box.SetBox(halfExtents);
        void* platformShape = PhysicsBackend::CreateShape(nullptr, box, Span<JsonAsset*>(&material, 1), true, false);
        REQUIRE(platformShape);
        SCOPE_EXIT { PhysicsBackend::DestroyShape(platformShape); };
        PhysicsBackend::SetShapeFilterMask(platformShape, 2, MAX_uint32);
        PhysicsBackend::AttachShape(platformShape, platform);
        PhysicsBackend::AddSceneActor(scene->GetPhysicsScene(), platform);
        SCOPE_EXIT { PhysicsBackend::RemoveSceneActor(scene->GetPhysicsScene(), platform, true); };
        probe.Origin = Vector3(113, 0, 0);
        probes.Add(probe);
        REQUIRE(SamplePlanetGround(scene, Vector3::Zero, 0.9, 2, 2, probes, samples, invalidIndex) == PlanetGroundBuildResult::Success);
        REQUIRE(samples.Count() == 2);
        CHECK(samples[0].Status == PlanetGroundSampleStatus::Candidate);
        CHECK(samples[0].Position.X == Approx(116.0).margin(0.001));
        CHECK(samples[1].Status == PlanetGroundSampleStatus::Candidate);
        CHECK(samples[1].Position.X == Approx(110.0).margin(0.001));
        PhysicsBackend::SetShapeState(platformShape, true, true);
        REQUIRE(SamplePlanetGround(scene, Vector3::Zero, 0.9, 2, 2, probes, samples, invalidIndex) == PlanetGroundBuildResult::Success);
        CHECK(samples[0].Position.X == Approx(110.0).margin(0.001));
        CHECK(samples[0].Status == PlanetGroundSampleStatus::Candidate);
    }

    SECTION("patch probes feed radial sampling with explicit readiness")
    {
        PlanetGroundPatchFrame frame;
        REQUIRE(CreatePlanetGroundProbePatch(Vector3::Zero, Vector3(125, 0, 0), 3, 1.0, 50.0f, 9,
            probes, frame) == PlanetGroundPatchResult::Success);
        REQUIRE(probes.Count() == 9);
        for (int32 i = 1; i < probes.Count(); i++)
            probes[i].GeometryReady = true;
        REQUIRE(SamplePlanetGround(scene, Vector3::Zero, 0.9, 2, 9, probes, samples, invalidIndex) == PlanetGroundBuildResult::Success);
        REQUIRE(samples.Count() == 9);
        CHECK(samples[0].Status == PlanetGroundSampleStatus::PendingGeometry);
        for (int32 i = 1; i < samples.Count(); i++)
            CHECK(samples[i].Status == PlanetGroundSampleStatus::Candidate);
        CHECK(samples[4].Position.X == Approx(110.0).margin(0.001));
        Array<PlanetGroundClearanceRequest> clearanceRequests;
        clearanceRequests.Resize(samples.Count());
        for (int32 i = 0; i < samples.Count(); i++)
        {
            clearanceRequests[i].Sample = samples[i];
            clearanceRequests[i].GeometryReady = true;
        }
        Array<PlanetGroundClearanceStatus> clearance;
        REQUIRE(CheckPlanetGroundClearance(scene, 0.1, 1.0, 2.0, 2, 9, clearanceRequests, clearance, invalidIndex) == PlanetGroundClearanceResult::Success);
        REQUIRE(clearance.Count() == 9);
        CHECK(clearance[0] == PlanetGroundClearanceStatus::PendingGeometry);
        CHECK(clearance[4] == PlanetGroundClearanceStatus::Clear);
        Array<PlanetGroundNode> nodes;
        nodes.Resize(samples.Count());
        for (int32 i = 0; i < samples.Count(); i++)
            nodes[i].Sample = samples[i];
        PlanetGroundNavigation navigation;
        REQUIRE(navigation.Reset(3, 9, nodes, invalidIndex) == PlanetGroundSnapshotResult::Success);
        Array<int32> path;
        CHECK(navigation.FindPath(4, 4, 1, path) == PlanetGroundPathResult::StartUnavailable);
    }

    SECTION("distinguishes pending geometry, misses, and hits")
    {
        probe.GeometryReady = false;
        probes.Add(probe);
        probe.GeometryReady = true;
        probe.Origin = Vector3(-125, 0, 0);
        probes.Add(probe);
        REQUIRE(SamplePlanetGround(scene, Vector3::Zero, 0.9, 2, 3, probes, samples, invalidIndex) == PlanetGroundBuildResult::Success);
        REQUIRE(samples.Count() == 3);
        CHECK(samples[0].Status == PlanetGroundSampleStatus::Candidate);
        CHECK(samples[1].Status == PlanetGroundSampleStatus::PendingGeometry);
        CHECK(samples[2].Status == PlanetGroundSampleStatus::NoHit);
        REQUIRE(SamplePlanetGround(scene, Vector3::Zero, 0.9, 1, 3, probes, samples, invalidIndex) == PlanetGroundBuildResult::Success);
        CHECK(samples[0].Status == PlanetGroundSampleStatus::NoHit);
        CHECK(samples[1].Status == PlanetGroundSampleStatus::PendingGeometry);
    }

    SECTION("invalid inputs do not replace previous samples")
    {
        samples.AddOne().Status = PlanetGroundSampleStatus::TooSteep;
        CHECK(SamplePlanetGround(scene, Vector3::Zero, 1.1, 2, 10, probes, samples, invalidIndex) == PlanetGroundBuildResult::InvalidConfiguration);
        CHECK(invalidIndex == -1);
        CHECK(SamplePlanetGround(scene, Vector3::Zero, 0.9, 2, 0, probes, samples, invalidIndex) == PlanetGroundBuildResult::InvalidConfiguration);
        probes.Add(probe);
        CHECK(SamplePlanetGround(scene, Vector3::Zero, 0.9, 2, 1, probes, samples, invalidIndex) == PlanetGroundBuildResult::WorkLimitExceeded);
        probes[1].MaxDistance = 125.0f;
        CHECK(SamplePlanetGround(scene, Vector3::Zero, 0.9, 2, 2, probes, samples, invalidIndex) == PlanetGroundBuildResult::InvalidProbe);
        CHECK(invalidIndex == 1);
        probes[1].MaxDistance = std::numeric_limits<float>::quiet_NaN();
        CHECK(SamplePlanetGround(scene, Vector3::Zero, 0.9, 2, 2, probes, samples, invalidIndex) == PlanetGroundBuildResult::InvalidProbe);
        CHECK(invalidIndex == 1);
        probes[1] = probe;
        probes[1].Origin = Vector3::Zero;
        CHECK(SamplePlanetGround(scene, Vector3::Zero, 0.9, 2, 2, probes, samples, invalidIndex) == PlanetGroundBuildResult::InvalidProbe);
        CHECK(invalidIndex == 1);
        probes[1] = probe;
        probes[1].MaxDistance = std::numeric_limits<float>::denorm_min();
        probes[1].GeometryReady = false;
        CHECK(SamplePlanetGround(scene, Vector3::Zero, 0.9, 2, 2, probes, samples, invalidIndex) == PlanetGroundBuildResult::InvalidProbe);
        CHECK(invalidIndex == 1);
        probes[1] = probe;
        probes[1].Origin = Vector3((Real)MAX_float, 0, 0);
        CHECK(SamplePlanetGround(scene, Vector3::Zero, 0.9, 2, 2, probes, samples, invalidIndex) == PlanetGroundBuildResult::InvalidProbe);
        CHECK(invalidIndex == 1);
        CHECK(SamplePlanetGround(nullptr, Vector3::Zero, 0.9, 2, 2, probes, samples, invalidIndex) == PlanetGroundBuildResult::InvalidScene);
        CHECK(invalidIndex == -1);
        REQUIRE(samples.Count() == 1);
        CHECK(samples[0].Status == PlanetGroundSampleStatus::TooSteep);
    }

    SECTION("empty input replaces the output with an empty result")
    {
        samples.AddOne();
        probes.Clear();
        REQUIRE(SamplePlanetGround(scene, Vector3::Zero, 0.9, 2, 1, probes, samples, invalidIndex) == PlanetGroundBuildResult::Success);
        CHECK(samples.IsEmpty());
        CHECK(invalidIndex == -1);
    }
}

TEST_CASE("Planet ground navigation rejects worker-thread physics sampling")
{
    if (JobSystem::GetThreadsCount() == 0)
        return;
    Array<PlanetGroundProbe> probes;
    Array<PlanetGroundSample> samples;
    samples.AddOne().Status = PlanetGroundSampleStatus::Candidate;
    int32 invalidIndex = 99;
    PlanetGroundBuildResult result = PlanetGroundBuildResult::Success;
    const Function<void(int32)> job = [&](int32)
    {
        result = SamplePlanetGround(nullptr, Vector3::Zero, 0.9, 2, 1, probes, samples, invalidIndex);
    };
    JobSystem::Dispatch(job);
    JobSystem::Wait();
    CHECK(result == PlanetGroundBuildResult::WrongThread);
    CHECK(invalidIndex == -1);
    REQUIRE(samples.Count() == 1);
    CHECK(samples[0].Status == PlanetGroundSampleStatus::Candidate);
}

TEST_CASE("Planet ground navigation tangent probe patches")
{
    Array<PlanetGroundProbe> probes;
    PlanetGroundPatchFrame frame;
    const Vector3 anchor(125, 0, 0);

    SECTION("orders symmetric probes and leaves them pending")
    {
        REQUIRE(CreatePlanetGroundProbePatch(Vector3::Zero, anchor, 3, 2.0, 50.0f, 9,
            probes, frame) == PlanetGroundPatchResult::Success);
        REQUIRE(probes.Count() == 9);
        CHECK(frame.Up == Vector3(1, 0, 0));
        CHECK(frame.Right == Vector3(0, 0, -1));
        CHECK(frame.Forward == Vector3(0, 1, 0));
        CHECK(probes[0].Origin == Vector3(125, -2, 2));
        CHECK(probes[4].Origin == anchor);
        CHECK(probes[8].Origin == Vector3(125, 2, -2));
        for (const auto& probe : probes)
        {
            CHECK_FALSE(probe.GeometryReady);
            CHECK(probe.MaxDistance == 50.0f);
        }
    }

    SECTION("handles cardinal and oblique gravity with an orthonormal frame")
    {
        const Vector3 anchors[] = { Vector3(0, 125, 0), Vector3(0, 0, -125), Vector3(100, 100, 100) };
        for (const auto& position : anchors)
        {
            REQUIRE(CreatePlanetGroundProbePatch(Vector3::Zero, position, 3, 2.0, 50.0f, 9,
                probes, frame) == PlanetGroundPatchResult::Success);
            CHECK(Vector3::Dot(frame.Up, frame.Right) == Approx(0.0).margin(0.00001));
            CHECK(Vector3::Dot(frame.Up, frame.Forward) == Approx(0.0).margin(0.00001));
            CHECK(Vector3::Dot(frame.Right, frame.Forward) == Approx(0.0).margin(0.00001));
            CHECK(Vector3::Dot(frame.Up, frame.Up) == Approx(1.0).margin(0.00001));
            CHECK(Vector3::Dot(Vector3::Cross(frame.Right, frame.Forward), frame.Up) == Approx(1.0).margin(0.00001));
            CHECK(probes[4].Origin == position);
        }
    }

    SECTION("fails without changing previously generated probes and frame")
    {
        REQUIRE(CreatePlanetGroundProbePatch(Vector3::Zero, anchor, 1, 1.0, 50.0f, 1,
            probes, frame) == PlanetGroundPatchResult::Success);
        const auto oldFrame = frame;
        CHECK(CreatePlanetGroundProbePatch(Vector3::Zero, anchor, 2, 1.0, 50.0f, 9,
            probes, frame) == PlanetGroundPatchResult::InvalidConfiguration);
        CHECK(CreatePlanetGroundProbePatch(Vector3::Zero, anchor, 3, 1.0, 50.0f, 8,
            probes, frame) == PlanetGroundPatchResult::WorkLimitExceeded);
        CHECK(CreatePlanetGroundProbePatch(Vector3::Zero, anchor, MAX_int32, 1.0, 50.0f, MAX_int32,
            probes, frame) == PlanetGroundPatchResult::WorkLimitExceeded);
        CHECK(CreatePlanetGroundProbePatch(Vector3::Zero, anchor, 3, 0.0, 50.0f, 9,
            probes, frame) == PlanetGroundPatchResult::InvalidConfiguration);
        CHECK(CreatePlanetGroundProbePatch(Vector3::Zero, anchor, 3, 1.0, 125.0f, 9,
            probes, frame) == PlanetGroundPatchResult::InvalidConfiguration);
        CHECK(CreatePlanetGroundProbePatch(Vector3::Zero, Vector3::Zero, 3, 1.0, 50.0f, 9,
            probes, frame) == PlanetGroundPatchResult::InvalidConfiguration);
        const Vector3 largeAnchor((Real)1e20, (Real)1e20, 0);
        CHECK(CreatePlanetGroundProbePatch(Vector3::Zero, largeAnchor, 3, 1.0, 50.0f, 9,
            probes, frame) == PlanetGroundPatchResult::Unrepresentable);
        REQUIRE(probes.Count() == 1);
        CHECK(probes[0].Origin == anchor);
        CHECK(frame.Up == oldFrame.Up);
        CHECK(frame.Right == oldFrame.Right);
        CHECK(frame.Forward == oldFrame.Forward);
    }
}
