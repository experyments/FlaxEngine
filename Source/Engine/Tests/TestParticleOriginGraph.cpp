// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Particles/Graph/CPU/ParticleEmitterGraph.CPU.h"
#include <ThirdParty/catch2/catch.hpp>

namespace
{
    void SetupOriginGraphNode(ParticleEmitterGraphCPUNode& node, uint32 id, uint32 type, int32 boxCount)
    {
        node.ID = id;
        node.Type = type;
        node.Boxes.Resize(boxCount);
        for (int32 i = 0; i < boxCount; i++)
        {
            node.Boxes[i].Parent = &node;
            node.Boxes[i].ID = (byte)i;
        }
    }

    ParticleOriginGraphValidation CheckOriginGraph(ParticleEmitterGraphCPUNode* initializer,
                                                   ParticleEmitterGraphCPUNode* updater = nullptr,
                                                   ParticleEmitterGraphCPUNode* renderer = nullptr,
                                                   ParticlesSimulationSpace space = ParticlesSimulationSpace::World,
                                                   bool requireConnectedPositions = false)
    {
        ParticleEmitterGraphCPUNode* init[] = { initializer };
        ParticleEmitterGraphCPUNode* update[] = { updater };
        ParticleEmitterGraphCPUNode* render[] = { renderer };
        return ValidateParticleOriginGraphCPU(space, Span<ParticleEmitterGraphCPUNode*>(),
            Span<ParticleEmitterGraphCPUNode*>(init, initializer ? 1 : 0),
            Span<ParticleEmitterGraphCPUNode*>(update, updater ? 1 : 0),
            Span<ParticleEmitterGraphCPUNode*>(render, renderer ? 1 : 0), requireConnectedPositions);
    }
}

TEST_CASE("Particle origin graph compatibility warnings do not block valid graphs")
{
    CHECK_FALSE(IsParticleOriginGraphFatal(ParticleOriginGraphIssue::None));
    CHECK_FALSE(IsParticleOriginGraphFatal(ParticleOriginGraphIssue::UnsupportedModule));
    CHECK_FALSE(IsParticleOriginGraphFatal(ParticleOriginGraphIssue::UnsupportedPositionDefault));
    CHECK_FALSE(IsParticleOriginGraphFatal(ParticleOriginGraphIssue::UnsupportedPositionInput));
    CHECK_FALSE(IsParticleOriginGraphFatal(ParticleOriginGraphIssue::UnsupportedValueInput));
    CHECK_FALSE(IsParticleOriginGraphFatal(ParticleOriginGraphIssue::MissingPositionInitializer));
    CHECK(IsParticleOriginGraphFatal(ParticleOriginGraphIssue::NotWorldSpace));
    CHECK(IsParticleOriginGraphFatal(ParticleOriginGraphIssue::MalformedGraph));
    CHECK(IsParticleOriginGraphFatal(ParticleOriginGraphIssue::MissingPositionInput));
}

TEST_CASE("Particle origin graph accepts supported frame-safe inputs")
{
    ParticleEmitterGraphCPUNode shape, effectPosition, constant, collision;
    SetupOriginGraphNode(shape, 42, GRAPH_NODE_MAKE_TYPE(15, 202), 3);
    SetupOriginGraphNode(effectPosition, 43, GRAPH_NODE_MAKE_TYPE(14, 200), 1);
    SetupOriginGraphNode(constant, 44, GRAPH_NODE_MAKE_TYPE(2, 1), 1);
    SetupOriginGraphNode(collision, 45, GRAPH_NODE_MAKE_TYPE(15, 331), 7);

    CHECK(CheckOriginGraph(&shape).Issue == ParticleOriginGraphIssue::None);
    shape.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    shape.Boxes[1].Connections.Add(&constant.Boxes[0]);
    collision.Boxes[5].Connections.Add(&effectPosition.Boxes[0]);
    CHECK(CheckOriginGraph(&shape, &collision).Issue == ParticleOriginGraphIssue::None);
}

TEST_CASE("GPU particle origin graph requires explicit position inputs")
{
    ParticleEmitterGraphCPUNode shape, effectPosition, collision;
    SetupOriginGraphNode(shape, 42, GRAPH_NODE_MAKE_TYPE(15, 202), 3);
    SetupOriginGraphNode(effectPosition, 43, GRAPH_NODE_MAKE_TYPE(14, 200), 1);
    SetupOriginGraphNode(collision, 44, GRAPH_NODE_MAKE_TYPE(15, 331), 7);

    CHECK(CheckOriginGraph(&shape).Issue == ParticleOriginGraphIssue::None);
    auto result = CheckOriginGraph(&shape, nullptr, nullptr, ParticlesSimulationSpace::World, true);
    CHECK(result.Issue == ParticleOriginGraphIssue::UnsupportedPositionDefault);
    CHECK(result.NodeId == 42);
    CHECK(result.BoxId == 0);
    shape.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    CHECK(CheckOriginGraph(&shape, nullptr, nullptr, ParticlesSimulationSpace::World, true).Issue == ParticleOriginGraphIssue::None);
    result = CheckOriginGraph(&shape, &collision, nullptr, ParticlesSimulationSpace::World, true);
    CHECK(result.Issue == ParticleOriginGraphIssue::UnsupportedPositionDefault);
    CHECK(result.NodeId == 44);
    CHECK(result.BoxId == 5);
    collision.Boxes[5].Connections.Add(&effectPosition.Boxes[0]);
    CHECK(CheckOriginGraph(&shape, &collision, nullptr, ParticlesSimulationSpace::World, true).Issue == ParticleOriginGraphIssue::None);
}

TEST_CASE("GPU particle origin graph accepts depth collision without treating thickness as a position")
{
    ParticleEmitterGraphCPUNode shape, effectPosition, depthCollision, constant;
    SetupOriginGraphNode(shape, 1, GRAPH_NODE_MAKE_TYPE(15, 250), 1);
    SetupOriginGraphNode(effectPosition, 2, GRAPH_NODE_MAKE_TYPE(14, 200), 1);
    SetupOriginGraphNode(depthCollision, 3, GRAPH_NODE_MAKE_TYPE(15, 334), 6);
    SetupOriginGraphNode(constant, 4, GRAPH_NODE_MAKE_TYPE(2, 1), 1);
    shape.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    depthCollision.Boxes[5].Connections.Add(&constant.Boxes[0]);
    CHECK(CheckOriginGraph(&shape, &depthCollision, nullptr, ParticlesSimulationSpace::World, true).Issue == ParticleOriginGraphIssue::None);
    CHECK(CheckOriginGraph(&shape, &depthCollision).Issue == ParticleOriginGraphIssue::UnsupportedModule);
    depthCollision.Boxes[5].Connections.Clear();
    depthCollision.Boxes[5].Connections.Add(&effectPosition.Boxes[0]);
    CHECK(CheckOriginGraph(&shape, &depthCollision, nullptr, ParticlesSimulationSpace::World, true).Issue == ParticleOriginGraphIssue::UnsupportedValueInput);
}

TEST_CASE("Particle origin spawn expressions cannot access particle buffers")
{
    ParticleEmitterGraphCPUNode spawn, shape, effectPosition, particleValue, constant;
    SetupOriginGraphNode(spawn, 1, GRAPH_NODE_MAKE_TYPE(15, 100), 1);
    SetupOriginGraphNode(shape, 2, GRAPH_NODE_MAKE_TYPE(15, 250), 1);
    SetupOriginGraphNode(effectPosition, 3, GRAPH_NODE_MAKE_TYPE(14, 200), 1);
    SetupOriginGraphNode(particleValue, 4, GRAPH_NODE_MAKE_TYPE(14, 102), 1);
    SetupOriginGraphNode(constant, 5, GRAPH_NODE_MAKE_TYPE(2, 3), 1);
    shape.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    spawn.Boxes[0].Connections.Add(&particleValue.Boxes[0]);
    ParticleEmitterGraphCPUNode* spawnModules[] = { &spawn };
    ParticleEmitterGraphCPUNode* initModules[] = { &shape };
    const auto validate = [&]()
    {
        return ValidateParticleOriginGraphCPU(ParticlesSimulationSpace::World,
            Span<ParticleEmitterGraphCPUNode*>(spawnModules, 1), Span<ParticleEmitterGraphCPUNode*>(initModules, 1),
            Span<ParticleEmitterGraphCPUNode*>(), Span<ParticleEmitterGraphCPUNode*>(), true);
    };
    auto result = validate();
    CHECK(result.Issue == ParticleOriginGraphIssue::UnsupportedValueInput);
    CHECK(result.NodeId == 1);
    CHECK(result.BoxId == 0);
    particleValue.Type = GRAPH_NODE_MAKE_TYPE(14, 302);
    CHECK(validate().Issue == ParticleOriginGraphIssue::UnsupportedValueInput);
    spawn.Boxes[0].Connections.Clear();
    spawn.Boxes[0].Connections.Add(&constant.Boxes[0]);
    CHECK(validate().Issue == ParticleOriginGraphIssue::None);
}

TEST_CASE("Particle origin graph rejects unsafe position and value expressions")
{
    ParticleEmitterGraphCPUNode shape, effectPosition, constant, math;
    SetupOriginGraphNode(shape, 42, GRAPH_NODE_MAKE_TYPE(15, 202), 3);
    SetupOriginGraphNode(effectPosition, 43, GRAPH_NODE_MAKE_TYPE(14, 200), 1);
    SetupOriginGraphNode(constant, 44, GRAPH_NODE_MAKE_TYPE(2, 5), 1);
    SetupOriginGraphNode(math, 45, GRAPH_NODE_MAKE_TYPE(3, 7), 1);

    shape.Boxes[0].Connections.Add(&constant.Boxes[0]);
    auto result = CheckOriginGraph(&shape);
    CHECK(result.Issue == ParticleOriginGraphIssue::UnsupportedPositionInput);
    CHECK(result.NodeId == 42);
    CHECK(result.BoxId == 0);

    shape.Boxes[0].Connections.Clear();
    shape.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    shape.Boxes[1].Connections.Add(&effectPosition.Boxes[0]);
    result = CheckOriginGraph(&shape);
    CHECK(result.Issue == ParticleOriginGraphIssue::UnsupportedValueInput);
    CHECK(result.BoxId == 1);

    shape.Boxes[1].Connections.Clear();
    shape.Boxes[1].Connections.Add(&math.Boxes[0]);
    CHECK(CheckOriginGraph(&shape).Issue == ParticleOriginGraphIssue::UnsupportedValueInput);
}

TEST_CASE("Particle origin graph supports normalized absolute effect directions")
{
    ParticleEmitterGraphCPUNode shape, effectPosition, force, negate, normalize, multiply, constant, offset;
    SetupOriginGraphNode(shape, 1, GRAPH_NODE_MAKE_TYPE(15, 250), 1);
    SetupOriginGraphNode(effectPosition, 2, GRAPH_NODE_MAKE_TYPE(14, 200), 1);
    SetupOriginGraphNode(force, 3, GRAPH_NODE_MAKE_TYPE(15, 301), 1);
    SetupOriginGraphNode(negate, 4, GRAPH_NODE_MAKE_TYPE(3, 27), 2);
    SetupOriginGraphNode(normalize, 5, GRAPH_NODE_MAKE_TYPE(3, 12), 2);
    SetupOriginGraphNode(multiply, 6, GRAPH_NODE_MAKE_TYPE(3, 3), 3);
    SetupOriginGraphNode(constant, 7, GRAPH_NODE_MAKE_TYPE(2, 1), 1);
    SetupOriginGraphNode(offset, 8, GRAPH_NODE_MAKE_TYPE(3, 1), 3);
    multiply.Values.Resize(2);
    offset.Values.Resize(2);
    shape.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    force.Boxes[0].Connections.Add(&multiply.Boxes[2]);
    multiply.Boxes[0].Connections.Add(&normalize.Boxes[1]);
    multiply.Boxes[1].Connections.Add(&constant.Boxes[0]);
    normalize.Boxes[0].Connections.Add(&negate.Boxes[1]);
    negate.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    CHECK(CheckOriginGraph(&shape, &force).Issue == ParticleOriginGraphIssue::None);
    CHECK(CheckOriginGraph(&shape, &force, nullptr, ParticlesSimulationSpace::World, true).Issue == ParticleOriginGraphIssue::None);
    ParticleEmitterGraphCPUNode* init[] = { &shape };
    ParticleEmitterGraphCPUNode* update[] = { &force };
    CHECK(ValidateParticleOriginGraphCPU(ParticlesSimulationSpace::World, Span<ParticleEmitterGraphCPUNode*>(),
        Span<ParticleEmitterGraphCPUNode*>(init, 1), Span<ParticleEmitterGraphCPUNode*>(update, 1),
        Span<ParticleEmitterGraphCPUNode*>(), true, false).Issue == ParticleOriginGraphIssue::UnsupportedValueInput);
    normalize.Boxes[0].Connections.Clear();
    normalize.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    CHECK(CheckOriginGraph(&shape, &force).Issue == ParticleOriginGraphIssue::None);
    normalize.Boxes[0].Connections.Clear();
    normalize.Boxes[0].Connections.Add(&negate.Boxes[1]);
    negate.Boxes[0].Connections.Clear();
    negate.Boxes[0].Connections.Add(&offset.Boxes[2]);
    offset.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    offset.Boxes[1].Connections.Add(&constant.Boxes[0]);
    CHECK(CheckOriginGraph(&shape, &force).Issue == ParticleOriginGraphIssue::UnsupportedValueInput);
    negate.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    CHECK(CheckOriginGraph(&shape, &force).Issue == ParticleOriginGraphIssue::UnsupportedValueInput);
}

TEST_CASE("Particle origin graph accepts random ranges only with invariant bounds")
{
    ParticleEmitterGraphCPUNode shape, effectPosition, velocity, randomRange, constant, particleValue;
    SetupOriginGraphNode(shape, 1, GRAPH_NODE_MAKE_TYPE(15, 250), 1);
    SetupOriginGraphNode(effectPosition, 2, GRAPH_NODE_MAKE_TYPE(14, 200), 1);
    SetupOriginGraphNode(velocity, 3, GRAPH_NODE_MAKE_TYPE(15, 251), 1);
    SetupOriginGraphNode(randomRange, 4, GRAPH_NODE_MAKE_TYPE(14, 213), 3);
    SetupOriginGraphNode(constant, 5, GRAPH_NODE_MAKE_TYPE(2, 1), 1);
    SetupOriginGraphNode(particleValue, 6, GRAPH_NODE_MAKE_TYPE(14, 102), 1);
    randomRange.Values.Resize(2);
    shape.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    velocity.Boxes[0].Connections.Add(&randomRange.Boxes[0]);
    ParticleEmitterGraphCPUNode* init[] = { &shape, &velocity };
    const auto validate = [&]()
    {
        return ValidateParticleOriginGraphCPU(ParticlesSimulationSpace::World, Span<ParticleEmitterGraphCPUNode*>(),
            Span<ParticleEmitterGraphCPUNode*>(init, 2), Span<ParticleEmitterGraphCPUNode*>(), Span<ParticleEmitterGraphCPUNode*>(), true);
    };
    for (uint32 type = 213; type <= 216; type++)
    {
        randomRange.Type = GRAPH_NODE_MAKE_TYPE(14, type);
        CHECK(validate().Issue == ParticleOriginGraphIssue::None);
    }
    randomRange.Boxes[1].Connections.Add(&constant.Boxes[0]);
    CHECK(validate().Issue == ParticleOriginGraphIssue::None);
    randomRange.Boxes[2].Connections.Add(&effectPosition.Boxes[0]);
    CHECK(validate().Issue == ParticleOriginGraphIssue::UnsupportedValueInput);
    randomRange.Boxes[2].Connections.Clear();
    randomRange.Boxes[2].Connections.Add(&particleValue.Boxes[0]);
    CHECK(validate().Issue == ParticleOriginGraphIssue::None);
    randomRange.Boxes[2].Connections.Add(&constant.Boxes[0]);
    CHECK(validate().Issue == ParticleOriginGraphIssue::MalformedGraph);
}

TEST_CASE("Particle origin graph accepts color gradients with invariant time")
{
    ParticleEmitterGraphCPUNode shape, effectPosition, age, gradient;
    SetupOriginGraphNode(shape, 1, GRAPH_NODE_MAKE_TYPE(15, 202), 2);
    SetupOriginGraphNode(effectPosition, 2, GRAPH_NODE_MAKE_TYPE(14, 200), 1);
    SetupOriginGraphNode(age, 3, GRAPH_NODE_MAKE_TYPE(14, 110), 1);
    SetupOriginGraphNode(gradient, 4, GRAPH_NODE_MAKE_TYPE(7, 10), 2);
    gradient.Values.Resize(3);
    gradient.Values[0] = 1;
    shape.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    shape.Boxes[1].Connections.Add(&gradient.Boxes[1]);
    gradient.Boxes[0].Connections.Add(&age.Boxes[0]);
    CHECK(CheckOriginGraph(&shape, nullptr, nullptr, ParticlesSimulationSpace::World, true).Issue == ParticleOriginGraphIssue::None);
    gradient.Boxes[0].Connections.Clear();
    gradient.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    CHECK(CheckOriginGraph(&shape).Issue == ParticleOriginGraphIssue::UnsupportedValueInput);
    gradient.Values[0] = 2;
    CHECK(CheckOriginGraph(&shape).Issue == ParticleOriginGraphIssue::MalformedGraph);
}

TEST_CASE("Particle origin graph supports position plus or minus invariant offsets")
{
    ParticleEmitterGraphCPUNode shape, effectPosition, offset, random, scale, positionMath, nested;
    SetupOriginGraphNode(shape, 1, GRAPH_NODE_MAKE_TYPE(15, 202), 3);
    SetupOriginGraphNode(effectPosition, 2, GRAPH_NODE_MAKE_TYPE(14, 200), 1);
    SetupOriginGraphNode(offset, 3, GRAPH_NODE_MAKE_TYPE(2, 5), 1);
    SetupOriginGraphNode(random, 4, GRAPH_NODE_MAKE_TYPE(14, 210), 1);
    SetupOriginGraphNode(scale, 5, GRAPH_NODE_MAKE_TYPE(3, 3), 3);
    SetupOriginGraphNode(positionMath, 6, GRAPH_NODE_MAKE_TYPE(3, 1), 3);
    SetupOriginGraphNode(nested, 7, GRAPH_NODE_MAKE_TYPE(3, 2), 3);
    scale.Values.Resize(2);
    positionMath.Values.Resize(2);
    nested.Values.Resize(2);
    scale.Boxes[0].Connections.Add(&random.Boxes[0]);
    scale.Boxes[1].Connections.Add(&offset.Boxes[0]);
    positionMath.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    positionMath.Boxes[1].Connections.Add(&scale.Boxes[2]);
    nested.Boxes[0].Connections.Add(&positionMath.Boxes[2]);
    nested.Boxes[1].Connections.Add(&offset.Boxes[0]);
    shape.Boxes[0].Connections.Add(&nested.Boxes[2]);
    shape.Boxes[1].Connections.Add(&scale.Boxes[2]);
    CHECK(CheckOriginGraph(&shape).Issue == ParticleOriginGraphIssue::None);
    CHECK(CheckOriginGraph(&shape, nullptr, nullptr, ParticlesSimulationSpace::World, true).Issue == ParticleOriginGraphIssue::None);
    positionMath.Type = GRAPH_NODE_MAKE_TYPE(3, 2);
    CHECK(CheckOriginGraph(&shape).Issue == ParticleOriginGraphIssue::None);
    positionMath.Boxes[1].Connections.Clear();
    CHECK(CheckOriginGraph(&shape).Issue == ParticleOriginGraphIssue::None);
}

TEST_CASE("Particle origin graph rejects unsafe and malformed offset expressions")
{
    ParticleEmitterGraphCPUNode shape, effectPosition, offset, math;
    SetupOriginGraphNode(shape, 1, GRAPH_NODE_MAKE_TYPE(15, 250), 1);
    SetupOriginGraphNode(effectPosition, 2, GRAPH_NODE_MAKE_TYPE(14, 200), 1);
    SetupOriginGraphNode(offset, 3, GRAPH_NODE_MAKE_TYPE(2, 5), 1);
    SetupOriginGraphNode(math, 4, GRAPH_NODE_MAKE_TYPE(3, 1), 3);
    math.Values.Resize(2);
    shape.Boxes[0].Connections.Add(&math.Boxes[2]);
    math.Boxes[0].Connections.Add(&offset.Boxes[0]);
    math.Boxes[1].Connections.Add(&effectPosition.Boxes[0]);
    CHECK(CheckOriginGraph(&shape).Issue == ParticleOriginGraphIssue::UnsupportedPositionInput);
    math.Type = GRAPH_NODE_MAKE_TYPE(3, 2);
    CHECK(CheckOriginGraph(&shape).Issue == ParticleOriginGraphIssue::UnsupportedPositionInput);
    math.Boxes[0].Connections.Clear();
    math.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    CHECK(CheckOriginGraph(&shape).Issue == ParticleOriginGraphIssue::UnsupportedPositionInput);
    math.Boxes[1].Connections.Clear();
    math.Boxes[1].Connections.Add(&offset.Boxes[0]);
    math.Type = GRAPH_NODE_MAKE_TYPE(3, 3);
    CHECK(CheckOriginGraph(&shape).Issue == ParticleOriginGraphIssue::UnsupportedPositionInput);
    math.Type = GRAPH_NODE_MAKE_TYPE(3, 1);
    math.Boxes[1].Connections.Add(&offset.Boxes[0]);
    auto result = CheckOriginGraph(&shape);
    CHECK(result.Issue == ParticleOriginGraphIssue::MalformedGraph);
    CHECK(result.NodeId == 1);
    CHECK(result.BoxId == 0);
    math.Boxes[1].Connections.Clear();
    math.Boxes[1].Connections.Add(&math.Boxes[2]);
    CHECK(CheckOriginGraph(&shape).Issue == ParticleOriginGraphIssue::UnsupportedPositionInput);
}

TEST_CASE("Particle origin graph checks every supported position input")
{
    ParticleEmitterGraphCPUNode shape, effectPosition, constant, update;
    SetupOriginGraphNode(shape, 10, GRAPH_NODE_MAKE_TYPE(15, 202), 2);
    SetupOriginGraphNode(effectPosition, 11, GRAPH_NODE_MAKE_TYPE(14, 200), 1);
    SetupOriginGraphNode(constant, 12, GRAPH_NODE_MAKE_TYPE(2, 5), 1);
    SetupOriginGraphNode(update, 13, GRAPH_NODE_MAKE_TYPE(15, 305), 6);
    shape.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);

    const uint16 initTypes[] = { 202, 203, 204, 205, 206, 207, 208, 209, 210, 211, 214, 250 };
    for (const uint16 type : initTypes)
    {
        shape.Type = GRAPH_NODE_MAKE_TYPE(15, type);
        shape.Boxes[1].Connections.Clear();
        if (type == 209)
            shape.Boxes[1].Connections.Add(&effectPosition.Boxes[0]);
        CHECK(CheckOriginGraph(&shape).Issue == ParticleOriginGraphIssue::None);
        const int32 positionBox = type == 209 ? 1 : 0;
        shape.Boxes[positionBox].Connections.Clear();
        shape.Boxes[positionBox].Connections.Add(&constant.Boxes[0]);
        const auto result = CheckOriginGraph(&shape);
        CHECK(result.Issue == ParticleOriginGraphIssue::UnsupportedPositionInput);
        CHECK(result.BoxId == positionBox);
        shape.Boxes[positionBox].Connections.Clear();
        shape.Boxes[0].Connections.Clear();
        shape.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    }

    shape.Type = GRAPH_NODE_MAKE_TYPE(15, 250);
    shape.Boxes[1].Connections.Clear();
    const uint16 updateTypes[] = { 305, 306, 307, 330, 331, 332, 333, 350 };
    for (const uint16 type : updateTypes)
    {
        update.Type = GRAPH_NODE_MAKE_TYPE(15, type);
        const int32 positionBox = type >= 330 && type <= 333 ? 5 : 0;
        update.Boxes[positionBox].Connections.Add(&effectPosition.Boxes[0]);
        CHECK(CheckOriginGraph(&shape, &update).Issue == ParticleOriginGraphIssue::None);
        update.Boxes[positionBox].Connections.Clear();
        update.Boxes[positionBox].Connections.Add(&constant.Boxes[0]);
        const auto result = CheckOriginGraph(&shape, &update);
        CHECK(result.Issue == ParticleOriginGraphIssue::UnsupportedPositionInput);
        CHECK(result.NodeId == 13);
        CHECK(result.BoxId == positionBox);
        update.Boxes[positionBox].Connections.Clear();
    }
}

TEST_CASE("Particle origin graph rejects unsupported or malformed modules")
{
    ParticleEmitterGraphCPUNode shape, unsupported, line, effectPosition, sorter;
    SetupOriginGraphNode(shape, 1, GRAPH_NODE_MAKE_TYPE(15, 250), 1);
    SetupOriginGraphNode(unsupported, 2, GRAPH_NODE_MAKE_TYPE(15, 302), 1);
    SetupOriginGraphNode(line, 3, GRAPH_NODE_MAKE_TYPE(15, 209), 1);
    SetupOriginGraphNode(effectPosition, 4, GRAPH_NODE_MAKE_TYPE(14, 200), 1);
    SetupOriginGraphNode(sorter, 5, GRAPH_NODE_MAKE_TYPE(15, 402), 0);
    sorter.Values.Resize(3);
    sorter.Values[2] = (int32)ParticleSortMode::CustomAscending;

    CHECK(CheckOriginGraph(nullptr).Issue == ParticleOriginGraphIssue::MissingPositionInitializer);
    CHECK(CheckOriginGraph(&shape, nullptr, nullptr, ParticlesSimulationSpace::Local).Issue == ParticleOriginGraphIssue::NotWorldSpace);
    shape.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    auto result = CheckOriginGraph(&shape, &unsupported);
    CHECK(result.Issue == ParticleOriginGraphIssue::UnsupportedModule);
    CHECK(result.NodeId == 2);
    CHECK(result.BoxId == -1);
    result = CheckOriginGraph(&line);
    CHECK(result.Issue == ParticleOriginGraphIssue::MissingPositionInput);
    CHECK(result.BoxId == 1);
    CHECK(CheckOriginGraph(&shape, nullptr, &sorter).Issue == ParticleOriginGraphIssue::UnsupportedModule);

    shape.Boxes[0].Connections.Add(&effectPosition.Boxes[0]);
    result = CheckOriginGraph(&shape);
    CHECK(result.Issue == ParticleOriginGraphIssue::MalformedGraph);
    CHECK(result.NodeId == 1);
    CHECK(result.BoxId == 0);
}
