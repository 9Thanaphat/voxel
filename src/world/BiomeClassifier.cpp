#include "world/BiomeClassifier.hpp"

#include "world/ContinentSim.hpp"
#include "world/ErosionGrid.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace voxel {

namespace {

[[nodiscard]] inline f32 clamp01(f32 v) noexcept {
    return std::clamp(v, 0.0f, 1.0f);
}

[[nodiscard]] inline u64 hashVolcCell(i32 gx, i32 gz, u32 seed) noexcept {
    u64 h = static_cast<u64>(static_cast<u32>(gx)) * 0x9E3779B97F4A7C15ULL ^
            static_cast<u64>(static_cast<u32>(gz)) * 0xBF58476D1CE4E5B9ULL ^
            (static_cast<u64>(seed) * 0x94D049BB133111EBULL);
    h ^= (h >> 30U);
    h *= 0xBF58476D1CE4E5B9ULL;
    h ^= (h >> 27U);
    h *= 0x94D049BB133111EBULL;
    return h ^ (h >> 31U);
}

[[nodiscard]] inline f32 hash01(u64 h, u32 shift) noexcept {
    return static_cast<f32>((h >> shift) & 0xFFFFU) / 65535.0f;
}

/// Smooth soft-box distance: 0 inside [lo, hi], linear ramp outside normalized by `scale`.
[[nodiscard]] inline f32 rangePenalty(f32 v, f32 lo, f32 hi, f32 scale) noexcept {
    if (v < lo) return (lo - v) / scale;
    if (v > hi) return (v - hi) / scale;
    return 0.0f;
}

[[nodiscard]] inline f32 minPenalty(f32 v, f32 lo, f32 scale) noexcept {
    return (v < lo) ? ((lo - v) / scale) : 0.0f;
}

[[nodiscard]] inline f32 maxPenalty(f32 v, f32 hi, f32 scale) noexcept {
    return (v > hi) ? ((v - hi) / scale) : 0.0f;
}

struct TopTwoBiomes {
    BiomeId first = BiomeId::Meadow;
    BiomeId second = BiomeId::Meadow;
    f32 d1 = 1e9f;
    f32 d2 = 1e9f;

    void consider(BiomeId b, f32 dist) noexcept {
        if (dist < d1) {
            d2 = d1;
            second = first;
            d1 = dist;
            first = b;
        } else if (dist < d2 && b != first) {
            d2 = dist;
            second = b;
        }
    }
};

} // namespace

VolcanicProvinceSample evaluateVolcanicProvince(
    f32 wx,
    f32 wz,
    f32 coastSignedM,
    u32 worldSeed) noexcept {
    VolcanicProvinceSample out{};

    // Suppress volcanic cones right on the open ocean shelf or starter spawn sanctuary (< 1.7 km)
    if (coastSignedM < -60.0f) {
        return out;
    }
    const f32 awaySpawn = erosionSmoothstep(1550.0f, 2450.0f, std::hypot(wx, wz));
    if (awaySpawn <= 0.001f) {
        return out;
    }

    // 3-scale organic domain warp so basalt lava tongues finger naturally into valleys (ZERO straight lines!)
    const f32 warpX =
        erosionFbm2D(wx / 320.0f + 13.7f, wz / 320.0f - 21.1f, 2, worldSeed ^ 0x501CA11U) * 145.0f +
        erosionFbm2D(wx / 78.0f  - 9.2f,  wz / 78.0f  + 17.5f, 2, worldSeed ^ 0x501CA12U) * 38.0f +
        erosionFbm2D(wx / 20.0f  + 3.1f,  wz / 20.0f  - 6.4f,  1, worldSeed ^ 0x501CA13U) * 9.0f;
    const f32 warpZ =
        erosionFbm2D(wx / 320.0f - 27.4f, wz / 320.0f + 15.8f, 2, worldSeed ^ 0x501CA14U) * 145.0f +
        erosionFbm2D(wx / 78.0f  + 31.6f, wz / 78.0f  - 12.9f, 2, worldSeed ^ 0x501CA15U) * 38.0f +
        erosionFbm2D(wx / 20.0f  - 14.3f, wz / 20.0f  + 8.7f,  1, worldSeed ^ 0x501CA16U) * 9.0f;

    constexpr f32 kCellM = 4800.0f;
    const i32 baseGx = static_cast<i32>(std::floor(wx / kCellM));
    const i32 baseGz = static_cast<i32>(std::floor(wz / kCellM));

    // Only inspect nearby lattice cells (bounding check keeps this O(1) & ultra-fast!)
    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            const i32 gx = baseGx + dx;
            const i32 gz = baseGz + dz;
            const u64 h = hashVolcCell(gx, gz, worldSeed);

            // ~70% of tectonic cells host a volcanic complex
            if (hash01(h, 0U) > 0.70f) {
                continue;
            }

            const f32 cx = (static_cast<f32>(gx) + 0.18f + hash01(h, 16U) * 0.64f) * kCellM;
            const f32 cz = (static_cast<f32>(gz) + 0.18f + hash01(h, 32U) * 0.64f) * kCellM;
            if (std::hypot(cx, cz) < 2200.0f) {
                continue;
            }

            const f32 radiusM = 760.0f + hash01(h, 48U) * 440.0f; // 760..1200 m Stratovolcano footprint
            const f32 maxReachM = radiusM * 1.48f;
            const f32 rawDist = std::hypot(wx - cx, wz - cz);
            if (rawDist > maxReachM + 190.0f) {
                continue;
            }

            // Tectonic coupling: ONLY activate on continental landmasses inside active tectonic belts!
            const PlanetaryClimateSample vpc = samplePlanetaryField(cx, cz, worldSeed);
            if (vpc.plateCont < 0.02f || vpc.reliefScale < 0.14f || vpc.rawTemp01 < 0.22f) {
                continue;
            }

            const f32 relX = (wx + warpX) - cx;
            const f32 relZ = (wz + warpZ) - cz;
            const f32 wDist = std::hypot(relX, relZ);

            // Angular basalt lava-flow ribs radiating organically down the volcano flanks
            const f32 ang = std::atan2(relZ, relX);
            const f32 angN = erosionRidged2D(
                std::cos(ang) * 1.65f + static_cast<f32>(gx) * 3.7f,
                std::sin(ang) * 1.65f - static_cast<f32>(gz) * 2.9f,
                3,
                worldSeed ^ 0x501CA22U);
            const f32 radialRib = 0.84f + 0.30f * angN;
            const f32 u = wDist / std::max(1.0f, radiusM * radialRib);
            if (u >= 1.38f) {
                continue;
            }

            // 1. Stratovolcano Cone + Recessed Caldera Bowl + Radial Lava Ribs (Choice 1A!)
            const f32 peakHeightM = 62.0f + hash01(h ^ 0xA5A5ULL, 8U) * 62.0f; // +62..124 m volcano!
            const f32 flankProfile = std::pow(1.0f - erosionSmoothstep(0.24f, 1.02f, u), 1.48f);
            const f32 lavaRidgeLift = angN * 14.0f * (1.0f - erosionSmoothstep(0.32f, 0.96f, u)) *
                                      erosionSmoothstep(0.18f, 0.36f, u);
            // Jagged caldera rim crest around u ~ 0.28, dipping -32..-48m into a dramatic ash/basalt crater bowl
            const f32 rimCrest = std::exp(-std::pow((u - 0.29f) / 0.11f, 2.0f)) * (14.0f + 10.0f * angN);
            const f32 craterDip = (1.0f - erosionSmoothstep(0.10f, 0.28f, u)) * (peakHeightM * 0.44f);
            const f32 coastGuard = erosionSmoothstep(-20.0f, 140.0f, coastSignedM);
            const f32 hDelta = (flankProfile * peakHeightM + lavaRidgeLift + rimCrest - craterDip) * awaySpawn * coastGuard;

            // 2. Concentric Geologic Zones: Core -> Geothermal Foothills -> Wide Scorched Ash-Fall Buffer
            const f32 coreW = (1.0f - erosionSmoothstep(0.42f, 0.72f, u)) * awaySpawn * coastGuard;
            const f32 craterFloor = (1.0f - erosionSmoothstep(0.08f, 0.22f, u)) * awaySpawn * coastGuard;
            const f32 foothillGeo =
                erosionSmoothstep(0.56f, 0.74f, u) * (1.0f - erosionSmoothstep(0.88f, 1.12f, u));
            const f32 geoW = std::max(foothillGeo, craterFloor * 0.85f) * awaySpawn * coastGuard;
            // Wide 240-400m scorched buffer extending smoothly well past the lava apron into neighboring forests!
            const f32 scorchW = (1.0f - erosionSmoothstep(0.62f, 1.38f, u)) * awaySpawn * coastGuard;

            out.heightDeltaM = std::max(out.heightDeltaM, hDelta);
            out.coreIntensity01 = std::max(out.coreIntensity01, coreW);
            out.geothermal01 = std::max(out.geothermal01, geoW);
            out.scorchFactor01 = std::max(out.scorchFactor01, scorchW);
            out.calderaFloor01 = std::max(out.calderaFloor01, craterFloor);
        }
    }

    return out;
}

BiomeClassification classifyEarthBiome(const BiomeQueryInput& in) noexcept {
    BiomeClassification out{};
    out.scorchFactor01 = clamp01(in.scorchFactor01);
    const u32 wSeed = in.worldSeed;

    // 1. Multi-Scale Organic Domain Warping (320m + 75m + 18m) -> ZERO ruler-straight biome lines!
    const f32 macroW = erosionFbm2D(in.wx / 320.0f + 11.3f, in.wz / 320.0f - 7.1f, 2, wSeed ^ 0xB1011U);
    const f32 mesoW  = erosionFbm2D(in.wx / 75.0f  - 19.4f, in.wz / 75.0f  + 23.2f, 2, wSeed ^ 0xB1012U);
    const f32 microW = erosionFbm2D(in.wx / 18.0f  + 5.7f,  in.wz / 18.0f  - 13.8f, 1, wSeed ^ 0xB1013U);

    const f32 macroB = erosionFbm2D(in.wx / 320.0f - 37.9f, in.wz / 320.0f + 29.5f, 2, wSeed ^ 0xB1021U);
    const f32 mesoB  = erosionFbm2D(in.wx / 75.0f  + 41.2f, in.wz / 75.0f  - 16.4f, 2, wSeed ^ 0xB1022U);
    const f32 microB = erosionFbm2D(in.wx / 18.0f  - 21.6f, in.wz / 18.0f  + 9.3f,  1, wSeed ^ 0xB1023U);

    const f32 wA = macroW * 0.042f + mesoW * 0.022f + microW * 0.008f;
    const f32 wBNoise = macroB * 0.042f + mesoB * 0.022f + microB * 0.008f;

    const f32 tB = clamp01(in.lapseTemp01 + wA);
    const f32 mB = clamp01(in.ripMoist01 + wBNoise);
    const f32 fB = clamp01(in.forest01 + wBNoise * 1.15f);
    const f32 wB = in.weirdness + wA * 1.55f;
    const f32 elev = in.elevAboveSea;
    const f32 snowElev = elev + wA * 240.0f;
    const f32 coast = in.coastSignedM + (macroW * 16.0f + mesoW * 7.0f);

    const bool isInlandSwamp = (coast > 40.0f && elev <= 11.0f && mB > 0.66f && tB > 0.33f && tB <= 0.60f);
    const bool isCoastalMangrove = (coast > -6.0f && coast < 58.0f && elev <= 7.8f && tB > 0.57f && mB > 0.51f);
    const f32 climateSnowLine = 128.0f + std::max(0.0f, in.rawTemp01 - 0.35f) * 280.0f;

    // -------------------------------------------------------------------------
    // Domain 1: Saltwater Ocean (FrozenOcean, CoralReef, Ocean, DeepOcean)
    // -------------------------------------------------------------------------
    if (in.hasWater && in.poolType == WaterPoolType::SaltWater) {
        TopTwoBiomes top{};
        top.consider(BiomeId::FrozenOcean, minPenalty(0.23f - tB, 0.0f, 0.07f) + (tB < 0.23f ? 0.0f : 1.0f + (tB - 0.23f) * 8.0f));
        const f32 reefDist =
            maxPenalty(in.waterDepth, 20.0f, 7.0f) +
            minPenalty(tB, 0.57f, 0.08f) +
            (isCoastalMangrove ? 4.0f : 0.0f);
        top.consider(BiomeId::CoralReef, reefDist + 0.04f);
        const f32 deepPenalty =
            (in.waterDepth > 28.0f || coast < -220.0f)
                ? 0.05f
                : (minPenalty(in.waterDepth, 28.0f, 10.0f) * 0.7f + minPenalty(-coast, 220.0f, 90.0f) * 0.7f + 0.12f);
        top.consider(BiomeId::DeepOcean, deepPenalty);
        top.consider(BiomeId::Ocean, 0.14f + (in.waterDepth > 32.0f ? (in.waterDepth - 32.0f) * 0.04f : 0.0f));

        out.primaryBiome = top.first;
        out.secondaryBiome = top.second;
        out.ecotoneBlend01 = 0.5f * (1.0f - erosionSmoothstep(0.0f, 0.24f, std::max(0.0f, top.d2 - top.d1)));
        return out;
    }

    // -------------------------------------------------------------------------
    // Domain 2: Inland Lakes (GeothermalSprings, MangroveSwamp, Swamp, Lake)
    // -------------------------------------------------------------------------
    if (in.hasWater && in.isInlandLake) {
        if ((in.geothermal01 > 0.30f || in.volcCore01 > 0.35f) && elev < 95.0f) {
            out.primaryBiome = BiomeId::GeothermalSprings;
            out.secondaryBiome = BiomeId::Lake;
            out.ecotoneBlend01 = 0.5f * (1.0f - erosionSmoothstep(0.30f, 0.65f, std::max(in.geothermal01, in.volcCore01)));
            out.promoteHotSpringWater = true;
            return out;
        }
        if (isCoastalMangrove) {
            out.primaryBiome = BiomeId::MangroveSwamp;
            out.secondaryBiome = BiomeId::Lake;
            out.ecotoneBlend01 = 0.18f;
            return out;
        }
        out.primaryBiome = isInlandSwamp ? BiomeId::Swamp : BiomeId::Lake;
        out.secondaryBiome = isInlandSwamp ? BiomeId::Lake : BiomeId::Swamp;
        out.ecotoneBlend01 = 0.0f;
        return out;
    }

    // -------------------------------------------------------------------------
    // Domain 3 + 4: Unified Continuous 6D Multi-Axis Land Biome Fitness
    //               (Wide 70-120m Organic Ecotones Across ALL Land Biomes!)
    // -------------------------------------------------------------------------
    TopTwoBiomes top{};

    // --- A. Volcanic Stratovolcano & Geothermal Foothills ---
    // Active volcanic heat overrides SnowPeaks on the sculpted caldera/cone and smoothly blends into
    // GeothermalSprings foothills and scorched Deadwood forests across a 100-180m warped lava apron!
    if (in.volcCore01 > 0.14f) {
        const f32 volcScore = minPenalty(in.volcCore01, 0.56f, 0.26f) + 0.015f;
        top.consider(BiomeId::VolcanicWasteland, volcScore);
    }
    if (in.geothermal01 > 0.18f) {
        const f32 geoScore =
            minPenalty(in.geothermal01, 0.62f, 0.26f) +
            maxPenalty(elev, 115.0f, 45.0f) * 0.35f + 0.025f;
        top.consider(BiomeId::GeothermalSprings, geoScore);
    }

    // --- B. Polar, Glacial & Alpine Vertical Zonation ---
    if (snowElev >= climateSnowLine - 28.0f || (snowElev >= 96.0f && tB < 0.28f)) {
        const f32 sLine = (tB < 0.24f) ? std::min(climateSnowLine, 112.0f) : climateSnowLine;
        const f32 spScore = minPenalty(snowElev, sLine, 26.0f) + 0.04f;
        top.consider(BiomeId::SnowPeaks, spScore);
    }
    if (tB < 0.24f && elev < 132.0f) {
        const f32 glScore = maxPenalty(tB, 0.16f, 0.055f) + maxPenalty(elev, 116.0f, 22.0f) + 0.07f;
        top.consider(BiomeId::GlacierIceSheet, glScore);
    }
    if (snowElev >= climateSnowLine - 78.0f && tB < 0.48f) {
        const f32 atScore =
            rangePenalty(snowElev, climateSnowLine - 58.0f, climateSnowLine - 2.0f, 24.0f) +
            maxPenalty(tB, 0.42f, 0.08f) + 0.10f;
        top.consider(BiomeId::AlpineTundra, atScore);
    }
    if (tB < 0.31f && elev < 90.0f) {
        const f32 ptScore =
            rangePenalty(tB, 0.16f, 0.245f, 0.06f) +
            maxPenalty(elev, 74.0f, 22.0f) + 0.12f;
        top.consider(BiomeId::PolarTundra, ptScore);
    }

    // --- C. Coastal Margin Landforms (Mangrove, Chalk Cliffs, Rocky Coast, Beach) ---
    if (coast < 74.0f && elev <= 14.0f && tB > 0.50f && mB > 0.42f) {
        const f32 mgScore =
            rangePenalty(coast, -6.0f, 56.0f, 22.0f) +
            maxPenalty(elev, 7.5f, 5.5f) +
            minPenalty(tB, 0.57f, 0.07f) +
            minPenalty(mB, 0.51f, 0.08f) + 0.06f;
        top.consider(BiomeId::MangroveSwamp, mgScore);
    }
    if (in.chalkWeight > 0.14f && coast < 92.0f && elev > 2.5f) {
        const f32 ckScore =
            minPenalty(in.chalkWeight, 0.36f, 0.22f) +
            maxPenalty(coast, 70.0f, 24.0f) +
            minPenalty(elev, 5.0f, 4.5f) + 0.07f;
        top.consider(BiomeId::ChalkCliffs, ckScore);
    }
    if (coast < 68.0f && elev > 4.5f) {
        const f32 rcTempOrW = std::min(maxPenalty(tB, 0.38f, 0.08f), minPenalty(wB, 0.24f, 0.14f));
        const f32 rcScore =
            maxPenalty(coast, 52.0f, 22.0f) +
            minPenalty(elev, 7.0f, 5.0f) +
            rcTempOrW + 0.11f;
        top.consider(BiomeId::RockyCoast, rcScore);
    }
    if (coast < 64.0f && elev <= 6.5f) {
        const f32 bchScore =
            maxPenalty(coast, 46.0f, 22.0f) +
            maxPenalty(elev, 2.8f, 3.2f) + 0.10f;
        top.consider(BiomeId::Beach, bchScore);
    }

    // --- D. Arid Deserts, Salt Flats, Badlands & Desert Oases ---
    const f32 oasisRim = std::max(
        in.riparianFactor,
        in.lakeProx * (1.0f - erosionSmoothstep(10.0f, 24.0f, elev)));
    if (tB > 0.50f && in.rawMoist01 < 0.42f && oasisRim > 0.08f) {
        const f32 oaScore =
            minPenalty(tB, 0.58f, 0.08f) +
            maxPenalty(in.rawMoist01, 0.34f, 0.08f) +
            minPenalty(oasisRim, 0.28f, 0.20f) + 0.08f;
        top.consider(BiomeId::DesertOasis, oaScore);
    }
    if (tB > 0.50f && mB < 0.44f) {
        const f32 aridBase = minPenalty(tB, 0.60f, 0.08f) + maxPenalty(mB, 0.33f, 0.08f);
        // Badlands (arid mesas > 24m)
        top.consider(BiomeId::Badlands, aridBase + minPenalty(elev, 24.0f, 10.0f) + 0.14f);
        // Salt Flats (mirror-flat evaporite basin)
        top.consider(
            BiomeId::SaltFlats,
            aridBase + maxPenalty(mB, 0.27f, 0.07f) + minPenalty(wB, 0.16f, 0.12f) + maxPenalty(elev, 19.0f, 8.0f) + 0.15f);
        // Red Desert (iron-oxide outback)
        top.consider(
            BiomeId::RedDesert,
            aridBase + maxPenalty(wB, -0.06f, 0.14f) + maxPenalty(elev, 25.0f, 10.0f) + 0.16f);
        // Classic Golden Sand Desert
        top.consider(
            BiomeId::Desert,
            aridBase + rangePenalty(wB, -0.06f, 0.18f, 0.16f) + maxPenalty(elev, 25.0f, 10.0f) + 0.17f);
    }

    // --- E. Karst Peaks (Guilin / Ha Long Limestone Towers) ---
    if (in.karstWeight > 0.15f && elev > 8.0f) {
        const f32 ksScore =
            minPenalty(in.karstWeight, 0.36f, 0.20f) +
            minPenalty(elev, 14.0f, 10.0f) + 0.13f;
        top.consider(BiomeId::KarstPeaks, ksScore);
    }

    // --- F. Tropical Jungles, Bamboo Groves & Inland Swamps ---
    if (tB > 0.44f && mB > 0.46f) {
        top.consider(
            BiomeId::BambooForest,
            minPenalty(tB, 0.52f, 0.08f) + minPenalty(mB, 0.58f, 0.09f) + minPenalty(wB, 0.12f, 0.14f) + 0.16f);
        top.consider(
            BiomeId::TropicalRainforest,
            minPenalty(tB, 0.60f, 0.08f) + minPenalty(mB, 0.54f, 0.09f) + maxPenalty(wB, 0.14f, 0.16f) + 0.17f);
    }
    if (coast > 28.0f && elev <= 18.0f && mB > 0.56f && tB > 0.26f && tB < 0.68f) {
        const f32 swScore =
            minPenalty(coast, 42.0f, 18.0f) +
            maxPenalty(elev, 10.5f, 6.5f) +
            minPenalty(mB, 0.66f, 0.08f) +
            rangePenalty(tB, 0.34f, 0.60f, 0.08f) + 0.15f;
        top.consider(BiomeId::Swamp, swScore);
    }

    // --- G. Warm Dry Mediterranean & Savanna ---
    if (tB > 0.46f && mB > 0.24f && mB < 0.56f) {
        const f32 warmSemi = minPenalty(tB, 0.55f, 0.08f) + rangePenalty(mB, 0.32f, 0.45f, 0.08f);
        top.consider(BiomeId::MediterraneanChaparral, warmSemi + maxPenalty(wB, -0.04f, 0.14f) + 0.19f);
        top.consider(BiomeId::Savanna,                warmSemi + minPenalty(wB, -0.04f, 0.14f) + 0.20f);
    }

    // --- H. Highland Moor & Boreal Taiga ---
    if (elev > 34.0f && elev < 126.0f) {
        const f32 hmScore =
            rangePenalty(elev, 46.0f, 108.0f, 16.0f) +
            maxPenalty(mB, 0.48f, 0.10f) +
            maxPenalty(fB, 0.48f, 0.10f) + 0.19f;
        top.consider(BiomeId::HighlandMoor, hmScore);
    }
    {
        const f32 taigaColdOrHigh = std::min(maxPenalty(tB, 0.34f, 0.08f), minPenalty(elev, 74.0f, 18.0f));
        top.consider(BiomeId::Taiga, taigaColdOrHigh + 0.21f);
    }

    // --- I. Temperate Forests, Groves, Prairies & Meadows ---
    top.consider(
        BiomeId::RedwoodForest,
        minPenalty(mB, 0.60f, 0.09f) + minPenalty(fB, 0.38f, 0.10f) + rangePenalty(tB, 0.32f, 0.58f, 0.09f) + 0.22f);
    top.consider(
        BiomeId::AutumnForest,
        maxPenalty(wB, -0.18f, 0.14f) + rangePenalty(tB, 0.33f, 0.56f, 0.08f) +
            minPenalty(mB, 0.36f, 0.09f) + minPenalty(fB, 0.34f, 0.10f) + 0.22f);
    top.consider(
        BiomeId::CherryBlossomGrove,
        minPenalty(wB, 0.22f, 0.14f) + rangePenalty(tB, 0.35f, 0.62f, 0.08f) +
            minPenalty(mB, 0.38f, 0.09f) + rangePenalty(elev, 16.0f, 76.0f, 12.0f) + 0.21f);
    top.consider(
        BiomeId::FlowerValley,
        minPenalty(wB, 0.20f, 0.14f) + rangePenalty(tB, 0.35f, 0.64f, 0.08f) +
            minPenalty(mB, 0.40f, 0.09f) + maxPenalty(elev, 58.0f, 14.0f) + 0.23f);
    top.consider(
        BiomeId::BirchForest,
        rangePenalty(tB, 0.34f, 0.52f, 0.08f) + rangePenalty(mB, 0.42f, 0.62f, 0.09f) +
            minPenalty(fB, 0.42f, 0.10f) + rangePenalty(wB, -0.14f, 0.16f, 0.14f) + 0.24f);
    top.consider(
        BiomeId::SteppePrairie,
        rangePenalty(tB, 0.36f, 0.58f, 0.08f) + maxPenalty(mB, 0.42f, 0.09f) +
            maxPenalty(fB, 0.44f, 0.10f) + 0.24f);
    top.consider(
        BiomeId::TemperateForest,
        minPenalty(fB, 0.46f, 0.11f) + rangePenalty(tB, 0.32f, 0.60f, 0.10f) + 0.26f);
    top.consider(
        BiomeId::Meadow,
        maxPenalty(fB, 0.48f, 0.14f) + rangePenalty(tB, 0.32f, 0.62f, 0.12f) + 0.27f);

    out.primaryBiome = top.first;
    out.secondaryBiome = top.second;

    // Wide realistic 70-120m ecotone transition band (Choice 2A):
    // Smoothly ramps from 0.0 (pure biome core) up to 0.5 (exact midpoint between primary & secondary)
    constexpr f32 kEcotoneMargin = 0.26f;
    const f32 margin = std::max(0.0f, top.d2 - top.d1);
    out.ecotoneBlend01 = (out.secondaryBiome != out.primaryBiome)
        ? (0.5f * (1.0f - erosionSmoothstep(0.0f, kEcotoneMargin, margin)))
        : 0.0f;

    if (out.primaryBiome == BiomeId::Swamp) {
        out.peatWeight = erosionSmoothstep(0.64f, 0.78f, mB);
    } else if (out.primaryBiome == BiomeId::MangroveSwamp) {
        out.peatWeight = erosionSmoothstep(0.50f, 0.72f, mB);
    }

    return out;
}

} // namespace voxel
