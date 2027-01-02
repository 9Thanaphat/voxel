#include "world/TerrainGenerator.hpp"
#include "world/OreDepositSystem.hpp"

#include <FastNoiseLite.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace voxel {

struct TerrainNoiseCache {
    i32 seed = 1337;
    FastNoiseLite detail;
    FastNoiseLite strataFold;
    FastNoiseLite overhang3D;
    FastNoiseLite caveRegion;
    FastNoiseLite tunnelA;
    FastNoiseLite tunnelB;
};

namespace {

[[nodiscard]] inline f32 smoothstepF(f32 e0, f32 e1, f32 x) noexcept {
    if (std::abs(e1 - e0) < 1e-6f) {
        return (x >= e1) ? 1.0f : 0.0f;
    }
    const f32 t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

[[nodiscard]] inline u64 hash2U64(i32 x, i32 z, u64 seed) noexcept {
    u64 h = seed ^ (static_cast<u64>(static_cast<u32>(x)) * 0xBF58476D1CE4E5B9ULL)
                 ^ (static_cast<u64>(static_cast<u32>(z)) * 0x94D049BB133111EBULL);
    h = (h ^ (h >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    h = (h ^ (h >> 27U)) * 0x94D049BB133111EBULL;
    return h ^ (h >> 31U);
}

[[nodiscard]] inline f32 hashTo01(u64 h) noexcept {
    return static_cast<f32>(h & 0xFFFFFFU) / static_cast<f32>(0x1000000U);
}

[[nodiscard]] std::shared_ptr<const TerrainNoiseCache> buildNoiseCache(i32 seed) {
    auto n = std::make_shared<TerrainNoiseCache>();
    n->seed = seed;

    n->detail.SetSeed(seed + 211);
    n->detail.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->detail.SetFractalType(FastNoiseLite::FractalType_FBm);
    n->detail.SetFractalOctaves(3);
    n->detail.SetFrequency(0.012f);

    n->strataFold.SetSeed(seed + 683);
    n->strataFold.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->strataFold.SetFrequency(0.0045f);

    n->overhang3D.SetSeed(seed + 701);
    n->overhang3D.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->overhang3D.SetFractalType(FastNoiseLite::FractalType_FBm);
    n->overhang3D.SetFractalOctaves(2);
    n->overhang3D.SetFrequency(0.048f);

    n->caveRegion.SetSeed(seed + 709);
    n->caveRegion.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->caveRegion.SetFrequency(0.0055f);

    n->tunnelA.SetSeed(seed + 811);
    n->tunnelA.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->tunnelA.SetFractalType(FastNoiseLite::FractalType_FBm);
    n->tunnelA.SetFractalOctaves(2);
    n->tunnelA.SetFrequency(0.018f);

    n->tunnelB.SetSeed(seed + 919);
    n->tunnelB.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->tunnelB.SetFractalType(FastNoiseLite::FractalType_FBm);
    n->tunnelB.SetFractalOctaves(2);
    n->tunnelB.SetFrequency(0.018f);

    return n;
}

/// Smooth organic ground-cover selector shared by both `generateSurfaceColumn()` and `generateCubicChunk()`!
/// Blends Podzol, ForestLitter, HeatherGrass, DryDirt, Mud, and Grass using continuous climate weights
/// and flowing multi-scale soil patches (zero 1x1 checkerboard and zero ruler-sharp biome seams!).
[[nodiscard]] BlockId resolveOrganicSoilBlock(
    const TerrainNoiseCache& n,
    f32 wx,
    f32 wz,
    f32 temp,
    f32 moist,
    f32 weirdness,
    f32 forestDens,
    f32 elevY,
    f32 slope,
    f32 curv,
    i32 seaLevelY,
    u32 patchHash) noexcept {
    // Organic ~16m soil patches + soft ~7m dappled edges + tiny 1-block micro feathering
    const f32 blobLarge = (n.detail.GetNoise(wx * 4.2f, wz * 4.2f) + 1.0f) * 0.5f;
    const f32 blobFine  = (n.detail.GetNoise(wx * 10.5f + 31.4f, wz * 10.5f - 17.8f) + 1.0f) * 0.5f;
    const f32 micro     = static_cast<f32>(patchHash) * 0.01f;
    const f32 soilField = std::clamp(blobLarge * 0.64f + blobFine * 0.24f + micro * 0.12f, 0.0f, 1.0f);

    // 1. Swamp wetland Mud blending smoothly into lush Grass
    const f32 swampW = (1.0f - smoothstepF(static_cast<f32>(seaLevelY) + 2.0f, static_cast<f32>(seaLevelY) + 12.0f, elevY)) *
                       smoothstepF(0.60f, 0.75f, moist) * smoothstepF(0.24f, 0.36f, temp);
    if (swampW > 0.08f) {
        const f32 lowBias = (elevY <= static_cast<f32>(seaLevelY) + 2.2f) ? 0.38f : 0.0f;
        if (soilField < swampW * 0.68f + lowBias) {
            return BlockId::Mud;
        }
    }

    // 2. Alpine Tundra exposed gravel/heather scree on high cold ridges
    const f32 tundraW = smoothstepF(100.0f, 118.0f, elevY) * (1.0f - smoothstepF(0.42f, 0.56f, temp));
    if (tundraW > 0.10f) {
        if ((slope > 0.62f || curv > 0.22f) && soilField < 0.75f * tundraW + 0.18f) {
            return BlockId::Gravel;
        }
        if (soilField < 0.42f * tundraW) {
            return BlockId::Gravel;
        }
        if (soilField < 0.72f * tundraW) {
            return BlockId::HeatherGrass;
        }
    }

    // 3. Highland Moor olive-heather beds fading organically into surrounding grass/taiga
    const f32 moorW = smoothstepF(40.0f, 56.0f, elevY) * (1.0f - smoothstepF(0.42f, 0.58f, moist)) *
                      (1.0f - smoothstepF(0.38f, 0.56f, forestDens));
    if (moorW > 0.10f) {
        if ((curv > 0.28f || slope > 0.72f) && soilField < 0.72f * moorW + 0.15f) {
            return BlockId::Gravel;
        }
        if (soilField < 0.86f * moorW) {
            return BlockId::HeatherGrass;
        }
    }

    // 4. Savanna & arid fringes: DryDirt patches feathering smoothly between Desert and Meadow
    const f32 aridSoilW = smoothstepF(0.48f, 0.64f, temp) * (1.0f - smoothstepF(0.28f, 0.48f, moist));
    if (aridSoilW > 0.08f && soilField < 0.58f * aridSoilW) {
        return BlockId::DryDirt;
    }

    // 5. Conifer (Redwood + Taiga) organic Podzol & ForestLitter beds — fades smoothly over ~25-40m!
    const f32 redwoodSoilW = smoothstepF(0.50f, 0.68f, moist) * smoothstepF(0.30f, 0.54f, forestDens);
    const f32 taigaSoilW   = (1.0f - smoothstepF(0.28f, 0.44f, temp)) * smoothstepF(0.34f, 0.56f, forestDens);
    const f32 coniferSoilW = std::max(redwoodSoilW, taigaSoilW);
    if (coniferSoilW > 0.06f) {
        // Core patches are rich dark Podzol; feathered outer rings transition via ForestLitter into Grass!
        const f32 podzolThresh = 0.62f * coniferSoilW;
        const f32 litterThresh = 0.84f * coniferSoilW;
        if (soilField < podzolThresh) {
            return BlockId::Podzol;
        }
        if (soilField < litterThresh) {
            return BlockId::ForestLitter;
        }
    }

    // 6. Broadleaf & Autumn Forest leaf-litter glades fading organically out into Meadows
    const f32 autumnW = smoothstepF(-0.14f, -0.34f, weirdness) * (1.0f - smoothstepF(0.50f, 0.64f, temp)) *
                        smoothstepF(0.34f, 0.50f, moist);
    const f32 broadW = smoothstepF(0.40f, 0.64f, forestDens) * (0.44f + 0.28f * autumnW);
    if (broadW > 0.06f && soilField < broadW) {
        return BlockId::ForestLitter;
    }

    return BlockId::Grass;
}

} // namespace

TerrainGenerator::~TerrainGenerator() noexcept = default;

TerrainGenerator::TerrainGenerator(
    const TerrainConfig& config,
    std::shared_ptr<RiverHydrologyCache> sharedHydrology,
    std::shared_ptr<ContinentWorld> sharedContinents)
    : config_(config),
      noise_(buildNoiseCache(config.seed)),
      continents_(sharedContinents
          ? std::move(sharedContinents)
          : std::make_shared<ContinentWorld>(config.seed, static_cast<f32>(config.seaLevelY))),
      hydrology_(std::move(sharedHydrology)),
      ravines_(config.seed, static_cast<f32>(config.seaLevelY)) {
    if (!hydrology_) {
        const auto contRef = continents_;
        hydrology_ = std::make_shared<RiverHydrologyCache>(
            static_cast<f32>(config_.seaLevelY),
            [contRef](f32 wx, f32 wz) -> f32 {
                return contRef->sampleFastMacroHeight(wx, wz);
            },
            config_.seed,
            [contRef](f32 wx, f32 wz) -> f32 {
                return contRef->sampleColumn(wx, wz, false).contProxy;
            });
    }
}

void TerrainGenerator::prewarmSpawnContinent(const SimulatedContinent::ProgressFn& progress) const {
    if (config_.flatLand || !continents_) {
        return;
    }
    (void)continents_->ensureSpawnContinent(progress);
}

RavineSample TerrainGenerator::sampleRavineAt(f32 wx, f32 wz) const {
    if (config_.flatLand) {
        return RavineSample{};
    }
    const ContinentColumnSample cs = continents_->sampleColumn(wx, wz, false);
    const f32 riverInf = std::max({
        (cs.water.hasWater || cs.water.isInlandLake) ? 1.0f : 0.0f,
        cs.water.bankBlend,
        cs.water.riparianFactor});
    return ravines_.sampleColumn(wx, wz, cs.macroGroundY, cs.contProxy, riverInf);
}

WaterForceSample TerrainGenerator::sampleWaterForce(f32 wx, f32 wz) const {
    if (config_.flatLand) {
        return WaterForceSample{};
    }
    const f32 gx = std::floor(wx);
    const f32 gz = std::floor(wz);
    const ContinentColumnSample cs = continents_->sampleColumn(gx, gz, true);
    WaterForceSample ws = cs.water;
    const f32 riverInf = std::max({
        (ws.hasWater || ws.isInlandLake) ? 1.0f : 0.0f,
        ws.bankBlend,
        ws.riparianFactor});
    const RavineSample rv = ravines_.sampleColumn(gx, gz, cs.macroGroundY, cs.contProxy, riverInf);

    f32 hC = cs.finalGroundY;
    if (rv.inRavine || rv.inSinkhole || rv.inSulfidePool) {
        hC = rv.hasNaturalBridge ? std::min(hC, rv.bridgeTopY) : std::min(hC, rv.floorY);
    }

    if (rv.hasPoolWater && (!ws.hasWater || rv.poolType == WaterPoolType::SulfideAcid || rv.inSinkhole)) {
        ws.hasWater = true;
        ws.waterSurfaceY = rv.poolWaterY;
        ws.carvedBedY = rv.floorY;
        ws.bankBlend = 1.0f;
        ws.depth = std::max(0.35f, rv.poolWaterY - hC);
        ws.poolType = rv.poolType;
        ws.foam = (rv.poolType == WaterPoolType::SulfideAcid) ? (0.28f + 0.34f * rv.acidIntensity01) : 0.14f;
        ws.flowVelocity = glm::vec3{0.05f, 0.0f, 0.04f};
    } else if (ws.hasWater && cs.coastSignedM < 0.0f && !ws.isRiver && !ws.isInlandLake && !ws.isPerchedLake) {
        ws.poolType = WaterPoolType::SaltWater;
    }

    // Match generateColumn's exact physical voxel-water clearance invariant so dry shoreline /
    // SulfideAcid rim blocks never falsely claim `hasWater = true` (which previously blocked DynamicWaterSystem!).
    if (ws.hasWater) {
        const f32 floorH = std::floor(hC);
        const f32 frac = hC - floorH;
        i32 sy = static_cast<i32>(floorH);
        u8 topIsSlab = 0U;
        if (frac < 0.10f) {
            sy -= 1;
        } else if (frac <= 0.55f) {
            topIsSlab = 1U;
        }
        const u8 finalSlab = (rv.inRavine || rv.inSinkhole) ? 0U : topIsSlab;
        const f32 voxelTopY = static_cast<f32>(sy) + ((finalSlab != 0U) ? 0.5f : 1.0f);
        const f32 actualClearance = ws.waterSurfaceY - voxelTopY;
        if (actualClearance <= 0.12f) {
            ws.hasWater = false;
            ws.depth = 0.0f;
            ws.foam = 0.0f;
        } else {
            ws.depth = actualClearance;
        }
    }
    return ws;
}

BiomeId TerrainGenerator::sampleBiomeAt(f32 wx, f32 wz) const {
    if (config_.flatLand) {
        return BiomeId::Meadow;
    }
    return continents_->sampleColumn(wx, wz, false).primaryBiome;
}

i32 TerrainGenerator::sampleSurfaceHeight(i32 wx, i32 wz) const noexcept {
    if (config_.flatLand) {
        return 0;
    }
    return static_cast<i32>(std::lround(
        continents_->sampleColumn(static_cast<f32>(wx), static_cast<f32>(wz), true).finalGroundY));
}

ScenicSpawn TerrainGenerator::findScenicSpawn() const {
    if (config_.flatLand) {
        return ScenicSpawn{glm::vec3{8.5f, 4.0f, 8.5f}, -45.0f, -12.0f};
    }
    const auto cont = continents_->ensureSpawnContinent();
    const glm::vec2 focus = cont ? cont->focusWorldXZ() : glm::vec2{0.0f, 0.0f};

    ScenicSpawn best{};
    f32 bestScore = -1e9f;

    auto evalCandidate = [&](f32 wx, f32 wz) {
        const ContinentColumnSample cs = continents_->sampleColumn(wx, wz, false);
        if (cs.water.hasWater || cs.coastSignedM < 12.0f ||
            cs.finalGroundY < 2.0f || cs.finalGroundY > 56.0f) {
            return;
        }
        if (cs.primaryBiome == BiomeId::Ocean || cs.primaryBiome == BiomeId::DeepOcean ||
            cs.primaryBiome == BiomeId::SnowPeaks) {
            return;
        }
        const f32 riverInf = std::max(cs.water.bankBlend, cs.water.riparianFactor);
        const RavineSample rv = ravines_.sampleColumn(wx, wz, cs.macroGroundY, cs.contProxy, riverInf);
        if (rv.inRavine || rv.inSinkhole || rv.inSulfidePool || rv.inSulfideRim) {
            return;
        }
        const f32 hX = continents_->sampleFastMacroHeight(wx + 4.0f, wz);
        const f32 hZ = continents_->sampleFastMacroHeight(wx, wz + 4.0f);
        const f32 slope = std::hypot(hX - cs.macroGroundY, hZ - cs.macroGroundY) * 0.25f;
        if (slope > 0.36f) {
            return;
        }

        // Look in 12 compass directions for towering eroded mountains AND nearby rivers/lakes/coast!
        f32 bestPeakElev = -100.0f;
        f32 bestPeakYaw = -45.0f;
        bool waterNearby = false;
        bool closeWaterNearby = false;
        bool lakeOrRiverNearby = false;
        constexpr f32 kTwoPi = 6.28318530717958647692f;
        for (i32 dir = 0; dir < 12; ++dir) {
            const f32 ang = static_cast<f32>(dir) * (kTwoPi / 12.0f);
            const f32 dx = std::cos(ang);
            const f32 dz = std::sin(ang);
            for (const f32 wr : {24.0f, 48.0f, 72.0f, 110.0f, 180.0f}) {
                const ContinentColumnSample tw = continents_->sampleColumn(wx + dx * wr, wz + dz * wr, false);
                if (tw.water.hasWater) {
                    waterNearby = true;
                    if (wr <= 74.0f) {
                        closeWaterNearby = true;
                    }
                    if (tw.water.isInlandLake || tw.water.isRiver) {
                        lakeOrRiverNearby = true;
                    }
                }
            }
            for (const f32 mr : {250.0f, 550.0f, 950.0f, 1450.0f}) {
                const f32 mh = continents_->sampleFastMacroHeight(wx + dx * mr, wz + dz * mr);
                if (mh > bestPeakElev) {
                    bestPeakElev = mh;
                    bestPeakYaw = std::atan2(dz, dx) * (180.0f / 3.14159265f);
                }
            }
        }

        const f32 distFromFocus = std::hypot(wx - focus.x, wz - focus.y);
        const f32 flatBonus = (1.0f - slope) * 28.0f;
        const f32 waterBonus = (lakeOrRiverNearby ? 110.0f : (waterNearby ? 60.0f : 0.0f)) + (closeWaterNearby ? 260.0f : 0.0f);
        const f32 peakBonus = std::clamp(bestPeakElev - cs.finalGroundY, 0.0f, 380.0f) * 0.95f;
        f32 biomeBonus = 0.0f;
        if (cs.primaryBiome == BiomeId::Meadow || cs.primaryBiome == BiomeId::FlowerValley) {
            biomeBonus = 220.0f;
        } else if (cs.primaryBiome == BiomeId::TemperateForest || cs.primaryBiome == BiomeId::AutumnForest) {
            biomeBonus = 110.0f;
        }
        const f32 warmMeadowBonus = (cs.temp01 >= 0.42f ? 60.0f : 0.0f) + (1.0f - cs.forest01) * 55.0f;
        const f32 score = peakBonus + waterBonus + flatBonus + biomeBonus + warmMeadowBonus - distFromFocus * 0.012f;

        if (score > bestScore) {
            bestScore = score;
            best.cameraPos = glm::vec3{wx + 0.5f, cs.finalGroundY + 26.0f, wz + 0.5f};
            best.yawDeg = bestPeakYaw;
            best.pitchDeg = -10.0f;
        }
    };

    // 1. Fine scenic scan near the continent's pre-computed valley-overlooking-peak focus
    for (i32 gz = -6; gz <= 6; ++gz) {
        for (i32 gx = -6; gx <= 6; ++gx) {
            evalCandidate(focus.x + static_cast<f32>(gx * 64), focus.y + static_cast<f32>(gz * 64));
        }
    }
    // 2. Broad continent-wide scenic scan (surveys the colossal ~24km interior of the spawn supercontinent!)
    for (i32 gz = -12; gz <= 12; ++gz) {
        for (i32 gx = -12; gx <= 12; ++gx) {
            evalCandidate(static_cast<f32>(gx * 640 + 8), static_cast<f32>(gz * 640 + 8));
        }
    }

    if (bestScore < 0.0f) {
        const f32 fx = focus.x;
        const f32 fz = focus.y;
        const i32 sy = std::max(2, sampleSurfaceHeight(static_cast<i32>(fx), static_cast<i32>(fz)));
        best.cameraPos = glm::vec3{fx + 0.5f, static_cast<f32>(sy + 26), fz + 0.5f};
        best.yawDeg = -45.0f;
        best.pitchDeg = -14.0f;
    }
    return best;
}

void TerrainGenerator::sampleLodGrid(
    i32 originWx,
    i32 originWz,
    i32 stepBlocks,
    i32 gridCount,
    std::vector<LodSample>& outSamples) const {
    outSamples.resize(static_cast<std::size_t>(gridCount) * static_cast<std::size_t>(gridCount));

    const f32 gradStep = static_cast<f32>(std::max(1, stepBlocks));
    for (i32 gz = 0; gz < gridCount; ++gz) {
        for (i32 gx = 0; gx < gridCount; ++gx) {
            const f32 wx = static_cast<f32>(originWx + gx * stepBlocks);
            const f32 wz = static_cast<f32>(originWz + gz * stepBlocks);
            const ContinentColumnSample cs = continents_->sampleColumn(wx, wz, false);
            const f32 hX = continents_->sampleFastMacroHeight(wx + gradStep, wz);
            const f32 hZ = continents_->sampleFastMacroHeight(wx, wz + gradStep);

            WaterForceSample ws = cs.water;
            const f32 riverInf = std::max({
                (ws.hasWater || ws.isInlandLake) ? 1.0f : 0.0f,
                ws.bankBlend,
                ws.riparianFactor});
            const RavineSample rv = ravines_.sampleColumn(wx, wz, cs.macroGroundY, cs.contProxy, riverInf);

            f32 effH = cs.finalGroundY;
            if (rv.inRavine || rv.inSinkhole || rv.inSulfidePool) {
                if (rv.hasNaturalBridge) {
                    effH = std::min(effH, rv.bridgeTopY);
                } else {
                    effH = std::min(effH, rv.floorY);
                }
            }
            if (rv.hasPoolWater && (!ws.hasWater || rv.poolType == WaterPoolType::SulfideAcid || rv.inSinkhole)) {
                ws.hasWater = true;
                ws.waterSurfaceY = rv.poolWaterY;
                ws.depth = std::max(0.35f, rv.poolWaterY - effH);
                ws.poolType = rv.poolType;
                ws.foam = (rv.poolType == WaterPoolType::SulfideAcid) ? (0.25f + 0.30f * rv.acidIntensity01) : 0.12f;
            } else if (ws.hasWater && cs.coastSignedM < 0.0f && !ws.isRiver && !ws.isInlandLake && !ws.isPerchedLake) {
                ws.poolType = WaterPoolType::SaltWater;
            }

            const i32 sy = static_cast<i32>(std::lround(ws.hasWater ? std::max(effH, ws.waterSurfaceY - 0.5f) : effH));
            const f32 dx = (hX - cs.macroGroundY) / gradStep;
            const f32 dz = (hZ - cs.macroGroundY) / gradStep;
            const f32 slope = std::hypot(dx, dz) + ((rv.inRavine || rv.inSinkhole) ? rv.wallFactor01 * 1.4f : 0.0f);
            const BiomeId biome = cs.primaryBiome;

            const bool steepCliff = (slope > 0.92f) || (ws.gorgeWallFactor > 0.35f);
            const bool isDryArid = (biome == BiomeId::Desert || biome == BiomeId::RedDesert ||
                                    biome == BiomeId::Badlands || biome == BiomeId::SaltFlats ||
                                    biome == BiomeId::VolcanicWasteland || biome == BiomeId::GeothermalSprings ||
                                    biome == BiomeId::GlacierIceSheet);

            LodSample s{};
            s.surfaceY = sy;
            s.forestDensity = (rv.inSulfideRim || rv.inRavine || rv.inSinkhole) ? 0.0f : cs.forest01;
            s.temperature = cs.temp01;
            s.biome = biome;
            s.waterPoolType = ws.poolType;
            s.isWater = ws.hasWater ? 1U : 0U;
            s.waterSurfaceY = ws.waterSurfaceY;
            s.waterDepth = ws.depth;
            s.waterFoam = ws.foam;
            s.canGrowTree = (!ws.hasWater && !steepCliff && !isDryArid && !rv.inSulfideRim &&
                             !rv.inRavine && !rv.inSinkhole &&
                             biome != BiomeId::SnowPeaks && biome != BiomeId::Ocean &&
                             biome != BiomeId::DeepOcean && biome != BiomeId::CoralReef &&
                             biome != BiomeId::FrozenOcean && biome != BiomeId::Beach &&
                             biome != BiomeId::Lake &&
                             sy > config_.seaLevelY) ? 1U : 0U;

            const glm::vec3 grassCol = SurfaceColumn::computeContinuousGrassTint(
                cs.temp01, cs.moist01, cs.weirdness, cs.forest01, effH);

            auto resolveBiomeLodColor = [&](BiomeId b) -> std::pair<glm::vec3, glm::vec3> {
                if (b == BiomeId::Beach) {
                    if (cs.temp01 < 0.32f) return {glm::vec3{0.50f, 0.50f, 0.49f}, glm::vec3{0.42f, 0.42f, 0.41f}};
                    if (cs.temp01 > 0.56f && cs.moist01 < 0.34f) return {glm::vec3{0.74f, 0.46f, 0.30f}, glm::vec3{0.62f, 0.38f, 0.24f}};
                    return {glm::vec3{0.82f, 0.76f, 0.58f}, glm::vec3{0.70f, 0.64f, 0.48f}};
                }
                if (b == BiomeId::Badlands || cs.canyonWeight > 0.45f) {
                    const i32 foldOff = static_cast<i32>(noise_->strataFold.GetNoise(wx, wz) * 14.0f);
                    const i32 band = (((sy + foldOff) % 14) + 14) % 14;
                    if (band < 4) return {glm::vec3{0.66f, 0.36f, 0.24f}, glm::vec3{0.58f, 0.30f, 0.20f}};
                    if (band < 8) return {glm::vec3{0.80f, 0.58f, 0.30f}, glm::vec3{0.68f, 0.48f, 0.24f}};
                    if (band < 11) return {glm::vec3{0.74f, 0.50f, 0.30f}, glm::vec3{0.64f, 0.42f, 0.24f}};
                    return {glm::vec3{0.56f, 0.28f, 0.20f}, glm::vec3{0.48f, 0.23f, 0.17f}};
                }
                if (b == BiomeId::SaltFlats) return {glm::vec3{0.91f, 0.90f, 0.87f}, glm::vec3{0.80f, 0.78f, 0.74f}};
                if (b == BiomeId::RedDesert) {
                    return {steepCliff ? glm::vec3{0.64f, 0.32f, 0.20f} : glm::vec3{0.76f, 0.38f, 0.24f}, glm::vec3{0.58f, 0.28f, 0.18f}};
                }
                if (b == BiomeId::DesertOasis) return {glm::vec3{0.26f, 0.56f, 0.24f}, glm::vec3{0.72f, 0.64f, 0.44f}};
                if (b == BiomeId::VolcanicWasteland) return {glm::vec3{0.20f, 0.19f, 0.21f}, glm::vec3{0.15f, 0.14f, 0.16f}};
                if (b == BiomeId::GeothermalSprings) return {glm::vec3{0.72f, 0.65f, 0.48f}, glm::vec3{0.58f, 0.49f, 0.36f}};
                if (b == BiomeId::GlacierIceSheet) return {glm::vec3{0.68f, 0.84f, 0.94f}, glm::vec3{0.48f, 0.68f, 0.82f}};
                if (b == BiomeId::PolarTundra) return {glm::vec3{0.62f, 0.66f, 0.64f}, glm::vec3{0.42f, 0.44f, 0.44f}};
                if (b == BiomeId::ChalkCliffs) return {steepCliff ? glm::vec3{0.88f, 0.87f, 0.82f} : grassCol * 0.78f, glm::vec3{0.84f, 0.83f, 0.78f}};
                if (b == BiomeId::KarstPeaks) return {steepCliff ? glm::vec3{0.58f, 0.58f, 0.54f} : glm::vec3{0.22f, 0.48f, 0.24f}, glm::vec3{0.48f, 0.48f, 0.45f}};
                if (b == BiomeId::MangroveSwamp) return {glm::vec3{0.24f, 0.28f, 0.20f}, glm::vec3{0.22f, 0.19f, 0.16f}};
                if (b == BiomeId::Desert) {
                    return {steepCliff ? glm::vec3{0.74f, 0.65f, 0.48f} : glm::vec3{0.80f, 0.73f, 0.54f},
                            steepCliff ? glm::vec3{0.64f, 0.56f, 0.40f} : glm::vec3{0.70f, 0.63f, 0.45f}};
                }
                if (b == BiomeId::RockyCoast) return {steepCliff ? glm::vec3{0.28f, 0.30f, 0.33f} : grassCol * 0.70f, glm::vec3{0.24f, 0.26f, 0.29f}};
                if (b == BiomeId::SnowPeaks) {
                    if (slope > 0.92f) {
                        return {(sy >= 155) ? glm::vec3{0.60f, 0.74f, 0.84f} : glm::vec3{0.46f, 0.44f, 0.43f}, glm::vec3{0.36f, 0.35f, 0.36f}};
                    }
                    return {glm::vec3{0.86f, 0.89f, 0.93f}, glm::vec3{0.52f, 0.52f, 0.54f}};
                }
                if (steepCliff) {
                    if (cs.karstWeight > 0.35f || b == BiomeId::Meadow ||
                        b == BiomeId::FlowerValley || b == BiomeId::TemperateForest) {
                        return {glm::vec3{0.62f, 0.61f, 0.57f}, glm::vec3{0.52f, 0.51f, 0.47f}};
                    }
                    if (b == BiomeId::HighlandMoor || b == BiomeId::AlpineTundra) {
                        return {glm::vec3{0.56f, 0.51f, 0.48f}, glm::vec3{0.46f, 0.42f, 0.40f}};
                    }
                    if (b == BiomeId::RedwoodForest || b == BiomeId::Taiga) {
                        return {glm::vec3{0.34f, 0.40f, 0.32f}, glm::vec3{0.30f, 0.34f, 0.29f}};
                    }
                    return {glm::vec3{0.44f, 0.42f, 0.40f}, glm::vec3{0.36f, 0.34f, 0.33f}};
                }
                if (b == BiomeId::HighlandMoor) return {glm::vec3{0.42f, 0.43f, 0.29f}, glm::vec3{0.44f, 0.38f, 0.33f}};
                if (b == BiomeId::Swamp) {
                    return {(sy <= config_.seaLevelY + 2) ? glm::vec3{0.26f, 0.24f, 0.21f} : grassCol * 0.72f, glm::vec3{0.25f, 0.22f, 0.19f}};
                }
                return {grassCol * 0.74f, glm::vec3{0.40f, 0.32f, 0.24f}};
            };

            if (ws.hasWater) {
                const glm::vec3 waterCol = SurfaceColumn::computeContinuousWaterTint(
                    cs.temp01, cs.moist01, cs.weirdness, ws.waterSurfaceY, ws.depth, biome, ws.poolType, rv.acidIntensity01);
                const glm::vec3 foamCol = (ws.poolType == WaterPoolType::SulfideAcid)
                    ? glm::vec3{0.84f, 0.88f, 0.42f}
                    : glm::vec3{0.82f, 0.85f, 0.86f};
                s.topColor = waterCol + (foamCol - waterCol) * (ws.foam * 0.72f);
                s.sideColor = ws.isWaterfall ? glm::vec3{0.78f, 0.82f, 0.84f} : waterCol * 0.85f;
            } else if (rv.inSulfideRim) {
                if (rv.acidRimFactor01 > 0.65f) {
                    s.topColor = glm::vec3{0.76f, 0.72f, 0.24f};
                    s.sideColor = glm::vec3{0.62f, 0.56f, 0.20f};
                } else if (rv.acidRimFactor01 > 0.30f) {
                    s.topColor = glm::vec3{0.78f, 0.68f, 0.50f};
                    s.sideColor = glm::vec3{0.64f, 0.52f, 0.36f};
                } else {
                    s.topColor = glm::vec3{0.22f, 0.21f, 0.22f};
                    s.sideColor = glm::vec3{0.18f, 0.17f, 0.18f};
                }
            } else if (rv.inSinkhole || (cs.chalkWeight > 0.35f && steepCliff)) {
                s.topColor = glm::vec3{0.84f, 0.83f, 0.78f}; // White Chalk cliffs / cenotes
                s.sideColor = glm::vec3{0.74f, 0.73f, 0.68f};
            } else if (rv.inRavine || ws.gorgeWallFactor > 0.35f) {
                s.topColor = glm::vec3{0.34f, 0.36f, 0.40f};
                s.sideColor = glm::vec3{0.28f, 0.29f, 0.32f};
            } else if (ws.pointBarFactor > 0.40f) {
                s.topColor = glm::vec3{0.70f, 0.66f, 0.54f};
                s.sideColor = glm::vec3{0.58f, 0.54f, 0.44f};
            } else {
                // Soft Ecotone Color Blending between Primary & Secondary Biomes (ZERO knife-edge LOD/Map seams!)
                auto [tCol, sCol] = resolveBiomeLodColor(biome);
                if (cs.ecotoneBlend01 > 0.01f && cs.secondaryBiome != biome) {
                    const auto [tCol2, sCol2] = resolveBiomeLodColor(cs.secondaryBiome);
                    tCol = tCol + (tCol2 - tCol) * cs.ecotoneBlend01;
                    sCol = sCol + (sCol2 - sCol) * cs.ecotoneBlend01;
                }
                // Smooth ash-fall & scorched basalt transition wrapping volcanic flanks organically into neighboring land
                const f32 ashMix = smoothstepF(0.10f, 0.78f, cs.scorchFactor01) * 0.65f;
                if (ashMix > 0.005f && biome != BiomeId::VolcanicWasteland && biome != BiomeId::GeothermalSprings) {
                    tCol = tCol + (glm::vec3{0.23f, 0.22f, 0.23f} - tCol) * ashMix;
                    sCol = sCol + (glm::vec3{0.18f, 0.17f, 0.19f} - sCol) * ashMix;
                }
                // Softly suppress distant LOD trees across scorched volcanic aprons too!
                if (cs.scorchFactor01 > 0.42f) {
                    s.canGrowTree = 0U;
                }
                s.topColor = tCol;
                s.sideColor = sCol;
            }
            outSamples[static_cast<std::size_t>(gx + gz * gridCount)] = s;
        }
    }
}

SurfaceColumn TerrainGenerator::generateSurfaceColumn(ColumnCoord coord) const {
    SurfaceColumn col{};
    col.coord = coord;
    if (config_.flatLand) {
        col.minSurfaceY = 0;
        col.maxSurfaceY = 0;
        col.maxSlope = 0.0f;
        col.hasOverhangZone = 0U;
        col.hasRavineZone = 0U;
        col.surfaceY.fill(0);
        col.surfaceFloatY.fill(0.0f);
        col.macroHeight.fill(0.0f);
        col.surfaceIsSlab.fill(0U);
        col.slope.fill(0.0f);
        col.curvature.fill(0.0f);
        col.aspectZ.fill(0.0f);
        col.temperature.fill(0.55f);
        col.moisture.fill(0.52f);
        col.weirdness.fill(0.0f);
        col.forestDensity.fill(0.0f);
        col.biome.fill(BiomeId::Meadow);
        col.secondaryBiome.fill(BiomeId::Meadow);
        col.ecotoneBlend.fill(0.0f);
        col.scorchFactor.fill(0.0f);
        col.surfaceBlock.fill(BlockId::Grass);
        col.hasWater.fill(0U);
        col.isRiverBed.fill(0U);
        col.isRiverBrook.fill(0U);
        col.isPlungePool.fill(0U);
        col.isSulfideRim.fill(0U);
        col.waterPoolType.fill(WaterPoolType::FreshWater);
        col.acidIntensity.fill(0.0f);
        col.pointBarFactor.fill(0.0f);
        col.gorgeWallFactor.fill(0.0f);
        col.waterSurfaceY.fill(-100.0f);
        col.waterDepth.fill(0.0f);
        col.waterFoam.fill(0.0f);
        col.waterFlowXZ.fill(glm::vec2{0.0f});
        col.oceanSurfaceY = static_cast<f32>(config_.seaLevelY) + 0.35f;
        col.paddedHasWater.fill(0U);
        col.paddedWaterY.fill(-100.0f);
        col.paddedWaterDepth.fill(0.0f);
        col.paddedPoolType.fill(WaterPoolType::FreshWater);
        col.paddedMacroHeight.fill(0.0f);
        col.paddedTerrainTopY.fill(1.0f);
        return col;
    }

    col.oceanSurfaceY = static_cast<f32>(config_.seaLevelY) + 0.35f;
    col.minSurfaceY = std::numeric_limits<i32>::max();
    col.maxSurfaceY = std::numeric_limits<i32>::min();
    col.maxSlope = 0.0f;
    col.hasOverhangZone = 0U;
    col.hasRavineZone = 0U;

    const i32 baseX = coord.x * kChunkSize;
    const i32 baseZ = coord.z * kChunkSize;

    // Pre-sample 18x18 padded ContinentColumnSample ONCE (with cached 8m gully detail!)
    constexpr i32 kPad = kChunkSize + 2;
    std::array<ContinentColumnSample, static_cast<std::size_t>(kPad * kPad)> padSamples{};
    std::array<f32, static_cast<std::size_t>(kPad * kPad)> padFinalH{};

    for (i32 lz = -1; lz <= kChunkSize; ++lz) {
        for (i32 lx = -1; lx <= kChunkSize; ++lx) {
            const f32 wx = static_cast<f32>(baseX + lx);
            const f32 wz = static_cast<f32>(baseZ + lz);
            const std::size_t pIdx = static_cast<std::size_t>((lx + 1) + (lz + 1) * kPad);
            padSamples[pIdx] = continents_->sampleColumn(wx, wz, true);
            padFinalH[pIdx] = padSamples[pIdx].finalGroundY;
        }
    }

    auto hPad = [&](i32 lx, i32 lz) noexcept -> f32 {
        return padFinalH[static_cast<std::size_t>((lx + 1) + (lz + 1) * kPad)];
    };

    for (i32 lz = 0; lz < kChunkSize; ++lz) {
        for (i32 lx = 0; lx < kChunkSize; ++lx) {
            const std::size_t idx = SurfaceColumn::indexOf(lx, lz);
            const std::size_t pIdx = SurfaceColumn::paddedIndexOf(lx, lz);
            const f32 wx = static_cast<f32>(baseX + lx);
            const f32 wz = static_cast<f32>(baseZ + lz);
            const ContinentColumnSample& cs = padSamples[pIdx];
            const f32 rawHC = cs.macroGroundY;
            const f32 hPX = hPad(lx + 1, lz);
            const f32 hMX = hPad(lx - 1, lz);
            const f32 hPZ = hPad(lx, lz + 1);
            const f32 hMZ = hPad(lx, lz - 1);

            WaterForceSample ws = cs.water;
            const f32 riverInf = std::max({
                (ws.hasWater || ws.isInlandLake) ? 1.0f : 0.0f,
                ws.bankBlend,
                ws.riparianFactor});
            const RavineSample rv = ravines_.sampleColumn(wx, wz, rawHC, cs.contProxy, riverInf);

            f32 hC = cs.finalGroundY;
            if (rv.inRavine || rv.inSinkhole || rv.inSulfidePool || rv.inSulfideRim) {
                col.hasRavineZone = 1U;
            }
            if (rv.inRavine || rv.inSinkhole || rv.inSulfidePool) {
                if (rv.hasNaturalBridge) {
                    hC = std::min(hC, rv.bridgeTopY);
                } else {
                    hC = std::min(hC, rv.floorY);
                }
            }

            if (rv.hasPoolWater && (!ws.hasWater || rv.poolType == WaterPoolType::SulfideAcid || rv.inSinkhole)) {
                ws.hasWater = true;
                ws.waterSurfaceY = rv.poolWaterY;
                ws.depth = std::max(0.35f, rv.poolWaterY - hC);
                ws.poolType = rv.poolType;
                ws.foam = (rv.poolType == WaterPoolType::SulfideAcid)
                    ? (0.28f + 0.34f * rv.acidIntensity01)
                    : 0.14f;
                ws.flowVelocity = glm::vec3{0.06f, 0.0f, 0.04f};
            } else if (ws.hasWater && cs.coastSignedM < 0.0f && !ws.isRiver && !ws.isInlandLake && !ws.isPerchedLake) {
                ws.poolType = WaterPoolType::SaltWater;
            } else if (ws.hasWater && rv.inRavine && !rv.hasNaturalBridge && ws.waterSurfaceY > hC + 3.0f) {
                ws.depth = std::max(ws.depth, ws.waterSurfaceY - hC);
                ws.foam = std::max(ws.foam, 0.85f);
            }

            const f32 floorH = std::floor(hC);
            const f32 frac = hC - floorH;
            i32 sy = static_cast<i32>(floorH);
            u8 topIsSlab = 0U;
            if (frac < 0.10f) {
                sy -= 1;
            } else if (frac <= 0.55f) {
                topIsSlab = 1U;
            }
            const u8 finalSlab = (rv.inRavine || rv.inSinkhole) ? 0U : topIsSlab;
            const f32 voxelTopY = static_cast<f32>(sy) + ((finalSlab != 0U) ? 0.5f : 1.0f);
            // Physical voxel-water invariant: a wet cell's solid bed MUST sit strictly below waterSurfaceY!
            // Prevents slab rounding (e.g. hC=0.20 -> slab top 0.50 > sea 0.35) from flagging dry sand as submerged.
            if (ws.hasWater) {
                const f32 actualClearance = ws.waterSurfaceY - voxelTopY;
                if (actualClearance <= 0.12f) {
                    ws.hasWater = false;
                    ws.depth = 0.0f;
                    ws.foam = 0.0f;
                } else {
                    ws.depth = actualClearance;
                }
            }

            const f32 dx = (hPX - hMX) * 0.5f;
            const f32 dz = (hPZ - hMZ) * 0.5f;
            const f32 slope = std::hypot(dx, dz) + ((rv.inRavine || rv.inSinkhole) ? rv.wallFactor01 * 1.45f : 0.0f);
            const f32 curvature = hC - 0.25f * (hPX + hMX + hPZ + hMZ);
            const f32 aspectZ = (slope > 0.05f) ? (-dz / std::sqrt(dx * dx + dz * dz + 1.0f)) : 0.0f;

            BiomeId biome = cs.primaryBiome;
            if (!ws.hasWater && (biome == BiomeId::Ocean || biome == BiomeId::DeepOcean ||
                                 biome == BiomeId::CoralReef || biome == BiomeId::FrozenOcean)) {
                biome = (cs.temp01 < 0.32f && slope > 0.72f) ? BiomeId::RockyCoast : BiomeId::Beach;
            }
            col.surfaceY[idx] = sy;
            col.surfaceFloatY[idx] = hC;
            col.macroHeight[idx] = rawHC;
            col.surfaceIsSlab[idx] = finalSlab;
            col.slope[idx] = slope;
            col.curvature[idx] = curvature;
            col.aspectZ[idx] = aspectZ;
            col.temperature[idx] = cs.temp01;
            col.moisture[idx] = cs.moist01;
            col.weirdness[idx] = cs.weirdness;
            col.forestDensity[idx] = (rv.inSulfideRim || rv.inSulfidePool || rv.inRavine || rv.inSinkhole)
                ? 0.0f
                : cs.forest01;
            col.biome[idx] = biome;
            col.secondaryBiome[idx] = cs.secondaryBiome;
            col.ecotoneBlend[idx] = cs.ecotoneBlend01;
            col.scorchFactor[idx] = cs.scorchFactor01;
            col.hasWater[idx] = ws.hasWater ? 1U : 0U;
            col.isRiverBed[idx] = (ws.isRiver || ws.bankBlend > 0.45f) ? 1U : 0U;
            col.isRiverBrook[idx] = ws.isStream ? 1U : 0U;
            col.isPlungePool[idx] = ws.isPlungePool ? 1U : 0U;
            col.isSulfideRim[idx] = (rv.inSulfideRim || rv.inSulfidePool) ? 1U : 0U;
            col.waterPoolType[idx] = ws.poolType;
            col.acidIntensity[idx] = rv.acidIntensity01;
            col.pointBarFactor[idx] = ws.pointBarFactor;
            col.gorgeWallFactor[idx] = ws.gorgeWallFactor;
            col.waterSurfaceY[idx] = ws.waterSurfaceY;
            col.waterDepth[idx] = ws.depth;
            col.waterFoam[idx] = ws.foam;
            col.waterFlowXZ[idx] = glm::vec2{ws.flowVelocity.x, ws.flowVelocity.z};

            const i32 wxI = baseX + lx;
            const i32 wzI = baseZ + lz;
            const u32 pHash = static_cast<u32>((wxI * 73856093) ^ (wzI * 19349663)) % 100U;
            const bool isRiverB = (col.isRiverBed[idx] != 0U);
            const bool isSteep = (slope > 0.92f) || (ws.gorgeWallFactor > 0.35f);
            const f32 bJit = noise_->detail.GetNoise(wx * 2.2f, wz * 2.2f);
            // Coherent organic multi-scale dither across the 70-120m ecotone zone (matches generateChunk 1:1!)
            const f32 ecotoneDither = std::clamp(
                0.5f + 0.38f * noise_->detail.GetNoise(wx * 0.65f + 3.1f, wz * 0.65f - 7.7f)
                     + 0.16f * (static_cast<f32>(pHash) / 100.0f - 0.5f),
                0.02f, 0.98f);
            const BiomeId matBiome = (!ws.hasWater && cs.ecotoneBlend01 > 0.02f &&
                                      cs.secondaryBiome != biome && ecotoneDither < cs.ecotoneBlend01)
                ? cs.secondaryBiome
                : biome;
            const f32 ashFallProb = smoothstepF(0.18f, 0.72f, cs.scorchFactor01) * 0.78f;
            BlockId topId = BlockId::Grass;
            if (rv.inSulfideRim || rv.inSulfidePool || ws.poolType == WaterPoolType::SulfideAcid) {
                topId = (ws.poolType == WaterPoolType::SulfideAcid || rv.acidRimFactor01 > 0.68f)
                    ? ((pHash < 68U) ? BlockId::SulfurCrust : BlockId::Travertine)
                    : ((rv.acidRimFactor01 > 0.30f) ? BlockId::Travertine : BlockId::BasaltScoria);
            } else if (rv.inSinkhole || (cs.chalkWeight > 0.40f && isSteep)) {
                topId = ws.hasWater ? BlockId::WetMossyCobble : BlockId::Chalk;
            } else if (cs.volcanicWeight > 0.42f && isSteep) {
                topId = (pHash < 55U) ? BlockId::BasaltScoria : BlockId::Basalt;
            } else if (rv.inRavine || ws.gorgeWallFactor > 0.35f) {
                topId = ws.hasWater ? BlockId::WetMossyCobble : BlockId::Slate;
            } else if (ws.hasWater) {
                if (biome == BiomeId::DeepOcean) topId = BlockId::Basalt;
                else if (biome == BiomeId::CoralReef) topId = BlockId::Sand;
                else if (biome == BiomeId::FrozenOcean) topId = (pHash < 55U) ? BlockId::Gravel : BlockId::Slate;
                else if (biome == BiomeId::MangroveSwamp || biome == BiomeId::Swamp) topId = BlockId::Mud;
                else if (biome == BiomeId::GeothermalSprings) topId = BlockId::Travertine;
                else if (ws.isPlungePool) topId = BlockId::WetMossyCobble;
                else if (ws.isStream) topId = BlockId::RiverPebbles;
                else if (ws.pointBarFactor > 0.35f) topId = (pHash < 58U) ? BlockId::RiverPebbles : BlockId::Sand;
                else if (biome == BiomeId::Desert || biome == BiomeId::DesertOasis) topId = BlockId::Sand;
                else if (biome == BiomeId::RedDesert) topId = BlockId::RedSand;
                else if (slope > 0.70f) topId = BlockId::RiverPebbles;
                else if (biome == BiomeId::Ocean) topId = (ws.depth < 12.0f) ? BlockId::Sand : BlockId::Gravel;
                else if (biome == BiomeId::Lake || isRiverB) topId = (pHash < 42U) ? BlockId::RiverPebbles : ((pHash < 74U) ? BlockId::AlluvialSilt : BlockId::Clay);
                else topId = BlockId::RiverPebbles;
            } else if (matBiome == BiomeId::SaltFlats) {
                topId = BlockId::SaltCrust;
            } else if (matBiome == BiomeId::VolcanicWasteland) {
                topId = isSteep ? BlockId::Basalt : ((pHash < 58U) ? BlockId::VolcanicAsh : BlockId::BasaltScoria);
            } else if (matBiome == BiomeId::GeothermalSprings) {
                topId = (pHash < 68U) ? BlockId::Travertine : ((pHash < 86U) ? BlockId::SulfurCrust : BlockId::BasaltScoria);
            } else if (ashFallProb > 0.04f && ecotoneDither < ashFallProb) {
                topId = (pHash < 52U) ? BlockId::VolcanicAsh : ((pHash < 82U) ? BlockId::BasaltScoria : BlockId::DryDirt);
            } else if (matBiome == BiomeId::GlacierIceSheet) {
                topId = (slope > 0.58f || pHash < 54U) ? BlockId::PackedGlacierIce : ((pHash < 78U) ? BlockId::Ice : BlockId::Snow);
            } else if (matBiome == BiomeId::PolarTundra) {
                topId = (pHash < 42U) ? BlockId::Snow : ((pHash < 74U) ? BlockId::HeatherGrass : BlockId::Gravel);
            } else if (matBiome == BiomeId::RedDesert) {
                topId = isSteep ? BlockId::RedSandstone : BlockId::RedSand;
            } else if (matBiome == BiomeId::DesertOasis) {
                topId = (pHash < 76U) ? BlockId::Grass : BlockId::Sand;
            } else if (matBiome == BiomeId::ChalkCliffs) {
                topId = (isSteep || slope > 0.55f) ? BlockId::Chalk : BlockId::Grass;
            } else if (matBiome == BiomeId::KarstPeaks) {
                topId = (isSteep || slope > 0.72f) ? BlockId::Limestone : BlockId::Grass;
            } else if (matBiome == BiomeId::MangroveSwamp) {
                topId = (pHash < 68U) ? BlockId::Mud : BlockId::Clay;
            } else if (matBiome == BiomeId::Beach) {
                topId = (cs.temp01 < 0.32f) ? BlockId::RiverPebbles : BlockId::Sand;
            } else if (matBiome == BiomeId::Badlands || cs.canyonWeight > 0.45f) {
                topId = BlockId::Terracotta;
            } else if (matBiome == BiomeId::Desert) {
                topId = isSteep ? BlockId::Sandstone : BlockId::Sand;
            } else if (matBiome == BiomeId::RockyCoast) {
                topId = (!isSteep && slope < 0.58f && sy > config_.seaLevelY + 6 && pHash >= 30U) ? BlockId::Grass : BlockId::Basalt;
            } else if (matBiome == BiomeId::SnowPeaks) {
                topId = (slope < (0.88f - curvature * 0.35f + bJit * 0.14f)) ? BlockId::Snow : BlockId::Slate;
            } else if (isSteep) {
                topId = (cs.karstWeight > 0.40f) ? BlockId::Limestone : BlockId::Slate;
            } else if (sy > 55 && slope > 0.60f && curvature < -0.08f) {
                topId = BlockId::Scree;
            } else if (isRiverB || ws.pointBarFactor > 0.25f) {
                if (ws.isPlungePool) topId = BlockId::WetMossyCobble;
                else if (ws.pointBarFactor > 0.35f) topId = (pHash < 54U) ? BlockId::RiverPebbles : BlockId::Sand;
                else if (ws.isStream || slope > 0.68f) topId = BlockId::RiverPebbles;
                else topId = (pHash < 58U) ? BlockId::AlluvialSilt : BlockId::RiverPebbles;
            } else if (cs.peatWeight > 0.45f && pHash < 55U) {
                topId = (pHash < 28U) ? BlockId::Mud : BlockId::Podzol;
            } else {
                topId = resolveOrganicSoilBlock(
                    *noise_, wx, wz, cs.temp01, cs.moist01, cs.weirdness, cs.forest01,
                    hC, slope, curvature, config_.seaLevelY, pHash);
            }
            col.surfaceBlock[idx] = topId;

            col.paddedHasWater[pIdx] = col.hasWater[idx];
            col.paddedWaterY[pIdx] = ws.waterSurfaceY;
            col.paddedWaterDepth[pIdx] = ws.hasWater ? ws.depth : 0.0f;
            col.paddedPoolType[pIdx] = ws.poolType;
            col.paddedMacroHeight[pIdx] = rawHC;
            col.paddedTerrainTopY[pIdx] = static_cast<f32>(sy) + ((col.surfaceIsSlab[idx] != 0U) ? 0.5f : 1.0f);

            col.minSurfaceY = std::min(col.minSurfaceY, sy);
            col.maxSurfaceY = std::max(col.maxSurfaceY, sy);
            col.maxSlope = std::max(col.maxSlope, slope);
            if (slope > 0.78f) {
                col.hasOverhangZone = 1U;
            }
        }
    }

    // Fill 1-cell padded border [-1..16] from pre-sampled padSamples for seamless chunk-boundary water & beach surf!
    for (i32 lz = -1; lz <= kChunkSize; ++lz) {
        for (i32 lx = -1; lx <= kChunkSize; ++lx) {
            if (lx >= 0 && lx < kChunkSize && lz >= 0 && lz < kChunkSize) {
                continue;
            }
            const std::size_t pIdx = SurfaceColumn::paddedIndexOf(lx, lz);
            const f32 wx = static_cast<f32>(baseX + lx);
            const f32 wz = static_cast<f32>(baseZ + lz);
            const ContinentColumnSample& bCs = padSamples[pIdx];
            WaterForceSample ws = bCs.water;
            const f32 riverInf = std::max({
                (ws.hasWater || ws.isInlandLake) ? 1.0f : 0.0f,
                ws.bankBlend,
                ws.riparianFactor});
            const RavineSample rv = ravines_.sampleColumn(wx, wz, bCs.macroGroundY, bCs.contProxy, riverInf);
            if (rv.hasPoolWater && (!ws.hasWater || rv.poolType == WaterPoolType::SulfideAcid || rv.inSinkhole)) {
                ws.hasWater = true;
                ws.waterSurfaceY = rv.poolWaterY;
                ws.depth = std::max(0.35f, rv.poolWaterY - rv.floorY);
                ws.poolType = rv.poolType;
            } else if (ws.hasWater && bCs.coastSignedM < 0.0f && !ws.isRiver && !ws.isInlandLake && !ws.isPerchedLake) {
                ws.poolType = WaterPoolType::SaltWater;
            }
            f32 bHC = bCs.finalGroundY;
            if (rv.inRavine || rv.inSinkhole || rv.inSulfidePool) {
                bHC = std::min(bHC, rv.hasNaturalBridge ? rv.bridgeTopY : rv.floorY);
            }
            const f32 bFloorH = std::floor(bHC);
            const f32 bFrac = bHC - bFloorH;
            i32 bSy = static_cast<i32>(bFloorH);
            bool bSlab = false;
            if (bFrac < 0.10f) {
                bSy -= 1;
            } else if (bFrac <= 0.55f && !rv.inRavine && !rv.inSinkhole) {
                bSlab = true;
            }
            const f32 bVoxelTopY = static_cast<f32>(bSy) + (bSlab ? 0.5f : 1.0f);
            if (ws.hasWater) {
                const f32 bClear = ws.waterSurfaceY - bVoxelTopY;
                if (bClear <= 0.12f) {
                    ws.hasWater = false;
                    ws.depth = 0.0f;
                } else {
                    ws.depth = bClear;
                }
            }
            col.paddedHasWater[pIdx] = ws.hasWater ? 1U : 0U;
            col.paddedWaterY[pIdx] = ws.waterSurfaceY;
            col.paddedWaterDepth[pIdx] = ws.hasWater ? ws.depth : 0.0f;
            col.paddedPoolType[pIdx] = ws.poolType;
            col.paddedMacroHeight[pIdx] = bCs.macroGroundY;
            col.paddedTerrainTopY[pIdx] = bVoxelTopY;
        }
    }

    return col;
}

std::shared_ptr<const Chunk> TerrainGenerator::generateCubicChunk(
    ChunkCoord coord,
    const SurfaceColumn& column) const {
    const i32 baseY = coord.y * kChunkSize;
    if (config_.flatLand) {
        if (baseY > 0 || baseY + kChunkSize <= -16) {
            return nullptr;
        }
        auto chunk = std::make_shared<Chunk>();
        const i32 maxLy = std::min(kChunkSize - 1, -baseY);
        for (i32 ly = 0; ly <= maxLy; ++ly) {
            const i32 wy = baseY + ly;
            BlockId id = BlockId::Stone;
            if (wy == 0) {
                id = BlockId::Grass;
            } else if (wy >= -3) {
                id = BlockId::Dirt;
            } else if (wy >= -6) {
                id = BlockId::Subsoil;
            }
            for (i32 lz = 0; lz < kChunkSize; ++lz) {
                for (i32 lx = 0; lx < kChunkSize; ++lx) {
                    chunk->set(lx, ly, lz, id);
                }
            }
        }
        chunk->recomputeSolidCount();
        return chunk->isAllAir() ? nullptr : chunk;
    }

    // Allow up to +6m headroom above maxSurfaceY for surface boulders, fallen logs & bounded 3D overhangs
    if (baseY > column.maxSurfaceY + 6) {
        return nullptr;
    }

    auto chunk = std::make_shared<Chunk>();
    const i32 baseX = coord.x * kChunkSize;
    const i32 baseZ = coord.z * kChunkSize;

    // Fast chunk-level cave region check: skips cave evaluation on solid rock regions!
    const f32 chunkRegSample = noise_->caveRegion.GetNoise(
        static_cast<f32>(baseX + 8),
        static_cast<f32>(baseY + 8) * 0.7f,
        static_cast<f32>(baseZ + 8));
    const bool mayHaveCaves = (chunkRegSample > 0.20f);
    const bool checkOverhangs = (column.hasOverhangZone != 0U);
    const std::vector<SurfaceOreDeposit> surfaceDeposits =
        (baseY <= column.maxSurfaceY && baseY + kChunkSize >= column.minSurfaceY - 12)
            ? querySurfaceOreDeposits(
                  config_.seed, baseX, baseX + kChunkSize - 1, baseZ, baseZ + kChunkSize - 1)
            : std::vector<SurfaceOreDeposit>{};

    for (i32 lz = 0; lz < kChunkSize; ++lz) {
        for (i32 lx = 0; lx < kChunkSize; ++lx) {
            const std::size_t cIdx = SurfaceColumn::indexOf(lx, lz);
            const i32 surfY = column.surfaceY[cIdx];
            const f32 surfF = column.surfaceFloatY[cIdx];
            const bool topSlab = (column.surfaceIsSlab[cIdx] != 0U);
            const f32 slope = column.slope[cIdx];
            const f32 curv = column.curvature[cIdx];
            const f32 fDens = column.forestDensity[cIdx];
            const BiomeId primaryBiomeCol = column.biome[cIdx];
            const BiomeId secBiomeCol = column.secondaryBiome[cIdx];
            const f32 ecotoneBlendCol = column.ecotoneBlend[cIdx];
            const f32 scorchCol = column.scorchFactor[cIdx];

            const bool submerged = (column.hasWater[cIdx] != 0U);
            const bool riverBed = (column.isRiverBed[cIdx] != 0U);
            const bool riverBrook = (column.isRiverBrook[cIdx] != 0U);
            const bool plungePool = (column.isPlungePool[cIdx] != 0U);
            const bool sulfideRimCell = (column.isSulfideRim[cIdx] != 0U);
            const WaterPoolType poolType = column.waterPoolType[cIdx];
            const f32 pointBar = column.pointBarFactor[cIdx];
            const f32 gorgeWall = column.gorgeWallFactor[cIdx];
            const f32 macroH = column.macroHeight[cIdx];
            const f32 temp = column.temperature[cIdx];
            const f32 moist = column.moisture[cIdx];
            const i32 wxI = baseX + lx;
            const i32 wzI = baseZ + lz;
            const f32 wxF = static_cast<f32>(wxI);
            const f32 wzF = static_cast<f32>(wzI);

            // Fast-path: only evaluate 3D ravine / sinkhole / sulfide geometry when this chunk column touches one!
            RavineSample rv{};
            if (column.hasRavineZone != 0U) {
                const ContinentColumnSample rCs = continents_->sampleColumn(wxF, wzF, false);
                const f32 rInf = std::max({
                    (rCs.water.hasWater || rCs.water.isInlandLake) ? 1.0f : 0.0f,
                    rCs.water.bankBlend,
                    rCs.water.riparianFactor});
                rv = ravines_.sampleColumn(wxF, wzF, macroH, rCs.contProxy, rInf);
            }
            const bool isRavineOrSink = (rv.inRavine || rv.inSinkhole);

            // Smooth continuous 3D cliff overhang amplitude purely from slope (ZERO discrete biome jumps!).
            // Flat ground (slope <= 0.78) always has overhangAmp == 0.0 -> never raises thin stone walls at borders!
            const f32 overhangAmp = (checkOverhangs && !submerged && !isRavineOrSink)
                ? (smoothstepF(0.78f, 1.55f, slope) * 4.5f)
                : 0.0f;
            const bool colOverhang = (overhangAmp > 0.05f);
            // If this column has a ravine/sinkhole with 3D bell-shaped overhangs or a natural bridge,
            // allow iterating up to macroH so rock overhangs & bridge decks are sculpted cleanly in 3D!
            const i32 effectiveTopY = (isRavineOrSink && rv.hasNaturalBridge)
                ? std::max(surfY, static_cast<i32>(std::floor(rv.bridgeTopY)))
                : surfY;
            // Floating Arctic Pack-Ice Floes & Miniature Icebergs on FrozenOcean!
            if (primaryBiomeCol == BiomeId::FrozenOcean && submerged && column.waterDepth[cIdx] > 1.5f) {
                const f32 floeN = noise_->detail.GetNoise(wxF * 0.55f + 19.3f, wzF * 0.55f - 11.7f);
                if (floeN > 0.14f) {
                    const i32 iceTopY = config_.seaLevelY + ((floeN > 0.44f) ? static_cast<i32>((floeN - 0.42f) * 10.0f) : 0);
                    const i32 iceBotY = config_.seaLevelY - ((floeN > 0.44f) ? 2 : 0);
                    for (i32 wyIce = std::max(baseY, iceBotY); wyIce <= std::min(baseY + kChunkSize - 1, iceTopY); ++wyIce) {
                        const BlockId iceBlk = (wyIce == iceTopY && floeN > 0.50f)
                            ? BlockId::Snow
                            : ((floeN > 0.34f) ? BlockId::PackedGlacierIce : BlockId::Ice);
                        chunk->set(lx, wyIce - baseY, lz, iceBlk);
                    }
                }
            }

            const i32 maxLocalY = std::min(kChunkSize - 1, effectiveTopY - baseY);
            if (maxLocalY < 0) {
                continue;
            }

            const bool steepCliff = (slope > 0.96f) || (gorgeWall > 0.35f);
            // Organic border jitter (+-7m spatial dither) softens block-type transitions at biome edges!
            const f32 borderJitter = noise_->detail.GetNoise(wxF * 2.2f, wzF * 2.2f);
            const i32 foldShift = static_cast<i32>(noise_->strataFold.GetNoise(wxF, wzF) * 14.0f);
            const u32 patchHash = static_cast<u32>((wxI * 73856093) ^ (wzI * 19349663)) % 100U;
            // Coherent organic multi-scale ecotone dither (matches generateSurfaceColumn 1:1!)
            const f32 ecotoneDither = std::clamp(
                0.5f + 0.38f * noise_->detail.GetNoise(wxF * 0.65f + 3.1f, wzF * 0.65f - 7.7f)
                     + 0.16f * (static_cast<f32>(patchHash) / 100.0f - 0.5f),
                0.02f, 0.98f);
            const BiomeId biome = (!submerged && ecotoneBlendCol > 0.02f &&
                                   secBiomeCol != primaryBiomeCol && ecotoneDither < ecotoneBlendCol)
                ? secBiomeCol
                : primaryBiomeCol;
            const f32 ashFallProb = smoothstepF(0.18f, 0.72f, scorchCol) * 0.78f;
            const bool ashDustedSurface = (!submerged && ashFallProb > 0.04f && ecotoneDither < ashFallProb);

            for (i32 ly = 0; ly <= maxLocalY; ++ly) {
                const i32 wy = baseY + ly;
                const f32 dySurf = surfF - static_cast<f32>(wy);
                const i32 depth = effectiveTopY - wy;

                // 0. 3D Ravine Stepped Ledges, Bell Undercuts, Cenote Lip Overhangs & Natural Stone Bridges!
                if (isRavineOrSink && ravines_.shouldCarve3D(wxI, wy, wzI, macroH, rv)) {
                    continue;
                }

                // 1. Bounded 3D Cliff Undercut / Overhang Sculpting (strictly below surfY so no thin walls pop upward!)
                const bool isOverhangRock = false;
                if (colOverhang && dySurf >= 1.2f && dySurf <= 6.5f) {
                    const f32 ohNoise = noise_->overhang3D.GetNoise(wxF, static_cast<f32>(wy) * 1.45f, wzF);
                    const f32 bandMask = smoothstepF(1.2f, 2.8f, dySurf) * (1.0f - smoothstepF(3.5f, 6.5f, dySurf));
                    const f32 field = dySurf + ohNoise * overhangAmp * bandMask;
                    if (field < 0.0f) {
                        continue; // Natural sculpted cliff undercut / overhang recess!
                    }
                }

                // 2. Underground Spaghetti Caverns + Discoverable Valley/Cliff/Chasm Cave Mouths!
                if (mayHaveCaves && !submerged) {
                    const bool allowCliffMouth = ((slope > 0.78f && wy >= config_.seaLevelY + 6) || rv.inRavine) && depth >= 1;
                    if (depth >= 12 || allowCliffMouth) {
                        const f32 wyCave = static_cast<f32>(wy) * 1.35f;
                        const f32 reg = noise_->caveRegion.GetNoise(wxF, static_cast<f32>(wy) * 0.7f, wzF);
                        if (reg > 0.32f) {
                            const f32 a = noise_->tunnelA.GetNoise(wxF, wyCave, wzF);
                            const f32 b = noise_->tunnelB.GetNoise(wxF, wyCave, wzF);
                            const f32 radius = 0.068f + (reg - 0.32f) * 0.095f;
                            if ((a * a + b * b) < (radius * radius)) {
                                continue;
                            }
                        }
                    }
                }

                // 3. 3D Folded Geological Strata & Biome-Accurate Surface Materials (56 Blocks!)
                const i32 strataY = wy + foldShift;
                BlockId id = BlockId::Stone;

                if (sulfideRimCell || poolType == WaterPoolType::SulfideAcid) {
                    // Geothermal Sulfide Acid Pool & Yellowstone-style mineral rim terraces!
                    if (depth <= 1) {
                        if (poolType == WaterPoolType::SulfideAcid || rv.acidRimFactor01 > 0.68f) {
                            id = (patchHash < 68U) ? BlockId::SulfurCrust : BlockId::Travertine;
                        } else if (rv.acidRimFactor01 > 0.30f) {
                            id = (patchHash < 76U) ? BlockId::Travertine : BlockId::SulfurCrust;
                        } else {
                            id = (patchHash < 78U) ? BlockId::BasaltScoria : BlockId::Basalt;
                        }
                    } else if (depth <= 4) {
                        id = (patchHash < 62U) ? BlockId::BasaltScoria : BlockId::Travertine;
                    } else {
                        id = BlockId::Basalt;
                    }
                } else if (rv.inSinkhole) {
                    // Karst Cenote Sinkhole: cream Chalk & Limestone walls, WetMossyCobble underwater floor
                    if (submerged && depth <= 1) {
                        id = (patchHash < 68U) ? BlockId::WetMossyCobble : BlockId::RiverPebbles;
                    } else {
                        const i32 band = ((strataY % 12) + 12) % 12;
                        if (band < 6) id = BlockId::Chalk;
                        else if (band < 10) id = BlockId::Limestone;
                        else id = BlockId::Shale;
                    }
                } else if (rv.inRavine || gorgeWall > 0.35f) {
                    // Deep Tectonic Chasms & River Gorges: broad natural geological beds (no repetitive thin stripes!)
                    if (depth == 0 && rv.inRavine && !rv.hasNaturalBridge && rv.wallFactor01 < 0.35f) {
                        id = submerged
                            ? ((patchHash < 55U) ? BlockId::WetMossyCobble : BlockId::RiverPebbles)
                            : ((patchHash < 62U) ? BlockId::Scree : BlockId::Slate);
                    } else {
                        const i32 band = ((strataY % 28) + 28) % 28;
                        if (band < 11) id = BlockId::Slate;
                        else if (band < 19) id = BlockId::Shale;
                        else if (band < 25) id = BlockId::Limestone;
                        else id = BlockId::Stone;
                    }
                } else if (wy < -24 && !submerged) {
                    id = ((strataY & 7) < 3) ? BlockId::Basalt : (((strataY & 7) < 5) ? BlockId::Slate : BlockId::DeepStone);
                } else if (submerged) {
                    if (biome == BiomeId::DeepOcean) {
                        if (depth == 0) {
                            id = (patchHash < 40U) ? BlockId::Gravel : ((patchHash < 72U) ? BlockId::Basalt : BlockId::DeepStone);
                        } else {
                            id = ((strataY & 7) < 3) ? BlockId::Basalt : BlockId::DeepStone;
                        }
                    } else if (depth == 0) {
                        if (plungePool) {
                            id = (patchHash < 70U) ? BlockId::WetMossyCobble : BlockId::RiverPebbles;
                        } else if (riverBrook) {
                            id = (patchHash < 72U) ? BlockId::RiverPebbles : BlockId::WetMossyCobble;
                        } else if (pointBar > 0.35f) {
                            id = (patchHash < 58U) ? BlockId::RiverPebbles : BlockId::Sand;
                        } else if (biome == BiomeId::Swamp) {
                            id = BlockId::Mud;
                        } else if (biome == BiomeId::Desert) {
                            id = BlockId::Sand;
                        } else if (slope > 0.70f) {
                            id = BlockId::RiverPebbles;
                        } else if (biome == BiomeId::Ocean) {
                            if (temp < 0.32f) id = (patchHash < 70U) ? BlockId::Gravel : BlockId::Sand;
                            else if (temp > 0.56f && moist < 0.34f) id = BlockId::RedSand;
                            else id = (column.waterDepth[cIdx] < 12.0f) ? BlockId::Sand : ((patchHash < 55U) ? BlockId::Gravel : BlockId::Clay);
                        } else if (biome == BiomeId::Lake || riverBed) {
                            id = (patchHash < 42U) ? BlockId::RiverPebbles : ((patchHash < 74U) ? BlockId::AlluvialSilt : BlockId::Clay);
                        } else {
                            id = BlockId::RiverPebbles;
                        }
                    } else if (depth <= 2) {
                        if (biome == BiomeId::Swamp) id = BlockId::Clay;
                        else if (biome == BiomeId::Ocean && column.waterDepth[cIdx] < 12.0f) id = BlockId::Sand;
                        else if (riverBed || biome == BiomeId::Lake) id = BlockId::AlluvialSilt;
                        else id = BlockId::Gravel;
                    } else {
                        id = (biome == BiomeId::Ocean) ? BlockId::Basalt : BlockId::Stone;
                    }
                } else if (biome == BiomeId::Beach) {
                    if (temp < 0.32f) {
                        id = (depth <= 2) ? ((patchHash < 55U) ? BlockId::RiverPebbles : BlockId::Gravel) : BlockId::Stone;
                    } else if (temp > 0.56f && moist < 0.34f) {
                        id = (depth <= 3) ? BlockId::RedSand : ((depth <= 6) ? BlockId::RedSandstone : BlockId::Stone);
                    } else {
                        id = (depth <= 3) ? BlockId::Sand : ((depth <= 6) ? BlockId::Sandstone : BlockId::Stone);
                    }
                } else if (biome == BiomeId::Badlands) {
                    if (depth == 0 && !steepCliff && !isOverhangRock && slope < 0.62f) {
                        id = (patchHash < 52U) ? BlockId::RedSand : BlockId::Terracotta;
                    } else {
                        const i32 band = ((strataY % 14) + 14) % 14;
                        if (band < 4) id = BlockId::Terracotta;
                        else if (band < 7) id = BlockId::OchreTerracotta;
                        else if (band < 10) id = BlockId::RedSandstone;
                        else if (band < 12) id = BlockId::Sandstone;
                        else id = BlockId::Shale;
                    }
                } else if (biome == BiomeId::SaltFlats) {
                    id = (depth <= 2) ? BlockId::SaltCrust : ((depth <= 6) ? BlockId::Clay : BlockId::Stone);
                } else if (biome == BiomeId::VolcanicWasteland) {
                    if (depth == 0 && !steepCliff) {
                        id = (patchHash < 58U) ? BlockId::VolcanicAsh : BlockId::BasaltScoria;
                    } else if (depth <= 3) {
                        id = (patchHash < 55U) ? BlockId::BasaltScoria : BlockId::Basalt;
                    } else {
                        id = BlockId::Basalt;
                    }
                } else if (biome == BiomeId::GeothermalSprings) {
                    if (depth <= 2) {
                        id = (patchHash < 72U) ? BlockId::Travertine : ((patchHash < 88U) ? BlockId::SulfurCrust : BlockId::BasaltScoria);
                    } else {
                        id = BlockId::Basalt;
                    }
                } else if (ashDustedSurface && depth <= 2) {
                    id = (depth == 0)
                        ? ((patchHash < 52U) ? BlockId::VolcanicAsh : ((patchHash < 82U) ? BlockId::BasaltScoria : BlockId::DryDirt))
                        : ((patchHash < 65U) ? BlockId::BasaltScoria : BlockId::Basalt);
                } else if (biome == BiomeId::GlacierIceSheet) {
                    if (depth == 0 && slope <= 0.58f && patchHash >= 78U) {
                        id = BlockId::Snow;
                    } else if (depth <= 8) {
                        id = ((strataY & 3) == 0) ? BlockId::Ice : BlockId::PackedGlacierIce;
                    } else {
                        id = BlockId::Slate;
                    }
                } else if (biome == BiomeId::PolarTundra) {
                    if (depth == 0 && !steepCliff) {
                        id = (patchHash < 42U) ? BlockId::Snow : ((patchHash < 74U) ? BlockId::HeatherGrass : BlockId::Gravel);
                    } else if (depth <= 3) {
                        id = BlockId::Gravel;
                    } else {
                        id = BlockId::Slate;
                    }
                } else if (biome == BiomeId::RedDesert) {
                    if (steepCliff || isOverhangRock) {
                        id = (depth <= 7) ? BlockId::RedSandstone : BlockId::Stone;
                    } else if (depth <= 3) {
                        id = BlockId::RedSand;
                    } else if (depth <= 10) {
                        id = BlockId::RedSandstone;
                    } else {
                        id = BlockId::Stone;
                    }
                } else if (biome == BiomeId::DesertOasis) {
                    id = (depth == 0) ? ((patchHash < 76U) ? BlockId::Grass : BlockId::Sand)
                                      : ((depth <= 3) ? BlockId::Dirt : BlockId::Sandstone);
                } else if (biome == BiomeId::ChalkCliffs) {
                    id = (depth == 0 && !steepCliff && slope <= 0.55f) ? BlockId::Grass
                                                                      : ((depth <= 14) ? BlockId::Chalk : BlockId::Limestone);
                } else if (biome == BiomeId::KarstPeaks) {
                    id = (depth == 0 && !steepCliff && slope <= 0.72f) ? BlockId::Grass : BlockId::Limestone;
                } else if (biome == BiomeId::MangroveSwamp) {
                    id = (depth <= 1) ? BlockId::Mud : ((depth <= 4) ? BlockId::Clay : BlockId::Stone);
                } else if (biome == BiomeId::Desert) {
                    if (steepCliff || isOverhangRock) {
                        id = (depth <= 7) ? BlockId::Sandstone : BlockId::Stone;
                    } else if (depth <= 3) {
                        id = BlockId::Sand;
                    } else if (depth <= 10) {
                        id = BlockId::Sandstone;
                    } else {
                        id = BlockId::Stone;
                    }
                } else if (biome == BiomeId::RockyCoast) {
                    if (column.surfaceBlock[cIdx] == BlockId::Chalk) {
                        // White Chalk Coast sea cliffs (Dover / Etretat style)
                        const f32 rockMass = noise_->strataFold.GetNoise(wxF * 0.55f, static_cast<f32>(wy) * 0.28f, wzF * 0.55f);
                        id = (rockMass > -0.35f) ? BlockId::Chalk : BlockId::Limestone;
                    } else if (depth == 0 && !steepCliff && !isOverhangRock && slope < 0.58f && wy > config_.seaLevelY + 6) {
                        id = (patchHash < 30U) ? BlockId::Scree : BlockId::Grass;
                    } else {
                        // Dark Nordic Fjord basalt & slate sea cliffs (broad geological rock masses, zero zebra stripes!)
                        const f32 rockMass = noise_->strataFold.GetNoise(wxF * 0.55f, static_cast<f32>(wy) * 0.28f, wzF * 0.55f);
                        if (rockMass > 0.18f) id = BlockId::Slate;
                        else if (rockMass > -0.32f) id = BlockId::Basalt;
                        else id = BlockId::DeepStone;
                    }
                } else if (biome == BiomeId::SnowPeaks) {
                    // Realistic slope- & curvature-driven snow retention + PackedGlacierIce cirques + natural dark alpine rock!
                    // Steep jagged arêtes & convex rock ribs shed snow, revealing dark Slate/Basalt/Granite mountain faces.
                    const bool snowHolds = !isOverhangRock && (slope < (0.72f - curv * 0.42f + borderJitter * 0.14f));
                    const f32 rockMass = noise_->strataFold.GetNoise(wxF * 0.65f, static_cast<f32>(wy) * 0.35f, wzF * 0.65f);
                    if (!snowHolds) {
                        if (wy >= 175 && depth <= 4 && slope < 1.25f && rockMass > 0.28f) {
                            id = BlockId::PackedGlacierIce;
                        } else if (rockMass > 0.22f) {
                            id = BlockId::Stone;
                        } else if (rockMass > -0.25f) {
                            id = BlockId::Slate;
                        } else {
                            id = BlockId::Basalt;
                        }
                    } else if (depth == 0) {
                        id = (wy >= 185 && curv < -0.18f && patchHash < 45U) ? BlockId::PackedGlacierIce : BlockId::Snow;
                    } else if (depth <= 3) {
                        id = (wy >= 158) ? BlockId::PackedGlacierIce : BlockId::Scree;
                    } else {
                        id = (rockMass > 0.15f) ? BlockId::Stone : BlockId::Slate;
                    }
                } else if (steepCliff || isOverhangRock) {
                    const f32 rockMass = noise_->strataFold.GetNoise(wxF * 0.60f, static_cast<f32>(wy) * 0.30f, wzF * 0.60f);
                    if (biome == BiomeId::Meadow || biome == BiomeId::FlowerValley || biome == BiomeId::TemperateForest) {
                        id = (rockMass > 0.10f) ? BlockId::Limestone : ((rockMass > -0.35f) ? BlockId::Stone : BlockId::Shale);
                    } else if (biome == BiomeId::HighlandMoor || biome == BiomeId::AlpineTundra) {
                        id = (rockMass > 0.20f) ? BlockId::Granite : ((rockMass > -0.25f) ? BlockId::Slate : BlockId::Stone);
                    } else if (biome == BiomeId::RedwoodForest || biome == BiomeId::Taiga) {
                        id = (depth <= 1 && patchHash < 45U) ? BlockId::WetMossyCobble
                            : ((rockMass > 0.0f) ? BlockId::Slate : BlockId::Stone);
                    } else if (biome == BiomeId::Savanna) {
                        id = (depth <= 6) ? BlockId::Sandstone : BlockId::Shale;
                    } else {
                        id = (depth == 0 && slope < 1.35f) ? BlockId::Scree : BlockId::Slate;
                    }
                } else if (wy > 55 && slope > 0.60f && curv < -0.08f && depth <= 2) {
                    // Mountain Talus / Scree debris cones accumulating at the base of steep alpine cliffs!
                    id = (patchHash < 72U) ? BlockId::Scree : BlockId::Gravel;
                } else if (riverBed || pointBar > 0.25f) {
                    if (depth == 0) {
                        if (plungePool) id = BlockId::WetMossyCobble;
                        else if (pointBar > 0.35f) id = (patchHash < 54U) ? BlockId::RiverPebbles : BlockId::Sand;
                        else if (riverBrook || slope > 0.68f) id = BlockId::RiverPebbles;
                        else id = (patchHash < 58U) ? BlockId::AlluvialSilt : BlockId::RiverPebbles;
                    } else if (depth <= 2) {
                        id = (pointBar > 0.35f) ? BlockId::Sand : BlockId::AlluvialSilt;
                    } else {
                        id = BlockId::Stone;
                    }
                } else if (depth == 0) {
                    id = resolveOrganicSoilBlock(
                        *noise_, wxF, wzF, temp, moist, column.weirdness[cIdx], fDens,
                        surfF, slope, curv, config_.seaLevelY, patchHash);
                } else if (biome == BiomeId::Swamp) {
                    if (depth <= 2) {
                        id = (patchHash < 50U) ? BlockId::AlluvialSilt : BlockId::Clay;
                    } else {
                        id = BlockId::Shale;
                    }
                } else if (biome == BiomeId::HighlandMoor) {
                    if (depth == 1) {
                        id = BlockId::Dirt;
                    } else if (depth <= 3) {
                        id = BlockId::Gravel;
                    } else {
                        id = (((strataY % 10) + 10) % 10 < 5) ? BlockId::Granite : BlockId::Limestone;
                    }
                } else if (biome == BiomeId::Savanna) {
                    if (depth <= 2) id = BlockId::DryDirt;
                    else if (depth <= 6) id = BlockId::Sandstone;
                    else id = BlockId::Stone;
                } else if (biome == BiomeId::Taiga || biome == BiomeId::RedwoodForest) {
                    if (depth == 1) {
                        id = BlockId::Dirt;
                    } else if (depth <= 3) {
                        id = BlockId::Subsoil;
                    } else if (depth == 4) {
                        id = BlockId::MossyStone;
                    } else {
                        id = (((strataY % 10) + 10) % 10 < 4) ? BlockId::Granite : BlockId::Stone;
                    }
                } else if (biome == BiomeId::TemperateForest || biome == BiomeId::AutumnForest) {
                    if (depth == 1) {
                        id = BlockId::Dirt;
                    } else if (depth <= 3) {
                        id = BlockId::Subsoil;
                    } else if (depth <= 6) {
                        id = BlockId::Limestone;
                    } else {
                        id = BlockId::Stone;
                    }
                } else if (biome == BiomeId::AlpineTundra) {
                    if (depth <= 2) {
                        id = BlockId::Gravel;
                    } else {
                        id = (((strataY % 10) + 10) % 10 < 5) ? BlockId::Granite : BlockId::Stone;
                    }
                } else {
                    // Meadow & FlowerValley
                    if (depth == 1) id = BlockId::Dirt;
                    else if (depth <= 3) id = BlockId::Subsoil;
                    else if (depth <= 6) id = BlockId::Limestone;
                    else id = BlockId::Stone;
                }

                if (depth == 0 && !isOverhangRock && topSlab) {
                    id = makeSlab(id);
                } else if (!surfaceDeposits.empty() && !submerged && depth >= 2 && depth <= 9 &&
                           isSurfaceOreHostBlock(id)) {
                    for (const SurfaceOreDeposit& dep : surfaceDeposits) {
                        if (shouldPlaceSurfaceOreAt(dep, wxI, wy, wzI, surfY)) {
                            id = oreBlockFor(dep.kind);
                            break;
                        }
                    }
                }

                chunk->set(lx, ly, lz, id);
            }
        }
    }

    // 4. Deterministic Cross-Chunk Surface Landmarks (Natural Boulders)
    //    Only runs when this chunk vertically overlaps the surface band [minSurfaceY-2 .. maxSurfaceY+5]!
    if (baseY + kChunkSize >= column.minSurfaceY - 2 && baseY <= column.maxSurfaceY + 5) {
        // Deterministic hydrology-aware surface probe (100% identical across chunk seams!)
        // Prevents boulders from ever spawning in/over carved rivers, lakes, or steep riverbanks.
        auto sampleCarvedDrySurface = [&](i32 wx, i32 wz, f32& outH, bool& outWetOrBank) noexcept {
            const ContinentColumnSample cs = continents_->sampleColumn(static_cast<f32>(wx), static_cast<f32>(wz), false);
            const RavineSample rv = ravines_.sampleColumn(
                static_cast<f32>(wx), static_cast<f32>(wz), cs.macroGroundY, cs.contProxy, cs.water.bankBlend);
            outH = cs.finalGroundY;
            outWetOrBank = cs.water.hasWater || (cs.water.bankBlend > 0.06f) ||
                           (outH <= static_cast<f32>(config_.seaLevelY)) ||
                           rv.inRavine || rv.inSinkhole || rv.inSulfidePool || rv.inSulfideRim;
        };

        // 4a. Natural Surface Boulders & Mossy Rock Outcrops (18m macro cell grid, 3x3 scan -> zero seam clipping!)
        constexpr i32 kBoulderCell = 18;
        const i32 minBx = floorDiv(baseX - 4, kBoulderCell);
        const i32 maxBx = floorDiv(baseX + kChunkSize + 3, kBoulderCell);
        const i32 minBz = floorDiv(baseZ - 4, kBoulderCell);
        const i32 maxBz = floorDiv(baseZ + kChunkSize + 3, kBoulderCell);
        const u64 boulderSeed = static_cast<u64>(static_cast<u32>(config_.seed)) ^ 0xA4093822299F31D0ULL;

        for (i32 cz = minBz; cz <= maxBz; ++cz) {
            for (i32 cx = minBx; cx <= maxBx; ++cx) {
                const u64 h0 = hash2U64(cx, cz, boulderSeed);
                const f32 roll = hashTo01(h0);
                if (roll > 0.24f) {
                    continue;
                }
                const u64 h1 = hash2U64(cx, cz, boulderSeed ^ 0x13198A2E03707344ULL);
                const i32 bWx = cx * kBoulderCell + 3 + static_cast<i32>(h0 % static_cast<u64>(kBoulderCell - 6));
                const i32 bWz = cz * kBoulderCell + 3 + static_cast<i32>(h1 % static_cast<u64>(kBoulderCell - 6));

                // Quick XZ AABB reject against this chunk
                if (bWx + 3 < baseX || bWx - 3 >= baseX + kChunkSize ||
                    bWz + 3 < baseZ || bWz - 3 >= baseZ + kChunkSize) {
                    continue;
                }

                // Deterministically evaluate the TRUE carved terrain & water footprint at center + 4 edges!
                f32 centerH = 0.0f;
                bool wetOrBank = false;
                sampleCarvedDrySurface(bWx, bWz, centerH, wetOrBank);
                if (wetOrBank) {
                    continue;
                }
                bool invalidFootprint = false;
                for (const auto [px, pz] : std::array<std::pair<i32, i32>, 4>{{{-3, 0}, {3, 0}, {0, -3}, {0, 3}}}) {
                    f32 edgeH = 0.0f;
                    bool edgeWet = false;
                    sampleCarvedDrySurface(bWx + px, bWz + pz, edgeH, edgeWet);
                    if (edgeWet || std::abs(edgeH - centerH) > 2.2f) {
                        invalidFootprint = true;
                        break;
                    }
                }
                if (invalidFootprint) {
                    continue;
                }

                const BiomeId bBiome = sampleBiomeAt(static_cast<f32>(bWx), static_cast<f32>(bWz));
                if (bBiome == BiomeId::Ocean || bBiome == BiomeId::Lake || bBiome == BiomeId::Desert || bBiome == BiomeId::SnowPeaks) {
                    continue;
                }

                const i32 bSurfY = static_cast<i32>(std::floor(centerH));
                if (bSurfY + 4 < baseY || bSurfY - 3 >= baseY + kChunkSize) {
                    continue;
                }

                // Choose biome-authentic rock block for boulder!
                BlockId rockId = BlockId::Stone;
                if (bBiome == BiomeId::Taiga || bBiome == BiomeId::RedwoodForest ||
                    bBiome == BiomeId::TemperateForest || bBiome == BiomeId::Swamp) {
                    rockId = BlockId::MossyStone;
                } else if (bBiome == BiomeId::HighlandMoor || bBiome == BiomeId::AlpineTundra) {
                    rockId = (h1 & 1U) ? BlockId::Granite : BlockId::Limestone;
                } else if (bBiome == BiomeId::RockyCoast) {
                    rockId = BlockId::Basalt;
                } else if (bBiome == BiomeId::Savanna || bBiome == BiomeId::Badlands) {
                    rockId = BlockId::Sandstone;
                } else {
                    rockId = (h1 & 1U) ? BlockId::Limestone : BlockId::MossyStone;
                }

                const f32 radXZ = 1.35f + hashTo01(h1 >> 8U) * 1.25f;
                const f32 radY = 1.05f + hashTo01(h1 >> 16U) * 0.95f;
                const i32 rCeil = static_cast<i32>(std::ceil(radXZ));
                const i32 yCeil = static_cast<i32>(std::ceil(radY));

                for (i32 oz = -rCeil; oz <= rCeil; ++oz) {
                    const i32 lz = (bWz + oz) - baseZ;
                    if (lz < 0 || lz >= kChunkSize) continue;
                    for (i32 ox = -rCeil; ox <= rCeil; ++ox) {
                        const i32 clx = (bWx + ox) - baseX;
                        if (clx < 0 || clx >= kChunkSize) continue;
                        const std::size_t cellIdx = SurfaceColumn::indexOf(clx, lz);
                        if (column.hasWater[cellIdx] != 0U) {
                            continue;
                        }
                        const i32 cellGroundY = column.surfaceY[cellIdx];
                        i32 lowestPlacedWy = bSurfY + yCeil + 2;
                        for (i32 oy = -1; oy <= yCeil; ++oy) {
                            const i32 wy = bSurfY + oy;
                            const i32 cly = wy - baseY;
                            if (cly < 0 || cly >= kChunkSize) continue;
                            const f32 nx = static_cast<f32>(ox) / radXZ;
                            const f32 ny = (static_cast<f32>(oy) - 0.35f) / radY;
                            const f32 nz = static_cast<f32>(oz) / radXZ;
                            const f32 wobble = (hashTo01(hash2U64(bWx + ox, bWz + oz, boulderSeed + static_cast<u64>(oy + 10))) - 0.5f) * 0.28f;
                            if (nx * nx + ny * ny + nz * nz + wobble <= 0.92f) {
                                const BlockId cur = chunk->get(clx, cly, lz);
                                if (!isFullBlock(cur)) {
                                    chunk->set(clx, cly, lz, rockId);
                                }
                                lowestPlacedWy = std::min(lowestPlacedWy, wy);
                            }
                        }
                        // Seat sloped edges solidly down into the ground so boulders never hover!
                        if (lowestPlacedWy <= bSurfY + yCeil && lowestPlacedWy > cellGroundY + 1) {
                            const i32 seatBottom = std::max(cellGroundY, lowestPlacedWy - 2);
                            for (i32 sy = seatBottom; sy < lowestPlacedWy; ++sy) {
                                const i32 cly = sy - baseY;
                                if (cly >= 0 && cly < kChunkSize && !isFullBlock(chunk->get(clx, cly, lz))) {
                                    chunk->set(clx, cly, lz, rockId);
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    chunk->recomputeSolidCount();
    if (chunk->isAllAir()) {
        return nullptr;
    }
    return chunk;
}

} // namespace voxel
