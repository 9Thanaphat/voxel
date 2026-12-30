#pragma once

#include "core/Types.hpp"

#include <glm/vec3.hpp>

#include <cstddef>
#include <unordered_map>

namespace voxel {

/// Returns true for all 11 soil/substrate block types that store NPK nutrients & pH
/// (supports both full blocks and half-slabs via baseBlock).
[[nodiscard]] constexpr bool isSoilBlock(BlockId rawId) noexcept {
    switch (baseBlock(rawId)) {
        case BlockId::Grass:
        case BlockId::Dirt:
        case BlockId::Subsoil:
        case BlockId::Podzol:
        case BlockId::ForestLitter:
        case BlockId::Mud:
        case BlockId::Clay:
        case BlockId::DryDirt:
        case BlockId::HeatherGrass:
        case BlockId::Sand:
        case BlockId::RedSand:
        case BlockId::Farmland:
            return true;
        default:
            return false;
    }
}

/// Returns true for soil blocks that can be tilled into `BlockId::Farmland`.
[[nodiscard]] constexpr bool isTillableSoilBlock(BlockId rawId) noexcept {
    switch (baseBlock(rawId)) {
        case BlockId::Grass:
        case BlockId::Dirt:
        case BlockId::Subsoil:
        case BlockId::Podzol:
        case BlockId::ForestLitter:
        case BlockId::Mud:
        case BlockId::Clay:
        case BlockId::DryDirt:
        case BlockId::HeatherGrass:
            return true;
        default:
            return false;
    }
}

/// Compact 5-byte per-voxel storage for modified soil chemistry & moisture (0 bytes used for unmodified terrain!).
struct CompactSoilData {
    u8 n = 50U;          // Nitrogen [0..100] %
    u8 p = 50U;          // Phosphorus [0..100] %
    u8 k = 50U;          // Potassium [0..100] %
    u8 phEncoded = 120U; // pH = 3.5 + phEncoded * 0.025 (range 3.50 .. 9.50, 0.025 step)
    u8 moisture = 50U;   // Soil Moisture [0..100] %
};
static_assert(sizeof(CompactSoilData) == 5U, "CompactSoilData must remain exactly 5 bytes");

struct SoilData {
    f32 nitrogen = 50.0f;   // N [0..100] %
    f32 phosphorus = 50.0f; // P [0..100] %
    f32 potassium = 50.0f;  // K [0..100] %
    f32 ph = 6.5f;          // pH [3.5..9.5]
    f32 moisture = 50.0f;   // Soil Moisture [0..100] %
    bool isModified = false;
    const char* fertilityLabel = "FERTILE";
    const char* phLabel = "NEUTRAL";
    const char* moistureLabel = "MOIST";
};

struct SoilPosHash {
    [[nodiscard]] std::size_t operator()(const glm::ivec3& p) const noexcept {
        const u64 hx = static_cast<u64>(static_cast<u32>(p.x)) * 73856093ULL;
        const u64 hy = static_cast<u64>(static_cast<u32>(p.y)) * 19349663ULL;
        const u64 hz = static_cast<u64>(static_cast<u32>(p.z)) * 83492791ULL;
        return static_cast<std::size_t>(hx ^ hy ^ hz);
    }
};

/// Pure-CPU 2-Tier Sparse Soil Chemistry System (zero OpenGL / SDL headers).
/// - Tier 1: Deterministic O(1) natural NPK & pH from BlockId + Biome + Water proximity + 3D spatial hash (0 bytes RAM).
/// - Tier 2: Sparse 4-byte override map storing modified/fertilized/depleted soil voxels.
class SoilSystem {
public:
    SoilSystem() = default;

    [[nodiscard]] static CompactSoilData encode(f32 n, f32 p, f32 k, f32 ph, f32 moisture = 50.0f) noexcept;
    [[nodiscard]] static SoilData decode(const CompactSoilData& compact, bool modified) noexcept;

    [[nodiscard]] static const char* fertilityLabelFor(f32 n, f32 p, f32 k) noexcept;
    [[nodiscard]] static const char* phLabelFor(f32 ph) noexcept;
    [[nodiscard]] static const char* moistureLabelFor(f32 moisture) noexcept;

    /// Tier 1: Deterministic natural soil chemistry for an untouched soil voxel (0 bytes RAM).
    [[nodiscard]] static SoilData sampleNaturalSoil(
        i32 wx,
        i32 wy,
        i32 wz,
        BlockId blockId,
        BiomeId biome,
        bool nearWater) noexcept;

    /// Queries soil chemistry at (wx, wy, wz): returns Tier 2 override if modified, otherwise Tier 1 natural baseline.
    [[nodiscard]] SoilData getSoil(
        i32 wx,
        i32 wy,
        i32 wz,
        BlockId blockId,
        BiomeId biome,
        bool nearWater) const noexcept;

    /// Explicitly sets soil chemistry & moisture for a voxel (stores in Tier 2 sparse override map).
    void setSoil(const glm::ivec3& pos, f32 n, f32 p, f32 k, f32 ph, f32 moisture = 50.0f);

    /// Applies relative nutrient/pH/moisture deltas (e.g. fertilizer, irrigation, crop uptake) and persists in Tier 2.
    SoilData applyAmendment(
        const glm::ivec3& pos,
        BlockId blockId,
        BiomeId biome,
        bool nearWater,
        f32 deltaN,
        f32 deltaP,
        f32 deltaK,
        f32 deltaPh,
        f32 deltaMoisture = 0.0f);

    /// Clears any sparse override at `pos` (call when a soil block is broken or replaced).
    void clearSoilAt(const glm::ivec3& pos) noexcept;

    [[nodiscard]] std::size_t modifiedCount() const noexcept { return overrides_.size(); }

private:
    std::unordered_map<glm::ivec3, CompactSoilData, SoilPosHash> overrides_;
};

} // namespace voxel
