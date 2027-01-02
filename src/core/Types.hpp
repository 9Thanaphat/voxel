#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace voxel {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;
using f32 = float;
using f64 = double;

constexpr i32 kChunkSize = 16;
constexpr i32 kChunkArea = kChunkSize * kChunkSize;
constexpr i32 kChunkVolume = kChunkSize * kChunkSize * kChunkSize;

enum class BlockId : u16 {
    Air = 0,
    Grass = 1,        // Grayscale top + grayscale side overlay (biome-tinted)
    Dirt = 2,         // Dark organic topsoil (Horizon A)
    Subsoil = 3,      // Warm clay-loam subsoil (Horizon B)
    Gravel = 4,       // Weathered regolith / talus (Horizon C)
    Sand = 5,         // Coastal / desert sand
    Stone = 6,        // Cliff & bedrock strata (Horizon R)
    DeepStone = 7,    // Deep dark slate / basalt
    Snow = 8,         // High-altitude alpine peaks
    Clay = 9,         // Blue-grey riverbank & marsh clay
    Podzol = 10,      // Taiga / redwood pine-needle forest floor
    ForestLitter = 11,// Broadleaf woodland mossy leaf-litter soil
    Mud = 12,         // Dark glistening swamp / wetland mud
    DryDirt = 13,     // Sun-baked cracked savanna earth
    RedSand = 14,     // Iron-oxide terracotta red desert sand
    Sandstone = 15,   // Warm buff desert / coastal sedimentary rock
    RedSandstone = 16,// Rust-orange badlands canyon sandstone
    Terracotta = 17,  // Banded red/ochre badlands claystone strata
    Limestone = 18,   // Pale cream-grey temperate cliff limestone
    MossyStone = 19,  // Weathered rock draped with dark forest moss
    Ice = 20,         // Compressed glacial blue-grey mountain ice
    OakLog = 21,      // Dark grooved oak / woodland trunk
    PineLog = 22,     // Reddish-brown conifer / redwood trunk
    BirchLog = 23,    // Pale birch bark with dark horizontal lenticels
    OakLeaves = 24,      // Grayscale broadleaf canopy (biome-tinted)
    PineLeaves = 25,     // Deep evergreen conifer needles
    AutumnLeaves = 26,   // Warm russet/amber woodland foliage
    Granite = 27,        // Speckled warm pink-grey alpine granite
    Basalt = 28,         // Dark columnar volcanic / coastal sea-cliff basalt
    OchreTerracotta = 29,// Warm golden-ochre banded badlands claystone
    HeatherGrass = 30,   // Olive-moss & heather-blossom highland moor turf
    StoneBrick = 31,     // Dressed medieval ashlar stone brick masonry
    CrackedStoneBrick = 32, // Weathered fissured medieval stone brick masonry
    Farmland = 33,       // Tilled agricultural furrow soil for planting crops
    OakPlanks = 34,      // Sawn warm medieval oak wood planks
    PinePlanks = 35,     // Weathered darker conifer wood planks
    MapleLog = 36,       // Warm amber-brown furrowed maple trunk
    SakuraLog = 37,      // Dark cherry-plum sakura bark with pale lenticels
    AcaciaLog = 38,      // Sun-weathered warm ash-grey savanna acacia trunk
    WillowLog = 39,      // Mossy ridged grey-brown wetland willow trunk
    RedwoodLog = 40,     // Rich fibrous cinnamon-mahogany sequoia trunk
    CypressLog = 41,     // Fluted ashy-tan swamp cypress trunk
    DeadwoodLog = 42,    // Sun-bleached weathered silver-grey deadwood trunk
    Scaffold = 43,       // Modular medieval rope-lashed timber scaffolding (auto-connects 6-way!)
    CopperOre = 44,      // Native copper ore veins embedded in shallow bedrock strata
    RiverPebbles = 45,   // Smooth water-worn river pebbles for mountain brooks & point bars
    AlluvialSilt = 46,   // Fine fertile river-valley silt for floodplains & deltas
    Slate = 47,          // Dark blue-grey metamorphic slate for alpine crags & deep gorges
    Shale = 48,          // Thin dark layered sedimentary shale for ravine ledges & cuestas
    Chalk = 49,          // Warm cream-white limestone chalk for karst sinkholes & cliffs
    Scree = 50,          // Angular fractured rock debris for mountain talus/scree cones
    PackedGlacierIce = 51, // Dense compressed deep-blue glacial ice for alpine cirques
    WetMossyCobble = 52, // Damp emerald-mossy cobbles for waterfall plunge pools & wet chasms
    SulfurCrust = 53,    // Crystalline yellow sulfur mineral crust around sulfide acid pools
    Travertine = 54,     // Banded geothermal mineral limestone terrace stone
    BasaltScoria = 55,   // Dark porous volcanic scoria rock around geothermal vents
    SaltCrust = 56,      // Bright crystalline evaporite salt pan crust (Salt Flats / Salar)
    VolcanicAsh = 57,    // Fine charcoal volcanic tephra ash (Volcanic Wasteland)
    JungleLog = 58,      // Moss-streaked mahogany tropical rainforest hardwood trunk
    PalmLog = 59,        // Warm ringed tropical palm trunk (Desert Oasis / Tropical Beach)
};

inline constexpr u8 kMaxBlockId = 59U;

/// Distinct hydrological / geochemical water pool classification for shaders, ecosystem & gameplay hooks.
enum class WaterPoolType : u8 {
    FreshWater = 0,
    SaltWater = 1,
    SulfideAcid = 2,
    HotSpring = 3,
};

enum class GameMode : u8 {
    Survival = 0,
    Creative = 1,
};

[[nodiscard]] constexpr const char* gameModeName(GameMode mode) noexcept {
    return (mode == GameMode::Survival) ? "SURVIVAL" : "CREATIVE";
}

enum class BlockShape : u8 {
    Full = 0,
    SlabBottom = 1,
    SlabTop = 2,
    WallX = 3,          // Centered vertical slab spanning X: [0..1, 0..1, 0.25..0.75]
    WallZ = 4,          // Centered vertical slab spanning Z: [0.25..0.75, 0..1, 0..1]
    VertSlabNorth = 5,  // Flush against -Z side: [0..1, 0..1, 0..0.5]
    VertSlabSouth = 6,  // Flush against +Z side: [0..1, 0..1, 0.5..1]
    VertSlabWest = 7,   // Flush against -X side: [0..0.5, 0..1, 0..1]
    VertSlabEast = 8,   // Flush against +X side: [0.5..1, 0..1, 0..1]
    StairNorth = 9,     // 2-step stair ascending toward -Z (high back at z in [0..0.5])
    StairSouth = 10,    // 2-step stair ascending toward +Z (high back at z in [0.5..1])
    StairWest = 11,     // 2-step stair ascending toward -X (high back at x in [0..0.5])
    StairEast = 12,     // 2-step stair ascending toward +X (high back at x in [0.5..1])
    StairTopNorth = 13, // Inverted ceiling stair, drop step at -Z
    StairTopSouth = 14, // Inverted ceiling stair, drop step at +Z
    StairTopWest = 15,  // Inverted ceiling stair, drop step at -X
    StairTopEast = 16,  // Inverted ceiling stair, drop step at +X
    RoofNorth = 17,     // 45-deg pitched roof rising toward -Z (y=1 at z=0, y=0 at z=1)
    RoofSouth = 18,     // 45-deg pitched roof rising toward +Z (y=1 at z=1, y=0 at z=0)
    RoofWest = 19,      // 45-deg pitched roof rising toward -X (y=1 at x=0, y=0 at x=1)
    RoofEast = 20,      // 45-deg pitched roof rising toward +X (y=1 at x=1, y=0 at x=0)
    Pillar = 21,        // Centered 0.75m square architectural column; bridges seamlessly into adjacent Walls!
};

/// Bits 0..7 store Base Material ID (0..255); Bits 8..14 store BlockShape (0..127);
/// Bit 15 (0x8000) stores Half-Y Vertical Shift (-0.5m) so ANY block can sit flush on top of a Bottom Slab!
constexpr u16 kBaseBlockMask = 0x00FFU;
constexpr u16 kShapeShift = 8U;
constexpr u16 kShapeMask = 0x7F00U;
constexpr u16 kHalfYOffsetMask = 0x8000U;
constexpr i32 kPlacementModeCount = 7;

[[nodiscard]] constexpr const char* blockName(BlockId id) noexcept {
    switch (static_cast<BlockId>(static_cast<u16>(id) & kBaseBlockMask)) {
        case BlockId::Air:             return "AIR";
        case BlockId::Grass:           return "GRASS";
        case BlockId::Dirt:            return "DIRT";
        case BlockId::Subsoil:         return "SUBSOIL";
        case BlockId::Gravel:          return "GRAVEL";
        case BlockId::Sand:            return "SAND";
        case BlockId::Stone:           return "STONE";
        case BlockId::DeepStone:       return "DEEP STONE";
        case BlockId::Snow:            return "SNOW";
        case BlockId::Clay:            return "CLAY";
        case BlockId::Podzol:          return "PODZOL";
        case BlockId::ForestLitter:    return "FOREST LITTER";
        case BlockId::Mud:             return "MUD";
        case BlockId::DryDirt:         return "DRY DIRT";
        case BlockId::RedSand:         return "RED SAND";
        case BlockId::Sandstone:       return "SANDSTONE";
        case BlockId::RedSandstone:    return "RED SANDSTONE";
        case BlockId::Terracotta:      return "TERRACOTTA";
        case BlockId::Limestone:       return "LIMESTONE";
        case BlockId::MossyStone:      return "MOSSY STONE";
        case BlockId::Ice:             return "ICE";
        case BlockId::OakLog:          return "OAK LOG";
        case BlockId::PineLog:         return "PINE LOG";
        case BlockId::BirchLog:        return "BIRCH LOG";
        case BlockId::OakLeaves:       return "OAK LEAVES";
        case BlockId::PineLeaves:      return "PINE LEAVES";
        case BlockId::AutumnLeaves:    return "AUTUMN LEAVES";
        case BlockId::Granite:         return "GRANITE";
        case BlockId::Basalt:          return "BASALT";
        case BlockId::OchreTerracotta:   return "OCHRE TERRACOTTA";
        case BlockId::HeatherGrass:      return "HEATHER MOOR";
        case BlockId::StoneBrick:        return "STONE BRICK";
        case BlockId::CrackedStoneBrick: return "CRACKED STONE BRICK";
        case BlockId::Farmland:          return "FARMLAND";
        case BlockId::OakPlanks:         return "OAK PLANKS";
        case BlockId::PinePlanks:        return "PINE PLANKS";
        case BlockId::MapleLog:          return "MAPLE LOG";
        case BlockId::SakuraLog:         return "SAKURA LOG";
        case BlockId::AcaciaLog:         return "ACACIA LOG";
        case BlockId::WillowLog:         return "WILLOW LOG";
        case BlockId::RedwoodLog:        return "REDWOOD LOG";
        case BlockId::CypressLog:        return "CYPRESS LOG";
        case BlockId::DeadwoodLog:       return "DEADWOOD LOG";
        case BlockId::Scaffold:          return "SCAFFOLD";
        case BlockId::CopperOre:         return "COPPER ORE";
        case BlockId::RiverPebbles:      return "RIVER PEBBLES";
        case BlockId::AlluvialSilt:      return "ALLUVIAL SILT";
        case BlockId::Slate:             return "SLATE";
        case BlockId::Shale:             return "SHALE";
        case BlockId::Chalk:             return "CHALK";
        case BlockId::Scree:             return "SCREE";
        case BlockId::PackedGlacierIce:  return "GLACIER ICE";
        case BlockId::WetMossyCobble:    return "WET MOSSY COBBLE";
        case BlockId::SulfurCrust:       return "SULFUR CRUST";
        case BlockId::Travertine:        return "TRAVERTINE";
        case BlockId::BasaltScoria:      return "BASALT SCORIA";
        case BlockId::SaltCrust:         return "SALT CRUST";
        case BlockId::VolcanicAsh:       return "VOLCANIC ASH";
        case BlockId::JungleLog:         return "JUNGLE LOG";
        case BlockId::PalmLog:           return "PALM LOG";
    }
    return "UNKNOWN";
}

enum class BiomeId : u8 {
    Ocean = 0,
    DeepOcean = 1,
    Beach = 2,
    RockyCoast = 3,
    Lake = 4,
    Swamp = 5,
    Meadow = 6,
    FlowerValley = 7,
    TemperateForest = 8,
    AutumnForest = 9,
    RedwoodForest = 10,
    Taiga = 11,
    HighlandMoor = 12,
    AlpineTundra = 13,
    SnowPeaks = 14,
    Savanna = 15,
    Desert = 16,
    Badlands = 17,
    // 18 New Real-World Earth Biomes (18..35 -> 36 Total Biomes!)
    TropicalRainforest = 18,
    BambooForest = 19,
    MangroveSwamp = 20,
    CoralReef = 21,
    CherryBlossomGrove = 22,
    BirchForest = 23,
    MediterraneanChaparral = 24,
    SteppePrairie = 25,
    PolarTundra = 26,
    GlacierIceSheet = 27,
    FrozenOcean = 28,
    RedDesert = 29,
    SaltFlats = 30,
    DesertOasis = 31,
    VolcanicWasteland = 32,
    GeothermalSprings = 33,
    KarstPeaks = 34,
    ChalkCliffs = 35,
};

inline constexpr std::size_t kBiomeCount = 36U;

[[nodiscard]] constexpr const char* biomeName(BiomeId biome) noexcept {
    switch (biome) {
        case BiomeId::Ocean:                  return "OCEAN";
        case BiomeId::DeepOcean:              return "DEEP OCEAN";
        case BiomeId::Beach:                  return "BEACH";
        case BiomeId::RockyCoast:             return "ROCKY COAST";
        case BiomeId::Lake:                   return "LAKE";
        case BiomeId::Swamp:                  return "SWAMP";
        case BiomeId::Meadow:                 return "MEADOW";
        case BiomeId::FlowerValley:           return "FLOWER VALLEY";
        case BiomeId::TemperateForest:        return "TEMPERATE FOREST";
        case BiomeId::AutumnForest:           return "AUTUMN FOREST";
        case BiomeId::RedwoodForest:          return "REDWOOD FOREST";
        case BiomeId::Taiga:                  return "TAIGA";
        case BiomeId::HighlandMoor:           return "HIGHLAND MOOR";
        case BiomeId::AlpineTundra:           return "ALPINE TUNDRA";
        case BiomeId::SnowPeaks:              return "SNOW PEAKS";
        case BiomeId::Savanna:                return "SAVANNA";
        case BiomeId::Desert:                 return "DESERT";
        case BiomeId::Badlands:               return "BADLANDS";
        case BiomeId::TropicalRainforest:     return "TROPICAL RAINFOREST";
        case BiomeId::BambooForest:           return "BAMBOO FOREST";
        case BiomeId::MangroveSwamp:          return "MANGROVE SWAMP";
        case BiomeId::CoralReef:              return "CORAL REEF";
        case BiomeId::CherryBlossomGrove:     return "CHERRY BLOSSOM GROVE";
        case BiomeId::BirchForest:            return "BIRCH FOREST";
        case BiomeId::MediterraneanChaparral: return "MEDITERRANEAN HILLS";
        case BiomeId::SteppePrairie:          return "STEPPE PRAIRIE";
        case BiomeId::PolarTundra:            return "POLAR TUNDRA";
        case BiomeId::GlacierIceSheet:        return "GLACIER ICE SHEET";
        case BiomeId::FrozenOcean:            return "FROZEN OCEAN";
        case BiomeId::RedDesert:              return "RED DESERT";
        case BiomeId::SaltFlats:              return "SALT FLATS";
        case BiomeId::DesertOasis:            return "DESERT OASIS";
        case BiomeId::VolcanicWasteland:      return "VOLCANIC WASTELAND";
        case BiomeId::GeothermalSprings:      return "GEOTHERMAL SPRINGS";
        case BiomeId::KarstPeaks:             return "KARST PEAKS";
        case BiomeId::ChalkCliffs:            return "CHALK CLIFFS";
    }
    return "MEADOW";
}

[[nodiscard]] constexpr BlockId baseBlock(BlockId id) noexcept {
    return static_cast<BlockId>(static_cast<u16>(id) & kBaseBlockMask);
}

[[nodiscard]] constexpr bool isSolidBlock(BlockId id) noexcept {
    return baseBlock(id) != BlockId::Air;
}

/// True ONLY for fertile soil/turf/silt/mud blocks where land grass, wildflowers, ferns, reeds & trees can root.
/// Explicitly excludes ALL stone, rock, pebbles, gravel, scree, slate, chalk, ice, snow & volcanic crust!
[[nodiscard]] constexpr bool isPlantableLandBlock(BlockId id) noexcept {
    switch (baseBlock(id)) {
        case BlockId::Grass:
        case BlockId::Dirt:
        case BlockId::Subsoil:
        case BlockId::Podzol:
        case BlockId::ForestLitter:
        case BlockId::Mud:
        case BlockId::Clay:
        case BlockId::AlluvialSilt:
        case BlockId::DryDirt:
        case BlockId::HeatherGrass:
        case BlockId::Farmland:
            return true;
        default:
            return false;
    }
}

/// True ONLY for soft submerged sediment beds (silt, mud, clay, sand, dirt) where aquatic plants can root
/// (NEVER solid rock, cobbles, pebbles, gravel, basalt, or sulfur crust!).
[[nodiscard]] constexpr bool isPlantableAquaticBed(BlockId id) noexcept {
    switch (baseBlock(id)) {
        case BlockId::AlluvialSilt:
        case BlockId::Mud:
        case BlockId::Clay:
        case BlockId::Sand:
        case BlockId::RedSand:
        case BlockId::Dirt:
        case BlockId::Subsoil:
            return true;
        default:
            return false;
    }
}

/// True for marine seabed substrates where corals, sponges, kelp holdfasts & marine seaweeds anchor.
/// Strictly excludes SulfurCrust, Travertine, Ice, Snow, and Wood.
[[nodiscard]] constexpr bool isCoralSubstrate(BlockId id) noexcept {
    switch (baseBlock(id)) {
        case BlockId::Sand:
        case BlockId::RedSand:
        case BlockId::Gravel:
        case BlockId::Clay:
        case BlockId::Basalt:
        case BlockId::DeepStone:
        case BlockId::Stone:
        case BlockId::Limestone:
        case BlockId::Slate:
        case BlockId::Shale:
        case BlockId::Chalk:
        case BlockId::RiverPebbles:
        case BlockId::WetMossyCobble:
            return true;
        default:
            return false;
    }
}

/// True for wet freshwater rock/pebble beds where submerged River Water Moss (Java Moss) naturally clings.
[[nodiscard]] constexpr bool isMossRockSubstrate(BlockId id) noexcept {
    switch (baseBlock(id)) {
        case BlockId::RiverPebbles:
        case BlockId::WetMossyCobble:
        case BlockId::MossyStone:
        case BlockId::Slate:
        case BlockId::Stone:
            return true;
        default:
            return false;
    }
}

/// Texture layer indices into u_GrassArray (32 layers: grass_0.png .. grass_31.png).
namespace PlantLayer {
inline constexpr i32 kShortGrass0        = 0;
inline constexpr i32 kShortGrass1        = 1;
inline constexpr i32 kTallGrass0         = 2;
inline constexpr i32 kTallGrass1         = 3;
inline constexpr i32 kCattail            = 4;
inline constexpr i32 kRiverReeds         = 5;
inline constexpr i32 kOceanSeagrass      = 6;
inline constexpr i32 kWaterFern          = 7;
inline constexpr i32 kTapeGrass          = 8;
inline constexpr i32 kHornwort           = 9;
// Saltwater Marine Corals, Kelp, Seaweeds & Abyssal Bioluminescent Flora (10..22)
inline constexpr i32 kStaghornCoral      = 10;
inline constexpr i32 kElkhornCoral       = 11;
inline constexpr i32 kGorgonianSeaFan    = 12;
inline constexpr i32 kFireCoral          = 13;
inline constexpr i32 kOrganPipeCoral     = 14;
inline constexpr i32 kSeaAnemone         = 15;
inline constexpr i32 kGiantKelpStalk     = 16;
inline constexpr i32 kGiantKelpCrown     = 17;
inline constexpr i32 kSeaLettuce         = 18;
inline constexpr i32 kRedSeaweed         = 19;
inline constexpr i32 kBladderwrack       = 20;
inline constexpr i32 kBiolumSeaPen       = 21;
inline constexpr i32 kAbyssalGlowAnemone = 22;
// Freshwater Submerged & Emergent Flora (23..31)
inline constexpr i32 kElodea             = 23;
inline constexpr i32 kAmazonSword        = 24;
inline constexpr i32 kRedRotala          = 25;
inline constexpr i32 kRiverWaterMoss     = 26;
inline constexpr i32 kDeepPondweed       = 27;
inline constexpr i32 kPapyrusSedge       = 28;
inline constexpr i32 kWaterIris          = 29;
inline constexpr i32 kArrowhead          = 30;
inline constexpr i32 kHorsetailRush      = 31;
// Real-World Terrestrial Flora (32..95 -> 64 botanical sprites powering 92 Tier-1 species in PlantRegistry!)
inline constexpr i32 kTerrestrialStart   = 32;
inline constexpr std::size_t kCount      = 96U;

[[nodiscard]] constexpr bool isHardCoralLayer(i32 layer) noexcept {
    return layer == kStaghornCoral || layer == kElkhornCoral ||
           layer == kFireCoral || layer == kOrganPipeCoral;
}

[[nodiscard]] constexpr bool isSaltwaterLayer(i32 layer) noexcept {
    return layer == kOceanSeagrass || (layer >= kStaghornCoral && layer <= kAbyssalGlowAnemone);
}
} // namespace PlantLayer

/// Texture layer indices into u_LilyArray (8 layers: lily_0.png .. lily_7.png).
namespace LilyLayer {
inline constexpr i32 kLilyPad            = 0;
inline constexpr i32 kPinkLotus          = 1;
inline constexpr i32 kGiantVictoriaLily  = 2;
inline constexpr i32 kDuckweedMat        = 3;
inline constexpr i32 kWaterHyacinth      = 4;
inline constexpr i32 kWaterLettuce       = 5;
inline constexpr i32 kRedAzolla          = 6;
inline constexpr i32 kFloatingSargassum  = 7;
inline constexpr std::size_t kCount      = 8U;
} // namespace LilyLayer

[[nodiscard]] constexpr bool isLeafBlock(BlockId id) noexcept {
    switch (baseBlock(id)) {
        case BlockId::OakLeaves:
        case BlockId::PineLeaves:
        case BlockId::AutumnLeaves:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] constexpr bool isLogBlock(BlockId id) noexcept {
    switch (baseBlock(id)) {
        case BlockId::OakLog:
        case BlockId::PineLog:
        case BlockId::BirchLog:
        case BlockId::MapleLog:
        case BlockId::SakuraLog:
        case BlockId::AcaciaLog:
        case BlockId::WillowLog:
        case BlockId::RedwoodLog:
        case BlockId::CypressLog:
        case BlockId::DeadwoodLog:
        case BlockId::JungleLog:
        case BlockId::PalmLog:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] constexpr bool isHalfYShifted(BlockId id) noexcept {
    return isSolidBlock(id) && ((static_cast<u16>(id) & kHalfYOffsetMask) != 0U);
}

[[nodiscard]] constexpr BlockId makeHalfYShifted(BlockId id) noexcept {
    if (!isSolidBlock(id)) {
        return BlockId::Air;
    }
    return static_cast<BlockId>(static_cast<u16>(id) | kHalfYOffsetMask);
}

[[nodiscard]] constexpr BlockId clearHalfYShift(BlockId id) noexcept {
    return static_cast<BlockId>(static_cast<u16>(id) & static_cast<u16>(~kHalfYOffsetMask));
}

[[nodiscard]] constexpr f32 blockYOffset(BlockId id) noexcept {
    return isHalfYShifted(id) ? -0.5f : 0.0f;
}

[[nodiscard]] constexpr BlockShape blockShape(BlockId id) noexcept {
    if (!isSolidBlock(id)) {
        return BlockShape::Full;
    }
    const u8 raw = static_cast<u8>((static_cast<u16>(id) & kShapeMask) >> kShapeShift);
    return (raw <= static_cast<u8>(BlockShape::Pillar))
        ? static_cast<BlockShape>(raw)
        : BlockShape::Full;
}

[[nodiscard]] constexpr BlockId makeBlockWithShape(BlockId id, BlockShape shape) noexcept {
    const BlockId base = baseBlock(id);
    if (base == BlockId::Air) {
        return BlockId::Air;
    }
    return static_cast<BlockId>(
        static_cast<u16>(base) |
        ((static_cast<u16>(shape) << kShapeShift) & kShapeMask));
}

[[nodiscard]] constexpr bool isSlab(BlockId id) noexcept {
    if (!isSolidBlock(id)) {
        return false;
    }
    const BlockShape s = blockShape(id);
    return s == BlockShape::SlabBottom || s == BlockShape::SlabTop;
}

[[nodiscard]] constexpr bool isTopSlab(BlockId id) noexcept {
    return isSolidBlock(id) && blockShape(id) == BlockShape::SlabTop;
}

[[nodiscard]] constexpr bool isBottomSlab(BlockId id) noexcept {
    return isSolidBlock(id) && blockShape(id) == BlockShape::SlabBottom;
}

[[nodiscard]] constexpr bool isWall(BlockId id) noexcept {
    if (!isSolidBlock(id)) {
        return false;
    }
    const BlockShape s = blockShape(id);
    return s == BlockShape::WallX || s == BlockShape::WallZ;
}

[[nodiscard]] constexpr bool isVertSlab(BlockId id) noexcept {
    if (!isSolidBlock(id)) {
        return false;
    }
    const BlockShape s = blockShape(id);
    return s == BlockShape::VertSlabNorth || s == BlockShape::VertSlabSouth ||
           s == BlockShape::VertSlabWest || s == BlockShape::VertSlabEast;
}

[[nodiscard]] constexpr bool isBottomStair(BlockId id) noexcept {
    if (!isSolidBlock(id)) {
        return false;
    }
    const BlockShape s = blockShape(id);
    return s == BlockShape::StairNorth || s == BlockShape::StairSouth ||
           s == BlockShape::StairWest || s == BlockShape::StairEast;
}

[[nodiscard]] constexpr bool isTopStair(BlockId id) noexcept {
    if (!isSolidBlock(id)) {
        return false;
    }
    const BlockShape s = blockShape(id);
    return s == BlockShape::StairTopNorth || s == BlockShape::StairTopSouth ||
           s == BlockShape::StairTopWest || s == BlockShape::StairTopEast;
}

[[nodiscard]] constexpr bool isStair(BlockId id) noexcept {
    return isBottomStair(id) || isTopStair(id);
}

[[nodiscard]] constexpr bool isRoof(BlockId id) noexcept {
    if (!isSolidBlock(id)) {
        return false;
    }
    const BlockShape s = blockShape(id);
    return s == BlockShape::RoofNorth || s == BlockShape::RoofSouth ||
           s == BlockShape::RoofWest || s == BlockShape::RoofEast;
}

[[nodiscard]] constexpr bool isPillar(BlockId id) noexcept {
    return isSolidBlock(id) && blockShape(id) == BlockShape::Pillar;
}

[[nodiscard]] constexpr BlockId makeSlab(BlockId id) noexcept {
    return makeBlockWithShape(id, BlockShape::SlabBottom);
}

[[nodiscard]] constexpr BlockId makeTopSlab(BlockId id) noexcept {
    return makeBlockWithShape(id, BlockShape::SlabTop);
}

[[nodiscard]] constexpr BlockId makeWall(BlockId id, bool alongZ = false) noexcept {
    return makeBlockWithShape(id, alongZ ? BlockShape::WallZ : BlockShape::WallX);
}

[[nodiscard]] constexpr BlockId makeVertSlab(
    BlockId id,
    BlockShape dir = BlockShape::VertSlabNorth) noexcept {
    const BlockShape validDir =
        (dir == BlockShape::VertSlabNorth || dir == BlockShape::VertSlabSouth ||
         dir == BlockShape::VertSlabWest || dir == BlockShape::VertSlabEast)
            ? dir
            : BlockShape::VertSlabNorth;
    return makeBlockWithShape(id, validDir);
}

[[nodiscard]] constexpr BlockId makeStair(
    BlockId id,
    BlockShape dir = BlockShape::StairNorth) noexcept {
    const bool valid =
        (dir == BlockShape::StairNorth || dir == BlockShape::StairSouth ||
         dir == BlockShape::StairWest || dir == BlockShape::StairEast ||
         dir == BlockShape::StairTopNorth || dir == BlockShape::StairTopSouth ||
         dir == BlockShape::StairTopWest || dir == BlockShape::StairTopEast);
    return makeBlockWithShape(id, valid ? dir : BlockShape::StairNorth);
}

[[nodiscard]] constexpr BlockId makeRoof(
    BlockId id,
    BlockShape dir = BlockShape::RoofNorth) noexcept {
    const bool valid =
        (dir == BlockShape::RoofNorth || dir == BlockShape::RoofSouth ||
         dir == BlockShape::RoofWest || dir == BlockShape::RoofEast);
    return makeBlockWithShape(id, valid ? dir : BlockShape::RoofNorth);
}

[[nodiscard]] constexpr BlockId makePillar(BlockId id) noexcept {
    return makeBlockWithShape(id, BlockShape::Pillar);
}

/// Normalizes orientation variants into their canonical Hotbar/item placement shape.
[[nodiscard]] constexpr BlockId canonicalItemBlock(BlockId id) noexcept {
    if (!isSolidBlock(id)) {
        return BlockId::Air;
    }
    if (isSlab(id)) {
        return makeSlab(id);
    }
    if (isWall(id)) {
        return makeWall(id, false);
    }
    if (isPillar(id)) {
        return makePillar(id);
    }
    if (isVertSlab(id)) {
        return makeVertSlab(id, BlockShape::VertSlabNorth);
    }
    if (isStair(id)) {
        return makeStair(id, BlockShape::StairNorth);
    }
    if (isRoof(id)) {
        return makeRoof(id, BlockShape::RoofNorth);
    }
    return baseBlock(id);
}

/// Maps a block's shape into the 7-mode radial wheel index (0=Full, 1=Slab, 2=Wall, 3=Pillar, 4=VertSlab, 5=Stair, 6=Roof).
[[nodiscard]] constexpr i32 blockPlacementModeIndex(BlockId id) noexcept {
    if (isSlab(id)) return 1;
    if (isWall(id)) return 2;
    if (isPillar(id)) return 3;
    if (isVertSlab(id)) return 4;
    if (isStair(id)) return 5;
    if (isRoof(id)) return 6;
    return 0;
}

[[nodiscard]] constexpr BlockId makeBlockForPlacementMode(BlockId id, i32 modeIndex) noexcept {
    switch (modeIndex) {
        case 1:  return makeSlab(id);
        case 2:  return makeWall(id, false);
        case 3:  return makePillar(id);
        case 4:  return makeVertSlab(id, BlockShape::VertSlabNorth);
        case 5:  return makeStair(id, BlockShape::StairNorth);
        case 6:  return makeRoof(id, BlockShape::RoofNorth);
        default: return baseBlock(id);
    }
}

[[nodiscard]] constexpr bool isFullBlock(BlockId id) noexcept {
    return isSolidBlock(id) && blockShape(id) == BlockShape::Full;
}

[[nodiscard]] constexpr bool isTilledFarmland(BlockId id) noexcept {
    return baseBlock(id) == BlockId::Farmland && blockShape(id) == BlockShape::Full;
}

[[nodiscard]] constexpr bool isScaffold(BlockId id) noexcept {
    return baseBlock(id) == BlockId::Scaffold;
}

struct BlockLocalBounds {
    f32 minX = 0.0f;
    f32 minY = 0.0f;
    f32 minZ = 0.0f;
    f32 maxX = 1.0f;
    f32 maxY = 1.0f;
    f32 maxZ = 1.0f;
};

struct BlockBoxList {
    BlockLocalBounds boxes[8]{};
    u8 count = 0U;

    constexpr void push(const BlockLocalBounds& b) noexcept {
        if (count < 8U) {
            boxes[count++] = b;
        }
    }
};

enum class CornerKind : u8 {
    Straight = 0,
    OuterLeft = 1,
    OuterRight = 2,
    InnerLeft = 3,
    InnerRight = 4,
};

[[nodiscard]] constexpr BlockLocalBounds blockLocalBounds(BlockId id) noexcept {
    if (!isSolidBlock(id)) {
        return BlockLocalBounds{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    }
    const f32 yOff = blockYOffset(id);
    if (isTilledFarmland(id)) {
        return {0.0f, yOff, 0.0f, 1.0f, 0.94f + yOff, 1.0f};
    }
    if (isScaffold(id) && blockShape(id) == BlockShape::Full) {
        return {0.0f, yOff, 0.0f, 1.0f, 0.96f + yOff, 1.0f};
    }
    switch (blockShape(id)) {
        case BlockShape::Full:          return {0.0f,   0.0f + yOff, 0.0f,   1.0f,  1.0f + yOff, 1.0f};
        case BlockShape::SlabBottom:    return {0.0f,   0.0f + yOff, 0.0f,   1.0f,  0.5f + yOff, 1.0f};
        case BlockShape::SlabTop:       return {0.0f,   0.5f + yOff, 0.0f,   1.0f,  1.0f + yOff, 1.0f};
        case BlockShape::WallX:         return {0.0f,   0.0f + yOff, 0.25f,  1.0f,  1.0f + yOff, 0.75f};
        case BlockShape::WallZ:         return {0.25f,  0.0f + yOff, 0.0f,   0.75f, 1.0f + yOff, 1.0f};
        case BlockShape::VertSlabNorth: return {0.0f,   0.0f + yOff, 0.0f,   1.0f,  1.0f + yOff, 0.5f};
        case BlockShape::VertSlabSouth: return {0.0f,   0.0f + yOff, 0.5f,   1.0f,  1.0f + yOff, 1.0f};
        case BlockShape::VertSlabWest:  return {0.0f,   0.0f + yOff, 0.0f,   0.5f,  1.0f + yOff, 1.0f};
        case BlockShape::VertSlabEast:  return {0.5f,   0.0f + yOff, 0.0f,   1.0f,  1.0f + yOff, 1.0f};
        case BlockShape::Pillar:        return {0.125f, 0.0f + yOff, 0.125f, 0.875f, 1.0f + yOff, 0.875f};
        case BlockShape::StairNorth:
        case BlockShape::StairSouth:
        case BlockShape::StairWest:
        case BlockShape::StairEast:
        case BlockShape::StairTopNorth:
        case BlockShape::StairTopSouth:
        case BlockShape::StairTopWest:
        case BlockShape::StairTopEast:
        case BlockShape::RoofNorth:
        case BlockShape::RoofSouth:
        case BlockShape::RoofWest:
        case BlockShape::RoofEast:
            return {0.0f, yOff, 0.0f, 1.0f, 1.0f + yOff, 1.0f};
    }
    return {0.0f, yOff, 0.0f, 1.0f, 1.0f + yOff, 1.0f};
}

/// Returns cardinal horizontal facing (fx, fz) toward the HIGH back side for Stair or Roof shapes.
constexpr void directionalFacingXZ(BlockShape shape, i32& outFx, i32& outFz) noexcept {
    switch (shape) {
        case BlockShape::StairNorth:
        case BlockShape::StairTopNorth:
        case BlockShape::RoofNorth:
            outFx = 0; outFz = -1; return;
        case BlockShape::StairSouth:
        case BlockShape::StairTopSouth:
        case BlockShape::RoofSouth:
            outFx = 0; outFz = 1; return;
        case BlockShape::StairWest:
        case BlockShape::StairTopWest:
        case BlockShape::RoofWest:
            outFx = -1; outFz = 0; return;
        case BlockShape::StairEast:
        case BlockShape::StairTopEast:
        case BlockShape::RoofEast:
            outFx = 1; outFz = 0; return;
        default:
            outFx = 0; outFz = -1; return;
    }
}

/// Returns true when a Wall should automatically connect its arm to horizontal neighbor `nb` at (dirX, dirZ).
[[nodiscard]] constexpr bool wallConnectsToNeighbor(
    BlockId wallId,
    BlockId nb,
    i32 dirX,
    i32 dirZ) noexcept {
    if (!isSolidBlock(nb)) {
        return false;
    }
    if (isFullBlock(nb)) {
        return true;
    }
    if (isHalfYShifted(wallId) != isHalfYShifted(nb)) {
        return false;
    }
    if (isWall(nb) || isPillar(nb)) {
        return true;
    }
    if (isVertSlab(nb)) {
        const BlockLocalBounds b = blockLocalBounds(nb);
        if (dirX == 1)  return b.minX <= 0.01f && b.minZ <= 0.26f && b.maxZ >= 0.74f;
        if (dirX == -1) return b.maxX >= 0.99f && b.minZ <= 0.26f && b.maxZ >= 0.74f;
        if (dirZ == 1)  return b.minZ <= 0.01f && b.minX <= 0.26f && b.maxX >= 0.74f;
        if (dirZ == -1) return b.maxZ >= 0.99f && b.minX <= 0.26f && b.maxX >= 0.74f;
    }
    return false;
}

[[nodiscard]] constexpr bool wallConnectsToNeighbor(BlockId nb, i32 dirX, i32 dirZ) noexcept {
    return wallConnectsToNeighbor(makeWall(BlockId::Stone, false), nb, dirX, dirZ);
}

/// Resolves exact non-overlapping sub-boxes for a Wall block with automatic L-corner, T-junction, and +-cross joining!
[[nodiscard]] constexpr BlockBoxList resolveWallBoxes(
    BlockId wallId,
    BlockId nbN,
    BlockId nbS,
    BlockId nbW,
    BlockId nbE) noexcept {
    BlockBoxList out{};
    const f32 y0 = blockYOffset(wallId);
    const f32 y1 = 1.0f + y0;
    const bool cN = wallConnectsToNeighbor(wallId, nbN, 0, -1);
    const bool cS = wallConnectsToNeighbor(wallId, nbS, 0,  1);
    const bool cW = wallConnectsToNeighbor(wallId, nbW, -1, 0);
    const bool cE = wallConnectsToNeighbor(wallId, nbE,  1, 0);
    const bool hasX = cW || cE;
    const bool hasZ = cN || cS;

    if (!hasX && !hasZ) {
        // Isolated wall preserves its placed orientation
        out.push(blockLocalBounds(wallId));
        return out;
    }
    if (hasX && !hasZ) {
        // Pure X run (straight or end-cap)
        out.push(BlockLocalBounds{0.0f, y0, 0.25f, 1.0f, y1, 0.75f});
        return out;
    }
    if (!hasX && hasZ) {
        // Pure Z run (straight or end-cap)
        out.push(BlockLocalBounds{0.25f, y0, 0.0f, 0.75f, y1, 1.0f});
        return out;
    }

    // L-corner, T-junction, or +-cross: center core + ONLY connected arms (zero overhang!)
    out.push(BlockLocalBounds{0.25f, y0, 0.25f, 0.75f, y1, 0.75f});
    if (cN) out.push(BlockLocalBounds{0.25f, y0, 0.00f, 0.75f, y1, 0.25f});
    if (cS) out.push(BlockLocalBounds{0.25f, y0, 0.75f, 0.75f, y1, 1.00f});
    if (cW) out.push(BlockLocalBounds{0.00f, y0, 0.25f, 0.25f, y1, 0.75f});
    if (cE) out.push(BlockLocalBounds{0.75f, y0, 0.25f, 1.00f, y1, 0.75f});
    return out;
}

/// Resolves sub-boxes for a Pillar (0.75m square column) + automatic 0.5m bridge arms into any adjacent Wall!
[[nodiscard]] constexpr BlockBoxList resolvePillarBoxes(
    BlockId pillarId,
    BlockId nbN,
    BlockId nbS,
    BlockId nbW,
    BlockId nbE) noexcept {
    BlockBoxList out{};
    const f32 y0 = blockYOffset(pillarId);
    const f32 y1 = 1.0f + y0;
    const bool shifted = isHalfYShifted(pillarId);
    auto wallMatch = [shifted](BlockId nb) noexcept -> bool {
        return isWall(nb) && (isHalfYShifted(nb) == shifted);
    };
    out.push(BlockLocalBounds{0.125f, y0, 0.125f, 0.875f, y1, 0.875f});
    if (wallMatch(nbN)) out.push(BlockLocalBounds{0.25f, y0, 0.000f, 0.75f, y1, 0.125f});
    if (wallMatch(nbS)) out.push(BlockLocalBounds{0.25f, y0, 0.875f, 0.75f, y1, 1.000f});
    if (wallMatch(nbW)) out.push(BlockLocalBounds{0.000f, y0, 0.25f, 0.125f, y1, 0.75f});
    if (wallMatch(nbE)) out.push(BlockLocalBounds{0.875f, y0, 0.25f, 1.000f, y1, 0.75f});
    return out;
}

[[nodiscard]] constexpr BlockBoxList resolvePillarBoxes(
    BlockId nbN,
    BlockId nbS,
    BlockId nbW,
    BlockId nbE) noexcept {
    return resolvePillarBoxes(makePillar(BlockId::Stone), nbN, nbS, nbW, nbE);
}

/// Resolves Outer/Inner corner joining for Stairs (matching top/bottom) and Pitched Roofs!
[[nodiscard]] constexpr CornerKind resolveDirectionalCorner(
    BlockId id,
    BlockId nbN,
    BlockId nbS,
    BlockId nbW,
    BlockId nbE) noexcept {
    const bool stairMode = isStair(id);
    const bool roofMode = isRoof(id);
    if (!stairMode && !roofMode) {
        return CornerKind::Straight;
    }
    const bool topStair = isTopStair(id);
    const bool shifted = isHalfYShifted(id);
    auto sameFamily = [&](BlockId nb) noexcept -> bool {
        if (isHalfYShifted(nb) != shifted) return false;
        if (roofMode) return isRoof(nb);
        return topStair ? isTopStair(nb) : isBottomStair(nb);
    };
    auto neighborAt = [&](i32 dx, i32 dz) noexcept -> BlockId {
        if (dz == -1) return nbN;
        if (dz ==  1) return nbS;
        if (dx == -1) return nbW;
        return nbE;
    };

    i32 fx = 0, fz = -1;
    directionalFacingXZ(blockShape(id), fx, fz);
    const i32 rx = -fz;
    const i32 rz =  fx;
    const i32 lx =  fz;
    const i32 lz = -fx;

    // 1) Check Back neighbor for Outer Corner (hip / outside stair corner)
    const BlockId backNb = neighborAt(fx, fz);
    if (sameFamily(backNb)) {
        i32 bfx = 0, bfz = -1;
        directionalFacingXZ(blockShape(backNb), bfx, bfz);
        if (bfx == lx && bfz == lz) {
            const BlockId rightNb = neighborAt(rx, rz);
            if (!(sameFamily(rightNb) && blockShape(rightNb) == blockShape(id))) {
                return CornerKind::OuterLeft;
            }
        } else if (bfx == rx && bfz == rz) {
            const BlockId leftNb = neighborAt(lx, lz);
            if (!(sameFamily(leftNb) && blockShape(leftNb) == blockShape(id))) {
                return CornerKind::OuterRight;
            }
        }
    }

    // 2) Check Front neighbor for Inner Corner (valley / inside stair corner)
    const BlockId frontNb = neighborAt(-fx, -fz);
    if (sameFamily(frontNb)) {
        i32 ffx = 0, ffz = -1;
        directionalFacingXZ(blockShape(frontNb), ffx, ffz);
        if (ffx == lx && ffz == lz) {
            const BlockId leftNb = neighborAt(lx, lz);
            if (!(sameFamily(leftNb) && blockShape(leftNb) == blockShape(id))) {
                return CornerKind::InnerLeft;
            }
        } else if (ffx == rx && ffz == rz) {
            const BlockId rightNb = neighborAt(rx, rz);
            if (!(sameFamily(rightNb) && blockShape(rightNb) == blockShape(id))) {
                return CornerKind::InnerRight;
            }
        }
    }
    return CornerKind::Straight;
}

/// Transforms canonical local (u in [0..1] Left->Right, v in [0..1] Back->Front) into voxel (lx, lz).
constexpr void directionalUvToLocalXZ(BlockShape shape, f32 u, f32 v, f32& outX, f32& outZ) noexcept {
    switch (shape) {
        case BlockShape::StairNorth:
        case BlockShape::StairTopNorth:
        case BlockShape::RoofNorth:
            outX = u; outZ = v; return;
        case BlockShape::StairSouth:
        case BlockShape::StairTopSouth:
        case BlockShape::RoofSouth:
            outX = 1.0f - u; outZ = 1.0f - v; return;
        case BlockShape::StairEast:
        case BlockShape::StairTopEast:
        case BlockShape::RoofEast:
            outX = 1.0f - v; outZ = u; return;
        case BlockShape::StairWest:
        case BlockShape::StairTopWest:
        case BlockShape::RoofWest:
            outX = v; outZ = 1.0f - u; return;
        default:
            outX = u; outZ = v; return;
    }
}

/// Inverse transform from voxel (lx, lz) into canonical directional (u Left->Right, v Back->Front).
constexpr void localXZToDirectionalUv(BlockShape shape, f32 lx, f32 lz, f32& outU, f32& outV) noexcept {
    switch (shape) {
        case BlockShape::StairNorth:
        case BlockShape::StairTopNorth:
        case BlockShape::RoofNorth:
            outU = lx; outV = lz; return;
        case BlockShape::StairSouth:
        case BlockShape::StairTopSouth:
        case BlockShape::RoofSouth:
            outU = 1.0f - lx; outV = 1.0f - lz; return;
        case BlockShape::StairEast:
        case BlockShape::StairTopEast:
        case BlockShape::RoofEast:
            outU = lz; outV = 1.0f - lx; return;
        case BlockShape::StairWest:
        case BlockShape::StairTopWest:
        case BlockShape::RoofWest:
            outU = 1.0f - lz; outV = lx; return;
        default:
            outU = lx; outV = lz; return;
    }
}

/// Converts a canonical (u0..u1, y0..y1, v0..v1) box into a voxel-space BlockLocalBounds for any Stair/Roof facing.
[[nodiscard]] constexpr BlockLocalBounds directionalBoxToLocal(
    BlockShape shape,
    f32 u0, f32 u1,
    f32 y0, f32 y1,
    f32 v0, f32 v1) noexcept {
    f32 ax = 0.0f, az = 0.0f, bx = 0.0f, bz = 0.0f;
    directionalUvToLocalXZ(shape, u0, v0, ax, az);
    directionalUvToLocalXZ(shape, u1, v1, bx, bz);
    const f32 minX = (ax < bx) ? ax : bx;
    const f32 maxX = (ax < bx) ? bx : ax;
    const f32 minZ = (az < bz) ? az : bz;
    const f32 maxZ = (az < bz) ? bz : az;
    return BlockLocalBounds{minX, y0, minZ, maxX, y1, maxZ};
}

/// Resolves exact Stair sub-boxes for collision & raycasting (2-3 minimal boxes).
[[nodiscard]] constexpr BlockBoxList resolveStairCollisionBoxes(BlockId id, CornerKind corner) noexcept {
    BlockBoxList out{};
    const BlockShape sh = blockShape(id);
    const bool inv = isTopStair(id);
    const f32 yOff = blockYOffset(id);
    const f32 baseY0 = (inv ? 0.5f : 0.0f) + yOff;
    const f32 baseY1 = (inv ? 1.0f : 0.5f) + yOff;
    const f32 stepY0 = (inv ? 0.0f : 0.5f) + yOff;
    const f32 stepY1 = (inv ? 0.5f : 1.0f) + yOff;

    out.push(BlockLocalBounds{0.0f, baseY0, 0.0f, 1.0f, baseY1, 1.0f});
    switch (corner) {
        case CornerKind::Straight:
            out.push(directionalBoxToLocal(sh, 0.0f, 1.0f, stepY0, stepY1, 0.0f, 0.5f));
            break;
        case CornerKind::OuterLeft:
            out.push(directionalBoxToLocal(sh, 0.0f, 0.5f, stepY0, stepY1, 0.0f, 0.5f));
            break;
        case CornerKind::OuterRight:
            out.push(directionalBoxToLocal(sh, 0.5f, 1.0f, stepY0, stepY1, 0.0f, 0.5f));
            break;
        case CornerKind::InnerLeft:
            out.push(directionalBoxToLocal(sh, 0.0f, 1.0f, stepY0, stepY1, 0.0f, 0.5f));
            out.push(directionalBoxToLocal(sh, 0.0f, 0.5f, stepY0, stepY1, 0.5f, 1.0f));
            break;
        case CornerKind::InnerRight:
            out.push(directionalBoxToLocal(sh, 0.0f, 1.0f, stepY0, stepY1, 0.0f, 0.5f));
            out.push(directionalBoxToLocal(sh, 0.5f, 1.0f, stepY0, stepY1, 0.5f, 1.0f));
            break;
    }
    return out;
}

/// Height tier in {1, 2, 3, 4} (each tier = 0.25m) of a 4-tier Voxel Stepped Roof cell (iu, iv in 0..3).
[[nodiscard]] constexpr i32 roofVoxelTier(CornerKind corner, i32 iu, i32 iv) noexcept {
    const i32 backH  = 4 - iv;
    const i32 leftH  = 4 - iu;
    const i32 rightH = iu + 1;
    switch (corner) {
        case CornerKind::Straight:   return backH;
        case CornerKind::OuterLeft:  return (backH < leftH)  ? backH : leftH;
        case CornerKind::OuterRight: return (backH < rightH) ? backH : rightH;
        case CornerKind::InnerLeft:  return (backH > leftH)  ? backH : leftH;
        case CornerKind::InnerRight: return (backH > rightH) ? backH : rightH;
    }
    return backH;
}

/// Resolves exact horizontal voxel tier sub-boxes (4-7 boxes) for a 4-tier Voxel Stepped Roof.
[[nodiscard]] constexpr BlockBoxList resolveRoofCollisionBoxes(BlockId id, CornerKind corner) noexcept {
    BlockBoxList out{};
    const BlockShape sh = blockShape(id);
    const f32 yOff = blockYOffset(id);
    out.push(BlockLocalBounds{0.0f, yOff, 0.0f, 1.0f, yOff + 0.25f, 1.0f});
    for (i32 k = 1; k < 4; ++k) {
        const f32 y0 = yOff + static_cast<f32>(k) * 0.25f;
        const f32 y1 = yOff + static_cast<f32>(k + 1) * 0.25f;
        const f32 span = static_cast<f32>(4 - k) * 0.25f; // 0.75, 0.50, 0.25
        switch (corner) {
            case CornerKind::Straight:
                out.push(directionalBoxToLocal(sh, 0.0f, 1.0f, y0, y1, 0.0f, span));
                break;
            case CornerKind::OuterLeft:
                out.push(directionalBoxToLocal(sh, 0.0f, span, y0, y1, 0.0f, span));
                break;
            case CornerKind::OuterRight:
                out.push(directionalBoxToLocal(sh, 1.0f - span, 1.0f, y0, y1, 0.0f, span));
                break;
            case CornerKind::InnerLeft:
                out.push(directionalBoxToLocal(sh, 0.0f, 1.0f, y0, y1, 0.0f, span));
                out.push(directionalBoxToLocal(sh, 0.0f, span, y0, y1, span, 1.0f));
                break;
            case CornerKind::InnerRight:
                out.push(directionalBoxToLocal(sh, 0.0f, 1.0f, y0, y1, 0.0f, span));
                out.push(directionalBoxToLocal(sh, 1.0f - span, 1.0f, y0, y1, span, 1.0f));
                break;
        }
    }
    return out;
}

/// Exact stepped voxel surface height in {0.25, 0.50, 0.75, 1.00} of a 4-tier Voxel Roof at local (lx, lz).
[[nodiscard]] constexpr f32 roofSurfaceY(
    BlockShape shape,
    CornerKind corner,
    f32 lx,
    f32 lz) noexcept {
    f32 u = 0.0f, v = 0.0f;
    localXZToDirectionalUv(shape, lx, lz, u, v);
    const f32 cu = (u < 0.0f) ? 0.0f : ((u > 0.9999f) ? 0.9999f : u);
    const f32 cv = (v < 0.0f) ? 0.0f : ((v > 0.9999f) ? 0.9999f : v);
    const i32 iu = static_cast<i32>(cu * 4.0f);
    const i32 iv = static_cast<i32>(cv * 4.0f);
    return static_cast<f32>(roofVoxelTier(corner, iu, iv)) * 0.25f;
}

[[nodiscard]] constexpr f32 blockMinHeight(BlockId id) noexcept {
    return blockLocalBounds(id).minY;
}

[[nodiscard]] constexpr f32 blockTopHeight(BlockId id) noexcept {
    return blockLocalBounds(id).maxY;
}

struct ChunkCoord {
    i32 x = 0;
    i32 y = 0;
    i32 z = 0;

    [[nodiscard]] constexpr bool operator==(const ChunkCoord&) const noexcept = default;
};

struct ChunkCoordHash {
    [[nodiscard]] std::size_t operator()(const ChunkCoord& c) const noexcept {
        u64 h = static_cast<u64>(static_cast<u32>(c.x)) * 73856093ULL;
        h ^= static_cast<u64>(static_cast<u32>(c.y)) * 19349663ULL;
        h ^= static_cast<u64>(static_cast<u32>(c.z)) * 83492791ULL;
        h ^= (h >> 33U);
        h *= 0xFF51AFD7ED558CCDULL;
        h ^= (h >> 33U);
        return static_cast<std::size_t>(h);
    }
};

struct ColumnCoord {
    i32 x = 0;
    i32 z = 0;

    [[nodiscard]] constexpr bool operator==(const ColumnCoord&) const noexcept = default;
};

struct ColumnCoordHash {
    [[nodiscard]] std::size_t operator()(const ColumnCoord& c) const noexcept {
        u64 h = (static_cast<u64>(static_cast<u32>(c.x)) << 32U) |
                static_cast<u64>(static_cast<u32>(c.z));
        h ^= (h >> 33U);
        h *= 0xFF51AFD7ED558CCDULL;
        h ^= (h >> 33U);
        return static_cast<std::size_t>(h);
    }
};

struct RegionCoord {
    i32 x = 0;
    i32 z = 0;

    [[nodiscard]] constexpr bool operator==(const RegionCoord&) const noexcept = default;
};

struct RegionCoordHash {
    [[nodiscard]] std::size_t operator()(const RegionCoord& c) const noexcept {
        u64 h = (static_cast<u64>(static_cast<u32>(c.x)) << 32U) |
                static_cast<u64>(static_cast<u32>(c.z));
        h ^= (h >> 33U);
        h *= 0xFF51AFD7ED558CCDULL;
        h ^= (h >> 33U);
        return static_cast<std::size_t>(h);
    }
};

[[nodiscard]] constexpr i32 floorDiv(i32 a, i32 b) noexcept {
    const i32 q = a / b;
    const i32 r = a % b;
    return (r != 0 && ((r < 0) != (b < 0))) ? (q - 1) : q;
}

[[nodiscard]] inline ChunkCoord worldToChunkCoord(f32 wx, f32 wy, f32 wz) noexcept {
    return ChunkCoord{
        floorDiv(static_cast<i32>(std::floor(wx)), kChunkSize),
        floorDiv(static_cast<i32>(std::floor(wy)), kChunkSize),
        floorDiv(static_cast<i32>(std::floor(wz)), kChunkSize),
    };
}

} // namespace voxel
