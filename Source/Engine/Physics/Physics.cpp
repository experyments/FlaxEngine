// Copyright (c) Wojciech Figat. All rights reserved.

#include "Physics.h"
#include "PhysicsScene.h"
#include "PhysicsBackend.h"
#include "CollisionData.h"
#include "PhysicalMaterial.h"
#include "PhysicsSettings.h"
#include "PhysicsStatistics.h"
#include "Colliders/Collider.h"
#include "Engine/Core/Log.h"
#include "Engine/Engine/Time.h"
#include "Engine/Engine/EngineService.h"
#include "Engine/Profiler/ProfilerCPU.h"
#include "Engine/Profiler/ProfilerMemory.h"
#include "Engine/Serialization/Serialization.h"
#include "Engine/Threading/Threading.h"
#include <cmath>
#include <limits>

PhysicsScene* Physics::DefaultScene = nullptr;
Array<PhysicsScene*> Physics::Scenes;
uint32 Physics::LayerMasks[32];

class PhysicsService : public EngineService
{
public:
    PhysicsService()
        : EngineService(TEXT("Physics"), 0)
    {
        for (int32 i = 0; i < 32; i++)
            Physics::LayerMasks[i] = MAX_uint32;
    }

    bool Init() override;
    void LateUpdate() override;
    void Dispose() override;
};

PhysicsService PhysicsServiceInstance;

PhysicsShapeBoundsResult PhysicsScene::TryGetShapeBounds(void* shape, BoundingBox& bounds) const
{
    if (!IsInMainThread())
        return PhysicsShapeBoundsResult::WrongThread;
    if (!_scene || _isDuringSimulation || _origin.IsNanOrInfinity())
        return PhysicsShapeBoundsResult::InvalidScene;
    if (!shape)
        return PhysicsShapeBoundsResult::InvalidInput;
#if COMPILE_WITH_PHYSX
    return PhysicsBackend::TryGetShapeBounds(_scene, shape, bounds);
#else
    return PhysicsShapeBoundsResult::UnsupportedBackend;
#endif
}

void PhysicsSettings::Apply()
{
    Time::_physicsMaxDeltaTime = MaxDeltaTime;
    Platform::MemoryCopy(Physics::LayerMasks, LayerMasks, sizeof(LayerMasks));
    Physics::SetGravity(DefaultGravity);
    Physics::SetBounceThresholdVelocity(BounceThresholdVelocity);
    Physics::SetEnableCCD(!DisableCCD);
    PhysicsBackend::ApplySettings(*this);
}

PhysicsSettings::PhysicsSettings()
{
    for (int32 i = 0; i < 32; i++)
        LayerMasks[i] = MAX_uint32;
}

#if USE_EDITOR

void PhysicsSettings::Serialize(SerializeStream& stream, const void* otherObj)
{
    SERIALIZE_GET_OTHER_OBJ(PhysicsSettings);

    SERIALIZE(DefaultGravity);
    SERIALIZE(TriangleMeshTriangleMinAreaThreshold);
    SERIALIZE(BounceThresholdVelocity);
    SERIALIZE(FrictionCombineMode);
    SERIALIZE(RestitutionCombineMode);
    SERIALIZE(DisableCCD);
    SERIALIZE(BroadPhaseType);
    SERIALIZE(SolverType);
    SERIALIZE(MaxDeltaTime);
    SERIALIZE(EnableSubstepping);
    SERIALIZE(SubstepDeltaTime);
    SERIALIZE(MaxSubsteps);
    SERIALIZE(QueriesHitTriggers);
    SERIALIZE(SupportCookingAtRuntime);

    stream.JKEY("LayerMasks");
    stream.StartArray();
    for (uint32 e : LayerMasks)
        stream.Uint(e);
    stream.EndArray();
}

#endif

void PhysicsSettings::Deserialize(DeserializeStream& stream, ISerializeModifier* modifier)
{
    DESERIALIZE(DefaultGravity);
    DESERIALIZE(TriangleMeshTriangleMinAreaThreshold);
    DESERIALIZE(BounceThresholdVelocity);
    DESERIALIZE(FrictionCombineMode);
    DESERIALIZE(RestitutionCombineMode);
    DESERIALIZE(DisableCCD);
    DESERIALIZE(BroadPhaseType);
    DESERIALIZE(SolverType);
    DESERIALIZE(MaxDeltaTime);
    DESERIALIZE(EnableSubstepping);
    DESERIALIZE(SubstepDeltaTime);
    DESERIALIZE(MaxSubsteps);
    DESERIALIZE(QueriesHitTriggers);
    DESERIALIZE(SupportCookingAtRuntime);

    const auto layers = stream.FindMember("LayerMasks");
    if (layers != stream.MemberEnd())
    {
        auto& layersArray = layers->value;
        ASSERT(layersArray.IsArray());
        for (uint32 i = 0; i < layersArray.Size() && i < ARRAY_COUNT(LayerMasks); i++)
        {
            LayerMasks[i] = layersArray[i].GetUint();
        }
    }
}

PhysicalMaterial::~PhysicalMaterial()
{
    if (_material)
        PhysicsBackend::DestroyMaterial(_material);
}

bool PhysicsService::Init()
{
    PROFILE_MEM(Physics);

    // Initialize backend
    if (PhysicsBackend::Init())
        return true;

    // Create default scene
    Physics::DefaultScene = Physics::FindOrCreateScene(TEXT("Default"));
    return Physics::DefaultScene == nullptr;
}

void PhysicsService::LateUpdate()
{
    Physics::FlushRequests();
}

void PhysicsService::Dispose()
{
    // Ensure to finish (wait for simulation end)
    for (PhysicsScene* scene : Physics::Scenes)
    {
        scene->CollectResults();
    }

    // Dispose scenes
    for (PhysicsScene* scene : Physics::Scenes)
    {
        Delete(scene);
    }
    Physics::Scenes.Resize(0);
    Physics::DefaultScene = nullptr;

    // Dispose backend
    PhysicsBackend::Shutdown();
}

PhysicsScene* Physics::FindOrCreateScene(const StringView& name)
{
    PROFILE_MEM(Physics);
    auto scene = FindScene(name);
    if (scene == nullptr)
    {
        const auto& settings = *PhysicsSettings::Get();
        scene = New<PhysicsScene>();
        if (scene->Init(name, settings))
        {
            Delete(scene);
            scene = nullptr;
        }
        else
            Scenes.Add(scene);
        return scene;
    }
    return scene;
}

PhysicsScene* Physics::FindScene(const StringView& name)
{
    for (PhysicsScene* scene : Scenes)
    {
        if (scene->GetName() == name)
            return scene;
    }
    return nullptr;
}

void Physics::DeleteScene(PhysicsScene* scene)
{
    if (scene == nullptr || scene == DefaultScene)
        return;
    scene->CollectResults();
    Scenes.RemoveKeepOrder(scene);
    Delete(scene);
}

bool Physics::GetAutoSimulation()
{
    return !DefaultScene || DefaultScene->GetAutoSimulation();
}

Vector3 Physics::GetGravity()
{
    return DefaultScene ? DefaultScene->GetGravity() : Vector3::Zero;
}

void Physics::SetGravity(const Vector3& value)
{
    if (DefaultScene)
        DefaultScene->SetGravity(value);
}

bool Physics::GetEnableCCD()
{
    return DefaultScene ? DefaultScene->GetEnableCCD() : !PhysicsSettings::Get()->DisableCCD;
}

void Physics::SetEnableCCD(const bool value)
{
    if (DefaultScene)
        DefaultScene->SetEnableCCD(value);
}

float Physics::GetBounceThresholdVelocity()
{
    return DefaultScene ? DefaultScene->GetBounceThresholdVelocity() : PhysicsSettings::Get()->BounceThresholdVelocity;
}

void Physics::SetBounceThresholdVelocity(const float value)
{
    if (DefaultScene)
        DefaultScene->SetBounceThresholdVelocity(value);
}

void Physics::Simulate(float dt)
{
    for (PhysicsScene* scene : Scenes)
    {
        if (scene->GetAutoSimulation())
            scene->Simulate(dt);
    }
}

void Physics::CollectResults()
{
    for (PhysicsScene* scene : Scenes)
    {
        if (scene->GetAutoSimulation())
            scene->CollectResults();
    }
}

bool Physics::IsDuringSimulation()
{
    return DefaultScene && DefaultScene->IsDuringSimulation();
}

void Physics::FlushRequests()
{
    PROFILE_CPU_NAMED("Physics.FlushRequests");
    PROFILE_MEM(Physics);
    for (PhysicsScene* scene : Scenes)
        PhysicsBackend::FlushRequests(scene->GetPhysicsScene());
    PhysicsBackend::FlushRequests();
}

bool Physics::RayCastBatch(Span<const PhysicsBatchRayCast> queries, Span<PhysicsBatchQueryResult> results)
{
    if (!DefaultScene)
    {
        LOG(Error, "Cannot execute raycast batch without a default physics scene.");
        return false;
    }
    return DefaultScene->RayCastBatch(queries, results);
}

bool Physics::SphereCastBatch(Span<const PhysicsBatchSphereCast> queries, Span<PhysicsBatchQueryResult> results)
{
    if (!DefaultScene)
    {
        LOG(Error, "Cannot execute sphere cast batch without a default physics scene.");
        return false;
    }
    return DefaultScene->SphereCastBatch(queries, results);
}

bool Physics::TryGetFaceNormal(const RayCastHit& hit, Vector3& normal)
{
    if (!IsInMainThread())
    {
        LOG(Error, "Mesh face normal lookup must execute on the main thread.");
        return false;
    }
    if (!hit.Collider || hit.FaceIndex == MAX_uint32 || !std::isfinite(hit.Distance) || hit.Distance <= 0.0f)
        return false;
    const auto collider = ScriptingObject::Cast<Collider>(hit.Collider);
    if (!collider)
        return false;
    const auto scene = collider->GetPhysicsScene();
    if (!scene || !scene->GetPhysicsScene() || scene->IsDuringSimulation())
    {
        LOG(Error, "Mesh face normal lookup requires an initialized physics scene outside simulation.");
        return false;
    }
    return PhysicsBackend::TryGetShapeFaceNormal(collider->GetPhysicsShape(), hit.FaceIndex, normal);
}

bool Physics::LineCast(const Vector3& start, const Vector3& end, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->LineCast(start, end, layerMask, hitTriggers);
}

bool Physics::LineCast(const Vector3& start, const Vector3& end, RayCastHit& hitInfo, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->LineCast(start, end, hitInfo, layerMask, hitTriggers);
}

bool Physics::LineCastAll(const Vector3& start, const Vector3& end, Array<RayCastHit>& results, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->LineCastAll(start, end, results, layerMask, hitTriggers);
}

bool Physics::RayCast(const Vector3& origin, const Vector3& direction, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->RayCast(origin, direction, maxDistance, layerMask, hitTriggers);
}

bool Physics::RayCast(const Vector3& origin, const Vector3& direction, RayCastHit& hitInfo, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->RayCast(origin, direction, hitInfo, maxDistance, layerMask, hitTriggers);
}

bool Physics::RayCastAll(const Vector3& origin, const Vector3& direction, Array<RayCastHit>& results, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->RayCastAll(origin, direction, results, maxDistance, layerMask, hitTriggers);
}

bool Physics::BoxCast(const Vector3& center, const Vector3& halfExtents, const Vector3& direction, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->BoxCast(center, halfExtents, direction, rotation, maxDistance, layerMask, hitTriggers);
}

bool Physics::BoxCast(const Vector3& center, const Vector3& halfExtents, const Vector3& direction, RayCastHit& hitInfo, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->BoxCast(center, halfExtents, direction, hitInfo, rotation, maxDistance, layerMask, hitTriggers);
}

bool Physics::BoxCastAll(const Vector3& center, const Vector3& halfExtents, const Vector3& direction, Array<RayCastHit>& results, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->BoxCastAll(center, halfExtents, direction, results, rotation, maxDistance, layerMask, hitTriggers);
}

bool Physics::SphereCast(const Vector3& center, const float radius, const Vector3& direction, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->SphereCast(center, radius, direction, maxDistance, layerMask, hitTriggers);
}

bool Physics::SphereCast(const Vector3& center, const float radius, const Vector3& direction, RayCastHit& hitInfo, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->SphereCast(center, radius, direction, hitInfo, maxDistance, layerMask, hitTriggers);
}

bool Physics::SphereCastAll(const Vector3& center, const float radius, const Vector3& direction, Array<RayCastHit>& results, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->SphereCastAll(center, radius, direction, results, maxDistance, layerMask, hitTriggers);
}

bool Physics::CapsuleCast(const Vector3& center, const float radius, const float height, const Vector3& direction, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->CapsuleCast(center, radius, height, direction, rotation, maxDistance, layerMask, hitTriggers);
}

bool Physics::CapsuleCast(const Vector3& center, const float radius, const float height, const Vector3& direction, RayCastHit& hitInfo, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->CapsuleCast(center, radius, height, direction, hitInfo, rotation, maxDistance, layerMask, hitTriggers);
}

bool Physics::CapsuleCastAll(const Vector3& center, const float radius, const float height, const Vector3& direction, Array<RayCastHit>& results, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->CapsuleCastAll(center, radius, height, direction, results, rotation, maxDistance, layerMask, hitTriggers);
}

bool Physics::ConvexCast(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, const Vector3& direction, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->ConvexCast(center, convexMesh, scale, direction, rotation, maxDistance, layerMask, hitTriggers);
}

bool Physics::ConvexCast(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, const Vector3& direction, RayCastHit& hitInfo, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->ConvexCast(center, convexMesh, scale, direction, hitInfo, rotation, maxDistance, layerMask, hitTriggers);
}

bool Physics::ConvexCastAll(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, const Vector3& direction, Array<RayCastHit>& results, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return DefaultScene->ConvexCastAll(center, convexMesh, scale, direction, results, rotation, maxDistance, layerMask, hitTriggers);
}

bool Physics::CheckBox(const Vector3& center, const Vector3& halfExtents, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->CheckBox(center, halfExtents, rotation, layerMask, hitTriggers);
}

bool Physics::CheckSphere(const Vector3& center, const float radius, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->CheckSphere(center, radius, layerMask, hitTriggers);
}

bool Physics::CheckCapsule(const Vector3& center, const float radius, const float height, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->CheckCapsule(center, radius, height, rotation, layerMask, hitTriggers);
}

bool Physics::CheckConvex(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->CheckConvex(center, convexMesh, scale, rotation, layerMask, hitTriggers);
}

bool Physics::OverlapBox(const Vector3& center, const Vector3& halfExtents, Array<Collider*>& results, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->OverlapBox(center, halfExtents, results, rotation, layerMask, hitTriggers);
}

bool Physics::OverlapSphere(const Vector3& center, const float radius, Array<Collider*>& results, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->OverlapSphere(center, radius, results, layerMask, hitTriggers);
}

bool Physics::OverlapCapsule(const Vector3& center, const float radius, const float height, Array<Collider*>& results, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->OverlapCapsule(center, radius, height, results, rotation, layerMask, hitTriggers);
}

bool Physics::OverlapConvex(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, Array<Collider*>& results, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->OverlapConvex(center, convexMesh, scale, results, rotation, layerMask, hitTriggers);
}

bool Physics::OverlapBox(const Vector3& center, const Vector3& halfExtents, Array<PhysicsColliderActor*>& results, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->OverlapBox(center, halfExtents, results, rotation, layerMask, hitTriggers);
}

bool Physics::OverlapSphere(const Vector3& center, const float radius, Array<PhysicsColliderActor*>& results, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->OverlapSphere(center, radius, results, layerMask, hitTriggers);
}

bool Physics::OverlapCapsule(const Vector3& center, const float radius, const float height, Array<PhysicsColliderActor*>& results, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->OverlapCapsule(center, radius, height, results, rotation, layerMask, hitTriggers);
}

bool Physics::OverlapConvex(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, Array<PhysicsColliderActor*>& results, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return DefaultScene->OverlapConvex(center, convexMesh, scale, results, rotation, layerMask, hitTriggers);
}

PhysicsScene::PhysicsScene(const SpawnParams& params)
    : ScriptingObject(params)
{
}

PhysicsScene::~PhysicsScene()
{
    if (_scene)
        PhysicsBackend::DestroyScene(_scene);
}

String PhysicsScene::GetName() const
{
    return _name;
}

bool PhysicsScene::GetAutoSimulation() const
{
    return _autoSimulation;
}

void PhysicsScene::SetAutoSimulation(bool value)
{
    _autoSimulation = value;
}

void PhysicsScene::SetGravity(const Vector3& value)
{
    PhysicsBackend::SetSceneGravity(_scene, value);
}

Vector3 PhysicsScene::GetGravity() const
{
    return PhysicsBackend::GetSceneGravity(_scene);
}

bool PhysicsScene::GetEnableCCD() const
{
    return PhysicsBackend::GetSceneEnableCCD(_scene);
}

void PhysicsScene::SetEnableCCD(bool value)
{
    PhysicsBackend::SetSceneEnableCCD(_scene, value);
}

float PhysicsScene::GetBounceThresholdVelocity()
{
    return PhysicsBackend::GetSceneBounceThresholdVelocity(_scene);
}

void PhysicsScene::SetBounceThresholdVelocity(float value)
{
    PhysicsBackend::SetSceneBounceThresholdVelocity(_scene, value);
}

void PhysicsScene::SetOrigin(const Vector3& value)
{
    if (_origin != value)
    {
        OriginChanging();
        PhysicsBackend::SetSceneOrigin(_scene, _origin, value);
        _origin = value;
    }
}

#if COMPILE_WITH_PROFILER

PhysicsStatistics PhysicsScene::GetStatistics() const
{
    PhysicsStatistics result;
    PhysicsBackend::GetSceneStatistics(_scene, result);
    return result;
}

#endif

bool PhysicsScene::Init(const StringView& name, const PhysicsSettings& settings)
{
    PROFILE_MEM(Physics);
    if (_scene)
    {
        PhysicsBackend::DestroyScene(_scene);
    }
    _name = name;
    _scene = PhysicsBackend::CreateScene(settings);
    return _scene == nullptr;
}

void PhysicsScene::Simulate(float dt)
{
    ASSERT(IsInMainThread() && !_isDuringSimulation);
    SimulationStarting();
    _isDuringSimulation = true;
    PhysicsBackend::StartSimulateScene(_scene, dt);
}

bool PhysicsScene::IsDuringSimulation() const
{
    return _isDuringSimulation;
}

bool PhysicsScene::SupportsSceneQueries() const
{
#if COMPILE_WITH_EMPTY_PHYSICS
    return false;
#else
    return true;
#endif
}

void PhysicsScene::CollectResults()
{
    if (!_isDuringSimulation)
        return;
    ASSERT(IsInMainThread());
    PhysicsBackend::EndSimulateScene(_scene);
    _isDuringSimulation = false;
    SimulationFinished();
}

namespace
{
    template<typename T>
    bool ValidateBatch(const PhysicsScene& scene, Span<const T> queries, Span<PhysicsBatchQueryResult> results)
    {
        if (!IsInMainThread())
        {
            LOG(Error, "Physics batch queries must execute on the main thread.");
            return false;
        }
        if (!scene.GetPhysicsScene() || scene.IsDuringSimulation())
        {
            LOG(Error, "Physics batch queries require an initialized scene outside simulation.");
            return false;
        }
        if (queries.Length() < 0 || results.Length() != queries.Length() ||
            (queries.Length() > 0 && (!queries.Get() || !results.Get())))
        {
            LOG(Error, "Physics batch query input and output spans must be valid and have equal lengths.");
            return false;
        }
        return true;
    }

    bool IsValidBatchCast(const Vector3& position, const Vector3& sceneOrigin, const Vector3& direction, float distance)
    {
        const Vector3 localPosition = position - sceneOrigin;
        return !position.IsNanOrInfinity() && !localPosition.IsNanOrInfinity() &&
            std::abs(localPosition.X) <= MAX_float && std::abs(localPosition.Y) <= MAX_float && std::abs(localPosition.Z) <= MAX_float &&
            direction.IsNormalized() && std::isfinite(distance) && distance > 0.0f;
    }
}

bool PhysicsScene::RayCastBatch(Span<const PhysicsBatchRayCast> queries, Span<PhysicsBatchQueryResult> results)
{
    if (!ValidateBatch(*this, queries, results))
        return false;

    for (int32 i = 0; i < queries.Length(); i++)
    {
        const auto& query = queries[i];
        auto& result = results[i];
        result = PhysicsBatchQueryResult();
        if (!IsValidBatchCast(query.Origin, _origin, query.Direction, query.MaxDistance))
            continue;
        result.Status = PhysicsBackend::RayCast(_scene, query.Origin, query.Direction, result.Hit, query.MaxDistance, query.LayerMask, query.HitTriggers)
            ? PhysicsBatchQueryStatus::Hit : PhysicsBatchQueryStatus::Miss;
    }
    return true;
}

bool PhysicsScene::SphereCastBatch(Span<const PhysicsBatchSphereCast> queries, Span<PhysicsBatchQueryResult> results)
{
    if (!ValidateBatch(*this, queries, results))
        return false;

    for (int32 i = 0; i < queries.Length(); i++)
    {
        const auto& query = queries[i];
        auto& result = results[i];
        result = PhysicsBatchQueryResult();
        if (!IsValidBatchCast(query.Center, _origin, query.Direction, query.MaxDistance) ||
            !std::isfinite(query.Radius) || query.Radius <= 0.0f)
            continue;
        result.Status = PhysicsBackend::SphereCast(_scene, query.Center, query.Radius, query.Direction, result.Hit, query.MaxDistance, query.LayerMask, query.HitTriggers)
            ? PhysicsBatchQueryStatus::Hit : PhysicsBatchQueryStatus::Miss;
    }
    return true;
}

PhysicsBoundedOverlapResult PhysicsScene::OverlapBoxBounded(const Vector3& center, const Vector3& halfExtents,
    int32 maxHits, Array<PhysicsColliderActor*>& results, uint32 layerMask, bool hitTriggers)
{
    Array<PhysicsShapeOverlapHit> hits;
    const auto status = OverlapBoxShapesBounded(center, halfExtents, maxHits, hits, layerMask, hitTriggers);
    if (status != PhysicsBoundedOverlapResult::Success)
        return status;
    Array<PhysicsColliderActor*> replacement;
    replacement.EnsureCapacity(hits.Count());
    for (const auto& hit : hits)
        replacement.Add(hit.Actor);
    results.Swap(replacement);
    return PhysicsBoundedOverlapResult::Success;
}

PhysicsBoundedOverlapResult PhysicsScene::OverlapBoxShapesBounded(const Vector3& center, const Vector3& halfExtents,
    int32 maxHits, Array<PhysicsShapeOverlapHit>& results, uint32 layerMask, bool hitTriggers)
{
    if (!IsInMainThread())
        return PhysicsBoundedOverlapResult::WrongThread;
    if (!_scene || _isDuringSimulation || _origin.IsNanOrInfinity())
        return PhysicsBoundedOverlapResult::InvalidScene;
    if (maxHits <= 0 || center.IsNanOrInfinity() || halfExtents.IsNanOrInfinity())
        return PhysicsBoundedOverlapResult::InvalidInput;
    const Vector3 local = center - _origin;
    if (local.IsNanOrInfinity())
        return PhysicsBoundedOverlapResult::InvalidInput;
    for (int32 axis = 0; axis < 3; axis++)
    {
        const double half = (double)halfExtents.Raw[axis];
        const double position = (double)local.Raw[axis];
        if (half < std::numeric_limits<float>::min() || half > MAX_float ||
            std::abs(position) + half >= MAX_float)
            return PhysicsBoundedOverlapResult::InvalidInput;
    }
#if COMPILE_WITH_PHYSX
    Array<PhysicsShapeOverlapHit> replacement;
    if (!PhysicsBackend::OverlapBoxShapesBounded(_scene, center, halfExtents, maxHits, replacement, layerMask, hitTriggers))
        return PhysicsBoundedOverlapResult::BudgetExceeded;
    results.Swap(replacement);
    return PhysicsBoundedOverlapResult::Success;
#else
    return PhysicsBoundedOverlapResult::UnsupportedBackend;
#endif
}

PhysicsShapeCaptureResult PhysicsScene::CaptureShapeTriangles(void* shape, const CollisionData* expectedMesh,
    const Vector3& origin, int32 maxVertices, int32 maxIndices, Array<Float3>& vertices, Array<int32>& indices)
{
    if (!IsInMainThread())
        return PhysicsShapeCaptureResult::WrongThread;
    if (!_scene || _isDuringSimulation || _origin.IsNanOrInfinity())
        return PhysicsShapeCaptureResult::InvalidScene;
    if (!shape || origin.IsNanOrInfinity() || maxVertices <= 0 || maxIndices <= 0)
        return PhysicsShapeCaptureResult::InvalidInput;
#if COMPILE_WITH_PHYSX
    if (expectedMesh && !expectedMesh->IsLoaded())
        return PhysicsShapeCaptureResult::GeometryUnavailable;
    return PhysicsBackend::CaptureShapeTriangles(_scene, shape, expectedMesh, origin, maxVertices, maxIndices, vertices, indices);
#else
    return PhysicsShapeCaptureResult::UnsupportedBackend;
#endif
}

PhysicsShapeCaptureResult PhysicsScene::CaptureShapeTrianglesWithinBox(void* shape, const CollisionData* expectedMesh,
    const Vector3& center, const Vector3& halfExtents, const Vector3& origin, int32 maxVertices, int32 maxIndices,
    Array<Float3>& vertices, Array<int32>& indices)
{
    if (!IsInMainThread())
        return PhysicsShapeCaptureResult::WrongThread;
    if (!_scene || _isDuringSimulation || _origin.IsNanOrInfinity())
        return PhysicsShapeCaptureResult::InvalidScene;
    if (!shape || center.IsNanOrInfinity() || halfExtents.IsNanOrInfinity() || origin.IsNanOrInfinity() ||
        maxVertices <= 0 || maxIndices <= 0)
        return PhysicsShapeCaptureResult::InvalidInput;
    const Vector3 local = center - _origin;
    if (local.IsNanOrInfinity())
        return PhysicsShapeCaptureResult::InvalidInput;
    for (int32 axis = 0; axis < 3; axis++)
    {
        const double half = (double)halfExtents.Raw[axis];
        if (half < std::numeric_limits<float>::min() || half > MAX_float ||
            std::abs((double)local.Raw[axis]) + half >= MAX_float)
            return PhysicsShapeCaptureResult::InvalidInput;
    }
#if COMPILE_WITH_PHYSX
    if (expectedMesh && !expectedMesh->IsLoaded())
        return PhysicsShapeCaptureResult::GeometryUnavailable;
    return PhysicsBackend::CaptureShapeTrianglesWithinBox(_scene, shape, expectedMesh, center, halfExtents,
        origin, maxVertices, maxIndices, vertices, indices);
#else
    return PhysicsShapeCaptureResult::UnsupportedBackend;
#endif
}

bool PhysicsScene::LineCast(const Vector3& start, const Vector3& end, uint32 layerMask, bool hitTriggers)
{
    Vector3 directionToEnd = end - start;
    const Real distanceToEnd = directionToEnd.Length();
    if (distanceToEnd >= ZeroTolerance)
        directionToEnd /= distanceToEnd;
    return PhysicsBackend::RayCast(_scene, start, directionToEnd, (float)distanceToEnd, layerMask, hitTriggers);
}

bool PhysicsScene::LineCast(const Vector3& start, const Vector3& end, RayCastHit& hitInfo, uint32 layerMask, bool hitTriggers)
{
    Vector3 directionToEnd = end - start;
    const Real distanceToEnd = directionToEnd.Length();
    if (distanceToEnd >= ZeroTolerance)
        directionToEnd /= distanceToEnd;
    return PhysicsBackend::RayCast(_scene, start, directionToEnd, hitInfo, (float)distanceToEnd, layerMask, hitTriggers);
}

bool PhysicsScene::LineCastAll(const Vector3& start, const Vector3& end, Array<RayCastHit>& results, uint32 layerMask, bool hitTriggers)
{
    Vector3 directionToEnd = end - start;
    const Real distanceToEnd = directionToEnd.Length();
    if (distanceToEnd >= ZeroTolerance)
        directionToEnd /= distanceToEnd;
    return PhysicsBackend::RayCastAll(_scene, start, directionToEnd, results, (float)distanceToEnd, layerMask, hitTriggers);
}

bool PhysicsScene::RayCast(const Vector3& origin, const Vector3& direction, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::RayCast(_scene, origin, direction, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::RayCast(const Vector3& origin, const Vector3& direction, RayCastHit& hitInfo, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::RayCast(_scene, origin, direction, hitInfo, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::RayCastAll(const Vector3& origin, const Vector3& direction, Array<RayCastHit>& results, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::RayCastAll(_scene, origin, direction, results, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::BoxCast(const Vector3& center, const Vector3& halfExtents, const Vector3& direction, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::BoxCast(_scene, center, halfExtents, direction, rotation, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::BoxCast(const Vector3& center, const Vector3& halfExtents, const Vector3& direction, RayCastHit& hitInfo, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::BoxCast(_scene, center, halfExtents, direction, hitInfo, rotation, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::BoxCastAll(const Vector3& center, const Vector3& halfExtents, const Vector3& direction, Array<RayCastHit>& results, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::BoxCastAll(_scene, center, halfExtents, direction, results, rotation, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::SphereCast(const Vector3& center, const float radius, const Vector3& direction, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::SphereCast(_scene, center, radius, direction, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::SphereCast(const Vector3& center, const float radius, const Vector3& direction, RayCastHit& hitInfo, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::SphereCast(_scene, center, radius, direction, hitInfo, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::SphereCastAll(const Vector3& center, const float radius, const Vector3& direction, Array<RayCastHit>& results, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::SphereCastAll(_scene, center, radius, direction, results, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::CapsuleCast(const Vector3& center, const float radius, const float height, const Vector3& direction, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::CapsuleCast(_scene, center, radius, height, direction, rotation, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::CapsuleCast(const Vector3& center, const float radius, const float height, const Vector3& direction, RayCastHit& hitInfo, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::CapsuleCast(_scene, center, radius, height, direction, hitInfo, rotation, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::CapsuleCastAll(const Vector3& center, const float radius, const float height, const Vector3& direction, Array<RayCastHit>& results, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::CapsuleCastAll(_scene, center, radius, height, direction, results, rotation, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::ConvexCast(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, const Vector3& direction, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::ConvexCast(_scene, center, convexMesh, scale, direction, rotation, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::ConvexCast(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, const Vector3& direction, RayCastHit& hitInfo, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::ConvexCast(_scene, center, convexMesh, scale, direction, hitInfo, rotation, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::ConvexCastAll(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, const Vector3& direction, Array<RayCastHit>& results, const Quaternion& rotation, const float maxDistance, uint32 layerMask, bool hitTriggers)
{
    CHECK_RETURN_DEBUG(direction.IsNormalized(), false);
    return PhysicsBackend::ConvexCastAll(_scene, center, convexMesh, scale, direction, results, rotation, maxDistance, layerMask, hitTriggers);
}

bool PhysicsScene::CheckBox(const Vector3& center, const Vector3& halfExtents, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return PhysicsBackend::CheckBox(_scene, center, halfExtents, rotation, layerMask, hitTriggers);
}

bool PhysicsScene::CheckSphere(const Vector3& center, const float radius, uint32 layerMask, bool hitTriggers)
{
    return PhysicsBackend::CheckSphere(_scene, center, radius, layerMask, hitTriggers);
}

bool PhysicsScene::CheckCapsule(const Vector3& center, const float radius, const float height, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return PhysicsBackend::CheckCapsule(_scene, center, radius, height, rotation, layerMask, hitTriggers);
}

bool PhysicsScene::CheckConvex(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return PhysicsBackend::CheckConvex(_scene, center, convexMesh, scale, rotation, layerMask, hitTriggers);
}

bool PhysicsScene::OverlapBox(const Vector3& center, const Vector3& halfExtents, Array<Collider*>& results, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    Array<PhysicsColliderActor*> tmp;
    if (PhysicsBackend::OverlapBox(_scene, center, halfExtents, tmp, rotation, layerMask, hitTriggers))
    {
        results.EnsureCapacity(tmp.Count());
        for (PhysicsColliderActor* e : tmp)
        {
            if (e && e->Is<Collider>())
                results.Add((Collider*)e);
        }
        return true;
    }
    return false;
}

bool PhysicsScene::OverlapSphere(const Vector3& center, const float radius, Array<Collider*>& results, uint32 layerMask, bool hitTriggers)
{
    Array<PhysicsColliderActor*> tmp;
    if (PhysicsBackend::OverlapSphere(_scene, center, radius, tmp, layerMask, hitTriggers))
    {
        results.EnsureCapacity(tmp.Count());
        for (PhysicsColliderActor* e : tmp)
        {
            if (e && e->Is<Collider>())
                results.Add((Collider*)e);
        }
        return true;
    }
    return false;
}

bool PhysicsScene::OverlapCapsule(const Vector3& center, const float radius, const float height, Array<Collider*>& results, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    Array<PhysicsColliderActor*> tmp;
    if (PhysicsBackend::OverlapCapsule(_scene, center, radius, height, tmp, rotation, layerMask, hitTriggers))
    {
        results.EnsureCapacity(tmp.Count());
        for (PhysicsColliderActor* e : tmp)
        {
            if (e && e->Is<Collider>())
                results.Add((Collider*)e);
        }
        return true;
    }
    return false;
}

bool PhysicsScene::OverlapConvex(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, Array<Collider*>& results, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    Array<PhysicsColliderActor*> tmp;
    if (PhysicsBackend::OverlapConvex(_scene, center, convexMesh, scale, tmp, rotation, layerMask, hitTriggers))
    {
        results.EnsureCapacity(tmp.Count());
        for (PhysicsColliderActor* e : tmp)
        {
            if (e && e->Is<Collider>())
                results.Add((Collider*)e);
        }
        return true;
    }
    return false;
}

bool PhysicsScene::OverlapBox(const Vector3& center, const Vector3& halfExtents, Array<PhysicsColliderActor*>& results, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return PhysicsBackend::OverlapBox(_scene, center, halfExtents, results, rotation, layerMask, hitTriggers);
}

bool PhysicsScene::OverlapSphere(const Vector3& center, const float radius, Array<PhysicsColliderActor*>& results, uint32 layerMask, bool hitTriggers)
{
    return PhysicsBackend::OverlapSphere(_scene, center, radius, results, layerMask, hitTriggers);
}

bool PhysicsScene::OverlapCapsule(const Vector3& center, const float radius, const float height, Array<PhysicsColliderActor*>& results, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return PhysicsBackend::OverlapCapsule(_scene, center, radius, height, results, rotation, layerMask, hitTriggers);
}

bool PhysicsScene::OverlapConvex(const Vector3& center, const CollisionData* convexMesh, const Vector3& scale, Array<PhysicsColliderActor*>& results, const Quaternion& rotation, uint32 layerMask, bool hitTriggers)
{
    return PhysicsBackend::OverlapConvex(_scene, center, convexMesh, scale, results, rotation, layerMask, hitTriggers);
}
