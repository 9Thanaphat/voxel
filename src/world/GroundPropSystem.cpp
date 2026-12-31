#include "world/GroundPropSystem.hpp"
#include "world/OreDepositSystem.hpp"

#include <glm/common.hpp>

#include <algorithm>
#include <cmath>

namespace voxel {

namespace {

constexpr f32 kTwoPi = 6.28318530718f;

[[nodiscard]] inline u64 splitMix64(u64 x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31U);
}

[[nodiscard]] inline f32 hashTo01(u64 h) noexcept {
    return static_cast<f32>(h & 0x00FFFFFFULL) / 16777215.0f;
}

[[nodiscard]] inline glm::vec3 cobbleTintForBiome(BiomeId biome, f32 jitter) noexcept {
    glm::vec3 base{1.0f, 1.0f, 1.0f};
    switch (biome) {
        case BiomeId::Desert:
        case BiomeId::Badlands:
            base = glm::vec3{1.12f, 0.96f, 0.78f}; // Warm sandstone / terracotta rock
            break;
        case BiomeId::Savanna:
            base = glm::vec3{1.06f, 0.98f, 0.86f}; // Sun-baked fieldstone
            break;
        case BiomeId::Beach:
        case BiomeId::RockyCoast:
            base = glm::vec3{0.96f, 0.98f, 1.03f}; // Cool sea-washed cobble
            break;
        case BiomeId::Taiga:
        case BiomeId::AlpineTundra:
        case BiomeId::SnowPeaks:
            base = glm::vec3{0.92f, 0.96f, 1.02f}; // Cold slate/granite
            break;
        case BiomeId::Swamp:
            base = glm::vec3{0.84f, 0.92f, 0.80f}; // Damp mossy cobble
            break;
        default:
            base = glm::vec3{0.98f, 0.99f, 0.98f};
            break;
    }
    const f32 shade = 0.88f + jitter * 0.24f;
    return base * shade;
}

[[nodiscard]] inline f32 cobbleDensityForBiome(BiomeId biome, f32 slope) noexcept {
    f32 base = 0.012f;
    switch (biome) {
        case BiomeId::Ocean:
        case BiomeId::DeepOcean:
        case BiomeId::Lake:
            return 0.0f;
        case BiomeId::RockyCoast:
            base = 0.036f;
            break;
        case BiomeId::Beach:
        case BiomeId::AlpineTundra:
        case BiomeId::HighlandMoor:
        case BiomeId::Badlands:
            base = 0.024f;
            break;
        case BiomeId::Meadow:
        case BiomeId::FlowerValley:
        case BiomeId::Savanna:
        case BiomeId::Desert:
            base = 0.015f;
            break;
        case BiomeId::TemperateForest:
        case BiomeId::AutumnForest:
        case BiomeId::RedwoodForest:
        case BiomeId::Taiga:
        case BiomeId::Swamp:
            base = 0.011f;
            break;
        case BiomeId::SnowPeaks:
            base = 0.008f;
            break;
    }
    // Rocky talus slopes naturally collect more loose cobblestones
    if (slope > 0.55f && slope < 1.85f) {
        base *= 1.65f;
    }
    return base;
}

[[nodiscard]] inline f32 flintDensityForBiome(BiomeId biome, f32 slope) noexcept {
    const f32 c = cobbleDensityForBiome(biome, slope);
    if (c <= 0.0f) {
        return 0.0f;
    }
    // Flint naturally occurs on dry ground & gravel/chalk coastlines (~48% of cobblestone density)
    f32 mult = 0.48f;
    if (biome == BiomeId::Beach || biome == BiomeId::RockyCoast ||
        biome == BiomeId::Meadow || biome == BiomeId::HighlandMoor) {
        mult = 0.62f;
    }
    return c * mult;
}

[[nodiscard]] inline glm::vec3 stickTintFromBark(const glm::vec3& barkColor, f32 jitter) noexcept {
    // Normalize relative to median oak bark (~0.40, 0.28, 0.18) so Blockbench wood texture keeps its grain
    const glm::vec3 ratio{
        std::clamp(barkColor.r / 0.40f, 0.72f, 1.32f),
        std::clamp(barkColor.g / 0.28f, 0.72f, 1.32f),
        std::clamp(barkColor.b / 0.18f, 0.72f, 1.32f),
    };
    const glm::vec3 subtle = glm::mix(glm::vec3{1.0f}, ratio, 0.42f);
    return subtle * (0.86f + jitter * 0.26f);
}

} // namespace

ColumnGroundPropResult generateColumnGroundProps(
    u32 worldSeed,
    const SurfaceColumn& column,
    const std::vector<TreeStickAnchor>& trees,
    i32 seaLevelY) {
    ColumnGroundPropResult out{};
    const i32 originX = column.coord.x * kChunkSize;
    const i32 originZ = column.coord.z * kChunkSize;

    auto isTooCloseToTreeTrunk = [&](f32 wx, f32 wz) noexcept -> bool {
        for (const TreeStickAnchor& t : trees) {
            const f32 dx = wx - t.basePos.x;
            const f32 dz = wz - t.basePos.z;
            const f32 minR = std::max(0.55f, t.baseTrunkRadius + 0.34f);
            if (dx * dx + dz * dz < minR * minR) {
                return true;
            }
        }
        return false;
    };

    auto isTooCloseToExisting = [&](f32 wx, f32 wz, f32 minDist) noexcept -> bool {
        const f32 minDistSq = minDist * minDist;
        for (const GroundPropData& p : out.props) {
            const f32 dx = wx - p.worldPos.x;
            const f32 dz = wz - p.worldPos.z;
            if (dx * dx + dz * dz < minDistSq) {
                return true;
            }
        }
        return false;
    };

    // -------------------------------------------------------------------------
    // 1) Fallen Sticks spawned underneath each Tree's canopy!
    // -------------------------------------------------------------------------
    for (const TreeStickAnchor& tree : trees) {
        u64 rng = splitMix64(tree.key ^ (static_cast<u64>(worldSeed) * 0x517CC1B727220A95ULL) ^ 0x571C0001ULL);
        const u32 stickCount = 2U + static_cast<u32>(rng % 4U); // 2..5 fallen sticks under every tree!
        const f32 minR = std::max(0.62f, tree.baseTrunkRadius + 0.42f);
        const f32 maxR = std::clamp(tree.canopyRadius * 0.92f, minR + 1.0f, 5.2f);

        for (u32 si = 0U; si < stickCount; ++si) {
            rng = splitMix64(rng + si * 1315423911ULL);
            const f32 angle = hashTo01(rng) * kTwoPi;
            rng = splitMix64(rng);
            const f32 radFrac = std::sqrt(hashTo01(rng)); // Uniform disc area under canopy
            const f32 radius = minR + (maxR - minR) * radFrac;

            const f32 wx = tree.basePos.x + std::cos(angle) * radius;
            const f32 wz = tree.basePos.z + std::sin(angle) * radius;
            const i32 lx = static_cast<i32>(std::floor(wx)) - originX;
            const i32 lz = static_cast<i32>(std::floor(wz)) - originZ;
            if (lx < 0 || lx >= kChunkSize || lz < 0 || lz >= kChunkSize) {
                continue;
            }
            const std::size_t idx = SurfaceColumn::indexOf(lx, lz);
            if (column.hasWater[idx] != 0U || column.surfaceY[idx] < seaLevelY || column.slope[idx] > 1.35f) {
                continue;
            }
            if (isTooCloseToTreeTrunk(wx, wz) || isTooCloseToExisting(wx, wz, 0.52f)) {
                continue;
            }

            const f32 topY = static_cast<f32>(column.surfaceY[idx]) + (column.surfaceIsSlab[idx] != 0U ? 0.5f : 1.0f);
            rng = splitMix64(rng);
            const u8 variant = static_cast<u8>(rng % kGroundPropVariants);
            const f32 yaw = hashTo01(rng >> 8U) * kTwoPi;
            rng = splitMix64(rng);
            const f32 lenScale = 0.78f + hashTo01(rng) * 0.50f;
            const f32 thickScale = 0.80f + hashTo01(rng >> 24U) * 0.38f;
            const f32 shadeJitter = hashTo01(splitMix64(rng));

            const u64 propKey = splitMix64(tree.key ^ (static_cast<u64>(si + 1U) * 0x9E3779B97F4A7C15ULL));
            out.props.push_back(GroundPropData{
                propKey,
                glm::vec3{wx, topY, wz},
                yaw,
                glm::vec3{lenScale, thickScale, thickScale},
                stickTintFromBark(tree.barkColor, shadeJitter),
                GroundPropKind::Stick,
                variant,
            });
        }
    }

    // -------------------------------------------------------------------------
    // 1.5) Surface Copper Indicator Bits directly above deterministic underground Copper Ore veins!
    //      Shares exact coordinates with TerrainGenerator via OreDepositSystem (zero seam clipping!).
    // -------------------------------------------------------------------------
    const auto oreDeposits = querySurfaceOreDeposits(
        static_cast<i32>(worldSeed),
        originX,
        originX + kChunkSize - 1,
        originZ,
        originZ + kChunkSize - 1);
    for (const SurfaceOreDeposit& dep : oreDeposits) {
        const f32 cxF = static_cast<f32>(dep.centerX) + 0.5f;
        const f32 czF = static_cast<f32>(dep.centerZ) + 0.5f;
        const f32 maxBitR = dep.discRadiusXZ + 0.90f;
        u64 rng = splitMix64(dep.seed ^ 0xC099E7B175000001ULL);

        for (u8 bi = 0U; bi < dep.surfaceBitCount; ++bi) {
            rng = splitMix64(rng + static_cast<u64>(bi + 1U) * 0x9E3779B97F4A7C15ULL);
            // First bit sits close to center (< 1.1m) so digging straight under it ALWAYS hits the core vein!
            const f32 angle = hashTo01(rng) * kTwoPi;
            rng = splitMix64(rng);
            const f32 radFrac = (bi == 0U)
                ? (0.15f + 0.25f * hashTo01(rng))
                : (0.28f + 0.72f * std::sqrt(hashTo01(rng)));
            const f32 radius = maxBitR * radFrac;

            const f32 wx = cxF + std::cos(angle) * radius;
            const f32 wz = czF + std::sin(angle) * radius;
            const i32 lx = static_cast<i32>(std::floor(wx)) - originX;
            const i32 lz = static_cast<i32>(std::floor(wz)) - originZ;
            if (lx < 0 || lx >= kChunkSize || lz < 0 || lz >= kChunkSize) {
                continue;
            }
            const std::size_t idx = SurfaceColumn::indexOf(lx, lz);
            if (column.hasWater[idx] != 0U || column.surfaceY[idx] < seaLevelY || column.slope[idx] > 1.55f) {
                continue;
            }
            if (isTooCloseToTreeTrunk(wx, wz) || isTooCloseToExisting(wx, wz, 0.55f)) {
                continue;
            }

            const f32 topY = static_cast<f32>(column.surfaceY[idx]) + (column.surfaceIsSlab[idx] != 0U ? 0.5f : 1.0f);
            const u64 h2 = splitMix64(rng + 41ULL);
            const u64 h3 = splitMix64(h2 + 83ULL);
            const u8 variant = static_cast<u8>(h2 % kGroundPropVariants);
            const f32 yaw = hashTo01(h2 >> 8U) * kTwoPi;
            const f32 baseSc = 0.86f + hashTo01(h2 >> 28U) * 0.34f;
            const glm::vec3 nonUniformScale{
                baseSc * (0.88f + hashTo01(h3) * 0.26f),
                baseSc * (0.84f + hashTo01(h3 >> 20U) * 0.30f),
                baseSc * (0.88f + hashTo01(h3 >> 40U) * 0.26f),
            };
            const f32 shade = 0.92f + hashTo01(splitMix64(h3)) * 0.16f;
            const u64 propKey = splitMix64(dep.key ^ (static_cast<u64>(bi + 1U) * 0xBF58476D1CE4E5B9ULL));

            out.props.push_back(GroundPropData{
                propKey,
                glm::vec3{wx, topY, wz},
                yaw,
                nonUniformScale,
                glm::vec3{shade, shade, shade},
                GroundPropKind::CopperBit,
                variant,
            });
        }
    }

    // -------------------------------------------------------------------------
    // 2) Loose Cobblestones (and rare windblown forest sticks) across the column
    // -------------------------------------------------------------------------
    for (i32 lz = 0; lz < kChunkSize; ++lz) {
        for (i32 lx = 0; lx < kChunkSize; ++lx) {
            const std::size_t idx = SurfaceColumn::indexOf(lx, lz);
            if (column.hasWater[idx] != 0U || column.surfaceY[idx] < seaLevelY) {
                continue;
            }
            const f32 sl = column.slope[idx];
            if (sl > 1.75f) {
                continue;
            }

            const i32 wxInt = originX + lx;
            const i32 wzInt = originZ + lz;
            const u64 cellKey = splitMix64(
                (static_cast<u64>(static_cast<u32>(wxInt)) << 32U) ^
                static_cast<u64>(static_cast<u32>(wzInt)) ^
                (static_cast<u64>(worldSeed) * 0xD6E8FEB86659FD93ULL));

            const BiomeId biome = column.biome[idx];
            const f32 roll = hashTo01(cellKey);
            const f32 cobbleChance = cobbleDensityForBiome(biome, sl);
            const f32 flintChance = flintDensityForBiome(biome, sl);

            if (roll < cobbleChance + flintChance) {
                const bool isFlint = (roll >= cobbleChance);
                const u64 h2 = splitMix64(cellKey + 17ULL);
                const f32 wx = static_cast<f32>(wxInt) + 0.18f + hashTo01(h2) * 0.64f;
                const f32 wz = static_cast<f32>(wzInt) + 0.18f + hashTo01(h2 >> 24U) * 0.64f;
                if (isTooCloseToTreeTrunk(wx, wz) || isTooCloseToExisting(wx, wz, 0.72f)) {
                    continue;
                }
                const f32 topY = static_cast<f32>(column.surfaceY[idx]) + (column.surfaceIsSlab[idx] != 0U ? 0.5f : 1.0f);
                const u64 h3 = splitMix64(h2 + 53ULL);
                const u64 h4 = splitMix64(h3 + 97ULL);
                const u8 variant = static_cast<u8>(h3 % kGroundPropVariants);
                const f32 yaw = hashTo01(h3 >> 8U) * kTwoPi;
                const f32 baseSc = isFlint
                    ? (0.76f + hashTo01(h3 >> 32U) * 0.34f)
                    : (0.78f + hashTo01(h3 >> 32U) * 0.36f);
                const glm::vec3 nonUniformScale{
                    baseSc * (0.82f + hashTo01(h4) * 0.36f),
                    baseSc * (0.76f + hashTo01(h4 >> 20U) * 0.42f),
                    baseSc * (0.82f + hashTo01(h4 >> 40U) * 0.36f),
                };
                const f32 jitter = hashTo01(splitMix64(h4));
                const glm::vec3 tint = isFlint
                    ? glm::vec3{0.92f + jitter * 0.18f, 0.94f + jitter * 0.18f, 0.98f + jitter * 0.18f}
                    : cobbleTintForBiome(biome, jitter);

                out.props.push_back(GroundPropData{
                    cellKey ^ (isFlint ? 0xF11A7000ULL : 0xC0BB1E00ULL),
                    glm::vec3{wx, topY, wz},
                    yaw,
                    nonUniformScale,
                    tint,
                    isFlint ? GroundPropKind::Flint : GroundPropKind::Cobblestone,
                    variant,
                });
            }
        }
    }

    if (!out.props.empty()) {
        glm::vec3 bMin{1e9f};
        glm::vec3 bMax{-1e9f};
        for (const GroundPropData& p : out.props) {
            bMin = glm::min(bMin, p.worldPos - glm::vec3{0.55f, 0.1f, 0.55f});
            bMax = glm::max(bMax, p.worldPos + glm::vec3{0.55f, 0.45f, 0.55f});
        }
        out.boundsMin = bMin;
        out.boundsMax = bMax;
    }

    return out;
}

} // namespace voxel
