// Copyright (c) Wojciech Figat. All rights reserved.

#include "Engine/Content/Content.h"
#include "Engine/Core/Math/Vector3.h"
#include "Engine/Core/Types/String.h"
#include "Engine/Core/Types/StringView.h"
#include "Engine/Core/ScopeExit.h"
#include "Engine/Graphics/RenderView.h"
#include "Engine/Level/Actors/ExponentialHeightFog.h"
#include "Engine/Level/Actors/QuadSphere.h"
#include "Engine/Level/Actors/Sky.h"
#include "Engine/Level/LargeWorlds.h"
#include "Engine/Level/Tags.h"
#include "Engine/Renderer/Lighting/PlanetCloudDetailNoise.h"
#include "Engine/Renderer/Lighting/PlanetCloudTemporal.h"
#include "Engine/Serialization/ISerializeModifier.h"
#include "Engine/Serialization/JsonWriters.h"
#include <ThirdParty/catch2/catch.hpp>
#include <limits>

FLAXENGINE_API void QuadSphereTestMaterialWeights(double height, double beachWidth, float smoothing, const byte* layers,
                                                  const bool* continuing, byte* material, double* placement, double& flattened);
FLAXENGINE_API bool QuadSphereTestBuildPatch(const QuadSphereActor& planet, int32 face, int32 x, int32 y,
                                             Array<Double3>& vertices, Array<Float3>& normals);

TEST_CASE("Native quad sphere grid terrain smoothing")
{
    auto* planet = ScriptingObject::NewObject<QuadSphereActor>();
    REQUIRE(planet);
    SCOPE_EXIT { planet->DeleteObject(); };
    CHECK(planet->TerrainSmoothingStrength == 0.0f);
    CHECK(planet->TerrainSmoothingKernel == QuadSphereTerrainSmoothingKernel::ThreeByThree);
    ISerializeModifier modifier;
    ISerializable::SerializeDocument legacy;
    legacy.Parse("{}");
    REQUIRE_FALSE(legacy.HasParseError());
    planet->Deserialize(legacy, &modifier);
    CHECK(planet->TerrainSmoothingStrength == 0.0f);
    CHECK(planet->TerrainSmoothingKernel == QuadSphereTerrainSmoothingKernel::ThreeByThree);

    planet->Radius = 10000.0;
    planet->PatchResolution = 8;
    planet->ChunksPerPatch = 2;
    planet->SkirtDepth = 0.0f;
    planet->NoiseHeight = 1000.0f;
    planet->NoiseFrequency = 12.0f;
    planet->NoiseOctaves = 4;
    planet->BeachWidth = 0.0;
    Array<Double3> raw, filtered, half, adjacent, otherFace;
    Array<Float3> normals, adjacentNormals, otherNormals;
    REQUIRE(QuadSphereTestBuildPatch(*planet, 0, 0, 0, raw, normals));
    REQUIRE(raw.Count() == 81);
    const int32 weights3[3] = { 1, 2, 1 };
    const int32 weights5[5] = { 1, 4, 6, 4, 1 };
    for (int32 radius = 1; radius <= 2; radius++)
    {
        planet->TerrainSmoothingKernel = radius == 1 ? QuadSphereTerrainSmoothingKernel::ThreeByThree : QuadSphereTerrainSmoothingKernel::FiveByFive;
        planet->TerrainSmoothingStrength = 0.0f;
        REQUIRE(QuadSphereTestBuildPatch(*planet, 0, 0, 0, filtered, normals));
        CHECK((filtered[4 * 9 + 4] - raw[4 * 9 + 4]).Length() < 0.001);
        planet->TerrainSmoothingStrength = 0.5f;
        REQUIRE(QuadSphereTestBuildPatch(*planet, 0, 0, 0, half, normals));
        planet->TerrainSmoothingStrength = 1.0f;
        REQUIRE(QuadSphereTestBuildPatch(*planet, 0, 0, 0, filtered, normals));
        REQUIRE(QuadSphereTestBuildPatch(*planet, 0, 1, 0, adjacent, adjacentNormals));
        REQUIRE(QuadSphereTestBuildPatch(*planet, 4, 1, 0, otherFace, otherNormals));
        const int32* weights = radius == 1 ? weights3 : weights5;
        double sum = 0.0;
        for (int32 dy = -radius; dy <= radius; dy++)
            for (int32 dx = -radius; dx <= radius; dx++)
                sum += raw[(4 + dy) * 9 + 4 + dx].Length() * weights[dy + radius] * weights[dx + radius];
        CHECK(filtered[4 * 9 + 4].Length() == Approx(sum / (radius == 1 ? 16.0 : 256.0)).margin(0.01));
        CHECK(half[4 * 9 + 4].Length() == Approx((raw[4 * 9 + 4].Length() + filtered[4 * 9 + 4].Length()) * 0.5).margin(0.01));
        for (int32 y = 0; y <= 8; y++)
        {
            CHECK((filtered[y * 9 + 8] - adjacent[y * 9]).Length() < 0.01);
            CHECK((normals[y * 9 + 8] - adjacentNormals[y * 9]).Length() < 0.001f);
            CHECK((filtered[y * 9] - otherFace[y * 9 + 8]).Length() < 0.01);
        }
    }
    rapidjson_flax::StringBuffer buffer;
    CompactJsonWriter writer(buffer);
    writer.StartObject();
    planet->Serialize(writer, nullptr);
    writer.EndObject();
    ISerializable::SerializeDocument data;
    data.Parse(buffer.GetString(), buffer.GetSize());
    REQUIRE_FALSE(data.HasParseError());
    auto* restored = ScriptingObject::NewObject<QuadSphereActor>();
    REQUIRE(restored);
    SCOPE_EXIT { restored->DeleteObject(); };
    restored->Deserialize(data, &modifier);
    CHECK(restored->TerrainSmoothingStrength == Approx(1.0f));
    CHECK(restored->TerrainSmoothingKernel == QuadSphereTerrainSmoothingKernel::FiveByFive);
}

TEST_CASE("Native quad sphere foliage collision configuration")
{
    QuadSphereFoliageConfig legacy;
    ISerializable::SerializeDocument oldData;
    oldData.Parse("{}");
    REQUIRE_FALSE(oldData.HasParseError());
    ISerializeModifier modifier;
    legacy.Deserialize(oldData, &modifier);
    CHECK(legacy.CollisionData.Get() == nullptr);
    CHECK(legacy.CollisionSize == Float3::Zero);

    auto* collision = Content::CreateVirtualAsset<CollisionData>();
    REQUIRE(collision);
    SCOPE_EXIT { Content::DeleteAsset(collision); };
    QuadSphereFoliageConfig settings;
    settings.CollisionData = collision;
    settings.CollisionSize = Float3(2, 4, 6);
    settings.CollisionOffset = Float3(1, 2, 3);
    settings.CollisionDistance = 250.0;
    settings.MaxColliders = 8;
    rapidjson_flax::StringBuffer buffer;
    CompactJsonWriter writer(buffer);
    writer.StartObject();
    settings.Serialize(writer, nullptr);
    writer.EndObject();

    ISerializable::SerializeDocument data;
    data.Parse(buffer.GetString(), buffer.GetSize());
    REQUIRE_FALSE(data.HasParseError());
    QuadSphereFoliageConfig restored;
    restored.Deserialize(data, &modifier);
    CHECK(restored.CollisionData.Get() == collision);
    CHECK(restored.CollisionSize == settings.CollisionSize);
    CHECK(restored.CollisionOffset == settings.CollisionOffset);
    CHECK(restored.CollisionDistance == settings.CollisionDistance);
    CHECK(restored.MaxColliders == settings.MaxColliders);
}

TEST_CASE("Native quad sphere foliage random orientation serialization")
{
    ISerializeModifier modifier;
    ISerializable::SerializeDocument oldData;
    oldData.Parse("{}");
    REQUIRE_FALSE(oldData.HasParseError());
    QuadSphereFoliageConfig legacy;
    legacy.Deserialize(oldData, &modifier);
    CHECK_FALSE(legacy.RandomOrientation);

    QuadSphereFoliageConfig settings;
    settings.RandomOrientation = true;
    settings.AlignToGroundNormal = true;
    rapidjson_flax::StringBuffer buffer;
    CompactJsonWriter writer(buffer);
    writer.StartObject();
    settings.Serialize(writer, nullptr);
    writer.EndObject();

    ISerializable::SerializeDocument data;
    data.Parse(buffer.GetString(), buffer.GetSize());
    REQUIRE_FALSE(data.HasParseError());
    QuadSphereFoliageConfig restored;
    restored.Deserialize(data, &modifier);
    CHECK(restored.RandomOrientation);
    CHECK(restored.AlignToGroundNormal);
}

TEST_CASE("Native quad sphere biome underwater terrain serialization")
{
    ISerializeModifier modifier;
    ISerializable::SerializeDocument oldData;
    oldData.Parse("{}");
    REQUIRE_FALSE(oldData.HasParseError());
    QuadSphereBiomeTerrainNoise legacy;
    legacy.Deserialize(oldData, &modifier);
    CHECK_FALSE(legacy.ContinueBelowSeaLevel);

    QuadSphereBiomeTerrainNoise settings;
    settings.ContinueBelowSeaLevel = true;
    settings.Height = 125.0f;
    rapidjson_flax::StringBuffer buffer;
    CompactJsonWriter writer(buffer);
    writer.StartObject();
    settings.Serialize(writer, nullptr);
    writer.EndObject();

    ISerializable::SerializeDocument data;
    data.Parse(buffer.GetString(), buffer.GetSize());
    REQUIRE_FALSE(data.HasParseError());
    QuadSphereBiomeTerrainNoise restored;
    restored.Deserialize(data, &modifier);
    CHECK(restored.ContinueBelowSeaLevel);
    CHECK(restored.Height == settings.Height);
}

TEST_CASE("Native quad sphere biome underwater material serialization")
{
    ISerializeModifier modifier;
    ISerializable::SerializeDocument oldData;
    oldData.Parse("{}");
    REQUIRE_FALSE(oldData.HasParseError());
    QuadSphereBiomeLayer legacy;
    legacy.Deserialize(oldData, &modifier);
    CHECK_FALSE(legacy.ContinueMaterialBelowSeaLevel);

    QuadSphereBiomeLayer settings;
    settings.ContinueMaterialBelowSeaLevel = true;
    settings.Weight = 0.5f;
    rapidjson_flax::StringBuffer buffer;
    CompactJsonWriter writer(buffer);
    writer.StartObject();
    settings.Serialize(writer, nullptr);
    writer.EndObject();

    ISerializable::SerializeDocument data;
    data.Parse(buffer.GetString(), buffer.GetSize());
    REQUIRE_FALSE(data.HasParseError());
    QuadSphereBiomeLayer restored;
    restored.Deserialize(data, &modifier);
    CHECK(restored.ContinueMaterialBelowSeaLevel);
    CHECK(restored.Weight == settings.Weight);
}

TEST_CASE("Native quad sphere continuing biome material preserves its beach band weight")
{
    const byte layers[8] = { 0, 128, 127, 0, 0, 0, 0, 0 };
    bool continuing[8] = { false, true, false, false, false, false, false, false };
    byte material[8];
    double placement[8], flattened;
    for (double height : { -200.0, -50.0, 0.0, 50.0, 200.0 })
    {
        QuadSphereTestMaterialWeights(height, 100.0, 1.0f, layers, continuing, material, placement, flattened);
        const double beach = height <= 0.0 ? 1.0 : height < 100.0 ? 0.5 : 0.0;
        CHECK(material[1] == 128);
        CHECK(material[0] + material[1] + material[2] == 255);
        CHECK(placement[1] == Approx(128.0 / 255.0));
        CHECK(placement[2] == Approx(127.0 / 255.0 * (1.0 - beach)));
        CHECK(placement[0] == Approx(127.0 / 255.0 * beach));
        CHECK(material[0] / 255.0 == Approx(placement[0]).margin(1.0 / 255.0));
        CHECK(material[2] / 255.0 == Approx(placement[2]).margin(1.0 / 255.0));
        const double expectedHeight = height == -50.0 ? -25.0 : height == 50.0 ? 25.0 : height;
        CHECK(flattened == Approx(expectedHeight));
    }

    continuing[1] = false;
    QuadSphereTestMaterialWeights(0.0, 100.0, 1.0f, layers, continuing, material, placement, flattened);
    CHECK(material[0] == 255);
    CHECK(material[1] == 0);
    CHECK(material[2] == 0);
    CHECK(placement[0] == Approx(1.0));
    CHECK(placement[1] == Approx(0.0));

    continuing[1] = true;
    QuadSphereTestMaterialWeights(50.0, 100.0, 0.0f, layers, continuing, material, placement, flattened);
    CHECK(material[1] == 128);
    CHECK(placement[1] == Approx(128.0 / 255.0));
    CHECK(flattened == Approx(50.0));

    continuing[2] = true;
    QuadSphereTestMaterialWeights(0.0, 100.0, 1.0f, layers, continuing, material, placement, flattened);
    CHECK(material[0] == 0);
    CHECK(material[1] == 128);
    CHECK(material[2] == 127);
    CHECK(placement[0] == Approx(0.0));

    continuing[2] = false;
    QuadSphereTestMaterialWeights(0.0, 0.0, 1.0f, layers, continuing, material, placement, flattened);
    CHECK(material[0] == 0);
    CHECK(material[1] == 128);
    CHECK(material[2] == 127);
}

TEST_CASE("Planet cloud defaults match the atmosphere")
{
    auto* sky = ScriptingObject::NewObject<PlanetSkyAtmosphere>();
    auto* clouds = ScriptingObject::NewObject<PlanetVolumetricClouds>();
    REQUIRE(sky);
    REQUIRE(clouds);
    SCOPE_EXIT { sky->DeleteObject(); clouds->DeleteObject(); };
    CHECK(clouds->PlanetRadius == sky->PlanetRadius);
    CHECK(clouds->CloudBaseHeight >= 0.0f);
    CHECK(clouds->CloudThickness > 0.0f);
    CHECK(clouds->CloudBaseFalloff == 0.15f);
    CHECK(clouds->CloudTopFalloff == 0.3f);
    CHECK(clouds->CloudBoundaryErosion == 0.0f);
    CHECK(clouds->GetCloudNoiseOptions() == Float4(4.0f, 0.15f, 0.3f, 0.0f));
    CHECK(clouds->Coverage > 0.0f);
    CHECK(clouds->Density > 0.0f);
    CHECK(clouds->AtmosphereColorInfluence == 0.5f);
    CHECK(clouds->AtmosphereBrightnessInfluence == 1.0f);
    CHECK(clouds->CloudBrightness == 1.0f);
    CHECK(clouds->NoiseOctaves == 4);
    CHECK(clouds->GetNoiseOctaveCount() == 4);
    CHECK(clouds->NoiseLacunarity == 2.0f);
    CHECK(clouds->NoiseGain == 0.5f);
    CHECK_FALSE(clouds->CacheCloudShapeNoise);
    CHECK_FALSE(clouds->CloudEmptySpaceSkipping);
    CHECK(clouds->CloudHierarchicalSkipping);
    CHECK(clouds->GetCloudNoiseFractal() == Float4(2.0f, 0.5f, 0.0f, 0.0f));
    CHECK_FALSE(clouds->FineCloudDetail);
    CHECK(clouds->FineCloudDetailStrength == 0.35f);
    CHECK(clouds->FineCloudDetailScale == 100000.0f);
    CHECK(clouds->CloudSelfShadowReuseDistance == 0.0f);
    CHECK(clouds->ShadowRaymarchSteps == 48);
    CHECK(clouds->ShadowMaxDistance == 0.0f);
    CHECK_FALSE(clouds->IntegrateRadialFog);
    CHECK(clouds->RenderResolutionScale == 0.5f);
    CHECK_FALSE(clouds->TemporalAccumulation);
    CHECK_FALSE(clouds->TemporalUpscaling);
    CHECK(clouds->TemporalHistoryWeight == 0.85f);
    CHECK_FALSE(clouds->AdaptiveCloudSteps);
    CHECK_FALSE(clouds->LowDiscrepancyCloudJitter);
    CHECK_FALSE(clouds->TemporalCloudInterlacing);
    CHECK_FALSE(clouds->TemporalCloudDenoising);
    CHECK_FALSE(clouds->InsideCloudTemporalStabilization);
    CHECK_FALSE(clouds->TemporalHistoryStabilization);
    CHECK(clouds->TemporalHistoryStabilizationTolerance == 3.0f);
    CHECK(clouds->TemporalHistoryRejectionEasing == 0.0f);
    CHECK(clouds->GetTemporalHistoryStabilizationTolerance() == 3.0f);
    CHECK_FALSE(clouds->CloudKuwahara);
    CHECK(clouds->CloudKuwaharaRadius == 2);
    CHECK(clouds->CloudKuwaharaStrength == 1.0f);
    CHECK_FALSE(clouds->FilterCloudNoiseFootprint);
    CHECK(clouds->FadeDistantCloudDetail);
    CHECK(clouds->CoarseCloudSelfShadows);
    CHECK(clouds->CoarseCloudFogDensity);
    CHECK(clouds->LimitCloudDepthEdgeSteps);
    CHECK(clouds->GetOptimizeCloudRendering());
    CHECK_FALSE(clouds->PhysicalLighting);
    CHECK(clouds->MultipleScatteringStrength == 1.0f);
    CHECK_FALSE(clouds->CastCloudShadows);
    CHECK_FALSE(clouds->TemporalCloudShadowUpdates);
    CHECK(clouds->FogDebug == PlanetCloudFogDebugMode::None);
    CHECK_FALSE(clouds->TemporalHistoryDebug);
    CHECK(clouds->CloudShadowMapResolution == 256);
    CHECK(clouds->GetCloudShadowMapResolution() == 256);
}

TEST_CASE("Planet cloud shadow map resolution is clamped")
{
    auto* clouds = ScriptingObject::NewObject<PlanetVolumetricClouds>();
    REQUIRE(clouds);
    SCOPE_EXIT { clouds->DeleteObject(); };

    clouds->CloudShadowMapResolution = 0;
    CHECK(clouds->GetCloudShadowMapResolution() == 64);
    clouds->CloudShadowMapResolution = 513;
    CHECK(clouds->GetCloudShadowMapResolution() == 513);
    clouds->CloudShadowMapResolution = 4096;
    CHECK(clouds->GetCloudShadowMapResolution() == 2048);
}

TEST_CASE("Planet cloud temporal history stabilization tolerance is clamped")
{
    auto* clouds = ScriptingObject::NewObject<PlanetVolumetricClouds>();
    REQUIRE(clouds);
    SCOPE_EXIT { clouds->DeleteObject(); };

    clouds->TemporalHistoryStabilizationTolerance = 1.0f;
    CHECK(clouds->GetTemporalHistoryStabilizationTolerance() == 1.01f);
    clouds->TemporalHistoryStabilizationTolerance = 5.0f;
    CHECK(clouds->GetTemporalHistoryStabilizationTolerance() == 5.0f);
    clouds->TemporalHistoryStabilizationTolerance = 11.0f;
    CHECK(clouds->GetTemporalHistoryStabilizationTolerance() == 10.0f);
    clouds->TemporalHistoryStabilizationTolerance = std::numeric_limits<float>::quiet_NaN();
    CHECK(clouds->GetTemporalHistoryStabilizationTolerance() == 3.0f);
}

TEST_CASE("Planet cloud height profile is clamped")
{
    auto* clouds = ScriptingObject::NewObject<PlanetVolumetricClouds>();
    REQUIRE(clouds);
    SCOPE_EXIT { clouds->DeleteObject(); };

    clouds->CloudBaseFalloff = 0.0f;
    clouds->CloudTopFalloff = 2.0f;
    clouds->CloudBoundaryErosion = 2.0f;
    CHECK(clouds->GetCloudNoiseOptions() == Float4(4.0f, 0.01f, 1.0f, 1.0f));
    clouds->CloudBaseFalloff = std::numeric_limits<float>::quiet_NaN();
    clouds->CloudTopFalloff = std::numeric_limits<float>::quiet_NaN();
    clouds->CloudBoundaryErosion = std::numeric_limits<float>::quiet_NaN();
    CHECK(clouds->GetCloudNoiseOptions() == Float4(4.0f, 0.15f, 0.3f, 0.0f));
}

TEST_CASE("Planet cloud noise fractal parameters are clamped")
{
    auto* clouds = ScriptingObject::NewObject<PlanetVolumetricClouds>();
    REQUIRE(clouds);
    SCOPE_EXIT { clouds->DeleteObject(); };

    clouds->NoiseLacunarity = 0.0f;
    clouds->NoiseGain = -1.0f;
    CHECK(clouds->GetCloudNoiseFractal() == Float4(1.0f, 0.0f, 0.0f, 0.0f));
    clouds->NoiseLacunarity = 5.0f;
    clouds->NoiseGain = 2.0f;
    CHECK(clouds->GetCloudNoiseFractal() == Float4(4.0f, 1.0f, 0.0f, 0.0f));
    clouds->NoiseLacunarity = 1.5f;
    clouds->NoiseGain = 0.75f;
    CHECK(clouds->GetCloudNoiseFractal() == Float4(1.5f, 0.75f, 0.0f, 0.0f));
    clouds->NoiseLacunarity = std::numeric_limits<float>::quiet_NaN();
    clouds->NoiseGain = std::numeric_limits<float>::quiet_NaN();
    CHECK(clouds->GetCloudNoiseFractal() == Float4(2.0f, 0.5f, 0.0f, 0.0f));
}

TEST_CASE("Planet cloud detail noise tiles and mipmaps")
{
    Float3 points[PlanetCloudDetailNoise::Cells * PlanetCloudDetailNoise::Cells * PlanetCloudDetailNoise::Cells];
    PlanetCloudDetailNoise::GeneratePoints(points);
    const Float3 position(0.375f, 1.25f, -0.5f);
    const float value = PlanetCloudDetailNoise::Sample(position, points);
    CHECK(value >= 0.0f);
    CHECK(value <= 1.0f);
    CHECK(PlanetCloudDetailNoise::Sample(position + Float3(8, 0, 0), points) == Approx(value));
    CHECK(PlanetCloudDetailNoise::Sample(position + Float3(0, -8, 0), points) == Approx(value));
    CHECK(PlanetCloudDetailNoise::Sample(position + Float3(0, 0, 8), points) == Approx(value));

    Array<byte> source;
    source.Resize(8);
    for (int32 i = 0; i < 8; i++)
        source[i] = (byte)(i * 10);
    Array<byte> mip;
    PlanetCloudDetailNoise::Downsample(source, 2, mip);
    REQUIRE(mip.Count() == 1);
    CHECK(mip[0] == 35);
}

TEST_CASE("Planet cloud noise octave count is clamped")
{
    auto* clouds = ScriptingObject::NewObject<PlanetVolumetricClouds>();
    REQUIRE(clouds);
    SCOPE_EXIT { clouds->DeleteObject(); };

    clouds->NoiseOctaves = 0;
    CHECK(clouds->GetNoiseOctaveCount() == 1);
    clouds->NoiseOctaves = 2;
    CHECK(clouds->GetNoiseOctaveCount() == 2);
    clouds->NoiseOctaves = 5;
    CHECK(clouds->GetNoiseOctaveCount() == 5);
    clouds->NoiseOctaves = 12;
    CHECK(clouds->GetNoiseOctaveCount() == 12);
    clouds->NoiseOctaves = 13;
    CHECK(clouds->GetNoiseOctaveCount() == 12);
}

TEST_CASE("Planet cloud render resolution")
{
    auto* clouds = ScriptingObject::NewObject<PlanetVolumetricClouds>();
    REQUIRE(clouds);
    SCOPE_EXIT { clouds->DeleteObject(); };

    CHECK(clouds->GetCloudRenderSize(1921, 1081) == Int2(961, 541));
    clouds->RenderResolutionScale = 0.25f;
    CHECK(clouds->GetCloudRenderSize(1921, 1081) == Int2(481, 271));
    clouds->RenderResolutionScale = 1.0f;
    CHECK(clouds->GetCloudRenderSize(1921, 1081) == Int2(1921, 1081));
    clouds->RenderResolutionScale = 0.75f;
    CHECK(clouds->GetCloudRenderSize(100, 100) == Int2(75, 75));
    clouds->RenderResolutionScale = 0.0f;
    CHECK(clouds->GetCloudRenderSize(1, 0) == Int2(1, 1));
    CHECK(clouds->GetCloudRenderSize(100, 100) == Int2(25, 25));
    clouds->RenderResolutionScale = 2.0f;
    CHECK(clouds->GetCloudRenderSize(100, 100) == Int2(100, 100));
    clouds->RenderResolutionScale = std::numeric_limits<float>::quiet_NaN();
    CHECK(clouds->GetCloudRenderSize(100, 100) == Int2(50, 50));
    clouds->RenderResolutionScale = std::numeric_limits<float>::infinity();
    CHECK(clouds->GetCloudRenderSize(100, 100) == Int2(100, 100));
}

TEST_CASE("Planet cloud upscale jitter covers each subpixel once")
{
    CHECK(PlanetCloudTemporal::GetUpscaleJitter(0) == Float2(-0.375f, -0.375f));
    for (uint32 frame = 0; frame < 16; frame++)
    {
        const Float2 jitter = PlanetCloudTemporal::GetUpscaleJitter(frame);
        CHECK(jitter.X >= -0.375f);
        CHECK(jitter.X <= 0.375f);
        CHECK(jitter.Y >= -0.375f);
        CHECK(jitter.Y <= 0.375f);
        CHECK(jitter == PlanetCloudTemporal::GetUpscaleJitter(frame + 16));
        for (uint32 previous = 0; previous < frame; previous++)
            CHECK(jitter != PlanetCloudTemporal::GetUpscaleJitter(previous));
    }
    CHECK(PlanetCloudTemporal::GetUpscaleJitter(std::numeric_limits<uint64>::max()) == PlanetCloudTemporal::GetUpscaleJitter(15));
}

TEST_CASE("Planet cloud temporal reprojection accounts for origin shifts and wind")
{
    const Vector3 previousOrigin(1000000000.0, -1000000000.0, 1000000000.0);
    const Vector3 currentOrigin = previousOrigin + Vector3(8192, -16384, 65536);
    const Float3 previousWind(1.0f, -1.0f, 0.25f);
    const Float3 currentWind(2.0f, -3.0f, 0.5f);

    CHECK(PlanetCloudTemporal::GetPreviousPositionOffset(previousOrigin, previousOrigin, previousWind, previousWind, 1.0f) == Float3::Zero);
    const Float3 originOffset = PlanetCloudTemporal::GetPreviousPositionOffset(currentOrigin, previousOrigin, previousWind, previousWind, 1.0f);
    CHECK(originOffset == Float3(8192, -16384, 65536));
    const Float3 currentPoint(1000, -2000, 3000);
    CHECK(currentOrigin + Vector3(currentPoint) == previousOrigin + Vector3(currentPoint + originOffset));

    const Float3 offset = PlanetCloudTemporal::GetPreviousPositionOffset(currentOrigin, previousOrigin, currentWind, previousWind, 1.0f);
    CHECK(offset == Float3(108192, -216384, 90536));
    const Float3 reverseOffset = PlanetCloudTemporal::GetPreviousPositionOffset(previousOrigin, currentOrigin, previousWind, currentWind, 1.0f);
    CHECK(reverseOffset == -offset);
}

TEST_CASE("Planet cloud quality settings serialization")
{
    auto* clouds = ScriptingObject::NewObject<PlanetVolumetricClouds>();
    auto* restored = ScriptingObject::NewObject<PlanetVolumetricClouds>();
    REQUIRE(clouds);
    REQUIRE(restored);
    SCOPE_EXIT { clouds->DeleteObject(); restored->DeleteObject(); };

    ISerializeModifier modifier;
    ISerializable::SerializeDocument legacy;
    legacy.Parse("{\"VoxelDensity\":true,\"SmoothVoxelDensity\":true,\"VoxelEmptySpaceSkipping\":true}");
    REQUIRE_FALSE(legacy.HasParseError());
    restored->Deserialize(legacy, &modifier);
    CHECK_FALSE(restored->TemporalAccumulation);
    CHECK_FALSE(restored->TemporalUpscaling);
    CHECK(restored->TemporalHistoryWeight == 0.85f);
    CHECK_FALSE(restored->AdaptiveCloudSteps);
    CHECK_FALSE(restored->LowDiscrepancyCloudJitter);
    CHECK_FALSE(restored->TemporalCloudInterlacing);
    CHECK_FALSE(restored->TemporalCloudDenoising);
    CHECK_FALSE(restored->InsideCloudTemporalStabilization);
    CHECK_FALSE(restored->TemporalHistoryStabilization);
    CHECK(restored->TemporalHistoryStabilizationTolerance == 3.0f);
    CHECK(restored->TemporalHistoryRejectionEasing == 0.0f);
    CHECK_FALSE(restored->CloudKuwahara);
    CHECK(restored->CloudKuwaharaRadius == 2);
    CHECK(restored->CloudKuwaharaStrength == 1.0f);
    CHECK_FALSE(restored->FilterCloudNoiseFootprint);
    CHECK(restored->FadeDistantCloudDetail);
    CHECK(restored->CoarseCloudSelfShadows);
    CHECK(restored->CoarseCloudFogDensity);
    CHECK(restored->LimitCloudDepthEdgeSteps);
    CHECK(restored->CloudSelfShadowReuseDistance == 0.0f);
    CHECK(restored->ShadowRaymarchSteps == 48);
    CHECK(restored->ShadowMaxDistance == 0.0f);
    CHECK(restored->NoiseOctaves == 4);
    CHECK(restored->NoiseLacunarity == 2.0f);
    CHECK(restored->NoiseGain == 0.5f);
    CHECK_FALSE(restored->CacheCloudShapeNoise);
    CHECK_FALSE(restored->CloudEmptySpaceSkipping);
    CHECK(restored->CloudHierarchicalSkipping);
    CHECK(restored->CloudBaseFalloff == 0.15f);
    CHECK(restored->CloudTopFalloff == 0.3f);
    CHECK(restored->CloudBoundaryErosion == 0.0f);
    CHECK_FALSE(restored->FineCloudDetail);
    CHECK(restored->FineCloudDetailStrength == 0.35f);
    CHECK(restored->FineCloudDetailScale == 100000.0f);
    CHECK_FALSE(restored->PhysicalLighting);
    CHECK(restored->MultipleScatteringStrength == 1.0f);
    CHECK_FALSE(restored->CastCloudShadows);
    CHECK(restored->CloudShadowMapResolution == 256);
    CHECK_FALSE(restored->TemporalCloudShadowUpdates);

    clouds->TemporalAccumulation = true;
    clouds->TemporalUpscaling = true;
    clouds->IntegrateRadialFog = true;
    clouds->TemporalHistoryWeight = 0.7f;
    clouds->AdaptiveCloudSteps = true;
    clouds->LowDiscrepancyCloudJitter = true;
    clouds->TemporalCloudInterlacing = true;
    clouds->TemporalCloudDenoising = true;
    clouds->InsideCloudTemporalStabilization = true;
    clouds->TemporalHistoryStabilization = true;
    clouds->TemporalHistoryStabilizationTolerance = 5.0f;
    clouds->TemporalHistoryRejectionEasing = 0.6f;
    clouds->CloudKuwahara = true;
    clouds->CloudKuwaharaRadius = 4;
    clouds->CloudKuwaharaStrength = 0.6f;
    clouds->FilterCloudNoiseFootprint = true;
    clouds->FadeDistantCloudDetail = false;
    clouds->CoarseCloudSelfShadows = true;
    clouds->CoarseCloudFogDensity = false;
    clouds->LimitCloudDepthEdgeSteps = true;
    clouds->CloudSelfShadowReuseDistance = 250000.0f;
    clouds->ShadowRaymarchSteps = 64;
    clouds->ShadowMaxDistance = 2000000.0f;
    clouds->NoiseOctaves = 12;
    clouds->NoiseLacunarity = 1.5f;
    clouds->NoiseGain = 0.75f;
    clouds->CacheCloudShapeNoise = true;
    clouds->CloudEmptySpaceSkipping = true;
    clouds->CloudHierarchicalSkipping = false;
    clouds->CloudBaseFalloff = 0.35f;
    clouds->CloudTopFalloff = 0.45f;
    clouds->CloudBoundaryErosion = 0.2f;
    clouds->FineCloudDetail = true;
    clouds->FineCloudDetailStrength = 0.6f;
    clouds->FineCloudDetailScale = 250000.0f;
    clouds->PhysicalLighting = true;
    clouds->MultipleScatteringStrength = 1.5f;
    clouds->CastCloudShadows = true;
    clouds->CloudShadowMapResolution = 513;
    clouds->TemporalCloudShadowUpdates = true;
    clouds->FogDebug = PlanetCloudFogDebugMode::Distance;
    clouds->TemporalHistoryDebug = true;
    rapidjson_flax::StringBuffer buffer;
    CompactJsonWriter writer(buffer);
    writer.StartObject();
    clouds->Serialize(writer, nullptr);
    writer.EndObject();
    ISerializable::SerializeDocument data;
    data.Parse(buffer.GetString(), buffer.GetSize());
    REQUIRE_FALSE(data.HasParseError());
    CHECK_FALSE(data.HasMember("OptimizeCloudRendering"));
    CHECK_FALSE(data.HasMember("FogDebug"));
    CHECK_FALSE(data.HasMember("TemporalHistoryDebug"));
    CHECK_FALSE(data.HasMember("VoxelDensity"));
    CHECK_FALSE(data.HasMember("SmoothVoxelDensity"));
    CHECK_FALSE(data.HasMember("VoxelEmptySpaceSkipping"));
    restored->Deserialize(data, &modifier);
    CHECK(restored->FogDebug == PlanetCloudFogDebugMode::None);
    CHECK_FALSE(restored->TemporalHistoryDebug);
    CHECK(restored->TemporalAccumulation);
    CHECK(restored->TemporalUpscaling);
    CHECK(restored->IntegrateRadialFog);
    CHECK(restored->TemporalHistoryWeight == Approx(0.7f));
    CHECK(restored->AdaptiveCloudSteps);
    CHECK(restored->LowDiscrepancyCloudJitter);
    CHECK(restored->TemporalCloudInterlacing);
    CHECK(restored->TemporalCloudDenoising);
    CHECK(restored->InsideCloudTemporalStabilization);
    CHECK(restored->TemporalHistoryStabilization);
    CHECK(restored->TemporalHistoryStabilizationTolerance == 5.0f);
    CHECK(restored->TemporalHistoryRejectionEasing == Approx(0.6f));
    CHECK(restored->CloudKuwahara);
    CHECK(restored->CloudKuwaharaRadius == 4);
    CHECK(restored->CloudKuwaharaStrength == Approx(0.6f));
    CHECK(restored->FilterCloudNoiseFootprint);
    CHECK_FALSE(restored->FadeDistantCloudDetail);
    CHECK(restored->CoarseCloudSelfShadows);
    CHECK_FALSE(restored->CoarseCloudFogDensity);
    CHECK(restored->LimitCloudDepthEdgeSteps);
    CHECK_FALSE(restored->GetOptimizeCloudRendering());
    CHECK(restored->CloudSelfShadowReuseDistance == 250000.0f);
    CHECK(restored->ShadowRaymarchSteps == 64);
    CHECK(restored->ShadowMaxDistance == 2000000.0f);
    CHECK(restored->NoiseOctaves == 12);
    CHECK(restored->NoiseLacunarity == Approx(1.5f));
    CHECK(restored->NoiseGain == Approx(0.75f));
    CHECK(restored->CacheCloudShapeNoise);
    CHECK(restored->CloudEmptySpaceSkipping);
    CHECK_FALSE(restored->CloudHierarchicalSkipping);
    CHECK(restored->CloudBaseFalloff == Approx(0.35f));
    CHECK(restored->CloudTopFalloff == Approx(0.45f));
    CHECK(restored->CloudBoundaryErosion == Approx(0.2f));
    CHECK(restored->FineCloudDetail);
    CHECK(restored->FineCloudDetailStrength == Approx(0.6f));
    CHECK(restored->FineCloudDetailScale == 250000.0f);
    CHECK(restored->PhysicalLighting);
    CHECK(restored->MultipleScatteringStrength == Approx(1.5f));
    CHECK(restored->CastCloudShadows);
    CHECK(restored->CloudShadowMapResolution == 513);
    CHECK(restored->TemporalCloudShadowUpdates);
}

TEST_CASE("Planet cloud legacy optimization migration")
{
    auto* clouds = ScriptingObject::NewObject<PlanetVolumetricClouds>();
    REQUIRE(clouds);
    SCOPE_EXIT { clouds->DeleteObject(); };
    ISerializeModifier modifier;
    ISerializable::SerializeDocument data;

    data.Parse("{\"OptimizeCloudRendering\":false}");
    REQUIRE_FALSE(data.HasParseError());
    clouds->Deserialize(data, &modifier);
    CHECK_FALSE(clouds->FadeDistantCloudDetail);
    CHECK_FALSE(clouds->CoarseCloudSelfShadows);
    CHECK_FALSE(clouds->CoarseCloudFogDensity);
    CHECK_FALSE(clouds->LimitCloudDepthEdgeSteps);

    data.Parse("{\"OptimizeCloudRendering\":true}");
    REQUIRE_FALSE(data.HasParseError());
    clouds->Deserialize(data, &modifier);
    CHECK(clouds->GetOptimizeCloudRendering());

    data.Parse("{\"OptimizeCloudRendering\":false,\"CoarseCloudFogDensity\":true}");
    REQUIRE_FALSE(data.HasParseError());
    clouds->Deserialize(data, &modifier);
    CHECK_FALSE(clouds->FadeDistantCloudDetail);
    CHECK_FALSE(clouds->CoarseCloudSelfShadows);
    CHECK(clouds->CoarseCloudFogDensity);
    CHECK_FALSE(clouds->LimitCloudDepthEdgeSteps);
    CHECK_FALSE(clouds->GetOptimizeCloudRendering());

    data.Parse("{\"FadeDistantCloudDetail\":true}");
    REQUIRE_FALSE(data.HasParseError());
    clouds->Deserialize(data, &modifier);
    CHECK(clouds->FadeDistantCloudDetail);
    CHECK_FALSE(clouds->CoarseCloudSelfShadows);
    CHECK(clouds->CoarseCloudFogDensity);
    CHECK_FALSE(clouds->LimitCloudDepthEdgeSteps);

    clouds->SetOptimizeCloudRendering(true);
    CHECK(clouds->GetOptimizeCloudRendering());
    clouds->SetOptimizeCloudRendering(false);
    CHECK_FALSE(clouds->FadeDistantCloudDetail);
    CHECK_FALSE(clouds->CoarseCloudSelfShadows);
    CHECK_FALSE(clouds->CoarseCloudFogDensity);
    CHECK_FALSE(clouds->LimitCloudDepthEdgeSteps);

    auto* inherited = ScriptingObject::NewObject<PlanetVolumetricClouds>();
    REQUIRE(inherited);
    SCOPE_EXIT { inherited->DeleteObject(); };
    inherited->SetOptimizeCloudRendering(false);
    clouds->FadeDistantCloudDetail = true;
    clouds->LimitCloudDepthEdgeSteps = true;
    rapidjson_flax::StringBuffer buffer;
    CompactJsonWriter writer(buffer);
    writer.StartObject();
    clouds->Serialize(writer, inherited);
    writer.EndObject();
    data.Parse(buffer.GetString(), buffer.GetSize());
    REQUIRE_FALSE(data.HasParseError());
    CHECK(data.HasMember("FadeDistantCloudDetail"));
    CHECK_FALSE(data.HasMember("CoarseCloudSelfShadows"));
    CHECK_FALSE(data.HasMember("CoarseCloudFogDensity"));
    CHECK(data.HasMember("LimitCloudDepthEdgeSteps"));
    inherited->Deserialize(data, &modifier);
    CHECK(inherited->FadeDistantCloudDetail);
    CHECK_FALSE(inherited->CoarseCloudSelfShadows);
    CHECK_FALSE(inherited->CoarseCloudFogDensity);
    CHECK(inherited->LimitCloudDepthEdgeSteps);
}

TEST_CASE("Radial exponential fog")
{
    auto* fog = ScriptingObject::NewObject<RadialExponentialHeightFog>();
    REQUIRE(fog);
    SCOPE_EXIT { fog->DeleteObject(); };
    CHECK(fog->Radius == 60000000.0f);
    CHECK(fog->AtmosphereColorFromSurface);
    CHECK(fog->IntegrationSteps == 32);
    fog->SetPosition(Vector3(100000000, 200000000, -300000000));
    fog->FogDensity = 0.1f;
    fog->VolumetricFogEnable = true;

    RenderView view;
    view.Origin = fog->GetPosition() + Vector3(60000000, 0, 0);
    view.Position = Float3(25, 0, 0);
    ShaderExponentialHeightFogData surface;
    VolumetricFogOptions volume;
    fog->GetExponentialHeightFogData(view, surface);
    fog->GetVolumetricFogOptions(view, volume);
    CHECK(surface.RadialParameters.X == 60000000.0f);
    CHECK(surface.RadialParameters.Y == 1.0f);
    CHECK(surface.RadialParameters.W == 1.0f);
    CHECK(surface.RadialCameraPosition.W == Approx(25.0f));
    CHECK(volume.RadialCameraPosition == surface.RadialCameraPosition);
    CHECK(volume.RadialParameters == surface.RadialParameters);
    CHECK(volume.Enable);
    CHECK(volume.FogParameters.X == Approx(0.0001f));
    CHECK(surface.RadialOptions.X == 32.0f);
    fog->IntegrationSteps = 1;
    fog->GetExponentialHeightFogData(view, surface);
    CHECK(surface.RadialOptions.X == 4.0f);
    fog->IntegrationSteps = 100;
    fog->GetExponentialHeightFogData(view, surface);
    CHECK(surface.RadialOptions.X == 64.0f);
    fog->IntegrationSteps = 12;
    fog->AtmosphereColorFromSurface = false;
    fog->GetExponentialHeightFogData(view, surface);
    CHECK(surface.RadialOptions.X == 12.0f);
    CHECK(surface.RadialParameters.W == 0.0f);
    fog->GetVolumetricFogOptions(view, volume);
    CHECK(volume.RadialParameters.W == 0.0f);

    rapidjson_flax::StringBuffer buffer;
    CompactJsonWriter writer(buffer);
    writer.StartObject();
    fog->Serialize(writer, nullptr);
    writer.EndObject();
    ISerializable::SerializeDocument data;
    data.Parse(buffer.GetString(), buffer.GetSize());
    REQUIRE_FALSE(data.HasParseError());
    auto* restored = ScriptingObject::NewObject<RadialExponentialHeightFog>();
    REQUIRE(restored);
    SCOPE_EXIT { restored->DeleteObject(); };
    ISerializeModifier modifier;
    restored->Deserialize(data, &modifier);
    CHECK_FALSE(restored->AtmosphereColorFromSurface);
    CHECK(restored->IntegrationSteps == 12);
}

TEST_CASE("LargeWorlds")
{
    SECTION("UpdateOrigin")
    {
        LargeWorlds::Enable = true;
        Vector3 origin = Vector3::Zero;
        LargeWorlds::UpdateOrigin(origin, Vector3::Zero);
        CHECK(origin == Vector3::Zero);
        LargeWorlds::UpdateOrigin(origin, Vector3(LargeWorlds::ChunkSize * 0.5, LargeWorlds::ChunkSize * 1.0001, LargeWorlds::ChunkSize * 1.5));
        CHECK(origin == Vector3(0, 0, LargeWorlds::ChunkSize * 1));
    }
}

TEST_CASE("Tags")
{
    SECTION("Tag")
    {
        auto prevTags = Tags::List;

        Tags::List = Array<String>({ TEXT("A"), TEXT("A.1"), TEXT("B"), TEXT("B.1"), });

        auto a = Tags::Get(TEXT("A"));
        auto a1 = Tags::Get(TEXT("A.1"));
        auto b = Tags::Get(TEXT("B"));
        auto b1 = Tags::Get(TEXT("B.1"));
        auto c = Tags::Get(TEXT("C"));
        CHECK(a.Index == 1);
        CHECK(a1.Index == 2);
        CHECK(b.Index == 3);
        CHECK(b1.Index == 4);
        CHECK(c.Index == 5);

        Tags::List = prevTags;
    }

    SECTION("Tags")
    {
        auto prevTags = Tags::List;

        Tags::List = Array<String>({ TEXT("A"), TEXT("A.1"), TEXT("B"), TEXT("B.1"), });

        auto a = Tags::Get(TEXT("A"));
        auto a1 = Tags::Get(TEXT("A.1"));
        auto b = Tags::Get(TEXT("B"));
        auto b1 = Tags::Get(TEXT("B.1"));
        auto c = Tags::Get(TEXT("C"));

        Array<Tag> list = { a1, b1 };

        CHECK(Tags::HasTag(list, Tag()) == false);
        CHECK(Tags::HasTag(list, a1) == true);
        CHECK(Tags::HasTag(list, a) == true);
        CHECK(Tags::HasTag(list, c) == false);

        CHECK(Tags::HasTagExact(list, a1) == true);
        CHECK(Tags::HasTagExact(list, a) == false);
        CHECK(Tags::HasTagExact(list, c) == false);

        Tags::List = prevTags;
    }
}
