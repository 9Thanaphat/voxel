#pragma once

#include "core/Types.hpp"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>

namespace voxel {

/// Lightweight 2D surface/biome/geomorphology cache for one 16x16 world column (cx, cz).
/// Lets Pure 3D Cubic Chunks at any vertical `cy` know surface height, slope, curvature,
/// soil horizon depth, continuous climate tint, and hydrology without loading chunks above!
struct SurfaceColumn {
    ColumnCoord coord{};
    i32 minSurfaceY = 0;
    i32 maxSurfaceY = 0;
    f32 maxSlope = 0.0f;
    u8 hasOverhangZone = 0U; // Fast-path flag: 1 if this column has steep cliffs/Badlands/Fjords for 3D overhangs!
    u8 hasRavineZone = 0U;   // Fast-path flag: 1 if this column overlaps a ravine, sinkhole, or sulfide pool!

    std::array<i32, static_cast<std::size_t>(kChunkArea)> surfaceY{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> surfaceFloatY{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> macroHeight{}; // Un-carved macro surface height for 3D ravine carving
    std::array<u8, static_cast<std::size_t>(kChunkArea)> surfaceIsSlab{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> slope{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> curvature{}; // >0 convex crest, <0 concave hollow/gully
    std::array<f32, static_cast<std::size_t>(kChunkArea)> aspectZ{};   // >0 sunlit south-facing, <0 shaded north-facing
    std::array<f32, static_cast<std::size_t>(kChunkArea)> temperature{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> moisture{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> weirdness{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> forestDensity{};
    std::array<BiomeId, static_cast<std::size_t>(kChunkArea)> biome{};
    std::array<BiomeId, static_cast<std::size_t>(kChunkArea)> secondaryBiome{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> ecotoneBlend{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> scorchFactor{};
    std::array<BlockId, static_cast<std::size_t>(kChunkArea)> surfaceBlock{}; // Exact top surface block (depth == 0) for plant/tree rooting!

    // Hydrology & flowing water state per (lx, lz) column cell
    static constexpr i32 kWaterPadDim = kChunkSize + 2;
    std::array<u8, static_cast<std::size_t>(kChunkArea)> hasWater{};
    std::array<u8, static_cast<std::size_t>(kChunkArea)> isRiverBed{};
    std::array<u8, static_cast<std::size_t>(kChunkArea)> isRiverBrook{};
    std::array<u8, static_cast<std::size_t>(kChunkArea)> isPlungePool{};
    std::array<u8, static_cast<std::size_t>(kChunkArea)> isSulfideRim{};
    std::array<WaterPoolType, static_cast<std::size_t>(kChunkArea)> waterPoolType{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> acidIntensity{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> pointBarFactor{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> gorgeWallFactor{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> waterSurfaceY{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> waterDepth{};
    std::array<f32, static_cast<std::size_t>(kChunkArea)> waterFoam{};
    std::array<glm::vec2, static_cast<std::size_t>(kChunkArea)> waterFlowXZ{};

    // 1-cell padded [-1..kChunkSize] water heights/depths/flags so WaterMesher has zero chunk-boundary seams
    f32 oceanSurfaceY = 0.35f;
    std::array<u8, static_cast<std::size_t>(kWaterPadDim * kWaterPadDim)> paddedHasWater{};
    std::array<f32, static_cast<std::size_t>(kWaterPadDim * kWaterPadDim)> paddedWaterY{};
    std::array<f32, static_cast<std::size_t>(kWaterPadDim * kWaterPadDim)> paddedWaterDepth{};
    std::array<WaterPoolType, static_cast<std::size_t>(kWaterPadDim * kWaterPadDim)> paddedPoolType{};
    std::array<f32, static_cast<std::size_t>(kWaterPadDim * kWaterPadDim)> paddedMacroHeight{};
    std::array<f32, static_cast<std::size_t>(kWaterPadDim * kWaterPadDim)> paddedTerrainTopY{};

    [[nodiscard]] static constexpr std::size_t indexOf(i32 lx, i32 lz) noexcept {
        return static_cast<std::size_t>(lx + lz * kChunkSize);
    }

    [[nodiscard]] static constexpr std::size_t paddedIndexOf(i32 lx, i32 lz) noexcept {
        return static_cast<std::size_t>((lx + 1) + (lz + 1) * kWaterPadDim);
    }

    [[nodiscard]] static inline f32 smooth01(f32 e0, f32 e1, f32 x) noexcept {
        const f32 t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    /// Continuous Climate-Space Watercolor Grass Tinting (ZERO hard discrete biome seams!).
    [[nodiscard]] static inline glm::vec3 computeContinuousGrassTint(
        f32 temp,
        f32 moist,
        f32 weirdnessVal,
        f32 forestDens,
        f32 elevY) noexcept {
        const f32 t = std::clamp(temp, 0.0f, 1.0f);
        const f32 m = std::clamp(moist, 0.0f, 1.0f);
        const f32 f = std::clamp(forestDens, 0.0f, 1.0f);

        // 4 continuous climate corners (no discrete jumps!)
        const glm::vec3 alpineOlive{0.44f, 0.48f, 0.31f};  // Cold + Dry (Tundra / Moor)
        const glm::vec3 borealMoss{0.25f, 0.40f, 0.25f};   // Cold + Wet (Taiga / Redwood)
        const glm::vec3 savannaGold{0.74f, 0.63f, 0.31f};  // Warm + Dry (Savanna / Steppe)
        const glm::vec3 lushMeadow{0.34f, 0.52f, 0.25f};   // Warm + Wet (Temperate / Meadow)

        const glm::vec3 dry = alpineOlive + (savannaGold - alpineOlive) * t;
        const glm::vec3 wet = borealMoss + (lushMeadow - borealMoss) * t;
        glm::vec3 col = dry + (wet - dry) * m;

        // Smooth wetland marsh olive shift near low elevation + high moisture (Swamp)
        const f32 marshW = (1.0f - smooth01(4.0f, 16.0f, elevY)) * smooth01(0.60f, 0.78f, m) * smooth01(0.24f, 0.44f, t);
        col = col + (glm::vec3{0.27f, 0.36f, 0.21f} - col) * (marshW * 0.62f);

        // Smooth highland moor olive-ochre blend on mid-high dry plateaus (HighlandMoor)
        const f32 moorW = smooth01(42.0f, 82.0f, elevY) * (1.0f - smooth01(0.32f, 0.56f, m)) * (1.0f - smooth01(0.38f, 0.62f, f));
        col = col + (glm::vec3{0.50f, 0.49f, 0.30f} - col) * (moorW * 0.56f);

        // Smooth warm golden-amber grass shift in Autumn Forest zones (negative weirdness, cool-temperate)
        const f32 autumnW = smooth01(-0.12f, -0.45f, weirdnessVal) *
                            smooth01(0.28f, 0.48f, t) * (1.0f - smooth01(0.56f, 0.72f, t)) *
                            smooth01(0.38f, 0.62f, m);
        col = col + (glm::vec3{0.56f, 0.48f, 0.25f} - col) * (autumnW * 0.52f);

        // Smooth vibrant spring-meadow bloom in Flower Valley zones (positive weirdness, temperate)
        const f32 flowerW = smooth01(0.24f, 0.56f, weirdnessVal) *
                            smooth01(0.34f, 0.52f, t) * (1.0f - smooth01(0.60f, 0.76f, t)) *
                            smooth01(0.42f, 0.64f, m);
        col = col + (glm::vec3{0.38f, 0.58f, 0.26f} - col) * (flowerW * 0.45f);

        // Smooth vibrant tropical emerald shift in hot humid rainforests & bamboo groves
        const f32 tropW = smooth01(0.56f, 0.74f, t) * smooth01(0.52f, 0.72f, m);
        col = col + (glm::vec3{0.20f, 0.52f, 0.20f} - col) * (tropW * 0.62f);

        // Under dense forest canopy, shift smoothly toward cooler, deeper woodland moss
        const glm::vec3 forestFloor{0.25f, 0.38f, 0.22f};
        return col + (forestFloor - col) * (f * 0.36f);
    }

    [[nodiscard]] glm::vec3 grassTintAt(i32 lx, i32 lz) const noexcept {
        const std::size_t idx = indexOf(
            std::clamp(lx, 0, kChunkSize - 1),
            std::clamp(lz, 0, kChunkSize - 1));
        glm::vec3 c = computeContinuousGrassTint(
            temperature[idx],
            moisture[idx],
            weirdness[idx],
            forestDensity[idx],
            surfaceFloatY[idx]);
        // Volcanic ash-fall & scorched buffer: smoothly dulls grass toward olive-charcoal near volcanic aprons
        const f32 sc = smooth01(0.08f, 0.65f, scorchFactor[idx]);
        if (sc > 0.001f) {
            c = c + (glm::vec3{0.26f, 0.25f, 0.22f} - c) * (sc * 0.72f);
        }
        return c;
    }

    /// Continuous Climate-Space Soil Tinting (smoothly matches earth/humus/peat/ochre across all biomes).
    [[nodiscard]] static inline glm::vec3 computeContinuousSoilTint(
        f32 temp,
        f32 moist,
        f32 weirdnessVal,
        f32 forestDens,
        f32 elevY) noexcept {
        const f32 t = std::clamp(temp, 0.0f, 1.0f);
        const f32 m = std::clamp(moist, 0.0f, 1.0f);
        const f32 f = std::clamp(forestDens, 0.0f, 1.0f);

        const glm::vec3 alpineEarth{0.86f, 0.88f, 0.91f};  // Cold + Dry (Permafrost / Tundra slate)
        const glm::vec3 borealHumus{0.82f, 0.80f, 0.77f};  // Cold + Wet (Acidic Taiga / Redwood)
        const glm::vec3 aridOchre{1.13f, 1.03f, 0.85f};    // Warm + Dry (Savanna / Desert edge)
        const glm::vec3 fertileLoam{1.00f, 0.98f, 0.94f};  // Warm + Wet (Meadow / Temperate)

        const glm::vec3 dry = alpineEarth + (aridOchre - alpineEarth) * t;
        const glm::vec3 wet = borealHumus + (fertileLoam - borealHumus) * t;
        glm::vec3 col = dry + (wet - dry) * m;

        // Swamp dark olive-peat soil
        const f32 marshW = (1.0f - smooth01(4.0f, 16.0f, elevY)) * smooth01(0.60f, 0.78f, m) * smooth01(0.24f, 0.44f, t);
        col = col + (glm::vec3{0.73f, 0.75f, 0.67f} - col) * (marshW * 0.70f);

        // Badlands iron-oxide warm terracotta soil
        const f32 badlandsW = smooth01(0.58f, 0.78f, t) * (1.0f - smooth01(0.22f, 0.40f, m)) * smooth01(-0.08f, -0.35f, weirdnessVal);
        col = col + (glm::vec3{1.15f, 0.86f, 0.74f} - col) * (badlandsW * 0.65f);

        // Autumn Forest warm russet woodland soil
        const f32 autumnW = smooth01(-0.12f, -0.45f, weirdnessVal) *
                            smooth01(0.28f, 0.48f, t) * (1.0f - smooth01(0.56f, 0.72f, t)) *
                            smooth01(0.38f, 0.62f, m);
        col = col + (glm::vec3{1.06f, 0.93f, 0.82f} - col) * (autumnW * 0.48f);

        // Dense canopy cool dark humus
        col = col + (glm::vec3{0.84f, 0.82f, 0.78f} - col) * (f * 0.25f);
        return col;
    }

    [[nodiscard]] glm::vec3 soilTintAt(i32 lx, i32 lz) const noexcept {
        const std::size_t idx = indexOf(
            std::clamp(lx, 0, kChunkSize - 1),
            std::clamp(lz, 0, kChunkSize - 1));
        return computeContinuousSoilTint(
            temperature[idx],
            moisture[idx],
            weirdness[idx],
            forestDensity[idx],
            surfaceFloatY[idx]);
    }

    /// Continuous Climate-Space Water Tint (glacial teal, swamp peat, forest stream, silty desert,
    /// deep ocean, and vivid yellow-green geothermal sulfide acid pools).
    [[nodiscard]] static inline glm::vec3 computeContinuousWaterTint(
        f32 temp,
        f32 moist,
        f32 weirdnessVal,
        f32 elevY,
        f32 depth,
        BiomeId biomeId,
        WaterPoolType poolType = WaterPoolType::FreshWater,
        f32 acidStrength = 0.0f) noexcept {
        if (poolType == WaterPoolType::SulfideAcid) {
            const f32 a = std::clamp(acidStrength, 0.0f, 1.0f);
            // Volcanic chartreuse-lime / sulfurous yellow-green mineral acid pool!
            const glm::vec3 rimAcid{0.34f, 0.48f, 0.12f};
            const glm::vec3 coreAcid{0.56f, 0.66f, 0.10f};
            return rimAcid + (coreAcid - rimAcid) * a;
        }
        if (poolType == WaterPoolType::HotSpring) {
            return glm::vec3{0.12f, 0.46f, 0.44f};
        }
        const f32 t = std::clamp(temp, 0.0f, 1.0f);
        const f32 m = std::clamp(moist, 0.0f, 1.0f);

        const glm::vec3 glacialTeal{0.11f, 0.25f, 0.28f};  // Cold + Dry (Alpine / SnowPeaks tarn)
        const glm::vec3 forestStream{0.10f, 0.19f, 0.17f}; // Cold + Wet (Taiga / Redwood tannin-emerald)
        const glm::vec3 oasisJade{0.20f, 0.23f, 0.16f};    // Warm + Dry (Desert / Savanna)
        const glm::vec3 riverOlive{0.13f, 0.22f, 0.19f};   // Warm + Wet (Meadow / Temperate)

        const glm::vec3 dry = glacialTeal + (oasisJade - glacialTeal) * t;
        const glm::vec3 wet = forestStream + (riverOlive - forestStream) * t;
        glm::vec3 col = dry + (wet - dry) * m;

        // Swamp lush bayou emerald-teal wetland water (cohesive above & below surface!)
        const f32 marshW = (1.0f - smooth01(4.0f, 16.0f, elevY)) * smooth01(0.58f, 0.78f, m) * smooth01(0.24f, 0.44f, t);
        col = col + (glm::vec3{0.11f, 0.20f, 0.16f} - col) * (marshW * 0.72f);

        // Badlands silty ochre canyon river
        const f32 badlandsW = smooth01(0.58f, 0.78f, t) * (1.0f - smooth01(0.22f, 0.40f, m)) * smooth01(-0.08f, -0.35f, weirdnessVal);
        col = col + (glm::vec3{0.23f, 0.18f, 0.13f} - col) * (badlandsW * 0.70f);

        // High-altitude glacial lake brilliance
        const f32 alpineW = smooth01(55.0f, 115.0f, elevY);
        col = col + (glm::vec3{0.10f, 0.26f, 0.30f} - col) * (alpineW * 0.65f);

        // Coastal shelf turquoise-slate (Ocean/Beach), luminous Coral Reef Lagoon, Polar Frozen Ocean -> Abyssal DeepOcean!
        if (biomeId == BiomeId::CoralReef) {
            const f32 lagoonW = 0.68f + 0.28f * (1.0f - smooth01(1.0f, 18.0f, depth));
            const glm::vec3 coralTurq{0.07f, 0.42f, 0.44f};
            col = col + (coralTurq - col) * lagoonW;
        } else if (biomeId == BiomeId::FrozenOcean) {
            const glm::vec3 arcticSea{0.04f, 0.12f, 0.24f};
            col = col + (arcticSea - col) * 0.78f;
        } else if (biomeId == BiomeId::MangroveSwamp) {
            const glm::vec3 brackish{0.10f, 0.22f, 0.17f};
            col = col + (brackish - col) * 0.72f;
        } else if (biomeId == BiomeId::DeepOcean) {
            const f32 abyssW = 0.72f + 0.27f * smooth01(36.0f, 260.0f, depth);
            col = col + (glm::vec3{0.018f, 0.055f, 0.135f} - col) * abyssW;
        } else if (biomeId == BiomeId::Ocean || biomeId == BiomeId::RockyCoast || biomeId == BiomeId::Beach) {
            const f32 shelfW = 0.50f + 0.45f * smooth01(1.5f, 22.0f, depth);
            const glm::vec3 shallowSea{0.08f, 0.20f, 0.24f};
            const glm::vec3 deeperSea{0.05f, 0.13f, 0.21f};
            const glm::vec3 seaTarget = shallowSea + (deeperSea - shallowSea) * smooth01(2.0f, 26.0f, depth);
            col = col + (seaTarget - col) * shelfW;
        }
        return col;
    }

    [[nodiscard]] glm::vec3 waterTintAt(i32 lx, i32 lz) const noexcept {
        const std::size_t idx = indexOf(
            std::clamp(lx, 0, kChunkSize - 1),
            std::clamp(lz, 0, kChunkSize - 1));
        return computeContinuousWaterTint(
            temperature[idx],
            moisture[idx],
            weirdness[idx],
            waterSurfaceY[idx],
            waterDepth[idx],
            biome[idx],
            waterPoolType[idx],
            acidIntensity[idx]);
    }
};

} // namespace voxel
