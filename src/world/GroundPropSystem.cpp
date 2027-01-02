#include "world/GroundPropSystem.hpp"
#include "world/OreDepositSystem.hpp"
#include "world/PlantRegistry.hpp"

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
        case BiomeId::CoralReef:
        case BiomeId::FrozenOcean:
        case BiomeId::Lake:
        case BiomeId::SaltFlats:
        case BiomeId::GlacierIceSheet:
            return 0.0f;
        case BiomeId::RockyCoast:
        case BiomeId::VolcanicWasteland:
        case BiomeId::GeothermalSprings:
        case BiomeId::KarstPeaks:
            base = 0.036f;
            break;
        case BiomeId::Beach:
        case BiomeId::ChalkCliffs:
        case BiomeId::AlpineTundra:
        case BiomeId::PolarTundra:
        case BiomeId::HighlandMoor:
        case BiomeId::Badlands:
        case BiomeId::RedDesert:
            base = 0.024f;
            break;
        case BiomeId::Meadow:
        case BiomeId::FlowerValley:
        case BiomeId::CherryBlossomGrove:
        case BiomeId::Savanna:
        case BiomeId::MediterraneanChaparral:
        case BiomeId::SteppePrairie:
        case BiomeId::Desert:
        case BiomeId::DesertOasis:
            base = 0.015f;
            break;
        case BiomeId::TemperateForest:
        case BiomeId::BirchForest:
        case BiomeId::AutumnForest:
        case BiomeId::RedwoodForest:
        case BiomeId::TropicalRainforest:
        case BiomeId::BambooForest:
        case BiomeId::MangroveSwamp:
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

[[nodiscard]] inline f32 valueNoise2DProp(u64 seed, f32 x, f32 z) noexcept {
    const i32 xi = static_cast<i32>(std::floor(x));
    const i32 zi = static_cast<i32>(std::floor(z));
    const f32 fx = x - static_cast<f32>(xi);
    const f32 fz = z - static_cast<f32>(zi);
    const f32 ux = fx * fx * (3.0f - 2.0f * fx);
    const f32 uz = fz * fz * (3.0f - 2.0f * fz);

    auto corner = [seed](i32 ix, i32 iz) noexcept -> f32 {
        const u64 k = (static_cast<u64>(static_cast<u32>(ix)) << 32U) |
                      static_cast<u64>(static_cast<u32>(iz));
        const u64 h = splitMix64(seed ^ k);
        return static_cast<f32>(h & 0xFFFFFFU) / static_cast<f32>(0x1000000U);
    };

    const f32 a = corner(xi, zi);
    const f32 b = corner(xi + 1, zi);
    const f32 c = corner(xi, zi + 1);
    const f32 d = corner(xi + 1, zi + 1);
    const f32 ab = a + (b - a) * ux;
    const f32 cd = c + (d - c) * ux;
    return ab + (cd - ab) * uz;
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

    // -------------------------------------------------------------------------
    // 3) 3D Volumetric Marine Coral Reef & Benthos Props (Brain Coral, Table Coral,
    //    Tube Sponge, Giant Clam, Sea Urchin, Starfish — strictly saltwater seabed!)
    //    Shares reefSeed with GrassSystem so 3D reef mounds cluster with branching corals!
    // -------------------------------------------------------------------------
    const u64 reefSeed = splitMix64(static_cast<u64>(worldSeed) ^ 0x3E3F71A955ULL);
    for (i32 lz = 0; lz < kChunkSize; ++lz) {
        for (i32 lx = 0; lx < kChunkSize; ++lx) {
            const std::size_t idx = SurfaceColumn::indexOf(lx, lz);
            if (column.hasWater[idx] == 0U || column.waterPoolType[idx] == WaterPoolType::SulfideAcid) {
                continue;
            }
            const BiomeId biome = column.biome[idx];
            const bool isSalt = (column.waterPoolType[idx] == WaterPoolType::SaltWater) ||
                                biome == BiomeId::Ocean || biome == BiomeId::DeepOcean ||
                                biome == BiomeId::CoralReef || biome == BiomeId::FrozenOcean ||
                                biome == BiomeId::Beach || biome == BiomeId::RockyCoast;
            if (!isSalt || biome == BiomeId::FrozenOcean) {
                continue;
            }
            const f32 topY = static_cast<f32>(column.surfaceY[idx]) + (column.surfaceIsSlab[idx] != 0U ? 0.5f : 1.0f) - 0.03f;
            const f32 depth = column.waterSurfaceY[idx] - topY;
            const f32 sl = column.slope[idx];
            const bool isRockyBed = (biome == BiomeId::RockyCoast ||
                                     column.surfaceBlock[idx] == BlockId::Basalt ||
                                     column.surfaceBlock[idx] == BlockId::Slate ||
                                     column.surfaceBlock[idx] == BlockId::Stone ||
                                     column.surfaceBlock[idx] == BlockId::Gravel);
            const bool isDedicatedReef = (biome == BiomeId::CoralReef);
            const f32 minBenthosDepth = isDedicatedReef ? 1.25f : (isRockyBed ? 1.85f : 3.20f);
            // Keep shallow sandy beach surf zones clean rippled sand — NO corals, sponges or urchins right in breaking waves!
            if (biome == BiomeId::Beach || depth < minBenthosDepth || depth > 22.0f || sl > 1.10f) {
                continue;
            }
            if (!isCoralSubstrate(column.surfaceBlock[idx])) {
                continue;
            }

            const i32 wxInt = originX + lx;
            const i32 wzInt = originZ + lz;
            const f32 temp = column.temperature[idx];
            const f32 reefPatch = valueNoise2DProp(reefSeed, static_cast<f32>(wxInt) * 0.017f, static_cast<f32>(wzInt) * 0.017f);
            const bool inWarmReef = isDedicatedReef
                ? (depth >= 1.35f && depth <= 19.0f && reefPatch > 0.22f)
                : (temp > 0.36f && depth >= 3.80f && depth <= 15.5f && reefPatch > 0.45f);
            const f32 reefStrength = inWarmReef
                ? (isDedicatedReef ? std::clamp((reefPatch - 0.22f) / 0.35f, 0.35f, 1.0f)
                                   : std::clamp((reefPatch - 0.45f) / 0.34f, 0.0f, 1.0f))
                : 0.0f;

            const u64 cellKey = splitMix64(
                (static_cast<u64>(static_cast<u32>(wxInt)) << 32U) ^
                static_cast<u64>(static_cast<u32>(wzInt)) ^
                (static_cast<u64>(worldSeed) * 0x94D049BB133111EBULL) ^
                0xC04A13D000ULL);
            const f32 roll = hashTo01(cellKey);

            // Reef gardens host Brain/Table Corals, Tube Sponges & occasional Giant Clams;
            // shallow coasts/rocky coves also host scattered Sea Urchins & Starfish!
            const f32 coralChance = reefStrength * 0.046f;
            const f32 benthosChance = (depth <= 12.0f) ? (0.007f + reefStrength * 0.014f) : 0.003f;
            if (roll >= coralChance + benthosChance) {
                continue;
            }

            const u64 h2 = splitMix64(cellKey + 29ULL);
            const f32 wx = static_cast<f32>(wxInt) + 0.16f + hashTo01(h2) * 0.68f;
            const f32 wz = static_cast<f32>(wzInt) + 0.16f + hashTo01(h2 >> 24U) * 0.68f;
            if (isTooCloseToExisting(wx, wz, 1.25f)) {
                continue;
            }

            const u64 h3 = splitMix64(h2 + 67ULL);
            const u64 h4 = splitMix64(h3 + 113ULL);
            const f32 yaw = hashTo01(h3) * kTwoPi;
            const f32 pick = hashTo01(h3 >> 24U);
            const f32 tintJit = hashTo01(h4);

            GroundPropKind kind = GroundPropKind::Starfish;
            glm::vec3 scale{1.0f};
            glm::vec3 tint{1.0f};

            if (roll < coralChance) {
                const f32 maxCoralScaleY = std::clamp((depth - 0.35f) / 0.95f, 0.45f, 1.60f);
                if (pick < 0.42f || (depth < 1.85f && pick < 0.88f)) {
                    kind = GroundPropKind::BrainCoral;
                    const f32 sc = 0.85f + hashTo01(h4 >> 16U) * 0.60f;
                    scale = glm::vec3{sc, std::min(sc * (0.85f + tintJit * 0.30f), maxCoralScaleY), sc};
                    // Natural olive-lime, warm ochre-gold, or muted teal-green brain coral hues!
                    if (tintJit < 0.40f) tint = glm::vec3{1.02f, 1.04f, 0.90f};
                    else if (tintJit < 0.75f) tint = glm::vec3{1.14f, 0.96f, 0.74f};
                    else tint = glm::vec3{0.84f, 1.06f, 0.98f};
                } else if (pick < 0.70f) {
                    kind = GroundPropKind::TableCoral;
                    const f32 sc = 0.82f + hashTo01(h4 >> 16U) * 0.58f;
                    scale = glm::vec3{sc, std::min(sc * (0.88f + tintJit * 0.24f), maxCoralScaleY), sc};
                    if (tintJit < 0.45f) tint = glm::vec3{1.05f, 0.96f, 1.04f};       // Lavender-pink
                    else if (tintJit < 0.78f) tint = glm::vec3{1.12f, 0.88f, 0.76f};  // Warm coral-peach
                    else tint = glm::vec3{0.88f, 1.04f, 1.12f};                        // Pale reef sky-violet
                } else if (pick < 0.91f) {
                    kind = GroundPropKind::TubeSponge;
                    const f32 sc = 0.80f + hashTo01(h4 >> 16U) * 0.55f;
                    scale = glm::vec3{sc, std::min(sc * (0.90f + tintJit * 0.42f), maxCoralScaleY), sc};
                    if (tintJit < 0.52f) tint = glm::vec3{1.04f, 1.00f, 0.88f};       // Golden saffron
                    else if (tintJit < 0.80f) tint = glm::vec3{1.10f, 0.76f, 0.66f};  // Burnt orange sponge
                    else tint = glm::vec3{0.92f, 0.74f, 1.14f};                        // Violet tube sponge
                } else {
                    kind = GroundPropKind::GiantClam;
                    const f32 sc = 0.82f + hashTo01(h4 >> 16U) * 0.44f;
                    scale = glm::vec3{sc, sc, sc};
                    tint = glm::vec3{0.94f + tintJit * 0.14f, 0.96f + tintJit * 0.12f, 1.02f};
                }
            } else {
                if (pick < 0.52f) {
                    kind = GroundPropKind::SeaUrchin;
                    const f32 sc = 0.78f + hashTo01(h4 >> 16U) * 0.46f;
                    scale = glm::vec3{sc, sc, sc};
                    tint = (tintJit < 0.65f)
                        ? glm::vec3{0.95f, 0.92f, 1.05f}
                        : glm::vec3{1.18f, 0.72f, 0.78f}; // Red rock urchin variant
                } else {
                    kind = GroundPropKind::Starfish;
                    const f32 sc = 0.76f + hashTo01(h4 >> 16U) * 0.52f;
                    scale = glm::vec3{sc, sc, sc};
                    if (tintJit < 0.55f) tint = glm::vec3{1.04f, 0.96f, 0.90f};       // Vermilion orange
                    else if (tintJit < 0.82f) tint = glm::vec3{1.12f, 0.68f, 0.82f};  // Rose-crimson starfish
                    else tint = glm::vec3{0.58f, 0.96f, 1.18f};                        // Blue Linckia starfish
                }
            }

            out.props.push_back(GroundPropData{
                cellKey ^ 0x5EA1EEFUL,
                glm::vec3{wx, topY, wz},
                yaw,
                scale,
                tint,
                kind,
                0U,
            });
        }
    }

    // -------------------------------------------------------------------------
    // 4) 3D Volumetric Terrestrial Flora (42 Species across 8 sculpted .bbmodel archetypes:
    //    Berry Bushes, Tall/Barrel Cacti, Mushrooms & Glowing Fungi, Woody Shrubs, Agave/Aloe, Wild Crops!)
    // -------------------------------------------------------------------------
    for (i32 lz = 0; lz < kChunkSize; ++lz) {
        for (i32 lx = 0; lx < kChunkSize; ++lx) {
            const std::size_t idx = SurfaceColumn::indexOf(lx, lz);
            if (column.hasWater[idx] != 0U || column.isSulfideRim[idx] != 0U ||
                column.surfaceY[idx] < seaLevelY || column.slope[idx] > 0.84f) {
                continue;
            }
            const BiomeId primaryB = column.biome[idx];
            if (primaryB == BiomeId::Ocean || primaryB == BiomeId::DeepOcean ||
                primaryB == BiomeId::CoralReef || primaryB == BiomeId::FrozenOcean ||
                primaryB == BiomeId::Lake) {
                continue;
            }

            const i32 wxInt = originX + lx;
            const i32 wzInt = originZ + lz;
            const u64 cellKey = splitMix64(
                (static_cast<u64>(static_cast<u32>(wxInt)) << 32U) ^
                static_cast<u64>(static_cast<u32>(wzInt)) ^
                (static_cast<u64>(worldSeed) * 0xF102A3D19B77ULL));

            const BiomeId queryB = (column.ecotoneBlend[idx] > 0.05f && hashTo01(cellKey >> 44U) < column.ecotoneBlend[idx])
                ? column.secondaryBiome[idx]
                : primaryB;
            const auto cands = biomeFloraCandidates(queryB, FloraTier::Tier2Prop3D);
            if (cands.empty()) {
                continue;
            }

            // Check whether this spot sits within ~4.5m of a tree trunk (boosts forest mushroom fruiting!)
            bool nearTree = false;
            const f32 cellCx = static_cast<f32>(wxInt) + 0.5f;
            const f32 cellCz = static_cast<f32>(wzInt) + 0.5f;
            for (const TreeStickAnchor& t : trees) {
                const f32 dx = cellCx - t.basePos.x;
                const f32 dz = cellCz - t.basePos.z;
                if (dx * dx + dz * dz <= 20.25f) {
                    nearTree = true;
                    break;
                }
            }

            const f32 moist = column.moisture[idx];
            f32 baseChance = 0.014f;
            if (queryB == BiomeId::Desert || queryB == BiomeId::RedDesert || queryB == BiomeId::Badlands) {
                baseChance = 0.011f;
            } else if (queryB == BiomeId::MediterraneanChaparral || queryB == BiomeId::Taiga ||
                       queryB == BiomeId::BirchForest || queryB == BiomeId::TemperateForest ||
                       queryB == BiomeId::TropicalRainforest || queryB == BiomeId::HighlandMoor) {
                baseChance = 0.020f;
            } else if (queryB == BiomeId::VolcanicWasteland || queryB == BiomeId::GeothermalSprings) {
                baseChance = 0.012f;
            } else if (queryB == BiomeId::SnowPeaks || queryB == BiomeId::GlacierIceSheet) {
                baseChance = 0.004f;
            }
            if (nearTree) {
                baseChance += 0.012f * (0.5f + 0.5f * moist);
            }
            if (hashTo01(cellKey) >= baseChance) {
                continue;
            }

            const u64 h2 = splitMix64(cellKey + 31ULL);
            const f32 wx = static_cast<f32>(wxInt) + 0.20f + hashTo01(h2) * 0.60f;
            const f32 wz = static_cast<f32>(wzInt) + 0.20f + hashTo01(h2 >> 24U) * 0.60f;
            if (isTooCloseToTreeTrunk(wx, wz) || isTooCloseToExisting(wx, wz, 1.25f)) {
                continue;
            }

            const BlockId surfBlk = column.surfaceBlock[idx];
            f32 totalW = 0.0f;
            for (const u16 fid : cands) {
                const FloraSpeciesDef* d = findTerrestrialFlora(fid);
                if (d == nullptr || !blockSupportsFloraSubstrate(surfBlk, d->substrate)) {
                    continue;
                }
                f32 w = d->spawnWeight;
                if (d->nearTreeBoost) {
                    w *= nearTree ? (2.1f + moist * 0.9f) : (0.35f + moist * 0.65f);
                }
                totalW += w;
            }
            if (totalW <= 0.0f) {
                continue;
            }

            const u64 h3 = splitMix64(h2 + 67ULL);
            f32 pick = hashTo01(h3) * totalW;
            const FloraSpeciesDef* chosen = nullptr;
            for (const u16 fid : cands) {
                const FloraSpeciesDef* d = findTerrestrialFlora(fid);
                if (d == nullptr || !blockSupportsFloraSubstrate(surfBlk, d->substrate)) {
                    continue;
                }
                f32 w = d->spawnWeight;
                if (d->nearTreeBoost) {
                    w *= nearTree ? (2.1f + moist * 0.9f) : (0.35f + moist * 0.65f);
                }
                chosen = d;
                pick -= w;
                if (pick <= 0.0f) {
                    break;
                }
            }
            if (chosen == nullptr) {
                continue;
            }

            const u64 h4 = splitMix64(h3 + 113ULL);
            const f32 topY = static_cast<f32>(column.surfaceY[idx]) + (column.surfaceIsSlab[idx] != 0U ? 0.5f : 1.0f);
            const f32 yaw = hashTo01(h3 >> 20U) * kTwoPi;
            const f32 hScale = chosen->heightMin + hashTo01(h4) * (chosen->heightMax - chosen->heightMin);
            const f32 wScale = chosen->widthMin + hashTo01(h4 >> 20U) * (chosen->widthMax - chosen->widthMin);
            const f32 shadeJit = 0.92f + hashTo01(h4 >> 40U) * 0.16f;
            const glm::vec3 tint = chosen->tintRgb * shadeJit;
            const GroundPropKind kind = static_cast<GroundPropKind>(chosen->visualSlot);
            const f32 swayW = (chosen->category == FloraCategory::WildCrop) ? 0.90f
                            : ((chosen->category == FloraCategory::BerryBush || chosen->category == FloraCategory::WoodyShrub) ? 0.55f : 0.0f);

            const glm::vec3 adultScale{wScale, hScale, wScale};
            const FloraGrowthTraits gTraits = floraGrowthTraits(*chosen);
            out.props.push_back(GroundPropData{
                cellKey ^ 0xF102A3D0ULL,
                glm::vec3{wx, topY, wz},
                yaw,
                adultScale,
                tint,
                kind,
                0U,
                chosen->id,
                chosen->glowStrength,
                swayW,
                adultScale,
                4U,
                static_cast<u8>(gTraits.usesUvFruitSplit ? 3U : 0U),
                1.0f,
                false,
                0.0f,
            });
        }
    }

    if (!out.props.empty()) {
        glm::vec3 bMin{1e9f};
        glm::vec3 bMax{-1e9f};
        for (const GroundPropData& p : out.props) {
            const f32 padXZ = isReefPropKind(p.kind) ? 1.05f : (isFloraPropKind(p.kind) ? 1.15f : 0.55f);
            const f32 padY  = (p.kind == GroundPropKind::FloraCactusTall) ? 3.80f
                            : (isFloraPropKind(p.kind) ? 1.55f
                            : (isReefPropKind(p.kind) ? 1.25f : 0.45f));
            bMin = glm::min(bMin, p.worldPos - glm::vec3{padXZ, 0.15f, padXZ});
            bMax = glm::max(bMax, p.worldPos + glm::vec3{padXZ, padY, padXZ});
        }
        out.boundsMin = bMin;
        out.boundsMax = bMax;
    }

    return out;
}

} // namespace voxel
