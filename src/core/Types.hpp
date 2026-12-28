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

enum class BlockId : u8 {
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
};

inline constexpr u8 kMaxBlockId = 30U;

[[nodiscard]] constexpr const char* blockName(BlockId id) noexcept {
    switch (static_cast<BlockId>(static_cast<u8>(id) & 0x3FU)) {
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
        case BlockId::OchreTerracotta: return "OCHRE TERRACOTTA";
        case BlockId::HeatherGrass:    return "HEATHER MOOR";
    }
    return "UNKNOWN";
}

enum class BiomeId : u8 {
    Ocean = 0,
    RockyCoast = 1,
    Lake = 2,
    Swamp = 3,
    Meadow = 4,
    FlowerValley = 5,
    TemperateForest = 6,
    AutumnForest = 7,
    RedwoodForest = 8,
    Taiga = 9,
    HighlandMoor = 10,
    AlpineTundra = 11,
    SnowPeaks = 12,
    Savanna = 13,
    Desert = 14,
    Badlands = 15,
};

inline constexpr std::size_t kBiomeCount = 16U;

[[nodiscard]] constexpr const char* biomeName(BiomeId biome) noexcept {
    switch (biome) {
        case BiomeId::Ocean:           return "OCEAN";
        case BiomeId::RockyCoast:      return "ROCKY COAST";
        case BiomeId::Lake:            return "LAKE";
        case BiomeId::Swamp:           return "SWAMP";
        case BiomeId::Meadow:          return "MEADOW";
        case BiomeId::FlowerValley:    return "FLOWER VALLEY";
        case BiomeId::TemperateForest: return "TEMPERATE FOREST";
        case BiomeId::AutumnForest:    return "AUTUMN FOREST";
        case BiomeId::RedwoodForest:   return "REDWOOD FOREST";
        case BiomeId::Taiga:           return "TAIGA";
        case BiomeId::HighlandMoor:    return "HIGHLAND MOOR";
        case BiomeId::AlpineTundra:    return "ALPINE TUNDRA";
        case BiomeId::SnowPeaks:       return "SNOW PEAKS";
        case BiomeId::Savanna:         return "SAVANNA";
        case BiomeId::Desert:          return "DESERT";
        case BiomeId::Badlands:        return "BADLANDS";
    }
    return "MEADOW";
}

/// Bit 7 marks ANY solid block as a half-height slab; Bit 6 selects Top Slab (y in [0.5..1.0]) vs Bottom Slab ([0.0..0.5]).
constexpr u8 kBaseBlockMask = 0x3FU;
constexpr u8 kTopSlabBit = 0x40U;
constexpr u8 kSlabBit = 0x80U;

[[nodiscard]] constexpr BlockId baseBlock(BlockId id) noexcept {
    return static_cast<BlockId>(static_cast<u8>(id) & kBaseBlockMask);
}

[[nodiscard]] constexpr bool isSlab(BlockId id) noexcept {
    return (static_cast<u8>(id) & kSlabBit) != 0U && baseBlock(id) != BlockId::Air;
}

[[nodiscard]] constexpr bool isTopSlab(BlockId id) noexcept {
    return isSlab(id) && (static_cast<u8>(id) & kTopSlabBit) != 0U;
}

[[nodiscard]] constexpr bool isBottomSlab(BlockId id) noexcept {
    return isSlab(id) && (static_cast<u8>(id) & kTopSlabBit) == 0U;
}

[[nodiscard]] constexpr BlockId makeSlab(BlockId id) noexcept {
    const BlockId base = baseBlock(id);
    if (base == BlockId::Air) {
        return BlockId::Air;
    }
    return static_cast<BlockId>(static_cast<u8>(base) | kSlabBit);
}

[[nodiscard]] constexpr BlockId makeTopSlab(BlockId id) noexcept {
    const BlockId base = baseBlock(id);
    if (base == BlockId::Air) {
        return BlockId::Air;
    }
    return static_cast<BlockId>(static_cast<u8>(base) | kSlabBit | kTopSlabBit);
}

[[nodiscard]] constexpr bool isSolidBlock(BlockId id) noexcept {
    return baseBlock(id) != BlockId::Air;
}

[[nodiscard]] constexpr bool isFullBlock(BlockId id) noexcept {
    return isSolidBlock(id) && !isSlab(id);
}

[[nodiscard]] constexpr f32 blockMinHeight(BlockId id) noexcept {
    return isTopSlab(id) ? 0.5f : 0.0f;
}

[[nodiscard]] constexpr f32 blockTopHeight(BlockId id) noexcept {
    if (!isSolidBlock(id)) {
        return 0.0f;
    }
    return isBottomSlab(id) ? 0.5f : 1.0f;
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
