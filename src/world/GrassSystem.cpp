#include "world/GrassSystem.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace voxel {

namespace {

constexpr f32 kTwoPi = 6.28318530717958647692f;

[[nodiscard]] inline u64 splitMix64(u64 x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31U);
}

[[nodiscard]] inline f32 next01(u64& state) noexcept {
    state = splitMix64(state);
    return static_cast<f32>(state & 0xFFFFFFU) / static_cast<f32>(0x1000000U);
}

[[nodiscard]] inline f32 valueNoise2D(u64 seed, f32 x, f32 z) noexcept {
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

} // namespace

ColumnGrassResult generateColumnGrass(
    i32 worldSeed,
    const SurfaceColumn& column,
    i32 seaLevelY) {
    ColumnGrassResult out{};
    out.instances.reserve(240U);

    const i32 baseX = column.coord.x * kChunkSize;
    const i32 baseZ = column.coord.z * kChunkSize;
    const u64 patchSeed = splitMix64(static_cast<u64>(static_cast<u32>(worldSeed)) ^ 0x5A17C9E1B3ULL);
    const u64 tallSeed = splitMix64(static_cast<u64>(static_cast<u32>(worldSeed)) ^ 0x2F418D6A77ULL);
    const u64 aquaSeed = splitMix64(static_cast<u64>(static_cast<u32>(worldSeed)) ^ 0x7C9E3779B9ULL);

    f32 minY = std::numeric_limits<f32>::max();
    f32 maxY = std::numeric_limits<f32>::lowest();

    auto isNearFreshwater = [&](i32 lx, i32 lz) noexcept -> bool {
        bool foundWater = false;
        bool foundOcean = false;
        for (i32 dz = -1; dz <= 1; ++dz) {
            for (i32 dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dz == 0) continue;
                if (column.paddedHasWater[SurfaceColumn::paddedIndexOf(lx + dx, lz + dz)] != 0U) {
                    foundWater = true;
                    const i32 nx = lx + dx;
                    const i32 nz = lz + dz;
                    if (nx >= 0 && nx < kChunkSize && nz >= 0 && nz < kChunkSize) {
                        const BiomeId nb = column.biome[SurfaceColumn::indexOf(nx, nz)];
                        if (nb == BiomeId::Ocean || nb == BiomeId::DeepOcean ||
                            nb == BiomeId::Beach || nb == BiomeId::RockyCoast) {
                            foundOcean = true;
                        }
                    }
                }
            }
        }
        return foundWater && !foundOcean;
    };

    for (i32 lz = 0; lz < kChunkSize; ++lz) {
        for (i32 lx = 0; lx < kChunkSize; ++lx) {
            const std::size_t idx = SurfaceColumn::indexOf(lx, lz);
            const i32 surfY = column.surfaceY[idx];
            const f32 slope = column.slope[idx];
            const f32 moist = column.moisture[idx];
            const f32 forest = column.forestDensity[idx];
            const BiomeId biome = column.biome[idx];

            const i32 wx = baseX + lx;
            const i32 wz = baseZ + lz;
            u64 rng = splitMix64(
                (static_cast<u64>(static_cast<u32>(worldSeed)) * 0x9E3779B97F4A7C15ULL) ^
                ((static_cast<u64>(static_cast<u32>(wx)) << 32U) | static_cast<u64>(static_cast<u32>(wz))));

            const f32 topOffset = (column.surfaceIsSlab[idx] != 0U) ? 0.5f : 1.0f;
            const f32 baseY = static_cast<f32>(surfY) + topOffset - 0.04f;
            const glm::vec3 baseTint = column.grassTintAt(lx, lz);

            // -----------------------------------------------------------------
            // 1. AQUATIC PLANTS IN FRESHWATER (Lakes, Rivers, Swamps — NEVER true Ocean!)
            // -----------------------------------------------------------------
            if (column.hasWater[idx] != 0U) {
                // True open Ocean, DeepOcean & RockyCoast sea water has NO freshwater cattails, reeds, or lily pads!
                if (biome == BiomeId::Ocean || biome == BiomeId::DeepOcean || biome == BiomeId::RockyCoast ||
                    biome == BiomeId::SnowPeaks || biome == BiomeId::Desert || biome == BiomeId::Badlands) {
                    continue;
                }
                const f32 waterDepth = column.waterDepth[idx];
                const f32 waterSurfY = column.waterSurfaceY[idx];
                const glm::vec2 flow = column.waterFlowXZ[idx];
                const f32 flowSpeed = std::hypot(flow.x, flow.y);
                const f32 aquaPatch = valueNoise2D(aquaSeed, static_cast<f32>(wx) * 0.11f, static_cast<f32>(wz) * 0.11f);
                const bool isSwamp = (biome == BiomeId::Swamp);

                // 1a. Emergent Cattails (Layer 4) & River Reeds (Layer 5) in natural clustered shallow-water clumps (0.10..0.85m)
                if (waterDepth >= 0.10f && waterDepth <= 0.85f && flowSpeed < 3.0f && slope < 0.72f) {
                    const f32 clumpMask = std::clamp(aquaPatch * 1.90f - 0.85f, 0.0f, 1.0f);
                    const f32 emergentChance = (isSwamp ? 0.34f : 0.24f) * clumpMask;
                    if (next01(rng) < emergentChance) {
                        const f32 ox = 0.18f + next01(rng) * 0.64f;
                        const f32 oz = 0.18f + next01(rng) * 0.64f;
                        const f32 yaw = next01(rng) * kTwoPi;
                        const f32 windPhase = next01(rng);
                        const bool isCattail = (next01(rng) < 0.55f);
                        // Rise cleanly 0.95..1.50m ABOVE the water surface!
                        const f32 height = waterDepth + 0.95f + next01(rng) * 0.55f;
                        const f32 widthScale = 0.90f + next01(rng) * 0.30f;
                        const f32 layer = isCattail ? 4.0f : 5.0f;
                        const glm::vec3 tint = glm::vec3{0.34f, 0.48f, 0.24f} * (0.88f + next01(rng) * 0.24f);
                        const f32 shade = 0.86f + next01(rng) * 0.20f;

                        out.instances.push_back(GrassInstanceData{
                            glm::vec4{static_cast<f32>(wx) + ox, baseY, static_cast<f32>(wz) + oz, widthScale},
                            glm::vec4{height, yaw, layer, windPhase},
                            glm::vec4{tint, shade},
                            glm::vec4{flow.x, flow.y, 0.45f, waterDepth},
                        });
                        minY = std::min(minY, baseY);
                        maxY = std::max(maxY, baseY + height);
                    }
                }

                // 1b. Floating Lily Pads & Lotus Blossoms on calm water (flowSpeed < 1.6 m/s)
                if (waterDepth >= 0.25f && waterDepth <= 3.8f && flowSpeed < 1.6f) {
                    const f32 lilyPatch = valueNoise2D(tallSeed, static_cast<f32>(wx) * 0.09f, static_cast<f32>(wz) * 0.09f);
                    const f32 lilyChance = (isSwamp ? 0.42f : 0.18f) * std::clamp(lilyPatch * 1.65f - 0.48f, 0.0f, 1.0f);
                    if (next01(rng) < lilyChance) {
                        const f32 ox = 0.15f + next01(rng) * 0.70f;
                        const f32 oz = 0.15f + next01(rng) * 0.70f;
                        const f32 padSize = 0.64f + next01(rng) * 0.44f;
                        const f32 yaw = next01(rng) * kTwoPi;
                        const f32 layer = (next01(rng) < 0.24f) ? 1.0f : 0.0f; // 24% with pink/cream lotus blossom
                        const f32 bobPhase = next01(rng);
                        const f32 yPad = waterSurfY + 0.032f;
                        const glm::vec3 padTint{0.88f + next01(rng) * 0.20f, 0.94f + next01(rng) * 0.12f, 0.86f + next01(rng) * 0.16f};

                        out.lilyPads.push_back(GrassInstanceData{
                            glm::vec4{static_cast<f32>(wx) + ox, yPad, static_cast<f32>(wz) + oz, padSize},
                            glm::vec4{0.05f, yaw, layer, bobPhase},
                            glm::vec4{padTint, 0.95f},
                            glm::vec4{flow.x, flow.y, 1.0f, waterDepth},
                        });
                        minY = std::min(minY, yPad - 0.1f);
                        maxY = std::max(maxY, yPad + 0.2f);
                    }
                }

                // 1c. Submerged Seagrass / River Kelp (Layer 6) strictly below waterSurfaceY (actual voxel clearance >= 0.45m)
                const f32 actualClearance = waterSurfY - baseY;
                if (actualClearance >= 0.45f && waterDepth <= 4.2f && slope < 0.75f) {
                    const f32 kelpChance = 0.28f * std::clamp(aquaPatch * 1.4f - 0.22f, 0.0f, 1.0f);
                    if (next01(rng) < kelpChance) {
                        const f32 ox = 0.20f + next01(rng) * 0.60f;
                        const f32 oz = 0.20f + next01(rng) * 0.60f;
                        const f32 yaw = next01(rng) * kTwoPi;
                        const f32 windPhase = next01(rng);
                        const f32 maxKelpH = std::max(0.25f, actualClearance - 0.18f);
                        const f32 height = std::min(maxKelpH, 0.45f + next01(rng) * 0.95f);
                        const f32 widthScale = 0.85f + next01(rng) * 0.30f;
                        const glm::vec3 kelpTint{0.20f, 0.36f + next01(rng) * 0.08f, 0.22f};

                        out.instances.push_back(GrassInstanceData{
                            glm::vec4{static_cast<f32>(wx) + ox, baseY, static_cast<f32>(wz) + oz, widthScale},
                            glm::vec4{height, yaw, 6.0f, windPhase},
                            glm::vec4{kelpTint, 0.82f},
                            glm::vec4{flow.x, flow.y, 1.0f, waterDepth},
                        });
                        minY = std::min(minY, baseY);
                        maxY = std::max(maxY, baseY + height);
                    }
                }
                continue;
            }

            // -----------------------------------------------------------------
            // 2. DRY LAND & RIPARIAN SHORELINE FLORA
            // -----------------------------------------------------------------
            if (biome == BiomeId::Ocean || biome == BiomeId::DeepOcean || biome == BiomeId::Beach ||
                biome == BiomeId::Lake || biome == BiomeId::Desert ||
                biome == BiomeId::Badlands || biome == BiomeId::SnowPeaks) {
                continue;
            }
            if (slope > 0.98f) {
                continue;
            }

            const bool wetBank = isNearFreshwater(lx, lz) || (column.isRiverBed[idx] != 0U);
            if (surfY < seaLevelY && !wetBank) {
                continue;
            }

            const f32 patch = valueNoise2D(patchSeed, static_cast<f32>(wx) * 0.085f, static_cast<f32>(wz) * 0.085f);
            const f32 tallPatch = valueNoise2D(tallSeed, static_cast<f32>(wx) * 0.065f, static_cast<f32>(wz) * 0.065f);

            // Wet riverbank / shoreline clumps: Cattails (4), River Reeds (5), Riparian Wildflowers (7)
            if (wetBank && slope < 0.78f) {
                const f32 aquaPatch = valueNoise2D(aquaSeed, static_cast<f32>(wx) * 0.11f, static_cast<f32>(wz) * 0.11f);
                const f32 clumpMask = std::clamp(aquaPatch * 1.85f - 0.78f, 0.0f, 1.0f);
                const f32 bankChance = ((biome == BiomeId::Swamp) ? 0.36f : 0.28f) * clumpMask;
                if (next01(rng) < bankChance) {
                    const f32 ox = 0.16f + next01(rng) * 0.68f;
                    const f32 oz = 0.16f + next01(rng) * 0.68f;
                    const f32 yaw = next01(rng) * kTwoPi;
                    const f32 windPhase = next01(rng);
                    const f32 pick = next01(rng);
                    f32 layer = 4.0f;
                    f32 height = 1.55f;
                    if (pick < 0.40f) {
                        layer = 4.0f; // Cattails
                        height = 1.35f + next01(rng) * 0.55f;
                    } else if (pick < 0.74f) {
                        layer = 5.0f; // River Reeds
                        height = 1.25f + next01(rng) * 0.55f;
                    } else {
                        layer = 7.0f; // Riparian Wildflowers
                        height = 0.74f + next01(rng) * 0.34f;
                    }
                    const f32 widthScale = 0.88f + next01(rng) * 0.30f;
                    const f32 shade = 0.85f + next01(rng) * 0.20f;
                    out.instances.push_back(GrassInstanceData{
                        glm::vec4{static_cast<f32>(wx) + ox, baseY, static_cast<f32>(wz) + oz, widthScale},
                        glm::vec4{height, yaw, layer, windPhase},
                        glm::vec4{baseTint, shade},
                        glm::vec4{0.0f},
                    });
                    minY = std::min(minY, baseY);
                    maxY = std::max(maxY, baseY + height);
                    continue;
                }
            }

            if (column.isRiverBed[idx] != 0U || surfY < seaLevelY) {
                continue;
            }

            const f32 curv = column.curvature[idx];
            const f32 meadowFactor = 1.0f - forest;
            const f32 slopeFade = 1.0f - std::clamp((slope - 0.58f) / 0.38f, 0.0f, 0.72f);
            f32 baseChance = (0.46f + meadowFactor * 0.36f + patch * 0.20f) * slopeFade;
            if (biome == BiomeId::Swamp) {
                // Keep dry swamp floor open with muddy paths, moss, and scattered wetland tufts
                baseChance = (0.22f + patch * 0.22f) * slopeFade;
            } else if (biome == BiomeId::Taiga || biome == BiomeId::RedwoodForest) {
                // Keep boreal & redwood forest floors clean so dark Podzol/ForestLitter & mossy boulders shine through!
                baseChance = (0.18f + patch * 0.24f) * slopeFade;
            } else if (biome == BiomeId::HighlandMoor) {
                // Rugged moorland heather tufts (sparser on rocky convex crests!)
                const f32 rockThin = (curv > 0.22f) ? 0.35f : 1.0f;
                baseChance = (0.34f + patch * 0.24f) * slopeFade * rockThin;
            } else if (biome == BiomeId::RockyCoast) {
                baseChance = (slope < 0.52f) ? (0.20f + patch * 0.16f) : 0.0f;
            } else if (biome == BiomeId::FlowerValley) {
                baseChance = (0.64f + patch * 0.28f) * slopeFade;
            } else if (biome == BiomeId::AutumnForest) {
                baseChance = (0.34f + patch * 0.22f) * slopeFade;
            } else if (biome == BiomeId::AlpineTundra) {
                baseChance *= 0.42f;
            } else if (biome == BiomeId::Swamp) {
                baseChance = (0.54f + patch * 0.26f) * slopeFade;
            } else if (biome == BiomeId::Savanna) {
                baseChance = (0.48f + patch * 0.24f) * slopeFade;
            }

            if (next01(rng) > baseChance) {
                continue;
            }

            // Place 1 tuft normally, or 2 overlapping tufts in dense sunlit meadows & flower valleys!
            const bool lushCarpetBiome = (biome == BiomeId::Meadow || biome == BiomeId::FlowerValley);
            const i32 tuftCount = (lushCarpetBiome && meadowFactor > 0.48f && patch > 0.42f && next01(rng) < 0.44f) ? 2 : 1;

            for (i32 t = 0; t < tuftCount; ++t) {
                const f32 ox = 0.16f + next01(rng) * 0.68f;
                const f32 oz = 0.16f + next01(rng) * 0.68f;
                const f32 yaw = next01(rng) * kTwoPi;
                const f32 windPhase = next01(rng);

                f32 height = 0.85f;
                f32 widthScale = 0.95f;
                f32 layer = 0.0f;
                bool isTall = false;

                if (biome == BiomeId::FlowerValley && next01(rng) < 0.44f) {
                    // Rich colorful wildflower clusters!
                    layer = 7.0f;
                    height = 0.72f + next01(rng) * 0.42f;
                    widthScale = 0.92f + next01(rng) * 0.30f;
                } else if (biome == BiomeId::Taiga || biome == BiomeId::RedwoodForest) {
                    // Low woodland ferns & moss tufts (NEVER wall-to-wall tall meadow grass in pine forests!)
                    layer = (next01(rng) < 0.76f) ? 1.0f : 0.0f;
                    height = 0.56f + next01(rng) * 0.42f;
                    widthScale = 0.90f + next01(rng) * 0.34f;
                } else if (biome == BiomeId::HighlandMoor || biome == BiomeId::AlpineTundra || biome == BiomeId::RockyCoast) {
                    // Short wind-swept heather & moor grass
                    layer = (next01(rng) < 0.68f) ? 0.0f : 1.0f;
                    height = 0.46f + next01(rng) * 0.42f;
                    widthScale = 0.84f + next01(rng) * 0.28f;
                } else {
                    const f32 tallProb = std::clamp(
                        0.26f + tallPatch * 0.32f + meadowFactor * 0.16f + moist * 0.12f,
                        0.18f,
                        0.72f);
                    isTall = (next01(rng) < tallProb);
                    if (isTall) {
                        height = 1.42f + next01(rng) * 0.58f;
                        widthScale = 0.96f + next01(rng) * 0.32f;
                        layer = (forest > 0.48f || moist > 0.66f) ? 3.0f : 2.0f;
                    } else {
                        height = 0.66f + next01(rng) * 0.36f;
                        widthScale = 0.86f + next01(rng) * 0.28f;
                        layer = (forest > 0.44f && next01(rng) < 0.68f) ? 1.0f : 0.0f;
                    }
                }

                // Subtle naturalistic per-tuft color variation
                const f32 hueRoll = next01(rng);
                glm::vec3 tint = baseTint;
                if (biome == BiomeId::AutumnForest && hueRoll < 0.24f) {
                    tint = glm::vec3{0.66f, 0.42f, 0.20f}; // Warm fallen-leaf russet understory
                } else if (biome == BiomeId::HighlandMoor && hueRoll < 0.22f) {
                    tint = (hueRoll < 0.10f) ? glm::vec3{0.52f, 0.36f, 0.42f} : glm::vec3{0.56f, 0.38f, 0.24f};
                } else if (meadowFactor > 0.45f && hueRoll < 0.06f) {
                    tint = glm::vec3{0.58f, 0.36f, 0.22f};
                } else {
                    const f32 warmShift = (next01(rng) - 0.45f) * 0.12f;
                    tint.r = std::clamp(tint.r + warmShift * 1.15f + (isTall ? 0.05f : 0.0f), 0.12f, 0.95f);
                    tint.g = std::clamp(tint.g + warmShift * 0.85f + (isTall ? 0.04f : 0.0f), 0.15f, 0.95f);
                    tint.b = std::clamp(tint.b - warmShift * 0.40f, 0.10f, 0.80f);
                }

                const f32 shade = 0.82f + next01(rng) * 0.24f;

                GrassInstanceData inst{};
                inst.posAndScale = glm::vec4{
                    static_cast<f32>(wx) + ox,
                    baseY,
                    static_cast<f32>(wz) + oz,
                    widthScale,
                };
                inst.heightYawVar = glm::vec4{height, yaw, layer, windPhase};
                inst.tintAndShade = glm::vec4{tint, shade};
                out.instances.push_back(inst);

                minY = std::min(minY, baseY);
                maxY = std::max(maxY, baseY + height);
            }
        }
    }

    if (!out.instances.empty() || !out.lilyPads.empty()) {
        out.boundsMin = glm::vec3{static_cast<f32>(baseX) - 0.5f, minY - 0.2f, static_cast<f32>(baseZ) - 0.5f};
        out.boundsMax = glm::vec3{static_cast<f32>(baseX + kChunkSize) + 0.5f, maxY + 0.3f, static_cast<f32>(baseZ + kChunkSize) + 0.5f};
    }

    return out;
}

} // namespace voxel
