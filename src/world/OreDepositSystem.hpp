#pragma once

#include "core/Types.hpp"

#include <vector>

namespace voxel {

/// Extensible geological ore deposit classification (Copper first; ready for Tin, Bismuth, Iron, Coal, Gold).
enum class OreKind : u8 {
    NativeCopper = 0,
};

/// Macro cell dimension (in blocks) for deterministic surface ore deposits (Choice 3A: 56x56m grid).
inline constexpr i32 kSurfaceOreCellSize = 56;

/// Deterministic shallow surface ore deposit shared 1:1 between TerrainGenerator (underground blocks)
/// and GroundPropSystem (surface indicator nuggets). Pure CPU (zero OpenGL / SDL headers).
struct SurfaceOreDeposit {
    u64 key = 0ULL;
    OreKind kind = OreKind::NativeCopper;
    i32 centerX = 0;
    i32 centerZ = 0;
    f32 discRadiusXZ = 2.6f;     // Horizontal pocket radius (~2.2..3.3m -> 6..14 ore blocks)
    i32 depthBelowSurface = 4;   // Shallow depth below surfY (3..6 blocks)
    i32 thicknessY = 2;          // Modest vertical pocket thickness (1..2 blocks)
    u8 surfaceBitCount = 4U;     // Loose indicator bits on ground above (3..6 bits)
    u64 seed = 0ULL;
};

[[nodiscard]] constexpr BlockId oreBlockFor(OreKind kind) noexcept {
    switch (kind) {
        case OreKind::NativeCopper:
            return BlockId::CopperOre;
    }
    return BlockId::CopperOre;
}

/// Returns true for natural underground host strata where a shallow surface ore vein may embed.
[[nodiscard]] constexpr bool isSurfaceOreHostBlock(BlockId id) noexcept {
    switch (baseBlock(id)) {
        case BlockId::Stone:
        case BlockId::DeepStone:
        case BlockId::Limestone:
        case BlockId::Granite:
        case BlockId::Basalt:
        case BlockId::Sandstone:
        case BlockId::RedSandstone:
        case BlockId::Terracotta:
        case BlockId::OchreTerracotta:
        case BlockId::MossyStone:
        case BlockId::Gravel:
        case BlockId::Subsoil:
        case BlockId::DryDirt:
            return true;
        default:
            return false;
    }
}

/// Queries all deterministic surface ore deposits whose horizontal reach (discRadiusXZ + surface bit margin)
/// overlaps the world XZ rectangle [minWorldX..maxWorldX] x [minWorldZ..maxWorldZ].
/// 100% seamless across 16x16 chunk boundaries.
[[nodiscard]] std::vector<SurfaceOreDeposit> querySurfaceOreDeposits(
    i32 worldSeed,
    i32 minWorldX,
    i32 maxWorldX,
    i32 minWorldZ,
    i32 maxWorldZ);

/// Returns true if world voxel (wx, wy, wz) below surface height `surfY` belongs to `dep`'s shallow ore pocket.
[[nodiscard]] bool shouldPlaceSurfaceOreAt(
    const SurfaceOreDeposit& dep,
    i32 wx,
    i32 wy,
    i32 wz,
    i32 surfY) noexcept;

} // namespace voxel
