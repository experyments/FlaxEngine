#pragma once
#include "../Actor.h"
#include "Engine/Content/Assets/MaterialBase.h"
#include "Engine/Content/Assets/Model.h"
#include "Engine/Content/JsonAsset.h"
#include "Engine/Core/Math/Color.h"
#include "Engine/Core/Types/String.h"
#include "Engine/Level/Prefabs/Prefab.h"
#include "Engine/Physics/CollisionData.h"
#include "Engine/Scripting/ScriptingObjectReference.h"

class QuadSphereRuntime;

/// <summary>Readiness of the quad-sphere's currently streamed prefab collision.</summary>
enum class QuadSpherePrefabNavigationStatus : uint8
{
    Ready,
    Pending,
    Unavailable,
    PlacementFailed,
    CollisionFailed,
    UnsupportedCollider,
    WorkLimitExceeded,
    InvalidInput,
    WrongThread,
};

/// <summary>Operation performed by a quad-sphere terrain brush.</summary>
API_ENUM() enum class QuadSphereBrushMode
{
    Carve,
    Flatten,
    None,
    RemoveFoliage,
};

/// <summary>Material layer applied by a quad-sphere brush. Beach paints layer 0; painting layers 4-7 requires more than four material layers. Older layer 0 overrides must be reassigned.</summary>
API_ENUM() enum class QuadSphereBrushBiome
{
    None,
    Beach = 5,
    Layer1 = 2,
    Layer2 = 3,
    Layer3 = 4,
    Layer4 = 6,
    Layer5,
    Layer6,
    Layer7,
};

/// <summary>Shape of a quad-sphere terrain brush.</summary>
API_ENUM() enum class QuadSphereBrushShape
{
    Circle,
    Square,
};

/// <summary>Weighted neighborhood used for quad-sphere terrain grid smoothing.</summary>
API_ENUM() enum class QuadSphereTerrainSmoothingKernel
{
    ThreeByThree,
    FiveByFive,
};

/// <summary>Noise used for biome-specific terrain displacement.</summary>
API_ENUM() enum class QuadSphereTerrainNoiseType
{
    Value,
    Perlin,
    RidgedPerlin,
    WarpedPerlin,
    Billow,
    Cellular,
    TerracedPerlin,
    HybridMountains,
};

/// <summary>Additional terrain displacement blended by the procedural biome weights.</summary>
API_STRUCT() struct FLAXENGINE_API QuadSphereBiomeTerrainNoise : ISerializable
{
    API_AUTO_SERIALIZATION();
    DECLARE_SCRIPTING_TYPE_MINIMAL(QuadSphereBiomeTerrainNoise);

    /// <summary>Noise shape. The combined octave output is normalized to the range [-1, 1].</summary>
    API_FIELD() QuadSphereTerrainNoiseType Type = QuadSphereTerrainNoiseType::Value;
    /// <summary>Maximum absolute displacement in local units before biome blending. Negative values invert the noise; zero disables this layer.</summary>
    API_FIELD() float Height = 0.0f;
    /// <summary>Continue this biome's terrain noise below sea level instead of fading it out above the water. Beach smoothing still applies to the combined terrain. Rebuild terrain after changing.</summary>
    API_FIELD() bool ContinueBelowSeaLevel = false;
    /// <summary>Initial noise frequency on the unit sphere.</summary>
    API_FIELD(Attributes="Limit(0, 4096)") float Frequency = 4.0f;
    /// <summary>Number of octaves; frequency doubles and amplitude halves for each octave.</summary>
    API_FIELD(Attributes="Limit(1, 8)") int32 Octaves = 3;
    /// <summary>Offset added to the planet's terrain noise seed.</summary>
    API_FIELD() int32 SeedOffset = 0;
    /// <summary>Also warp Ridged Perlin or Hybrid Mountains. Warped Perlin always uses the warp controls.</summary>
    API_FIELD() bool WarpRidges = false;
    /// <summary>Warp frequency on the unit sphere.</summary>
    API_FIELD(Attributes="Limit(0, 4096)") float WarpFrequency = 2.0f;
    /// <summary>Warp displacement of noise coordinates as a fraction of the sphere radius. Zero disables warping.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float WarpStrength = 0.1f;
    /// <summary>Terraced Perlin: number of elevation steps across the noise range.</summary>
    API_FIELD(Attributes="Limit(2, 32)") int32 TerraceSteps = 6;
    /// <summary>Terraced Perlin: fraction of each step used for a smooth transition. Zero creates hard steps.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float TerraceSmoothing = 0.25f;
    /// <summary>Hybrid mountains: approximate coverage of the broad mountain mask, not a guaranteed area percentage.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float MountainCoverage = 0.5f;
    /// <summary>Hybrid mountains: amount of fine ridged detail within mountain regions.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float MountainDetail = 0.7f;

    QuadSphereBiomeTerrainNoise() = default;
    explicit QuadSphereBiomeTerrainNoise(int32 seedOffset)
        : SeedOffset(seedOffset)
    {
    }
};

/// <summary>Noise shape used to distribute procedural biome layers.</summary>
API_ENUM() enum class QuadSphereBiomeNoiseType
{
    Value,
    Perlin,
    RidgedPerlin,
    WarpedPerlin,
    Billow,
    Cellular,
};

/// <summary>Distribution settings for one quad-sphere biome layer.</summary>
API_STRUCT() struct FLAXENGINE_API QuadSphereBiomeLayer : ISerializable
{
    API_AUTO_SERIALIZATION();
    DECLARE_SCRIPTING_TYPE_MINIMAL(QuadSphereBiomeLayer);


    /// <summary>Noise shape used for biome distribution, independent of the biome's terrain displacement noise. Rebuild terrain after changing.</summary>
    API_FIELD() QuadSphereBiomeNoiseType NoiseType = QuadSphereBiomeNoiseType::Value;
    /// <summary>Noise frequency on the unit sphere.</summary>
    API_FIELD(Attributes="Limit(0, 4096)") float NoiseFrequency = 0.0f;
    /// <summary>Number of noise octaves.</summary>
    API_FIELD(Attributes="Limit(1, 8)") int32 NoiseOctaves = 0;
    /// <summary>Offset added to the terrain noise seed.</summary>
    API_FIELD() int32 SeedOffset = 0;
    /// <summary>Scales this layer's noise score relative to other layers.</summary>
    API_FIELD(Attributes="Limit(0, 16)") float NoiseContrast = 0.0f;
    /// <summary>Warped Perlin: warp frequency on the unit sphere.</summary>
    API_FIELD(Attributes="Limit(0, 4096)") float NoiseWarpFrequency = 2.0f;
    /// <summary>Warped Perlin: displacement of noise coordinates as a fraction of the sphere radius. Zero disables warping.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float NoiseWarpStrength = 0.1f;
    /// <summary>Relative procedural distribution preference, not an area percentage: 1 is unchanged, values below 1 make the layer rarer, and 0 disables it procedurally. Biome brushes can still override it. Rebuild terrain after changing.</summary>
    API_FIELD(Attributes="Limit(0, 100, 0.01f)") float Weight = 1.0f;
    /// <summary>Preserve this biome's material through the beach band and below water instead of replacing its weight with beach. Also affects biome-filtered placement. Independent of terrain noise; biome brushes can still override material weights. Has no effect when beach width is zero. Rebuild terrain after changing.</summary>
    API_FIELD() bool ContinueMaterialBelowSeaLevel = false;
    /// <summary>Minimum preferred temperature, from 0 at the poles to 1 at the equator. Rebuild terrain after changing.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float MinTemperature = 0.0f;
    /// <summary>Maximum preferred temperature, from 0 at the poles to 1 at the equator.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float MaxTemperature = 1.0f;
    /// <summary>Temperature distance outside the preferred range over which the biome's selection preference fades to zero. Zero gives a hard boundary; the planet's biome blend width controls the resulting material blend. If no enabled biome is eligible, the closest range is used.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float TemperatureFalloff = 0.0f;

    QuadSphereBiomeLayer() = default;
    explicit QuadSphereBiomeLayer(int32 seedOffset)
        : NoiseFrequency(4.0f)
        , NoiseOctaves(3)
        , SeedOffset(seedOffset)
        , NoiseContrast(2.0f)
    {
    }
};

/// <summary>Shadow casting selection for a quad-sphere foliage entry.</summary>
API_ENUM() enum class QuadSphereFoliageShadows
{
    Legacy,
    Enabled,
    Disabled,
};

/// <summary>Hemispheres eligible for placement, relative to the planet's local Y axis.</summary>
API_ENUM() enum class QuadSphereFoliageHemisphere
{
    Both,
    North,
    South,
};

/// <summary>Noise used to modulate foliage density and scale.</summary>
API_ENUM() enum class QuadSphereFoliageNoiseType
{
    Value,
    Perlin,
    RidgedPerlin,
};

/// <summary>Biome layers eligible for prefab or foliage placement.</summary>
API_ENUM(Attributes="Flags") enum class QuadSpherePrefabBiomes
{
    None = 0,
    Layer1 = 2,
    Layer2 = 4,
    Layer3 = 8,
    Beach = 16,
    Layer4 = 32,
    Layer5 = 64,
    Layer6 = 128,
    Layer7 = 256,
    All = 510,
};
DECLARE_ENUM_OPERATORS(QuadSpherePrefabBiomes);

/// <summary>Deterministic placement settings for one prefab.</summary>
API_STRUCT() struct FLAXENGINE_API QuadSpherePrefabConfig : ISerializable
{
    API_AUTO_SERIALIZATION();
    DECLARE_SCRIPTING_TYPE_MINIMAL(QuadSpherePrefabConfig);

    /// <summary>Descriptive name; required and unique among single-instance entries on the same planet.</summary>
    API_FIELD() String Name;
    /// <summary>Place one instance on the planet in play mode, independently of camera streaming. Density and spawn distance do not apply; the other placement filters still apply. Rebuilding replaces it, and external destruction does not trigger a respawn until rebuild.</summary>
    API_FIELD() bool SingleInstance = false;
    /// <summary>Maximum deterministic placement attempts for a single instance. Failure is reported if no attempt succeeds, even if an eligible location exists outside the sampled candidates.</summary>
    API_FIELD(Attributes="Limit(1, 1000000)") int32 SingleInstanceMaxAttempts = 16384;
    /// <summary>Prefab to instantiate.</summary>
    API_FIELD() AssetReference<Prefab> Prefab;
    /// <summary>Eligible material and beach layers. The former biome layer 0 has been replaced by Beach; review older entry masks.</summary>
    API_FIELD() QuadSpherePrefabBiomes Biomes = QuadSpherePrefabBiomes::All;
    /// <summary>Prefab placement density, using the reference implementation's radius / 2,000,000 scale.</summary>
    API_FIELD(Attributes="Limit(0, 1000000)") float Density = 1.0f;
    /// <summary>Probability of accepting an eligible placement.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float Probability = 1.0f;
    /// <summary>Frequency of the optional placement noise on the unit sphere.</summary>
    API_FIELD(Attributes="Limit(0, 4096)") float NoiseFrequency = 4.0f;
    /// <summary>Number of placement noise octaves.</summary>
    API_FIELD(Attributes="Limit(1, 8)") int32 NoiseOctaves = 3;
    /// <summary>Offset added to the planet seed for placement noise.</summary>
    API_FIELD() int32 SeedOffset = 0;

    /// <summary>Strength of noise modulation; zero disables it.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float NoiseStrength = 0.0f;
    /// <summary>Minimum distance from the planet center; zero disables the limit.</summary>
    API_FIELD() double MinAltitude = 0.0;
    /// <summary>Maximum distance from the planet center; zero disables the limit.</summary>
    API_FIELD() double MaxAltitude = MAX_double;
    /// <summary>Distance inside either altitude boundary over which probability fades in.</summary>
    API_FIELD(Attributes="Limit(0, float.MaxValue)") float AltitudeFalloff = 0.0f;
    /// <summary>Minimum allowed terrain slope in degrees from radial up.</summary>
    API_FIELD(Attributes="Limit(0, 90)") float MinSlope = 0.0f;
    /// <summary>Maximum allowed terrain slope in degrees from radial up.</summary>
    API_FIELD(Attributes="Limit(0, 90)") float MaxSlope = 90.0f;
    /// <summary>Minimum temperature; 1 at the equator and 0 at the poles.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float MinTemperature = 0.0f;
    /// <summary>Maximum temperature; 1 at the equator and 0 at the poles.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float MaxTemperature = 1.0f;
    /// <summary>Hemisphere restriction.</summary>
    API_FIELD() QuadSphereFoliageHemisphere Hemisphere = QuadSphereFoliageHemisphere::Both;
    /// <summary>World-space streaming distance; zero disables spawning.</summary>
    API_FIELD(Attributes="Limit(0)") double SpawnDistance = 10000.0;
};

/// <summary>Named world transform of a successfully placed single-instance prefab.</summary>
API_STRUCT() struct FLAXENGINE_API QuadSphereSinglePrefabTransform
{
    DECLARE_SCRIPTING_TYPE_MINIMAL(QuadSphereSinglePrefabTransform);

    /// <summary>Unique entry name.</summary>
    API_FIELD() String Name;
    /// <summary>Current world transform, or the last recorded transform if the instance was destroyed.</summary>
    API_FIELD() Transform WorldTransform = Transform::Identity;
};

/// <summary>Deterministic instanced foliage placement settings.</summary>
API_STRUCT() struct FLAXENGINE_API QuadSphereFoliageConfig : ISerializable
{
    API_AUTO_SERIALIZATION();
    DECLARE_SCRIPTING_TYPE_MINIMAL(QuadSphereFoliageConfig);

    /// <summary>Model rendered by the foliage instances.</summary>
    API_FIELD() AssetReference<Model> Model;
    /// <summary>Shadow casting policy for this entry.</summary>
    API_FIELD() QuadSphereFoliageShadows Shadows = QuadSphereFoliageShadows::Legacy;
    /// <summary>Align instances to the ground normal instead of radial up, unless random orientation is enabled.</summary>
    API_FIELD() bool AlignToGroundNormal = false;
    /// <summary>Use a deterministic, fully random orientation instead of aligning to the ground or radial up. Rebuild terrain after changing.</summary>
    API_FIELD() bool RandomOrientation = false;
    /// <summary>Eligible material and beach layers. The former biome layer 0 has been replaced by Beach; review older entry masks.</summary>
    API_FIELD() QuadSpherePrefabBiomes Biomes = QuadSpherePrefabBiomes::All;
    /// <summary>Placement attempts per million square local units.</summary>
    API_FIELD(Attributes="Limit(0, 1000000)") float Density = 1.0f;
    /// <summary>Probability of accepting an eligible placement.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float Probability = 1.0f;
    /// <summary>Noise type used for density and scale.</summary>
    API_FIELD() QuadSphereFoliageNoiseType NoiseType = QuadSphereFoliageNoiseType::Value;
    /// <summary>Frequency of foliage noise on the unit sphere.</summary>
    API_FIELD(Attributes="Limit(0, 4096)") float NoiseFrequency = 4.0f;
    /// <summary>Number of foliage noise octaves.</summary>
    API_FIELD(Attributes="Limit(1, 8)") int32 NoiseOctaves = 3;
    /// <summary>Offset added to the planet seed for foliage noise.</summary>
    API_FIELD() int32 NoiseSeedOffset = 0;
    /// <summary>Strength of noise modulation of placement probability.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float NoiseDensityStrength = 0.0f;
    /// <summary>Strength of noise modulation of instance scale.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float NoiseScaleStrength = 0.0f;
    /// <summary>Minimum radial altitude; zero disables the limit.</summary>
    API_FIELD() double MinAltitude = 0.0;
    /// <summary>Maximum radial altitude; zero disables the limit.</summary>
    API_FIELD() double MaxAltitude = MAX_double;
    /// <summary>Minimum allowed slope in degrees.</summary>
    API_FIELD(Attributes="Limit(0, 90)") float MinSlope = 0.0f;
    /// <summary>Maximum allowed slope in degrees.</summary>
    API_FIELD(Attributes="Limit(0, 90)") float MaxSlope = 90.0f;
    /// <summary>Fade density from full at minimum slope to zero at maximum slope.</summary>
    API_FIELD() bool SmoothSlope = false;
    /// <summary>Minimum temperature; 1 at the equator and 0 at the poles.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float MinTemperature = 0.0f;
    /// <summary>Maximum temperature; 1 at the equator and 0 at the poles.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float MaxTemperature = 1.0f;
    /// <summary>Hemisphere restriction.</summary>
    API_FIELD() QuadSphereFoliageHemisphere Hemisphere = QuadSphereFoliageHemisphere::Both;
    /// <summary>Minimum uniform instance scale.</summary>
    API_FIELD(Attributes="Limit(0.001f)") float MinScale = 1.0f;
    /// <summary>Maximum uniform instance scale.</summary>
    API_FIELD(Attributes="Limit(0.001f)") float MaxScale = 1.0f;
    /// <summary>World-space streaming distance; -1 uses the legacy actor setting.</summary>
    API_FIELD(Attributes="Limit(-1)") double SpawnDistance = -1.0;
    /// <summary>Maximum streamed cells; -1 uses only the actor-wide limit.</summary>
    API_FIELD(Attributes="Limit(-1, 4096)") int32 MaxCells = -1;
    /// <summary>World-space collision distance; -1 uses the legacy actor setting.</summary>
    API_FIELD(Attributes="Limit(-1)") double CollisionDistance = -1.0;
    /// <summary>Maximum active colliders; -1 uses the legacy actor setting.</summary>
    API_FIELD(Attributes="Limit(-1, 1024)") int32 MaxColliders = -1;
    /// <summary>Optional convex or triangle mesh collision asset. When set, it uses the foliage instance transform and ignores the box settings. Rebuild terrain after changing.</summary>
    API_FIELD() AssetReference<CollisionData> CollisionData;
    /// <summary>Model-local collision box dimensions used when no collision asset is set. A zero component disables box collision.</summary>
    API_FIELD() Float3 CollisionSize = Float3::Zero;
    /// <summary>Model-local offset of the collision box center.</summary>
    API_FIELD() Float3 CollisionOffset = Float3::Zero;

    QuadSphereFoliageConfig() = default;
    explicit QuadSphereFoliageConfig(double spawnDistance)
        : SpawnDistance(spawnDistance)
    {
    }
};

/// <summary>Reusable prefab placement entry for a quad sphere.</summary>
API_CLASS(Attributes="ContentContextMenu(\"New/Terrain/Quad Sphere Prefab Entry\")") class FLAXENGINE_API QuadSpherePrefabAsset : public ScriptingObject, public ISerializable
{
    API_AUTO_SERIALIZATION();
    DECLARE_SCRIPTING_TYPE_WITH_CONSTRUCTOR_IMPL(QuadSpherePrefabAsset, ScriptingObject);

public:
    /// <summary>Placement and streaming settings for this prefab.</summary>
    API_FIELD() QuadSpherePrefabConfig Settings;
};

/// <summary>Reusable foliage placement entry for a quad sphere.</summary>
API_CLASS(Attributes="ContentContextMenu(\"New/Terrain/Quad Sphere Foliage Entry\")") class FLAXENGINE_API QuadSphereFoliageAsset : public ScriptingObject, public ISerializable
{
    API_AUTO_SERIALIZATION();
    DECLARE_SCRIPTING_TYPE_WITH_CONSTRUCTOR_IMPL(QuadSphereFoliageAsset, ScriptingObject);

public:
    /// <summary>Placement and streaming settings for this foliage.</summary>
    API_FIELD() QuadSphereFoliageConfig Settings = QuadSphereFoliageConfig(10000.0);
};

/// <summary>Quad-sphere terrain actor with an editor foliage preview.</summary>
API_CLASS(Attributes="ActorContextMenu(\"New/Terrain/Quad Sphere (Native)\"), ActorToolbox(\"Terrain\", \"Quad Sphere (Native)\")") class FLAXENGINE_API QuadSphereActor : public Actor
{
    API_AUTO_SERIALIZATION();
    DECLARE_SCENE_OBJECT(QuadSphereActor);

public:
    /// <summary>Actor used for LOD in play mode; defaults to the main camera when unset. In edit mode, the scene viewport is preferred.</summary>
    API_FIELD(Attributes="EditorOrder(300), EditorDisplay(\"LOD\")") ScriptingObjectReference<Actor> LodTarget;
    /// <summary>Material applied to terrain patches.</summary>
    API_FIELD(Attributes="EditorOrder(700), EditorDisplay(\"Rendering\")") AssetReference<MaterialBase> Material;
    /// <summary>Repeats per base UV unit used to rebase patch UVs; zero disables rebasing.</summary>
    API_FIELD(Attributes="EditorOrder(710), EditorDisplay(\"Rendering\")") float UvRebaseRepeat = 0.0f;
    /// <summary>Base planet radius in local units.</summary>
    API_FIELD(Attributes="EditorOrder(100), EditorDisplay(\"Planet\")") double Radius = 100000.0;
    /// <summary>Generate a sphere without terrain displacement or biome noise.</summary>
    API_FIELD(Attributes="EditorOrder(110), EditorDisplay(\"Planet\")") bool SimpleSphere = false;
    /// <summary>Whether to generate terrain collision in play mode.</summary>
    API_FIELD(Attributes="EditorOrder(120), EditorDisplay(\"Planet\")") bool GenerateCollision = true;
    /// <summary>Whether terrain patches cast shadows.</summary>
    API_FIELD(Attributes="EditorOrder(720), EditorDisplay(\"Rendering\")") bool CastShadows = true;
    /// <summary>Number of mesh subdivisions per side of a terrain patch.</summary>
    API_FIELD(Attributes="EditorOrder(200), EditorDisplay(\"Chunks\")") int32 PatchResolution = 16;
    /// <summary>Number of base chunks per side of each cube face.</summary>
    API_FIELD(Attributes="EditorOrder(210), EditorDisplay(\"Chunks\")") int32 ChunksPerPatch = 1;
    /// <summary>Maximum quadtree refinement level for terrain LOD.</summary>
    API_FIELD(Attributes="EditorOrder(310), EditorDisplay(\"LOD\"), Limit(0, 10)") int32 MaxLod = 5;
    /// <summary>Distance threshold for refinement as a multiple of chunk size.</summary>
    API_FIELD(Attributes="EditorOrder(320), EditorDisplay(\"LOD\")") float LodDistance = 2.0f;
    /// <summary>Interval in seconds between terrain LOD updates.</summary>
    API_FIELD(Attributes="EditorOrder(330), EditorDisplay(\"LOD\")") float LodUpdateInterval = 0.5f;
    /// <summary>Maximum concurrent batches for terrain geometry, foliage placement, streamed prefab placement and single-prefab searches, each separately; zero selects a worker count automatically.</summary>
    API_FIELD(Attributes="EditorOrder(800), EditorDisplay(\"Generation\"), Limit(0, 32)") int32 GenerationWorkers = 0;
    /// <summary>Approximate main-thread patch installation budget in milliseconds.</summary>
    API_FIELD(Attributes="EditorOrder(810), EditorDisplay(\"Generation\")") float PatchInstallBudgetMs = 3.0f;
    /// <summary>Maximum world-space distance to a base chunk's conservative bounds; zero disables render culling without affecting collision.</summary>
    API_FIELD(Attributes="EditorOrder(230), EditorDisplay(\"Chunks\")") double ChunkCullDistance = 0.0;
    /// <summary>Fraction of the culling distance added to the hide threshold to reduce flicker.</summary>
    API_FIELD(Attributes="EditorOrder(240), EditorDisplay(\"Chunks\"), Limit(0, 1, 0.01f)") double ChunkCullHysteresis = 0.05;
    /// <summary>Depth of patch edge skirts in local units.</summary>
    API_FIELD(Attributes="EditorOrder(220), EditorDisplay(\"Chunks\")") float SkirtDepth = 100.0f;
    /// <summary>Initial amplitude of terrain noise in local units.</summary>
    API_FIELD(Attributes="EditorOrder(400), EditorDisplay(\"Terrain Shape\")") float NoiseHeight = 1000.0f;
    /// <summary>Additive offset applied to the generated terrain height in local units; does not affect biome distribution.</summary>
    API_FIELD(Attributes="EditorOrder(405), EditorDisplay(\"Terrain Shape\")") float NoiseHeightOffset = 0.0f;
    /// <summary>Initial frequency of terrain noise.</summary>
    API_FIELD(Attributes="EditorOrder(410), EditorDisplay(\"Terrain Shape\")") float NoiseFrequency = 4.0f;
    /// <summary>Number of terrain noise octaves.</summary>
    API_FIELD(Attributes="EditorOrder(420), EditorDisplay(\"Terrain Shape\")") int32 NoiseOctaves = 4;
    /// <summary>Seed used to generate terrain noise.</summary>
    API_FIELD(Attributes="EditorOrder(430), EditorDisplay(\"Terrain Shape\")") int32 NoiseSeed = 12345;
    /// <summary>Blend procedural heights toward neighboring grid samples. Zero disables smoothing. Smoothing varies with terrain LOD and fades at cube-face edges; prefab placement still uses the unsmoothed procedural surface. Rebuild after changing.</summary>
    API_FIELD(Attributes="EditorOrder(440), EditorDisplay(\"Terrain Shape\"), Limit(0, 1, 0.01f)") float TerrainSmoothingStrength = 0.0f;
    /// <summary>Weighted 3x3 or 5x5 height-grid smoothing kernel. Applies before beach shaping and terrain brushes. Rebuild after changing.</summary>
    API_FIELD(Attributes="EditorOrder(450), EditorDisplay(\"Terrain Shape\")") QuadSphereTerrainSmoothingKernel TerrainSmoothingKernel = QuadSphereTerrainSmoothingKernel::ThreeByThree;
    /// <summary>Number of material layers including beach as layer 0 (minimum 2). UV1-UV4 XY store layer weights 0-7 in pairs; UV0 remains the texture coordinate channel. Weights sum to one; beach is stored explicitly. Rebuild and update the material after changing.</summary>
    API_FIELD(Attributes="EditorOrder(500), EditorDisplay(\"Biomes\"), Limit(2, 8)") int32 BiomeLayerCount = 4;
    /// <summary>Width of the transition between competing biome layers.</summary>
    API_FIELD(Attributes="EditorOrder(510), EditorDisplay(\"Biomes\"), Limit(0, 1, 0.01f)") float BiomeBlendWidth = 0.5f;
    /// <summary>Optional descriptive name for this biome. Does not affect generation or material layer indices.</summary>
    API_FIELD(Attributes = "EditorOrder(529), EditorDisplay(\"Biome 1\")") String Biome1Name;
    /// <summary>Noise settings for material layer 1.</summary>
    API_FIELD(Attributes="EditorOrder(530), EditorDisplay(\"Biome 1\", \"Biome Settings\")") QuadSphereBiomeLayer BiomeLayer1 = QuadSphereBiomeLayer(104729);
    /// <summary>Extra terrain noise for biome layer 1. Biome brushes do not affect displacement weights; rebuild after changes.</summary>
    API_FIELD(Attributes="EditorOrder(531), EditorDisplay(\"Biome 1\", \"Terrain Settings\")") QuadSphereBiomeTerrainNoise TerrainLayer1 = QuadSphereBiomeTerrainNoise(104729);
    /// <summary>Optional descriptive name for this biome. Does not affect generation or material layer indices.</summary>
    API_FIELD(Attributes = "EditorOrder(539), EditorDisplay(\"Biome 2\")") String Biome2Name;
    /// <summary>Noise settings for material layer 2.</summary>
    API_FIELD(Attributes="EditorOrder(540), EditorDisplay(\"Biome 2\", \"Biome Settings\")") QuadSphereBiomeLayer BiomeLayer2 = QuadSphereBiomeLayer(209458);
    /// <summary>Extra terrain noise for biome layer 2.</summary>
    API_FIELD(Attributes="EditorOrder(541), EditorDisplay(\"Biome 2\", \"Terrain Settings\")") QuadSphereBiomeTerrainNoise TerrainLayer2 = QuadSphereBiomeTerrainNoise(209458);
    /// <summary>Optional descriptive name for this biome. Does not affect generation or material layer indices.</summary>
    API_FIELD(Attributes = "EditorOrder(549), EditorDisplay(\"Biome 3\")") String Biome3Name;
    /// <summary>Noise settings for material layer 3.</summary>
    API_FIELD(Attributes="EditorOrder(550), EditorDisplay(\"Biome 3\", \"Biome Settings\")") QuadSphereBiomeLayer BiomeLayer3 = QuadSphereBiomeLayer(314187);
    /// <summary>Extra terrain noise for biome layer 3.</summary>
    API_FIELD(Attributes="EditorOrder(551), EditorDisplay(\"Biome 3\", \"Terrain Settings\")") QuadSphereBiomeTerrainNoise TerrainLayer3 = QuadSphereBiomeTerrainNoise(314187);
    /// <summary>Optional descriptive name for this biome. Does not affect generation or material layer indices.</summary>
    API_FIELD(Attributes = "EditorOrder(559), EditorDisplay(\"Biome 4\")") String Biome4Name;
    /// <summary>Noise settings for material layer 4.</summary>
    API_FIELD(Attributes="EditorOrder(560), EditorDisplay(\"Biome 4\", \"Biome Settings\")") QuadSphereBiomeLayer BiomeLayer4 = QuadSphereBiomeLayer(418916);
    /// <summary>Extra terrain noise for biome layer 4.</summary>
    API_FIELD(Attributes="EditorOrder(561), EditorDisplay(\"Biome 4\", \"Terrain Settings\")") QuadSphereBiomeTerrainNoise TerrainLayer4 = QuadSphereBiomeTerrainNoise(418916);
    /// <summary>Optional descriptive name for this biome. Does not affect generation or material layer indices.</summary>
    API_FIELD(Attributes = "EditorOrder(569), EditorDisplay(\"Biome 5\")") String Biome5Name;
    /// <summary>Noise settings for material layer 5.</summary>
    API_FIELD(Attributes="EditorOrder(570), EditorDisplay(\"Biome 5\", \"Biome Settings\")") QuadSphereBiomeLayer BiomeLayer5 = QuadSphereBiomeLayer(523645);
    /// <summary>Extra terrain noise for biome layer 5.</summary>
    API_FIELD(Attributes="EditorOrder(571), EditorDisplay(\"Biome 5\", \"Terrain Settings\")") QuadSphereBiomeTerrainNoise TerrainLayer5 = QuadSphereBiomeTerrainNoise(523645);
    /// <summary>Optional descriptive name for this biome. Does not affect generation or material layer indices.</summary>
    API_FIELD(Attributes = "EditorOrder(579), EditorDisplay(\"Biome 6\")") String Biome6Name;
    /// <summary>Noise settings for material layer 6.</summary>
    API_FIELD(Attributes="EditorOrder(580), EditorDisplay(\"Biome 6\", \"Biome Settings\")") QuadSphereBiomeLayer BiomeLayer6 = QuadSphereBiomeLayer(628374);
    /// <summary>Extra terrain noise for biome layer 6.</summary>
    API_FIELD(Attributes="EditorOrder(581), EditorDisplay(\"Biome 6\", \"Terrain Settings\")") QuadSphereBiomeTerrainNoise TerrainLayer6 = QuadSphereBiomeTerrainNoise(628374);
    /// <summary>Optional descriptive name for this biome. Does not affect generation or material layer indices.</summary>
    API_FIELD(Attributes = "EditorOrder(589), EditorDisplay(\"Biome 7\")") String Biome7Name;
    /// <summary>Noise settings for material layer 7.</summary>
    API_FIELD(Attributes="EditorOrder(590), EditorDisplay(\"Biome 7\", \"Biome Settings\")") QuadSphereBiomeLayer BiomeLayer7 = QuadSphereBiomeLayer(733103);
    /// <summary>Extra terrain noise for biome layer 7.</summary>
    API_FIELD(Attributes="EditorOrder(591), EditorDisplay(\"Biome 7\", \"Terrain Settings\")") QuadSphereBiomeTerrainNoise TerrainLayer7 = QuadSphereBiomeTerrainNoise(733103);
    /// <summary>Water surface radius measured from the planet center in local units.</summary>
    API_FIELD(Attributes="EditorOrder(600), EditorDisplay(\"Water and Beach\")") double WaterHeight = 100000.0;
    /// <summary>Radial half-width of the beach band around the water surface.</summary>
    API_FIELD(Attributes="EditorOrder(610), EditorDisplay(\"Water and Beach\")") double BeachWidth = 0.0;
    /// <summary>Strength of terrain flattening toward the water surface within the beach band.</summary>
    API_FIELD(Attributes="EditorOrder(620), EditorDisplay(\"Water and Beach\"), Limit(0, 1, 0.01f)") float BeachSmoothing = 0.5f;
    /// <summary>Reusable prefab entry JSON assets, sampled on base terrain. Stable placement requires each asset to appear only once. Rebuild after editing assets or this list.</summary>
    API_FIELD(Attributes="EditorOrder(900), EditorDisplay(\"Prefabs\"), AssetReference(\"FlaxEngine.QuadSpherePrefabAsset\")") Array<AssetReference<JsonAsset>> PrefabAssets;
    /// <summary>Use the entry asset ID instead of its list index for prefab placement randomness. Enabling this changes existing placements and save identities but makes them independent of entry ordering. With this disabled, entry reordering also changes save identities. Rebuild after changing.</summary>
    API_FIELD(Attributes="EditorOrder(901), EditorDisplay(\"Prefabs\")") bool StablePrefabPlacement = false;
    /// <summary>Persistent identity of this planet for prefab saves. Empty uses the actor ID; set this explicitly for dynamically created planets and keep it unique per planet. Rebuild after changing.</summary>
    API_FIELD(Attributes="EditorOrder(902), EditorDisplay(\"Prefabs\")") Guid PrefabSavePlanetId = Guid::Empty;
    /// <summary>Save identity version. Increment and rebuild when changing generation settings in ways that make old prefab save data incompatible. The terrain seed and base chunk count are already part of the identity.</summary>
    API_FIELD(Attributes="EditorOrder(903), EditorDisplay(\"Prefabs\"), Limit(0)") int32 PrefabSaveVersion = 0;
    /// <summary>Maximum prefab placement attempts scheduled per update for streamed entries and, separately, for single-instance searches. Placement runs on workers; spawning remains on the main thread. Pending earlier eligible chunks or single-instance searches can delay later ones.</summary>
    API_FIELD(Attributes="EditorOrder(910), EditorDisplay(\"Prefabs\"), Limit(1, 100000)") int32 PrefabAttemptsPerUpdate = 128;
    /// <summary>Reusable foliage entry JSON assets placed on committed terrain. Rebuild after editing assets or this list.</summary>
    API_FIELD(Attributes="EditorOrder(1000), EditorDisplay(\"Foliage\"), AssetReference(\"FlaxEngine.QuadSphereFoliageAsset\")") Array<AssetReference<JsonAsset>> FoliageAssets;
    /// <summary>Show streamed foliage around the scene viewport outside play mode.</summary>
    API_FIELD(Attributes="EditorOrder(1010), EditorDisplay(\"Foliage\")") bool PreviewFoliageInEditor = true;
    /// <summary>Editor preview distance for entries using the legacy distance when that distance is zero. Zero disables this fallback.</summary>
    API_FIELD(Attributes="EditorOrder(1020), EditorDisplay(\"Foliage\"), Limit(0)") double EditorFoliagePreviewDistance = 10000.0;
    /// <summary>Legacy default foliage streaming distance.</summary>
    API_FIELD(Attributes="HideInEditor") double FoliageSpawnDistance = 0.0;
    /// <summary>Number of foliage cells per cube-face side.</summary>
    API_FIELD(Attributes="EditorOrder(1030), EditorDisplay(\"Foliage\"), Limit(1, 1024)") int32 FoliageCellsPerFace = 1024;
    /// <summary>Maximum simultaneously streamed foliage entry/cell pairs. Entries with no possible biome match do not consume this limit.</summary>
    API_FIELD(Attributes="EditorOrder(1040), EditorDisplay(\"Foliage\"), Limit(1, 4096)") int32 MaxFoliageCells = 512;
    /// <summary>Maximum foliage placement attempts scheduled per update and maximum instances installed per update. Placement runs on workers; installation and cluster updates run on the main thread.</summary>
    API_FIELD(Attributes="EditorOrder(1050), EditorDisplay(\"Foliage\"), Limit(1, 100000)") int32 FoliageAttemptsPerUpdate = 1024;
    /// <summary>Minimum seconds between intermediate cluster rebuilds for a dense cell. Zero publishes every installation batch; the first and final batches are always published immediately. Terrain LOD replacements publish only when the replacement cell is complete.</summary>
    API_FIELD(Attributes="EditorOrder(1060), EditorDisplay(\"Foliage\"), Limit(0)") float FoliageClusterRebuildInterval = 0.1f;
    /// <summary>Legacy default foliage shadow setting.</summary>
    API_FIELD(Attributes="HideInEditor") bool FoliageCastShadows = true;
    /// <summary>Legacy default foliage collision distance.</summary>
    API_FIELD(Attributes="HideInEditor") double FoliageCollisionDistance = 0.0;
    /// <summary>Legacy default maximum active foliage colliders per entry.</summary>
    API_FIELD(Attributes="HideInEditor") int32 MaxFoliageColliders = 64;

    /// <summary>Gets latitude, longitude and altitude from a world-space position.</summary>
    /// <returns>True on success; false for invalid input or transform.</returns>
    API_FUNCTION() bool GetCoordinates(API_PARAM(Ref) const Vector3& worldPosition, API_PARAM(Out) float& latitude,
                                       API_PARAM(Out) float& longitude, API_PARAM(Out) float& altitude) const;

    /// <summary>Rebuilds terrain after settings or brushes have changed.</summary>
    API_FUNCTION(Attributes="Button(\"Rebuild Terrain\", \"Update the planet preview after changing terrain settings.\")") void RebuildTerrain();

    /// <summary>Whether all committed terrain patches have active static physics shapes in play mode.</summary>
    API_PROPERTY(Attributes="HideInEditor, NoSerialize") bool GetIsTerrainReady() const;

    /// <summary>Whether committed terrain has an active static physics shape in the direction of a world-space position.</summary>
    /// <remarks>This tests one direction, not complete terrain or prefab readiness in a volume.</remarks>
    API_FUNCTION() bool IsGroundReady(API_PARAM(Ref) const Vector3& worldPosition) const;

    /// <summary>Checks placement and installed collision for currently streamed owned prefabs.</summary>
    /// <remarks>
    /// Main thread only, outside scene mutation and simulation. The work limit includes placement
    /// entries, candidates and prefab hierarchy actors. This is a conservative check across all
    /// camera-streamed chunks and single instances, not just the requested navigation area. On Ready,
    /// target and usesTarget identify the current camera selection for IsPrefabNavigationCurrent;
    /// failedActor identifies a collider when a hierarchy check fails or is pending, otherwise it is empty.
    /// Only static box and mesh colliders on the selected layers are supported. It does not certify
    /// terrain, foliage, other scene geometry, unspawned out-of-range prefabs, future mutations,
    /// or that camera streaming covers the navigation volume.
    /// </remarks>
    QuadSpherePrefabNavigationStatus CheckPrefabNavigationReadiness(uint32 layerMask, int32 maxWork,
        Vector3& target, bool& usesTarget, Guid& failedActor) const;

    /// <summary>Checks whether a previously ready prefab streaming target remains current.</summary>
    /// <remarks>This inexpensive check must be combined with geometry change observation and a fresh readiness check on each update.</remarks>
    bool IsPrefabNavigationCurrent(const Vector3& target, bool usesTarget) const;

    /// <summary>Native notification before quad-sphere-owned terrain or prefab collision may change.</summary>
    /// <remarks>
    /// Called on the main thread before terrain patch commits, runtime teardown and before spawning or
    /// despawning a quad-sphere-owned prefab. Subscribers must not mutate the planet, scene, or
    /// subscriptions from this callback. This is a conservative notification, not a complete physics change observer or
    /// a certificate that streamed geometry is ready. Unsubscribe before the actor is destroyed.
    /// </remarks>
    Delegate<> NavigationGeometryChanging;

    /// <summary>Gets named world transforms of successfully spawned single-instance prefabs. Results are runtime-only, become available after terrain generation and placement, and are regenerated on rebuild. Destroyed instances retain their last recorded transform until rebuild.</summary>
    API_FUNCTION() void GetSinglePrefabTransforms(API_PARAM(Out) Array<QuadSphereSinglePrefabTransform>& transforms) const;

    /// <summary>Gets a single-instance prefab's world transform by its case-sensitive entry name.</summary>
    /// <returns>True if the instance has been placed, including when it has since been destroyed; false if unknown or placement is pending or failed.</returns>
    API_FUNCTION() bool TryGetSinglePrefabTransform(const String& name, API_PARAM(Out) Transform& worldTransform) const;

    /// <summary>Called before a prefab is created. Subscribe before terrain placement begins. Set allowSpawn to false to suppress a saved destroyed placement. Called again if a streamed placement is reconsidered; a suppressed single instance is reconsidered on rebuild.</summary>
    API_EVENT() Delegate<const String&, bool&> PrefabSpawning;
    /// <summary>Called after creating and positioning a prefab but before parenting it to the planet and beginning play. Restore saved state here; the actor has no planet parent yet, and its scripts have already received OnAwake.</summary>
    API_EVENT() Delegate<const String&, Actor*> PrefabPreparing;
    /// <summary>Called before a quad-sphere-owned prefab is deactivated for streaming, rebuild or teardown. Externally destroyed actors must be saved by game code when they are destroyed.</summary>
    API_EVENT() Delegate<const String&, Actor*> PrefabDespawning;

    /// <summary>Gets the deterministic save identity for a currently spawned prefab root actor. Available during PrefabPreparing and while the actor is tracked.</summary>
    API_FUNCTION() bool TryGetPrefabPlacementId(Actor* instance, API_PARAM(Out) String& placementId) const;

    ~QuadSphereActor() override;
    void OnBeginPlay() override;
    void OnEndPlay() override;

private:
    friend class QuadSphereBrush;
    QuadSphereRuntime* _runtime = nullptr;
    void UpdateTerrain();
};

/// <summary>
/// A non-destructive brush for quad-sphere terrain. Add each native quad sphere to Targets and place the influence volume
/// across its unbrushed surface. Simple Sphere disables brushes. Changes are applied asynchronously to affected patches;
/// brushes smaller than the terrain vertex spacing may not visibly deform the mesh.
/// </summary>
API_CLASS(Attributes="ActorContextMenu(\"New/Terrain/Quad Sphere Brush (Native)\"), ActorToolbox(\"Terrain\", \"Quad Sphere Brush (Native)\")") class FLAXENGINE_API QuadSphereBrush : public Actor
{
    DECLARE_SCENE_OBJECT(QuadSphereBrush);

public:
    /// <summary>Explicitly targeted native quad spheres. Brushes in prefabs spawned by a quad sphere also target their owner.</summary>
    API_FIELD() Array<ScriptingObjectReference<QuadSphereActor>> Targets;

    /// <summary>Brush operation.</summary>
    API_FIELD() QuadSphereBrushMode Mode = QuadSphereBrushMode::Carve;

    /// <summary>Optional material and foliage biome override.</summary>
    API_FIELD() QuadSphereBrushBiome BiomeOverride = QuadSphereBrushBiome::None;

    /// <summary>Whether this brush paints vertex colors. Painting is independent of the terrain operation and biome override.</summary>
    API_FIELD() bool PaintVertexColors = false;

    /// <summary>RGBA paint target, with each component in the range [0, 1]. Brushes blend all channels over transparent black in brush order using their falloff. Set Mode to None for painting without terrain deformation. Paint is sampled at the unbrushed surface and follows the current patch resolution.</summary>
    API_FIELD() Color VertexPaintColor = Color(0.0f);

    /// <summary>Enables vertex color painting with the supplied RGBA target on the main thread. The brush must remain active and target the planet; moving, disabling or removing it removes its previous contribution. Paint-only changes update affected color buffers without rebuilding terrain, collision or foliage; updates wait for any active terrain generation. Save and restore runtime-created brushes in game code. Returns false when called off the main thread or for components outside [0, 1] or non-finite values.</summary>
    API_FUNCTION() bool SetVertexColorPaint(const Color& color);

    /// <summary>Shape of the brush influence volume.</summary>
    API_FIELD() QuadSphereBrushShape Shape = QuadSphereBrushShape::Circle;

    /// <summary>World-space radius or cube half-size. Actor scale does not affect this size.</summary>
    API_FIELD() float Radius = 1000.0f;

    /// <summary>Fraction of the radius used for a smooth edge.</summary>
    API_FIELD(Attributes="Limit(0, 1, 0.01f)") float Falloff = 0.25f;

    /// <summary>Amount by which the carve operation lowers terrain, in planet-local units.</summary>
    API_FIELD() float Depth = 100.0f;

    /// <summary>Order in which overlapping brushes are applied; ties are ordered by actor ID.</summary>
    API_FIELD() int32 Order = 0;

public:
    bool TargetsActor(const QuadSphereActor* actor) const;
    static void GetSquareAxes(const Vector3& position, const Vector3& planetCenter, const Quaternion& rotation,
                              Vector3& normal, Vector3& axisX, Vector3& axisY);

    void Serialize(SerializeStream& stream, const void* otherObj) override;
    void Deserialize(DeserializeStream& stream, ISerializeModifier* modifier) override;
#if USE_EDITOR
    void OnDebugDrawSelected() override;
#endif
};
