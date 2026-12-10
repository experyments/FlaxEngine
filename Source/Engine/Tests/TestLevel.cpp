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
#include "Engine/Serialization/ISerializeModifier.h"
#include "Engine/Serialization/JsonWriters.h"
#include <ThirdParty/catch2/catch.hpp>
#include <limits>

FLAXENGINE_API void QuadSphereTestMaterialWeights(double height, double beachWidth, float smoothing, const byte* layers,
                                                  const bool* continuing, byte* material, double* placement, double& flattened);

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
    CHECK(clouds->Coverage > 0.0f);
    CHECK(clouds->Density > 0.0f);
    CHECK(clouds->AtmosphereColorInfluence == 0.5f);
    CHECK(clouds->AtmosphereBrightnessInfluence == 1.0f);
    CHECK(clouds->CloudBrightness == 1.0f);
    CHECK(clouds->RenderResolutionScale == 0.5f);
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

TEST_CASE("Radial exponential fog")
{
    auto* fog = ScriptingObject::NewObject<RadialExponentialHeightFog>();
    REQUIRE(fog);
    SCOPE_EXIT { fog->DeleteObject(); };
    CHECK(fog->Radius == 60000000.0f);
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
    CHECK(surface.RadialCameraPosition.W == Approx(25.0f));
    CHECK(volume.RadialCameraPosition == surface.RadialCameraPosition);
    CHECK(volume.RadialParameters == surface.RadialParameters);
    CHECK(volume.Enable);
    CHECK(volume.FogParameters.X == Approx(0.0001f));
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
