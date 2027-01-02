#include "world/GrassSystem.hpp"
#include "world/PlantRegistry.hpp"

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

[[nodiscard]] inline f32 smooth01(f32 e0, f32 e1, f32 x) noexcept {
    const f32 t = std::clamp((x - e0) / std::max(e1 - e0, 1e-5f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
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
    const u64 tallSeed  = splitMix64(static_cast<u64>(static_cast<u32>(worldSeed)) ^ 0x2F418D6A77ULL);
    const u64 aquaSeed  = splitMix64(static_cast<u64>(static_cast<u32>(worldSeed)) ^ 0x7C9E3779B9ULL);
    const u64 reefSeed  = splitMix64(static_cast<u64>(static_cast<u32>(worldSeed)) ^ 0x3E3F71A955ULL);
    const u64 kelpSeed  = splitMix64(static_cast<u64>(static_cast<u32>(worldSeed)) ^ 0x6E19F04E57ULL);
    const u64 floraSeed = splitMix64(static_cast<u64>(static_cast<u32>(worldSeed)) ^ 0xF102A7B5C3ULL);

    // Helper: picks a spatially-patched native Tier-1 botanical species from PlantRegistry for `(biome, substrate)`!
    auto pickNativeTier1Flora = [&](BiomeId b, BlockId surfBlk, i32 wx, i32 wz, u64& localRng) -> const FloraSpeciesDef* {
        const auto cands = biomeFloraCandidates(b, FloraTier::Tier1Card);
        if (cands.empty()) {
            return nullptr;
        }
        // Coherent ~16m spatial drift noise so wildflowers/ferns/herbs form natural botanical patches (not confetti!)
        const f32 driftA = valueNoise2D(floraSeed, static_cast<f32>(wx) * 0.062f + 13.7f, static_cast<f32>(wz) * 0.062f - 8.4f);
        const f32 driftB = valueNoise2D(floraSeed ^ 0x993311ULL, static_cast<f32>(wx) * 0.14f - 5.1f, static_cast<f32>(wz) * 0.14f + 19.2f);
        const f32 selector01 = std::clamp(driftA * 0.76f + driftB * 0.18f + next01(localRng) * 0.06f, 0.0f, 0.9999f);

        f32 totalW = 0.0f;
        for (const u16 fid : cands) {
            const FloraSpeciesDef* d = findTerrestrialFlora(fid);
            if (d != nullptr && blockSupportsFloraSubstrate(surfBlk, d->substrate)) {
                totalW += d->spawnWeight;
            }
        }
        if (totalW <= 0.0f) {
            return nullptr;
        }
        f32 target = selector01 * totalW;
        const FloraSpeciesDef* fallback = nullptr;
        for (const u16 fid : cands) {
            const FloraSpeciesDef* d = findTerrestrialFlora(fid);
            if (d == nullptr || !blockSupportsFloraSubstrate(surfBlk, d->substrate)) {
                continue;
            }
            fallback = d;
            target -= d->spawnWeight;
            if (target <= 0.0f) {
                return d;
            }
        }
        return fallback;
    };

    f32 minY = std::numeric_limits<f32>::max();
    f32 maxY = std::numeric_limits<f32>::lowest();

    auto pushTier1FloraInstance = [&](const FloraSpeciesDef& def, i32 wx, i32 wz, f32 baseYVal, u64& localRng) {
        const f32 ox = 0.16f + next01(localRng) * 0.68f;
        const f32 oz = 0.16f + next01(localRng) * 0.68f;
        const f32 yaw = next01(localRng) * kTwoPi;
        const f32 windPhase = next01(localRng);
        const f32 h = def.heightMin + next01(localRng) * (def.heightMax - def.heightMin);
        const f32 w = def.widthMin + next01(localRng) * (def.widthMax - def.widthMin);
        const f32 shade = 0.86f + next01(localRng) * 0.18f;
        const f32 modeZ = (def.shaderMode == FloraShaderMode::Flower) ? -1.0f
                        : ((def.shaderMode == FloraShaderMode::HardyEvergreen) ? -2.0f
                        : ((def.shaderMode == FloraShaderMode::Bioluminescent) ? -3.0f : 0.0f));
        const f32 glowW = (def.glowStrength > 0.05f) ? -1.0f : 0.0f;
        GrassInstanceData inst{};
        inst.posAndScale = glm::vec4{static_cast<f32>(wx) + ox, baseYVal, static_cast<f32>(wz) + oz, w};
        inst.heightYawVar = glm::vec4{h, yaw, static_cast<f32>(def.visualSlot), windPhase};
        inst.tintAndShade = glm::vec4{def.tintRgb, shade};
        inst.waterFlow = glm::vec4{static_cast<f32>(def.id) + 1.0f, 0.0f, modeZ, glowW};
        out.instances.push_back(inst);
        minY = std::min(minY, baseYVal);
        maxY = std::max(maxY, baseYVal + h);
    };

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
            // 1. AQUATIC PLANTS, CORAL REEFS & KELP FORESTS (Saltwater vs Freshwater!)
            //    Strictly ZERO life inside boiling Sulfide Acid pools!
            // -----------------------------------------------------------------
            if (column.hasWater[idx] != 0U) {
                if (column.waterPoolType[idx] == WaterPoolType::SulfideAcid ||
                    biome == BiomeId::SnowPeaks) {
                    continue;
                }
                const f32 waterDepth = column.waterDepth[idx];
                const f32 waterSurfY = column.waterSurfaceY[idx];
                const glm::vec2 flow = column.waterFlowXZ[idx];
                const f32 flowSpeed = std::hypot(flow.x, flow.y);
                const f32 actualClearance = waterSurfY - baseY;
                const f32 temp = column.temperature[idx];
                const BlockId bedBlock = column.surfaceBlock[idx];
                const bool isSaltwater =
                    (column.waterPoolType[idx] == WaterPoolType::SaltWater) ||
                    biome == BiomeId::Ocean || biome == BiomeId::DeepOcean ||
                    biome == BiomeId::CoralReef || biome == BiomeId::FrozenOcean ||
                    biome == BiomeId::Beach || biome == BiomeId::RockyCoast;

                // =============================================================
                // 1S. SALTWATER MARINE ECOSYSTEMS (Coral Reefs, Giant Kelp Forests,
                //     Seagrass Meadows, Coastal Seaweeds, Sargassum & Abyssal Glow!)
                // =============================================================
                if (isSaltwater) {
                    const f32 reefPatch = valueNoise2D(reefSeed, static_cast<f32>(wx) * 0.017f, static_cast<f32>(wz) * 0.017f);
                    const f32 kelpPatch = valueNoise2D(kelpSeed, static_cast<f32>(wx) * 0.019f, static_cast<f32>(wz) * 0.019f);
                    const f32 meadowPatch = valueNoise2D(aquaSeed, static_cast<f32>(wx) * 0.045f, static_cast<f32>(wz) * 0.045f);
                    const bool validBed = isCoralSubstrate(bedBlock);

                    // 1S-a. Floating Marine Sargassum Seaweed Rafts on warm/temperate Ocean surface
                    if (biome == BiomeId::Ocean && temp > 0.34f && waterDepth >= 1.8f && waterDepth <= 28.0f) {
                        const f32 sargPatch = valueNoise2D(tallSeed, static_cast<f32>(wx) * 0.038f, static_cast<f32>(wz) * 0.038f);
                        const f32 sargChance = 0.095f * std::clamp((sargPatch - 0.64f) / 0.28f, 0.0f, 1.0f);
                        if (next01(rng) < sargChance) {
                            const f32 ox = 0.14f + next01(rng) * 0.72f;
                            const f32 oz = 0.14f + next01(rng) * 0.72f;
                            const f32 padSize = 0.75f + next01(rng) * 0.65f;
                            const f32 yaw = next01(rng) * kTwoPi;
                            const f32 yPad = waterSurfY + 0.036f;
                            out.lilyPads.push_back(GrassInstanceData{
                                glm::vec4{static_cast<f32>(wx) + ox, yPad, static_cast<f32>(wz) + oz, padSize},
                                glm::vec4{0.05f, yaw, static_cast<f32>(LilyLayer::kFloatingSargassum), next01(rng)},
                                glm::vec4{0.96f + next01(rng) * 0.12f, 0.94f + next01(rng) * 0.10f, 0.88f, 0.95f},
                                glm::vec4{flow.x, flow.y, 1.0f, waterDepth},
                            });
                            minY = std::min(minY, yPad - 0.1f);
                            maxY = std::max(maxY, yPad + 0.2f);
                        }
                    }

                    if (!validBed || slope > 1.15f || actualClearance < 0.35f) {
                        continue;
                    }

                    // 1S-b. Deep Twilight & Abyssal Bioluminescent Flora (depth 15..55m, soft cyan/violet glow!)
                    if (waterDepth >= 15.0f && waterDepth <= 58.0f) {
                        const f32 deepPatch = valueNoise2D(aquaSeed ^ 0xD339ULL, static_cast<f32>(wx) * 0.055f, static_cast<f32>(wz) * 0.055f);
                        const f32 deepChance = 0.085f * std::clamp((deepPatch - 0.48f) / 0.38f, 0.0f, 1.0f);
                        if (next01(rng) < deepChance) {
                            const f32 ox = 0.18f + next01(rng) * 0.64f;
                            const f32 oz = 0.18f + next01(rng) * 0.64f;
                            const f32 yaw = next01(rng) * kTwoPi;
                            const f32 phase = next01(rng);
                            const bool isSeaPen = (next01(rng) < 0.56f);
                            const f32 layer = static_cast<f32>(isSeaPen ? PlantLayer::kBiolumSeaPen : PlantLayer::kAbyssalGlowAnemone);
                            const f32 height = isSeaPen ? (0.85f + next01(rng) * 0.75f) : (0.65f + next01(rng) * 0.55f);
                            const f32 widthScale = 0.85f + next01(rng) * 0.45f;
                            // Negative waterFlow.w signals soft bioluminescent emissive in grass.frag!
                            out.instances.push_back(GrassInstanceData{
                                glm::vec4{static_cast<f32>(wx) + ox, baseY, static_cast<f32>(wz) + oz, widthScale},
                                glm::vec4{height, yaw, layer, phase},
                                glm::vec4{0.92f, 0.96f, 1.0f, 0.95f},
                                glm::vec4{flow.x, flow.y, 1.0f, -waterDepth},
                            });
                            minY = std::min(minY, baseY);
                            maxY = std::max(maxY, baseY + height);
                        }
                        continue;
                    }

                    // 1S-c. Warm/Temperate Offshore Coral Reef Gardens (Dedicated CoralReef lagoon gets 3x-4x denser reef flora!)
                    const bool isDedicatedReef = (biome == BiomeId::CoralReef);
                    const bool inReefZone = isDedicatedReef
                        ? (actualClearance >= 1.15f && waterDepth >= 1.35f && waterDepth <= 19.0f && reefPatch > 0.22f)
                        : (biome != BiomeId::Beach && biome != BiomeId::FrozenOcean && temp > 0.36f &&
                           actualClearance >= 3.20f && waterDepth >= 3.80f && waterDepth <= 15.5f &&
                           reefPatch > 0.45f);
                    if (inReefZone) {
                        const f32 reefIntensity = isDedicatedReef
                            ? std::clamp((reefPatch - 0.22f) / 0.40f, 0.25f, 1.0f)
                            : std::clamp((reefPatch - 0.45f) / 0.34f, 0.0f, 1.0f);
                        const f32 coralChance = (isDedicatedReef ? 0.62f : 0.28f) * reefIntensity;
                        if (next01(rng) < coralChance) {
                            const f32 ox = 0.16f + next01(rng) * 0.68f;
                            const f32 oz = 0.16f + next01(rng) * 0.68f;
                            const f32 yaw = next01(rng) * kTwoPi;
                            const f32 phase = next01(rng);
                            const f32 pick = next01(rng);
                            i32 layer = PlantLayer::kStaghornCoral;
                            f32 waterSwayMode = 2.0f; // Rigid calcified stone coral (0% wind, 0% sway)
                            f32 height = 0.85f + next01(rng) * 0.65f;
                            f32 widthScale = 0.88f + next01(rng) * 0.42f;
                            if (pick < 0.24f) {
                                layer = PlantLayer::kStaghornCoral;
                                height = 0.85f + next01(rng) * 0.70f;
                            } else if (pick < 0.40f && waterDepth <= 9.5f) {
                                layer = PlantLayer::kElkhornCoral;
                                height = 0.80f + next01(rng) * 0.65f;
                                widthScale = 1.05f + next01(rng) * 0.45f;
                            } else if (pick < 0.58f && waterDepth >= 1.8f) {
                                layer = PlantLayer::kGorgonianSeaFan;
                                waterSwayMode = 2.2f; // Soft flexible sea fan: gentle 12% underwater shimmer!
                                height = 0.95f + next01(rng) * 0.75f;
                                widthScale = 0.95f + next01(rng) * 0.40f;
                            } else if (pick < 0.72f) {
                                layer = PlantLayer::kFireCoral;
                                height = 0.72f + next01(rng) * 0.52f;
                            } else if (pick < 0.86f) {
                                layer = PlantLayer::kOrganPipeCoral;
                                height = 0.62f + next01(rng) * 0.42f;
                            } else {
                                layer = PlantLayer::kSeaAnemone;
                                waterSwayMode = 1.0f; // Soft tentacles sway gently in current!
                                height = 0.55f + next01(rng) * 0.38f;
                                widthScale = 0.82f + next01(rng) * 0.32f;
                            }
                            height = std::min(height, std::max(0.32f, actualClearance - 0.16f));
                            const f32 shade = 0.88f + next01(rng) * 0.22f;
                            out.instances.push_back(GrassInstanceData{
                                glm::vec4{static_cast<f32>(wx) + ox, baseY, static_cast<f32>(wz) + oz, widthScale},
                                glm::vec4{height, yaw, static_cast<f32>(layer), phase},
                                glm::vec4{0.96f, 0.96f, 0.96f, shade},
                                glm::vec4{flow.x, flow.y, waterSwayMode, waterDepth},
                            });
                            minY = std::min(minY, baseY);
                            maxY = std::max(maxY, baseY + height);
                            continue;
                        }
                    }

                    // 1S-d. Temperate & Cold Ocean Giant Kelp Forests (Multi-Segment 3..11m tall columns!)
                    const bool inKelpZone = (!inReefZone && temp < 0.62f && waterDepth >= 3.6f && waterDepth <= 22.0f && kelpPatch > 0.46f);
                    if (inKelpZone) {
                        const f32 kelpIntensity = std::clamp((kelpPatch - 0.46f) / 0.36f, 0.0f, 1.0f);
                        const f32 kelpChance = 0.24f * kelpIntensity;
                        if (next01(rng) < kelpChance) {
                            const f32 ox = 0.18f + next01(rng) * 0.64f;
                            const f32 oz = 0.18f + next01(rng) * 0.64f;
                            const f32 yaw = next01(rng) * kTwoPi;
                            const f32 phase = next01(rng);
                            const f32 segH = 1.42f;
                            const f32 maxReach = std::min(11.4f, actualClearance - 0.50f);
                            const i32 maxSegs = std::clamp(static_cast<i32>(maxReach / segH), 2, 8);
                            const i32 segCount = std::max(2, maxSegs - static_cast<i32>(next01(rng) * 2.0f));
                            const f32 widthScale = 0.88f + next01(rng) * 0.34f;
                            const f32 shadeBase = 0.78f + next01(rng) * 0.22f;
                            for (i32 s = 0; s < segCount; ++s) {
                                const f32 segBaseY = baseY + static_cast<f32>(s) * segH;
                                const bool isCrown = (s == segCount - 1);
                                const f32 layer = static_cast<f32>(isCrown ? PlantLayer::kGiantKelpCrown : PlantLayer::kGiantKelpStalk);
                                const f32 segShade = std::min(1.08f, shadeBase + static_cast<f32>(s) * 0.045f);
                                // waterW = 3.0f enables continuous worldPos.y phase S-wave across stacked segments!
                                out.instances.push_back(GrassInstanceData{
                                    glm::vec4{static_cast<f32>(wx) + ox, segBaseY, static_cast<f32>(wz) + oz, widthScale},
                                    glm::vec4{segH + 0.04f, yaw, layer, phase},
                                    glm::vec4{0.96f, 0.98f, 0.90f, segShade},
                                    glm::vec4{flow.x, flow.y, 3.0f, waterDepth},
                                });
                            }
                            minY = std::min(minY, baseY);
                            maxY = std::max(maxY, baseY + static_cast<f32>(segCount) * segH);
                            continue;
                        }
                    }

                    // 1S-e. Offshore Seagrass Meadows, Sea Lettuce, Red Seaweed & Rocky-Coast Bladderwrack
                    //       Keep shallow sandy beach surf zones (< 3.2m) clean rippled sand (no seagrass right in breaking surf!)
                    const bool isRocky = (biome == BiomeId::RockyCoast || bedBlock == BlockId::Basalt ||
                                          bedBlock == BlockId::Slate || bedBlock == BlockId::Stone || bedBlock == BlockId::Gravel);
                    const f32 minFloraDepth = isRocky ? 2.10f : 3.25f;
                    if (biome != BiomeId::Beach && waterDepth >= minFloraDepth && waterDepth <= 14.0f) {
                        const f32 surfFade = smooth01(minFloraDepth, minFloraDepth + 2.0f, waterDepth);
                        const f32 clump = std::clamp(meadowPatch * 1.65f - 0.42f, 0.0f, 1.0f);
                        const f32 chance = (isRocky ? 0.22f : 0.28f) * clump * surfFade;
                        if (next01(rng) < chance) {
                            const f32 ox = 0.16f + next01(rng) * 0.68f;
                            const f32 oz = 0.16f + next01(rng) * 0.68f;
                            const f32 yaw = next01(rng) * kTwoPi;
                            const f32 phase = next01(rng);
                            const f32 pick = next01(rng);
                            i32 layer = PlantLayer::kOceanSeagrass;
                            f32 height = 0.65f + next01(rng) * 0.72f;
                            f32 widthScale = 0.80f + next01(rng) * 0.34f;
                            glm::vec3 tint{0.26f, 0.50f, 0.30f};
                            if (isRocky && waterDepth <= 5.5f && pick < 0.42f) {
                                layer = PlantLayer::kBladderwrack;
                                height = 0.55f + next01(rng) * 0.55f;
                                tint = glm::vec3{0.94f, 0.94f, 0.88f};
                            } else if ((isRocky || temp < 0.44f) && pick < 0.74f) {
                                layer = PlantLayer::kRedSeaweed;
                                height = 0.60f + next01(rng) * 0.65f;
                                tint = glm::vec3{0.96f, 0.92f, 0.94f};
                            } else if (waterDepth <= 6.2f && pick > 0.78f) {
                                layer = PlantLayer::kSeaLettuce;
                                height = 0.42f + next01(rng) * 0.36f;
                                widthScale = 0.90f + next01(rng) * 0.35f;
                                tint = glm::vec3{0.94f, 0.98f, 0.92f};
                            } else if (waterDepth <= 9.0f) {
                                layer = PlantLayer::kOceanSeagrass;
                                const f32 tv = next01(rng);
                                tint = glm::vec3{0.22f + tv * 0.08f, 0.46f + tv * 0.12f, 0.28f + tv * 0.06f};
                            } else {
                                continue;
                            }
                            height = std::min(height, std::max(0.24f, actualClearance - 0.16f));
                            out.instances.push_back(GrassInstanceData{
                                glm::vec4{static_cast<f32>(wx) + ox, baseY, static_cast<f32>(wz) + oz, widthScale},
                                glm::vec4{height, yaw, static_cast<f32>(layer), phase},
                                glm::vec4{tint, 0.86f},
                                glm::vec4{flow.x, flow.y, 1.0f, waterDepth},
                            });
                            minY = std::min(minY, baseY);
                            maxY = std::max(maxY, baseY + height);
                        }
                    }
                    continue;
                }

                // =============================================================
                // 1F. FRESHWATER AQUATIC FLORA (Rivers, Mountain Brooks, Lakes, Swamps & Cenotes!)
                // =============================================================
                if (biome == BiomeId::Desert || biome == BiomeId::Badlands) {
                    continue;
                }
                const f32 aquaPatch = valueNoise2D(aquaSeed, static_cast<f32>(wx) * 0.11f, static_cast<f32>(wz) * 0.11f);
                const bool isSwamp = (biome == BiomeId::Swamp);
                const bool isColdForest = (biome == BiomeId::Taiga || biome == BiomeId::RedwoodForest ||
                                           biome == BiomeId::HighlandMoor || biome == BiomeId::AlpineTundra);
                const bool isWarmWetland = (isSwamp || biome == BiomeId::Savanna || temp > 0.50f);
                const bool plantableBed = isPlantableAquaticBed(bedBlock);

                // 1F-a. Emergent Shallow-Water Flora (0.08..0.88m): Cattail, Reeds, Papyrus, Water Iris, Arrowhead, Horsetail!
                if (plantableBed && waterDepth >= 0.08f && waterDepth <= 0.88f && flowSpeed < 3.0f && slope < 0.72f) {
                    const f32 clumpMask = std::clamp(aquaPatch * 1.90f - 0.80f, 0.0f, 1.0f);
                    const f32 emergentChance = (isSwamp ? 0.36f : 0.26f) * clumpMask;
                    if (next01(rng) < emergentChance) {
                        const f32 ox = 0.18f + next01(rng) * 0.64f;
                        const f32 oz = 0.18f + next01(rng) * 0.64f;
                        const f32 yaw = next01(rng) * kTwoPi;
                        const f32 windPhase = next01(rng);
                        const f32 pick = next01(rng);
                        i32 layer = PlantLayer::kCattail;
                        f32 aboveH = 0.95f + next01(rng) * 0.55f;
                        f32 widthScale = 0.90f + next01(rng) * 0.30f;
                        glm::vec3 tint = glm::vec3{0.34f, 0.48f, 0.24f} * (0.88f + next01(rng) * 0.24f);

                        if (isColdForest && pick < 0.42f) {
                            layer = PlantLayer::kHorsetailRush;
                            aboveH = 0.72f + next01(rng) * 0.55f;
                            tint = glm::vec3{0.94f, 0.96f, 0.92f};
                        } else if (isWarmWetland && pick < 0.30f) {
                            layer = PlantLayer::kPapyrusSedge;
                            aboveH = 1.35f + next01(rng) * 0.65f;
                            widthScale = 1.02f + next01(rng) * 0.32f;
                            tint = glm::vec3{0.96f, 0.98f, 0.92f};
                        } else if (isSwamp && waterDepth <= 0.55f && pick < 0.52f) {
                            layer = PlantLayer::kArrowhead;
                            aboveH = 0.48f + next01(rng) * 0.36f;
                            tint = glm::vec3{0.96f, 0.98f, 0.94f};
                        } else if ((biome == BiomeId::FlowerValley || biome == BiomeId::Meadow ||
                                    biome == BiomeId::Lake || biome == BiomeId::TemperateForest) &&
                                   waterDepth <= 0.48f && pick < 0.44f) {
                            layer = PlantLayer::kWaterIris;
                            aboveH = 0.65f + next01(rng) * 0.42f;
                            tint = glm::vec3{0.98f, 0.98f, 0.96f};
                        } else if (pick < 0.74f) {
                            layer = PlantLayer::kCattail;
                        } else {
                            layer = PlantLayer::kRiverReeds;
                        }
                        const f32 height = waterDepth + aboveH;
                        const f32 shade = 0.86f + next01(rng) * 0.20f;

                        out.instances.push_back(GrassInstanceData{
                            glm::vec4{static_cast<f32>(wx) + ox, baseY, static_cast<f32>(wz) + oz, widthScale},
                            glm::vec4{height, yaw, static_cast<f32>(layer), windPhase},
                            glm::vec4{tint, shade},
                            glm::vec4{flow.x, flow.y, 0.45f, waterDepth},
                        });
                        minY = std::min(minY, baseY);
                        maxY = std::max(maxY, baseY + height);
                    }
                }

                // 1F-b. Floating Freshwater Surface Flora on calm water (flowSpeed < 1.6 m/s):
                //       Lily Pads, Pink Lotus, Giant Victoria Lily, Duckweed Mats, Water Hyacinth, Water Lettuce & Red Azolla!
                if (waterDepth >= 0.25f && waterDepth <= 4.5f && flowSpeed < 1.6f) {
                    const f32 lilyPatch = valueNoise2D(tallSeed, static_cast<f32>(wx) * 0.085f, static_cast<f32>(wz) * 0.085f);
                    const f32 matPatch  = valueNoise2D(patchSeed ^ 0x4201ULL, static_cast<f32>(wx) * 0.065f, static_cast<f32>(wz) * 0.065f);
                    const f32 floatChance = (isSwamp ? 0.48f : 0.24f) * std::clamp(lilyPatch * 1.65f - 0.44f, 0.0f, 1.0f);
                    if (next01(rng) < floatChance) {
                        const f32 ox = 0.14f + next01(rng) * 0.72f;
                        const f32 oz = 0.14f + next01(rng) * 0.72f;
                        const f32 yaw = next01(rng) * kTwoPi;
                        const f32 bobPhase = next01(rng);
                        const f32 yPad = waterSurfY + 0.032f;
                        const f32 pick = next01(rng);

                        i32 lLayer = LilyLayer::kLilyPad;
                        f32 padSize = 0.64f + next01(rng) * 0.44f;
                        glm::vec3 padTint{0.88f + next01(rng) * 0.20f, 0.94f + next01(rng) * 0.12f, 0.86f + next01(rng) * 0.16f};

                        if (flowSpeed < 0.75f && matPatch > 0.64f && pick < 0.52f) {
                            // Calm quiet pockets host dense Duckweed or Autumn Red Azolla mats!
                            const bool useAzolla = (biome == BiomeId::AutumnForest) || (isSwamp && matPatch > 0.78f);
                            lLayer = useAzolla ? LilyLayer::kRedAzolla : LilyLayer::kDuckweedMat;
                            padSize = 0.86f + next01(rng) * 0.48f;
                            padTint = glm::vec3{0.96f, 0.98f, 0.94f};
                        } else if (isWarmWetland && pick < 0.16f) {
                            lLayer = LilyLayer::kGiantVictoriaLily;
                            padSize = 1.12f + next01(rng) * 0.46f;
                            padTint = glm::vec3{0.94f, 0.98f, 0.92f};
                        } else if (pick < 0.34f) {
                            lLayer = LilyLayer::kWaterHyacinth;
                            padSize = 0.68f + next01(rng) * 0.36f;
                            padTint = glm::vec3{0.96f, 0.96f, 1.0f};
                        } else if (isSwamp && pick < 0.50f) {
                            lLayer = LilyLayer::kWaterLettuce;
                            padSize = 0.48f + next01(rng) * 0.32f;
                            padTint = glm::vec3{0.94f, 1.0f, 0.92f};
                        } else if (pick < 0.66f) {
                            lLayer = LilyLayer::kPinkLotus;
                        } else {
                            lLayer = LilyLayer::kLilyPad;
                        }

                        out.lilyPads.push_back(GrassInstanceData{
                            glm::vec4{static_cast<f32>(wx) + ox, yPad, static_cast<f32>(wz) + oz, padSize},
                            glm::vec4{0.05f, yaw, static_cast<f32>(lLayer), bobPhase},
                            glm::vec4{padTint, 0.95f},
                            glm::vec4{flow.x, flow.y, 1.0f, waterDepth},
                        });
                        minY = std::min(minY, yPad - 0.1f);
                        maxY = std::max(maxY, yPad + 0.2f);
                    }
                }

                // 1F-c. Submerged River Water Moss (Java Moss) clinging to wet stones in brooks & plunge pools!
                if (isMossRockSubstrate(bedBlock) && actualClearance >= 0.24f && waterDepth <= 2.6f && slope < 0.88f) {
                    const bool fastRocky = (column.isRiverBrook[idx] != 0U || column.isPlungePool[idx] != 0U || flowSpeed > 0.8f);
                    const f32 mossChance = (fastRocky ? 0.30f : 0.16f) * std::clamp(aquaPatch * 1.45f - 0.28f, 0.0f, 1.0f);
                    if (next01(rng) < mossChance) {
                        const f32 ox = 0.18f + next01(rng) * 0.64f;
                        const f32 oz = 0.18f + next01(rng) * 0.64f;
                        const f32 yaw = next01(rng) * kTwoPi;
                        const f32 height = std::min(actualClearance - 0.12f, 0.34f + next01(rng) * 0.26f);
                        out.instances.push_back(GrassInstanceData{
                            glm::vec4{static_cast<f32>(wx) + ox, baseY, static_cast<f32>(wz) + oz, 0.86f + next01(rng) * 0.34f},
                            glm::vec4{height, yaw, static_cast<f32>(PlantLayer::kRiverWaterMoss), next01(rng)},
                            glm::vec4{0.92f, 0.98f, 0.90f, 0.84f},
                            glm::vec4{flow.x, flow.y, 1.0f, waterDepth},
                        });
                        minY = std::min(minY, baseY);
                        maxY = std::max(maxY, baseY + height);
                    }
                }

                // 1F-d. Submerged Freshwater Sediment Plants (Tape Grass, Hornwort, Elodea, Amazon Sword, Red Rotala, Deep Pondweed!)
                if (plantableBed && actualClearance >= 0.45f && waterDepth <= 7.2f && slope < 0.78f) {
                    // Deep Pondweed multi-segment stalks in deep inland lakes & wide rivers (depth 2.2..7.0m)
                    if (waterDepth >= 2.2f && flowSpeed < 1.8f) {
                        const f32 deepP = valueNoise2D(kelpSeed, static_cast<f32>(wx) * 0.05f, static_cast<f32>(wz) * 0.05f);
                        const f32 pondweedChance = 0.18f * std::clamp((deepP - 0.46f) / 0.38f, 0.0f, 1.0f);
                        if (next01(rng) < pondweedChance) {
                            const f32 ox = 0.18f + next01(rng) * 0.64f;
                            const f32 oz = 0.18f + next01(rng) * 0.64f;
                            const f32 yaw = next01(rng) * kTwoPi;
                            const f32 phase = next01(rng);
                            const f32 segH = 1.25f;
                            const i32 segCount = std::clamp(static_cast<i32>((actualClearance - 0.35f) / segH), 2, 4);
                            const f32 widthScale = 0.78f + next01(rng) * 0.28f;
                            for (i32 s = 0; s < segCount; ++s) {
                                out.instances.push_back(GrassInstanceData{
                                    glm::vec4{static_cast<f32>(wx) + ox, baseY + static_cast<f32>(s) * segH, static_cast<f32>(wz) + oz, widthScale},
                                    glm::vec4{segH + 0.04f, yaw, static_cast<f32>(PlantLayer::kDeepPondweed), phase},
                                    glm::vec4{0.92f, 0.96f, 0.88f, 0.82f + static_cast<f32>(s) * 0.04f},
                                    glm::vec4{flow.x, flow.y, 3.0f, waterDepth},
                                });
                            }
                            minY = std::min(minY, baseY);
                            maxY = std::max(maxY, baseY + static_cast<f32>(segCount) * segH);
                            continue;
                        }
                    }

                    if (waterDepth <= 4.6f) {
                        const f32 subChance = 0.30f * std::clamp(aquaPatch * 1.45f - 0.20f, 0.0f, 1.0f);
                        if (next01(rng) < subChance) {
                            const f32 ox = 0.20f + next01(rng) * 0.60f;
                            const f32 oz = 0.20f + next01(rng) * 0.60f;
                            const f32 yaw = next01(rng) * kTwoPi;
                            const f32 windPhase = next01(rng);
                            const f32 maxH = std::max(0.25f, actualClearance - 0.18f);
                            const f32 pick = next01(rng);
                            i32 layer = PlantLayer::kTapeGrass;
                            f32 height = std::min(maxH, 0.60f + next01(rng) * 1.05f);
                            f32 widthScale = 0.72f + next01(rng) * 0.28f;
                            glm::vec3 subTint{0.94f, 0.98f, 0.92f};

                            if (pick < 0.26f) {
                                layer = PlantLayer::kTapeGrass;
                                const f32 tv = next01(rng);
                                subTint = glm::vec3{0.34f + tv * 0.06f, 0.50f + tv * 0.08f, 0.22f};
                            } else if (pick < 0.46f && (isSwamp || flowSpeed < 0.85f)) {
                                layer = PlantLayer::kHornwort;
                                height = std::min(maxH, 0.42f + next01(rng) * 0.70f);
                                widthScale = 0.80f + next01(rng) * 0.30f;
                                const f32 tv = next01(rng);
                                subTint = glm::vec3{0.18f + tv * 0.04f, 0.38f + tv * 0.08f, 0.16f};
                            } else if (pick < 0.68f) {
                                layer = PlantLayer::kElodea;
                                height = std::min(maxH, 0.48f + next01(rng) * 0.82f);
                            } else if (pick < 0.84f && flowSpeed < 1.3f) {
                                layer = PlantLayer::kAmazonSword;
                                height = std::min(maxH, 0.45f + next01(rng) * 0.55f);
                                widthScale = 0.88f + next01(rng) * 0.34f;
                            } else {
                                layer = PlantLayer::kRedRotala;
                                height = std::min(maxH, 0.50f + next01(rng) * 0.78f);
                                subTint = glm::vec3{0.98f, 0.94f, 0.92f};
                            }

                            out.instances.push_back(GrassInstanceData{
                                glm::vec4{static_cast<f32>(wx) + ox, baseY, static_cast<f32>(wz) + oz, widthScale},
                                glm::vec4{height, yaw, static_cast<f32>(layer), windPhase},
                                glm::vec4{subTint, 0.84f},
                                glm::vec4{flow.x, flow.y, 1.0f, waterDepth},
                            });
                            minY = std::min(minY, baseY);
                            maxY = std::max(maxY, baseY + height);
                        }
                    }
                }
                continue;
            }

            // -----------------------------------------------------------------
            // 2. DRY LAND, EXTREME SUBSTRATES & RIPARIAN SHORELINE FLORA
            // -----------------------------------------------------------------
            if (column.isSulfideRim[idx] != 0U || slope > 0.98f) {
                continue;
            }
            const bool isExtremeOrAridBiome =
                (biome == BiomeId::Beach || biome == BiomeId::Desert || biome == BiomeId::RedDesert ||
                 biome == BiomeId::Badlands || biome == BiomeId::SaltFlats ||
                 biome == BiomeId::SnowPeaks || biome == BiomeId::GlacierIceSheet ||
                 biome == BiomeId::PolarTundra || biome == BiomeId::VolcanicWasteland ||
                 biome == BiomeId::GeothermalSprings);

            // 2a. Specialized Extreme-Biome Pioneer Flora (Desert Marigold, Sturt's Pea, Marram Grass,
            //     Arctic Poppy, Reindeer Lichen, Salt Glasswort, Lava Pioneer Fern, Sulfur Lichen!)
            if (isExtremeOrAridBiome || !isPlantableLandBlock(column.surfaceBlock[idx])) {
                if (biome == BiomeId::Ocean || biome == BiomeId::DeepOcean ||
                    biome == BiomeId::CoralReef || biome == BiomeId::FrozenOcean ||
                    biome == BiomeId::Lake || surfY < seaLevelY || slope > 0.86f) {
                    continue;
                }
                const f32 pPatch = valueNoise2D(patchSeed, static_cast<f32>(wx) * 0.08f, static_cast<f32>(wz) * 0.08f);
                f32 pioneerChance = 0.0f;
                if (biome == BiomeId::Beach) pioneerChance = (surfY >= seaLevelY + 1) ? (0.045f + pPatch * 0.075f) : 0.0f;
                else if (biome == BiomeId::Desert || biome == BiomeId::RedDesert || biome == BiomeId::Badlands) pioneerChance = 0.018f + pPatch * 0.036f;
                else if (biome == BiomeId::SaltFlats) pioneerChance = (column.ecotoneBlend[idx] > 0.12f) ? (0.03f + pPatch * 0.05f) : 0.004f;
                else if (biome == BiomeId::PolarTundra) pioneerChance = 0.08f + pPatch * 0.14f;
                else if (biome == BiomeId::GlacierIceSheet || biome == BiomeId::SnowPeaks) pioneerChance = (slope < 0.55f) ? (0.008f + pPatch * 0.016f) : 0.0f;
                else if (biome == BiomeId::VolcanicWasteland) pioneerChance = 0.022f + pPatch * 0.045f;
                else if (biome == BiomeId::GeothermalSprings) pioneerChance = 0.065f + pPatch * 0.11f;
                else if (biome == BiomeId::ChalkCliffs || biome == BiomeId::RockyCoast || biome == BiomeId::KarstPeaks) pioneerChance = 0.04f + pPatch * 0.08f;

                if (pioneerChance > 0.001f && next01(rng) < pioneerChance) {
                    const BiomeId queryB = (column.ecotoneBlend[idx] > 0.05f && next01(rng) < column.ecotoneBlend[idx])
                        ? column.secondaryBiome[idx]
                        : biome;
                    if (const FloraSpeciesDef* def = pickNativeTier1Flora(queryB, column.surfaceBlock[idx], wx, wz, rng)) {
                        pushTier1FloraInstance(*def, wx, wz, baseY, rng);
                    }
                }
                continue;
            }
            if (biome == BiomeId::Ocean || biome == BiomeId::DeepOcean || biome == BiomeId::CoralReef ||
                biome == BiomeId::FrozenOcean || biome == BiomeId::Lake) {
                continue;
            }

            const bool wetBank = isNearFreshwater(lx, lz) || (column.isRiverBed[idx] != 0U);
            if (surfY < seaLevelY && !wetBank) {
                continue;
            }

            const f32 patch = valueNoise2D(patchSeed, static_cast<f32>(wx) * 0.085f, static_cast<f32>(wz) * 0.085f);
            const f32 tallPatch = valueNoise2D(tallSeed, static_cast<f32>(wx) * 0.065f, static_cast<f32>(wz) * 0.065f);

            // Wet riverbank / shoreline clumps: Cattails, Reeds, Water Ferns, Papyrus, Water Iris, Arrowhead & Horsetail!
            if (wetBank && slope < 0.78f) {
                const f32 aquaPatch = valueNoise2D(aquaSeed, static_cast<f32>(wx) * 0.11f, static_cast<f32>(wz) * 0.11f);
                const f32 clumpMask = std::clamp(aquaPatch * 1.85f - 0.74f, 0.0f, 1.0f);
                const f32 bankChance = ((biome == BiomeId::Swamp) ? 0.38f : 0.30f) * clumpMask;
                if (next01(rng) < bankChance) {
                    const f32 ox = 0.16f + next01(rng) * 0.68f;
                    const f32 oz = 0.16f + next01(rng) * 0.68f;
                    const f32 yaw = next01(rng) * kTwoPi;
                    const f32 windPhase = next01(rng);
                    const f32 pick = next01(rng);
                    const bool isColdF = (biome == BiomeId::Taiga || biome == BiomeId::RedwoodForest ||
                                          biome == BiomeId::HighlandMoor || biome == BiomeId::AlpineTundra);
                    f32 layer = static_cast<f32>(PlantLayer::kCattail);
                    f32 height = 1.55f;
                    glm::vec3 bankTint = baseTint;
                    if (isColdF && pick < 0.34f) {
                        layer = static_cast<f32>(PlantLayer::kHorsetailRush);
                        height = 0.90f + next01(rng) * 0.58f;
                        bankTint = glm::vec3{0.94f, 0.96f, 0.92f};
                    } else if ((biome == BiomeId::Swamp || biome == BiomeId::Savanna) && pick < 0.28f) {
                        layer = static_cast<f32>(PlantLayer::kPapyrusSedge);
                        height = 1.55f + next01(rng) * 0.70f;
                        bankTint = glm::vec3{0.96f, 0.98f, 0.92f};
                    } else if (pick < 0.44f) {
                        layer = static_cast<f32>(PlantLayer::kWaterIris);
                        height = 0.72f + next01(rng) * 0.42f;
                        bankTint = glm::vec3{0.98f, 0.98f, 0.96f};
                    } else if (pick < 0.62f) {
                        layer = static_cast<f32>(PlantLayer::kCattail);
                        height = 1.35f + next01(rng) * 0.55f;
                    } else if (pick < 0.80f) {
                        layer = static_cast<f32>(PlantLayer::kRiverReeds);
                        height = 1.25f + next01(rng) * 0.55f;
                    } else {
                        layer = static_cast<f32>(PlantLayer::kWaterFern);
                        height = 0.74f + next01(rng) * 0.34f;
                    }
                    const f32 widthScale = 0.88f + next01(rng) * 0.30f;
                    const f32 shade = 0.85f + next01(rng) * 0.20f;
                    out.instances.push_back(GrassInstanceData{
                        glm::vec4{static_cast<f32>(wx) + ox, baseY, static_cast<f32>(wz) + oz, widthScale},
                        glm::vec4{height, yaw, layer, windPhase},
                        glm::vec4{bankTint, shade},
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
            const f32 temp = column.temperature[idx];
            const f32 weird = column.weirdness[idx];
            const f32 elevF = column.surfaceFloatY[idx];
            const f32 meadowFactor = 1.0f - forest;
            const f32 slopeFade = 1.0f - std::clamp((slope - 0.58f) / 0.38f, 0.0f, 0.72f);

            // Continuous Climate-Space Ecotone Weights:
            // Eliminates harsh 1-block grass height / density / species walls at biome boundaries!
            const f32 coolW     = 1.0f - smooth01(0.28f, 0.44f, temp);
            const f32 elevCoolW = smooth01(60.0f, 82.0f, elevF);
            const f32 redwoodW  = smooth01(0.50f, 0.68f, moist) * smooth01(0.30f, 0.52f, forest);
            const f32 coniferW  = std::clamp(std::max({coolW, elevCoolW, redwoodW}), 0.0f, 1.0f);

            const f32 moorW = smooth01(38.0f, 56.0f, elevF) * (1.0f - smooth01(0.42f, 0.58f, moist)) *
                              (1.0f - smooth01(0.38f, 0.56f, forest));
            const f32 tundraW = smooth01(98.0f, 118.0f, elevF) * (1.0f - smooth01(0.40f, 0.56f, temp));
            const f32 alpineShortW = std::clamp(std::max(moorW, tundraW), 0.0f, 1.0f);

            const f32 swampW = (1.0f - smooth01(3.0f, 14.0f, elevF)) *
                               smooth01(0.58f, 0.74f, moist) * smooth01(0.24f, 0.36f, temp);
            const f32 flowerW = smooth01(0.18f, 0.36f, weird) *
                                smooth01(0.32f, 0.42f, temp) * (1.0f - smooth01(0.56f, 0.68f, temp)) *
                                smooth01(0.38f, 0.50f, moist) * (1.0f - smooth01(48.0f, 66.0f, elevF));
            const f32 autumnW = smooth01(-0.14f, -0.32f, weird) *
                                (1.0f - smooth01(0.50f, 0.62f, temp)) *
                                smooth01(0.34f, 0.48f, moist) * smooth01(0.28f, 0.46f, forest);
            const f32 aridW = smooth01(0.50f, 0.65f, temp) * (1.0f - smooth01(0.24f, 0.40f, moist));
            const f32 snowW = std::max(
                smooth01(138.0f, 154.0f, elevF),
                smooth01(110.0f, 126.0f, elevF) * (1.0f - smooth01(0.20f, 0.30f, temp)));
            const f32 coastFade = (biome == BiomeId::RockyCoast) ? (1.0f - smooth01(0.40f, 0.56f, slope)) : 1.0f;

            // Smoothly interpolated grass density across all biome transitions (no sharp density cliff!)
            const f32 meadowChance  = 0.46f + meadowFactor * 0.34f + patch * 0.20f;
            const f32 coniferChance = 0.20f + patch * 0.24f;
            const f32 swampChance   = 0.24f + patch * 0.22f;
            const f32 rockThin      = 1.0f - smooth01(0.18f, 0.34f, curv) * 0.60f * moorW;
            f32 baseChance = meadowChance;
            baseChance = baseChance + (coniferChance - baseChance) * coniferW;
            baseChance = baseChance + (swampChance - baseChance) * swampW;
            baseChance = baseChance + ((0.32f + patch * 0.22f) - baseChance) * alpineShortW;
            baseChance = baseChance + ((0.64f + patch * 0.26f) - baseChance) * flowerW;
            baseChance = baseChance + ((0.36f + patch * 0.22f) - baseChance) * (autumnW * 0.65f);
            baseChance *= slopeFade * rockThin * coastFade * (1.0f - aridW * 0.85f) * (1.0f - snowW);

            if (next01(rng) > baseChance) {
                continue;
            }

            // Open sunlit meadow factor (0 deep inside conifer/alpine/swamp -> 1 in open warm meadow)
            const f32 openMeadowW = std::clamp(
                (1.0f - coniferW) * (1.0f - alpineShortW) * (1.0f - swampW * 0.72f) *
                (1.0f - aridW * 0.65f) * (1.0f - forest * 0.45f),
                0.0f,
                1.0f);

            // Place 1 tuft normally, or 2 overlapping tufts smoothly in open sunlit meadows & flower valleys!
            const f32 doubleChance = 0.44f * smooth01(0.35f, 0.78f, openMeadowW + flowerW * 0.4f);
            const i32 tuftCount = (patch > 0.42f && next01(rng) < doubleChance) ? 2 : 1;

            for (i32 t = 0; t < tuftCount; ++t) {
                // Blend native Real-World Botanical Flora from PlantRegistry (92 Tier-1 species across all biomes!)
                // while keeping a lush meadow/forest grass carpet underneath!
                const f32 floraChance =
                    (biome == BiomeId::FlowerValley || biome == BiomeId::CherryBlossomGrove) ? 0.56f
                    : ((biome == BiomeId::TropicalRainforest || biome == BiomeId::BambooForest ||
                        biome == BiomeId::MediterraneanChaparral || biome == BiomeId::HighlandMoor ||
                        biome == BiomeId::KarstPeaks || biome == BiomeId::ChalkCliffs) ? 0.50f
                    : ((biome == BiomeId::Swamp || biome == BiomeId::MangroveSwamp ||
                        biome == BiomeId::RedwoodForest || biome == BiomeId::AutumnForest ||
                        biome == BiomeId::BirchForest || biome == BiomeId::AlpineTundra) ? 0.42f : 0.30f));

                if (next01(rng) < floraChance) {
                    BiomeId floraB = (column.ecotoneBlend[idx] > 0.04f && next01(rng) < column.ecotoneBlend[idx])
                        ? column.secondaryBiome[idx]
                        : biome;
                    // Inside volcanic scorch buffers, pioneer Fireweed & Lava Ferns naturally appear!
                    if (column.scorchFactor[idx] > 0.28f && next01(rng) < column.scorchFactor[idx] * 0.65f) {
                        floraB = BiomeId::VolcanicWasteland;
                    }
                    if (const FloraSpeciesDef* def = pickNativeTier1Flora(floraB, column.surfaceBlock[idx], wx, wz, rng)) {
                        pushTier1FloraInstance(*def, wx, wz, baseY, rng);
                        continue;
                    }
                }

                const f32 ox = 0.16f + next01(rng) * 0.68f;
                const f32 oz = 0.16f + next01(rng) * 0.68f;
                const f32 yaw = next01(rng) * kTwoPi;
                const f32 windPhase = next01(rng);

                f32 height = 0.85f;
                f32 widthScale = 0.95f;
                f32 layer = 0.0f;
                bool isTall = false;

                const f32 flowerProb = 0.44f * flowerW;
                // Tall grass probability AND height ramp smoothly with openMeadowW so grass never forms a hard cliff wall!
                const f32 tallProb = std::clamp(
                    (0.24f + tallPatch * 0.34f + meadowFactor * 0.16f + moist * 0.10f) *
                    smooth01(0.08f, 0.75f, openMeadowW),
                    0.0f,
                    0.72f);

                if (flowerProb > 0.02f && next01(rng) < flowerProb) {
                    layer = 7.0f;
                    height = 0.66f + 0.14f * flowerW + next01(rng) * 0.38f;
                    widthScale = 0.90f + next01(rng) * 0.30f;
                } else if (next01(rng) < tallProb) {
                    isTall = true;
                    // Height smoothly ramps from ~0.82m along forest ecotones up to ~1.98m in full open meadows!
                    const f32 tallEase = smooth01(0.10f, 0.88f, openMeadowW);
                    height = (0.78f + 0.64f * tallEase) + next01(rng) * (0.34f + 0.24f * tallEase);
                    widthScale = 0.88f + 0.08f * tallEase + next01(rng) * 0.30f;
                    layer = (forest > 0.48f || moist > 0.66f) ? 3.0f : 2.0f;
                } else {
                    // Short understory blends continuously between woodland ferns (layer 1) and short grass (layer 0)
                    const f32 fernProb = std::clamp(
                        0.10f + coniferW * 0.68f + smooth01(0.35f, 0.68f, forest) * 0.45f - alpineShortW * 0.42f,
                        0.06f,
                        0.82f);
                    layer = (next01(rng) < fernProb) ? 1.0f : 0.0f;
                    const f32 baseShortH = 0.66f - 0.10f * coniferW - 0.18f * alpineShortW;
                    height = baseShortH + next01(rng) * 0.38f;
                    widthScale = 0.86f + 0.04f * coniferW + next01(rng) * 0.28f;
                }

                // Subtle naturalistic per-tuft color variation blended continuously across ecotones
                const f32 hueRoll = next01(rng);
                glm::vec3 tint = baseTint;
                if (autumnW > 0.12f && hueRoll < 0.24f * autumnW) {
                    const glm::vec3 russet{0.66f, 0.42f, 0.20f};
                    tint = tint + (russet - tint) * smooth01(0.12f, 0.72f, autumnW);
                } else if (moorW > 0.12f && hueRoll < 0.22f * moorW) {
                    const glm::vec3 heather = (hueRoll < 0.10f * moorW)
                        ? glm::vec3{0.52f, 0.36f, 0.42f}
                        : glm::vec3{0.56f, 0.38f, 0.24f};
                    tint = tint + (heather - tint) * smooth01(0.12f, 0.72f, moorW);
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
