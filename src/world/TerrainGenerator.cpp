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
    FastNoiseLite warp;
    FastNoiseLite cont;
    FastNoiseLite erosion;
    FastNoiseLite pv;
    FastNoiseLite detail;
    FastNoiseLite temp;
    FastNoiseLite moist;
    FastNoiseLite weirdness;
    FastNoiseLite forest;
    FastNoiseLite duneWarp;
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

/// Analytical 2D value noise returning {value in [0..1], (dVal/dx, dVal/dz)} for Gradient-Weighted Erosion FBM!
[[nodiscard]] inline std::pair<f32, glm::vec2> valueNoise2DWithDeriv(f32 x, f32 z, u64 seed) noexcept {
    const i32 xi = static_cast<i32>(std::floor(x));
    const i32 zi = static_cast<i32>(std::floor(z));
    const f32 fx = x - static_cast<f32>(xi);
    const f32 fz = z - static_cast<f32>(zi);

    // Quintic C2 smoothstep & exact derivative
    const f32 ux = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f);
    const f32 uz = fz * fz * fz * (fz * (fz * 6.0f - 15.0f) + 10.0f);
    const f32 dux = 30.0f * fx * fx * (fx - 1.0f) * (fx - 1.0f);
    const f32 duz = 30.0f * fz * fz * (fz - 1.0f) * (fz - 1.0f);

    const f32 a = hashTo01(hash2U64(xi,     zi,     seed));
    const f32 b = hashTo01(hash2U64(xi + 1, zi,     seed));
    const f32 c = hashTo01(hash2U64(xi,     zi + 1, seed));
    const f32 d = hashTo01(hash2U64(xi + 1, zi + 1, seed));

    const f32 k0 = a;
    const f32 k1 = b - a;
    const f32 k2 = c - a;
    const f32 k3 = a - b - c + d;

    const f32 val = k0 + k1 * ux + k2 * uz + k3 * ux * uz;
    const glm::vec2 deriv{
        (k1 + k3 * uz) * dux,
        (k2 + k3 * ux) * duz,
    };
    return {val, deriv};
}

/// Analytical Gradient-Weighted Erosion FBM (De Carpentier / Inigo Quilez style):
/// Sharpens alpine arêtes while carving realistic dendritic flank gullies & smooth concave valley aprons!
[[nodiscard]] f32 evalErodedMountainFbm(f32 qx, f32 qz, i32 seed) noexcept {
    f32 sum = 0.0f;
    f32 norm = 0.0f;
    f32 amp = 0.54f;
    f32 freq = 0.00058f; // ~1.72km macro massif wavelength (WorldGen v2 expanded scale!)
    glm::vec2 gradSum{0.0f};
    const u64 baseSeed = static_cast<u64>(static_cast<u32>(seed)) ^ 0x517CC1B727220A95ULL;

    for (i32 oct = 0; oct < 5; ++oct) {
        const auto [val, dVal] = valueNoise2DWithDeriv(qx * freq, qz * freq, baseSeed + static_cast<u64>(oct) * 977ULL);
        // Sharp ridged fold with signed derivative chain rule
        const f32 centered = val * 2.0f - 1.0f;
        const f32 ridge = 1.0f - std::abs(centered);
        const f32 signD = (centered >= 0.0f) ? -2.0f : 2.0f;
        gradSum += dVal * (signD * amp);

        const f32 gradSq = gradSum.x * gradSum.x + gradSum.y * gradSum.y;
        const f32 erosionDamp = 1.0f / (1.0f + 1.80f * gradSq);
        const f32 ridgeShaped = ridge * ridge;

        const f32 w = amp * (0.40f + 0.60f * erosionDamp);
        sum += ridgeShaped * w;
        norm += amp;

        // Subtle octave rotation breaks axis-aligned grid artifacts completely!
        const f32 rx = qx * 0.80f - qz * 0.60f;
        const f32 rz = qx * 0.60f + qz * 0.80f;
        qx = rx;
        qz = rz;
        freq *= 2.03f;
        amp *= 0.48f;
    }
    return std::clamp(sum / std::max(norm, 1e-4f), 0.0f, 1.0f);
}

[[nodiscard]] std::shared_ptr<const TerrainNoiseCache> buildNoiseCache(i32 seed) {
    auto n = std::make_shared<TerrainNoiseCache>();
    n->seed = seed;

    n->warp.SetSeed(seed + 57);
    n->warp.SetDomainWarpType(FastNoiseLite::DomainWarpType_OpenSimplex2);
    n->warp.SetDomainWarpAmp(185.0f);
    n->warp.SetFrequency(0.00056f);
    n->warp.SetFractalType(FastNoiseLite::FractalType_DomainWarpProgressive);
    n->warp.SetFractalOctaves(2);

    n->cont.SetSeed(seed);
    n->cont.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->cont.SetFractalType(FastNoiseLite::FractalType_FBm);
    n->cont.SetFractalOctaves(4);
    n->cont.SetFrequency(0.000047f); // Planetary-scale oceans (~15-24km) & massive continents (~12-20km)!

    n->erosion.SetSeed(seed + 157);
    n->erosion.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->erosion.SetFractalType(FastNoiseLite::FractalType_FBm);
    n->erosion.SetFractalOctaves(3);
    n->erosion.SetFrequency(0.00046f); // ~1.8x wider plains & mountain belts!

    n->pv.SetSeed(seed + 101);
    n->pv.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->pv.SetFractalType(FastNoiseLite::FractalType_FBm);
    n->pv.SetFractalOctaves(3);
    n->pv.SetFrequency(0.00052f); // Sweeping glacial U-valleys & alpine chains!

    n->detail.SetSeed(seed + 211);
    n->detail.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->detail.SetFractalType(FastNoiseLite::FractalType_FBm);
    n->detail.SetFractalOctaves(3);
    n->detail.SetFrequency(0.012f);

    n->temp.SetSeed(seed + 401);
    n->temp.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->temp.SetFrequency(0.00018f); // Expanded ~4.0-6.0km macro Earth climate & biome zones!

    n->moist.SetSeed(seed + 503);
    n->moist.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->moist.SetFrequency(0.00019f);

    n->weirdness.SetSeed(seed + 577);
    n->weirdness.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->weirdness.SetFractalType(FastNoiseLite::FractalType_FBm);
    n->weirdness.SetFractalOctaves(2);
    n->weirdness.SetFrequency(0.00034f);

    n->forest.SetSeed(seed + 613);
    n->forest.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->forest.SetFrequency(0.0024f);

    n->duneWarp.SetSeed(seed + 647);
    n->duneWarp.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->duneWarp.SetFrequency(0.0065f);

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

struct MacroGeoSample {
    f32 height = 0.0f;
    f32 cont = 0.0f;
    f32 erosion = 0.5f;
    f32 pv = 0.0f;
    f32 rawTemp = 0.5f;
    f32 rawMoist = 0.5f;
    f32 weirdness = 0.0f;
    f32 fjordWeight = 0.0f;
    f32 badlandsWeight = 0.0f;
    f32 cuestaWeight = 0.0f;
    f32 alpineSpineWeight = 0.0f;
};

/// Smooth mesa terrace transfer function for Badlands stepped plateaus & flat-topped canyons.
[[nodiscard]] inline f32 applyMesaTerracing(f32 h, f32 stepMeters) noexcept {
    const f32 scaled = h / stepMeters;
    const f32 fl = std::floor(scaled);
    const f32 fr = scaled - fl;
    // Flat tabletop across [0..0.64], crisp stepped cliff riser across [0.64..0.96]
    const f32 riser = smoothstepF(0.64f, 0.96f, fr);
    return (fl + riser) * stepMeters;
}

/// Core geomorphology & biome-sculpted heightfield (100% continuous across all biome borders!).
[[nodiscard]] MacroGeoSample evalMacroGeo(
    const TerrainNoiseCache& n,
    f32 mountainScale,
    f32 wx,
    f32 wz) noexcept {
    MacroGeoSample out{};
    f32 qx = wx;
    f32 qz = wz;
    n.warp.DomainWarp(qx, qz);

    const f32 c = n.cont.GetNoise(qx, qz);                    // [-1..1] ocean -> continent
    const f32 e = (n.erosion.GetNoise(qx, qz) + 1.0f) * 0.5f; // [0..1] 0=tectonic peaks, 1=broad plains
    const f32 pvRaw = n.pv.GetNoise(qx, qz);                  // [-1..1]
    // Folded Peaks-and-Valleys spline (Minecraft 1.18+): creates U-shaped valleys between tall mountain ranges!
    const f32 pv = 1.0f - std::abs(3.0f * std::abs(pvRaw) - 2.0f);
    const f32 rawTemp = (n.temp.GetNoise(qx, qz) + 1.0f) * 0.5f;
    const f32 rawMoist = (n.moist.GetNoise(qx, qz) + 1.0f) * 0.5f;
    const f32 weird = n.weirdness.GetNoise(qx, qz);
    const f32 d = n.detail.GetNoise(wx, wz);

    out.cont = c;
    out.erosion = e;
    out.pv = pv;
    out.rawTemp = rawTemp;
    out.rawMoist = rawMoist;
    out.weirdness = weird;

    // 1. Continentalness spline: 1,000m Deep Ocean abyssal trenches (<-0.35), wide Continental Shelf (-0.35..-0.02),
    //    crisp natural Coastal Beach (~25-65m wide: -0.02..+0.016), and Massive Continents (>=+0.016)!
    const f32 plainsMask = smoothstepF(0.38f, 0.54f, e);
    f32 baseH = 0.0f;
    if (c < -0.35f) {
        // Deep Ocean continental slope -> abyssal plain -> 1,000m Hadal Trench (-1000m .. -36m, exact C0 match!)
        const f32 t = smoothstepF(-0.92f, -0.35f, c);
        const f32 trench = smoothstepF(-0.68f, -0.94f, c) * 240.0f;
        baseH = -36.0f - std::pow(1.0f - t, 1.45f) * 724.0f - trench;
    } else if (c < -0.02f) {
        // Wide Continental Shelf gently rising from deep ocean (-36m .. -1.2m, exact C0 match!)
        const f32 t = smoothstepF(-0.35f, -0.02f, c);
        baseH = -36.0f + t * 34.8f;
    } else if (c < 0.016f) {
        // Crisp Coastal Beach & Shoreline margin (-1.2m .. +4.5m -> realistic ~25-65m beach strip, NOT continent-wide!)
        const f32 t = smoothstepF(-0.02f, 0.016f, c);
        baseH = -1.2f + t * 5.7f;
    } else if (c < 0.40f) {
        // Continental lowlands, inland lakes, and sweeping walkable plains (Y ~ 4.5..14m)
        const f32 t = smoothstepF(0.016f, 0.40f, c);
        const f32 plainElev = 4.5f + t * 9.5f;
        const f32 hillElev = 4.5f + t * 20.5f;
        baseH = hillElev + (plainElev - hillElev) * plainsMask;
    } else {
        // Continental interior plateaus & foothills
        const f32 t = smoothstepF(0.40f, 0.92f, c);
        const f32 highPlain = 14.0f + t * 12.0f;
        const f32 highlandBase = 25.0f + t * 42.0f;
        baseH = highlandBase + (highPlain - highlandBase) * plainsMask;
    }

    // 2. Analytical Gradient-Weighted Eroded Mountain Massifs + Folded PV Valley Carve!
    //    Fast-path skip 5-octave erosion FBM on deep ocean & flat plains (identical output, ~2.5x faster!)
    const f32 inlandMask = smoothstepF(0.022f, 0.22f, c);
    const f32 coastBand = smoothstepF(-0.03f, 0.005f, c) * (1.0f - smoothstepF(0.025f, 0.065f, c));
    const f32 fjordW = coastBand * smoothstepF(0.18f, 0.48f, weird);
    out.fjordWeight = fjordW;

    f32 erodedRidge = 0.0f;
    f32 mountainH = 0.0f;
    if ((inlandMask > 0.001f && e < 0.62f) || fjordW > 0.001f) {
        erodedRidge = smoothstepF(0.08f, 0.65f, evalErodedMountainFbm(qx, qz, n.seed));
        if (inlandMask > 0.001f && e < 0.62f) {
            const f32 peakFactor = std::pow(smoothstepF(0.50f, 0.10f, e), 1.12f);
            const f32 pvLift = smoothstepF(-0.55f, 0.72f, pv);

            // 2a. Anisotropic Folded Alpine Spine Chains (2.5-6km tectonic mountain belts!)
            const u64 spineSeed = static_cast<u64>(static_cast<u32>(n.seed)) ^ 0x71E92A4C55B13077ULL;
            const f32 strikeX = (qx * 0.88f + qz * 0.47f) * 0.00054f;
            const f32 strikeZ = (-qx * 0.47f + qz * 0.88f) * 0.00022f;
            const f32 spineRaw = valueNoise2DWithDeriv(strikeX, strikeZ, spineSeed).first * 2.0f - 1.0f;
            const f32 spineRidge = std::pow(1.0f - std::abs(spineRaw), 1.85f);
            // Glacial U-Valley carve between parallel alpine spines (broad U-bottom, steep valley walls!)
            const f32 uValleyMask = smoothstepF(0.55f, 0.92f, std::abs(spineRaw));
            out.alpineSpineWeight = peakFactor * spineRidge;

            const f32 mountainShape = std::pow(erodedRidge, 1.12f) * (0.44f + 0.56f * pvLift);
            const f32 spineBoost = spineRidge * (0.35f + 0.65f * erodedRidge) * (mountainScale * 0.32f);
            const f32 valleyCarve = uValleyMask * peakFactor * erodedRidge * 44.0f;
            // Alluvial foothill aprons smoothly rising from 5-18m plains -> 25-95m foothills -> 320-420m+ peaks
            const f32 talusApron = smoothstepF(0.60f, 0.32f, e) * inlandMask * erodedRidge * 32.0f;
            mountainH = std::max(
                0.0f,
                inlandMask * peakFactor * (mountainShape * (mountainScale * 1.08f) + spineBoost) - valleyCarve + talusApron);
        }
    }

    f32 h = baseH + mountainH;

    // 3. Smoothly-Blended Biome-Specific Landform Shapers (ZERO height cliffs across biome borders!)
    // 3a. Rocky Coast / Nordic Fjord Sea-Cliffs along ocean border when weirdness > 0.16!
    if (fjordW > 0.001f) {
        const f32 cliffPlateau = 18.0f + erodedRidge * 34.0f;
        h += fjordW * std::max(0.0f, cliffPlateau - std::max(h, 0.0f));
    }

    // 3b. Desert Wind-Carved Rolling Sand Dunes (anisotropic oriented dunes!)
    const f32 desertW = smoothstepF(0.56f, 0.70f, rawTemp) *
                        (1.0f - smoothstepF(0.20f, 0.34f, rawMoist)) *
                        smoothstepF(-0.10f, 0.12f, c) *
                        (1.0f - smoothstepF(24.0f, 44.0f, h));
    if (desertW > 0.001f) {
        const f32 dWarp = n.duneWarp.GetNoise(wx, wz) * 2.1f;
        const f32 windCoord = (wx * 0.84f + wz * 0.54f) * 0.042f + dWarp;
        const f32 primaryDune = std::pow(0.5f + 0.5f * std::sin(windCoord), 1.45f);
        const f32 crossRipple = 0.5f + 0.5f * std::sin((wx * -0.45f + wz * 0.89f) * 0.09f + dWarp * 0.6f);
        h += desertW * (primaryDune * 6.8f + crossRipple * 1.4f - 2.2f);
    }

    // 3c. Badlands Flat-Topped Terraced Mesas & Canyon Walls
    const f32 badlandsW = smoothstepF(0.54f, 0.68f, rawTemp) *
                          (1.0f - smoothstepF(0.26f, 0.42f, rawMoist)) *
                          smoothstepF(16.0f, 36.0f, h);
    out.badlandsWeight = badlandsW;
    if (badlandsW > 0.001f) {
        const f32 terraced = applyMesaTerracing(h, 9.0f);
        h = h + (terraced - h) * (badlandsW * 0.86f);
    }

    // 3d. Swamp Flooded Bayou Hummocks & Shallow Channels (strictly INLAND on continental lowlands —
    //     never overlaps Ocean surf c < 0.035 or Coastal Beach!)
    const f32 swampW = (1.0f - smoothstepF(6.0f, 16.0f, h)) *
                       smoothstepF(0.045f, 0.11f, c) *
                       smoothstepF(0.62f, 0.78f, rawMoist) *
                       smoothstepF(0.26f, 0.42f, rawTemp);
    if (swampW > 0.001f) {
        const f32 hummock = n.detail.GetNoise(wx * 1.6f, wz * 1.6f);
        const f32 bayouH = -0.65f + smoothstepF(-0.25f, 0.45f, hummock) * 2.55f;
        h = h + (bayouH - h) * (swampW * 0.80f);
    }

    // 4. Adaptive micro-detail: smooth walkable plains (~0.45m), rugged alpine crags (~4.4m) on peaks
    const f32 detailAmp = 0.45f + (1.0f - plainsMask) * inlandMask * 3.9f * (1.0f - badlandsW * 0.65f);
    out.height = h + d * detailAmp;
    return out;
}

[[nodiscard]] f32 evalForestDensity(
    const FastNoiseLite& forestN,
    f32 wx,
    f32 wz,
    f32 elevY,
    f32 slope,
    f32 moist,
    f32 riparian) noexcept {
    const f32 fn = (forestN.GetNoise(wx, wz) + 1.0f) * 0.5f;
    const f32 ridgeThin = smoothstepF(86.0f, 148.0f, elevY) * 0.65f;
    const f32 slopeThin = smoothstepF(0.75f, 1.15f, slope) * 0.65f;
    const f32 raw = fn * 0.60f + moist * 0.34f + riparian * 0.30f - ridgeThin - slopeThin;
    return std::clamp(raw, 0.0f, 1.0f);
}

[[nodiscard]] BiomeId classifyBiome(
    f32 elevY,
    f32 cont,
    f32 temp,
    f32 moist,
    f32 weirdness,
    f32 slope,
    f32 forestDensity,
    f32 fjordWeight,
    bool isWater,
    bool isPerchedLake,
    i32 seaLevelY) noexcept {
    const f32 seaF = static_cast<f32>(seaLevelY);
    const bool isInlandSwamp = (cont >= 0.045f && elevY <= seaF + 10.0f && moist > 0.67f && temp > 0.28f && slope < 0.45f);
    if (isWater) {
        if (isPerchedLake) {
            return BiomeId::Lake;
        }
        if (elevY <= seaF + 0.5f) {
            if (cont < -0.35f) {
                return BiomeId::DeepOcean;
            }
            // Entire ocean + shallow coastal surf zone (cont < 0.035) is Ocean -> NEVER mixes with Swamp or Lake!
            if (cont < 0.035f) {
                return BiomeId::Ocean;
            }
            return isInlandSwamp ? BiomeId::Swamp : BiomeId::Lake;
        }
    }
    if (elevY >= 152.0f || (elevY >= 122.0f && temp < 0.24f)) {
        return BiomeId::SnowPeaks;
    }
    if (elevY >= 110.0f && temp < 0.48f) {
        return BiomeId::AlpineTundra;
    }
    // Dramatic Rocky Coast / Nordic Fjord sea cliffs overlooking true open Ocean
    if (!isWater && ((fjordWeight > 0.26f) || (cont < 0.025f && elevY > seaF + 4.0f && slope > 0.50f))) {
        return BiomeId::RockyCoast;
    }
    // Natural Coastal Beaches (~25-65m wide shoreline strip — NEVER continent-wide!)
    if (!isWater && cont < 0.020f && elevY <= seaF + 2.8f && slope < 0.46f && fjordWeight < 0.24f) {
        return BiomeId::Beach;
    }
    // Hot & arid regions: Badlands terraced mesas on highlands, wind-carved Desert Dunes in basins
    if (temp > 0.60f && moist < 0.29f) {
        return (elevY > 24.0f || slope > 0.52f) ? BiomeId::Badlands : BiomeId::Desert;
    }
    if (temp > 0.56f && moist < 0.37f && elevY > 34.0f) {
        return BiomeId::Badlands;
    }
    if (isInlandSwamp) {
        return BiomeId::Swamp;
    }
    if (temp > 0.55f && moist < 0.46f) {
        return BiomeId::Savanna;
    }
    // Windswept Highland Moor plateaus & ridges (olive-gold heather & limestone outcrops!)
    if (elevY >= 46.0f && elevY < 114.0f && moist < 0.50f && forestDensity < 0.48f) {
        return BiomeId::HighlandMoor;
    }
    if (temp < 0.35f || elevY >= 72.0f) {
        return BiomeId::Taiga;
    }
    if (moist > 0.60f && forestDensity > 0.40f) {
        return BiomeId::RedwoodForest;
    }
    // Vivid Autumn Forest (golden birch & crimson/amber maple highlands)
    if (weirdness < -0.22f && temp < 0.56f && moist > 0.40f && forestDensity > 0.36f) {
        return BiomeId::AutumnForest;
    }
    if (forestDensity > 0.46f) {
        return BiomeId::TemperateForest;
    }
    // Sunlit Flower Valley basins
    if (weirdness > 0.28f && temp >= 0.36f && temp <= 0.62f && moist >= 0.44f && elevY < 58.0f) {
        return BiomeId::FlowerValley;
    }
    return BiomeId::Meadow;
}

/// Evaluates final climate (including Orographic Rain-Shadow & Solar Aspect) at (wx, wz).
struct ResolvedClimate {
    f32 temp = 0.5f;
    f32 moist = 0.5f;
    f32 forestDens = 0.4f;
    BiomeId biome = BiomeId::Meadow;
};

[[nodiscard]] ResolvedClimate resolveClimate(
    const TerrainNoiseCache& n,
    const MacroGeoSample& geo,
    f32 effH,
    f32 hUpwind,
    f32 slope,
    f32 aspectZ,
    const WaterForceSample& ws,
    i32 seaLevelY,
    f32 wx,
    f32 wz) noexcept {
    // Realistic altitude cooling + Solar Aspect (south-facing slopes warmer, north-facing slopes cooler!)
    const f32 altCool = std::clamp((effH - 32.0f) / 178.0f, 0.0f, 0.80f);
    const f32 aspectShift = std::clamp(aspectZ, -1.0f, 1.0f) * 0.065f;
    const f32 temp = std::clamp(geo.rawTemp - altCool + aspectShift, 0.0f, 1.0f);

    // Orographic Rain-Shadow: windward mountain flanks capture moisture; leeward shadows dry out!
    const f32 elevDiffUpwind = effH - hUpwind; // >0 rising windward slope, <0 sheltered leeward shadow
    const f32 oroMoist = std::clamp(elevDiffUpwind / 95.0f, -0.20f, 0.16f);
    const f32 moist = std::clamp(geo.rawMoist + oroMoist + ws.riparianFactor * 0.36f, 0.0f, 1.0f);

    const f32 fDens = evalForestDensity(n.forest, wx, wz, effH, slope, moist, ws.riparianFactor);
    const BiomeId biome = classifyBiome(
        effH, geo.cont, temp, moist, geo.weirdness, slope, fDens,
        geo.fjordWeight, ws.hasWater, ws.isPerchedLake || ws.isInlandLake, seaLevelY);
    return ResolvedClimate{temp, moist, fDens, biome};
}

} // namespace

TerrainGenerator::~TerrainGenerator() noexcept = default;

TerrainGenerator::TerrainGenerator(
    const TerrainConfig& config,
    std::shared_ptr<RiverHydrologyCache> sharedHydrology)
    : config_(config),
      noise_(buildNoiseCache(config.seed)),
      hydrology_(std::move(sharedHydrology)),
      ravines_(config.seed, static_cast<f32>(config.seaLevelY)) {
    if (!hydrology_) {
        const auto noiseRef = noise_;
        const f32 scale = config_.mountainScale;
        hydrology_ = std::make_shared<RiverHydrologyCache>(
            static_cast<f32>(config_.seaLevelY),
            [noiseRef, scale](f32 wx, f32 wz) -> f32 {
                return evalMacroGeo(*noiseRef, scale, wx, wz).height;
            },
            config_.seed,
            [noiseRef](f32 wx, f32 wz) -> f32 {
                f32 qx = wx;
                f32 qz = wz;
                noiseRef->warp.DomainWarp(qx, qz);
                return noiseRef->cont.GetNoise(qx, qz);
            });
    }
}

RavineSample TerrainGenerator::sampleRavineAt(f32 wx, f32 wz) const {
    if (config_.flatLand) {
        return RavineSample{};
    }
    const MacroGeoSample geo = evalMacroGeo(*noise_, config_.mountainScale, wx, wz);
    const WaterForceSample ws = hydrology_->sampleWaterWithCont(wx, wz, geo.height, geo.cont);
    const f32 riverInf = std::max({(ws.hasWater || ws.isInlandLake) ? 1.0f : 0.0f, ws.bankBlend, ws.riparianFactor});
    return ravines_.sampleColumn(wx, wz, geo.height, geo.cont, riverInf);
}

WaterForceSample TerrainGenerator::sampleWaterForce(f32 wx, f32 wz) const {
    if (config_.flatLand) {
        return WaterForceSample{};
    }
    const MacroGeoSample geo = evalMacroGeo(*noise_, config_.mountainScale, wx, wz);
    WaterForceSample ws = hydrology_->sampleWaterWithCont(wx, wz, geo.height, geo.cont);
    const f32 riverInf = std::max({(ws.hasWater || ws.isInlandLake) ? 1.0f : 0.0f, ws.bankBlend, ws.riparianFactor});
    const RavineSample rv = ravines_.sampleColumn(wx, wz, geo.height, geo.cont, riverInf);
    if (rv.hasPoolWater && (!ws.hasWater || rv.poolType == WaterPoolType::SulfideAcid || rv.inSinkhole)) {
        ws.hasWater = true;
        ws.waterSurfaceY = rv.poolWaterY;
        ws.carvedBedY = rv.floorY;
        ws.bankBlend = 1.0f;
        ws.depth = std::max(0.35f, rv.poolWaterY - rv.floorY);
        ws.poolType = rv.poolType;
        ws.foam = (rv.poolType == WaterPoolType::SulfideAcid) ? (0.28f + 0.32f * rv.acidIntensity01) : 0.12f;
        ws.flowVelocity = glm::vec3{0.05f, 0.0f, 0.04f};
    } else if (ws.hasWater && geo.cont < 0.035f && !ws.isRiver && !ws.isInlandLake && !ws.isPerchedLake) {
        ws.poolType = WaterPoolType::SaltWater;
    }
    return ws;
}

BiomeId TerrainGenerator::sampleBiomeAt(f32 wx, f32 wz) const {
    if (config_.flatLand) {
        return BiomeId::Meadow;
    }
    const MacroGeoSample geo = evalMacroGeo(*noise_, config_.mountainScale, wx, wz);
    const f32 hX = evalMacroGeo(*noise_, config_.mountainScale, wx + 1.0f, wz).height;
    const f32 hZ = evalMacroGeo(*noise_, config_.mountainScale, wx, wz + 1.0f).height;
    const f32 hUpwind = evalMacroGeo(*noise_, config_.mountainScale, wx - 84.0f, wz).height;
    const WaterForceSample ws = hydrology_->sampleWater(wx, wz, geo.height);
    const f32 effH = (ws.bankBlend > 0.01f) ? ws.carvedBedY : geo.height;
    const f32 dx = hX - geo.height;
    const f32 dz = hZ - geo.height;
    const f32 slope = std::hypot(dx, dz);
    const f32 aspectZ = (slope > 0.05f) ? (-dz / std::sqrt(dx * dx + dz * dz + 1.0f)) : 0.0f;
    return resolveClimate(*noise_, geo, effH, hUpwind, slope, aspectZ, ws, config_.seaLevelY, wx, wz).biome;
}

i32 TerrainGenerator::sampleSurfaceHeight(i32 wx, i32 wz) const noexcept {
    if (config_.flatLand) {
        return 0;
    }
    return static_cast<i32>(std::lround(
        evalMacroGeo(*noise_, config_.mountainScale,
                     static_cast<f32>(wx), static_cast<f32>(wz)).height));
}

ScenicSpawn TerrainGenerator::findScenicSpawn() const {
    if (config_.flatLand) {
        return ScenicSpawn{glm::vec3{8.5f, 4.0f, 8.5f}, -45.0f, -12.0f};
    }
    ScenicSpawn best{};
    f32 bestScore = -1e9f;

    // Deterministic spiral grid search out to ~16.2 km (step 900m) guaranteed on a Continent (never in DeepOcean!)
    for (i32 gz = -18; gz <= 18; ++gz) {
        for (i32 gx = -18; gx <= 18; ++gx) {
            const f32 wx = static_cast<f32>(gx * 900 + 8);
            const f32 wz = static_cast<f32>(gz * 900 + 8);
            const MacroGeoSample geo = evalMacroGeo(*noise_, config_.mountainScale, wx, wz);
            if (geo.cont < 0.04f || geo.height < 2.0f || geo.height > 44.0f) {
                continue;
            }
            const WaterForceSample ws = hydrology_->sampleWater(wx, wz, geo.height);
            if (ws.hasWater) {
                continue;
            }
            const RavineSample rv = ravines_.sampleColumn(wx, wz, geo.height, geo.cont, ws.bankBlend);
            if (rv.inRavine || rv.inSinkhole || rv.inSulfidePool || rv.inSulfideRim) {
                continue;
            }
            const f32 hX = evalMacroGeo(*noise_, config_.mountainScale, wx + 4.0f, wz).height;
            const f32 hZ = evalMacroGeo(*noise_, config_.mountainScale, wx, wz + 4.0f).height;
            const f32 slope = std::hypot(hX - geo.height, hZ - geo.height) * 0.25f;
            if (slope > 0.42f) {
                continue;
            }

            // Look in 8 compass directions at 320m & 640m for a towering expanded mountain panorama + nearby wide river/lake!
            f32 bestPeakElev = -100.0f;
            f32 bestPeakYaw = -45.0f;
            bool waterNearby = false;
            bool wideWaterNearby = false;
            constexpr f32 kTwoPi = 6.28318530717958647692f;
            for (i32 dir = 0; dir < 8; ++dir) {
                const f32 ang = static_cast<f32>(dir) * (kTwoPi / 8.0f);
                const f32 dx = std::cos(ang);
                const f32 dz = std::sin(ang);
                for (const f32 wr : {75.0f, 150.0f}) {
                    const f32 tx = wx + dx * wr;
                    const f32 tz = wz + dz * wr;
                    const f32 th = evalMacroGeo(*noise_, config_.mountainScale, tx, tz).height;
                    const WaterForceSample tws = hydrology_->sampleWater(tx, tz, th);
                    if (tws.hasWater) {
                        waterNearby = true;
                        if (tws.isInlandLake || tws.channelWidth >= 18.0f) {
                            wideWaterNearby = true;
                        }
                    }
                }
                for (const f32 mr : {320.0f, 640.0f}) {
                    const f32 mh = evalMacroGeo(*noise_, config_.mountainScale, wx + dx * mr, wz + dz * mr).height;
                    if (mh > bestPeakElev) {
                        bestPeakElev = mh;
                        bestPeakYaw = std::atan2(dz, dx) * (180.0f / 3.14159265f);
                    }
                }
            }

            const f32 distPenalty = std::hypot(wx, wz) * 0.014f;
            const f32 flatBonus = (1.0f - slope) * 25.0f;
            const f32 waterBonus = wideWaterNearby ? 75.0f : (waterNearby ? 45.0f : 0.0f);
            const f32 peakBonus = std::clamp(bestPeakElev - geo.height, 0.0f, 340.0f) * 1.1f;
            const f32 score = peakBonus + waterBonus + flatBonus - distPenalty;

            if (score > bestScore) {
                bestScore = score;
                best.cameraPos = glm::vec3{wx + 0.5f, geo.height + 26.0f, wz + 0.5f};
                best.yawDeg = bestPeakYaw;
                best.pitchDeg = -10.0f;
            }
        }
    }

    if (bestScore < 0.0f) {
        const i32 sy = sampleSurfaceHeight(8, 8);
        best.cameraPos = glm::vec3{8.5f, static_cast<f32>(sy + 26), 8.5f};
        best.yawDeg = -45.0f;
        best.pitchDeg = -18.0f;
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
            const MacroGeoSample geo = evalMacroGeo(*noise_, config_.mountainScale, wx, wz);
            const f32 hX = evalMacroGeo(*noise_, config_.mountainScale, wx + gradStep, wz).height;
            const f32 hZ = evalMacroGeo(*noise_, config_.mountainScale, wx, wz + gradStep).height;
            const f32 hUpwind = evalMacroGeo(*noise_, config_.mountainScale, wx - 84.0f, wz).height;

            WaterForceSample ws = hydrology_->sampleWaterWithCont(wx, wz, geo.height, geo.cont);
            const f32 riverInf = std::max({(ws.hasWater || ws.isInlandLake) ? 1.0f : 0.0f, ws.bankBlend, ws.riparianFactor});
            const RavineSample rv = ravines_.sampleColumn(wx, wz, geo.height, geo.cont, riverInf);

            f32 effH = (ws.bankBlend > 0.01f) ? ws.carvedBedY : geo.height;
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
            } else if (ws.hasWater && geo.cont < 0.035f && !ws.isRiver && !ws.isInlandLake && !ws.isPerchedLake) {
                ws.poolType = WaterPoolType::SaltWater;
            }

            const i32 sy = static_cast<i32>(std::lround(ws.hasWater ? std::max(effH, ws.waterSurfaceY - 0.5f) : effH));
            const f32 dx = (hX - geo.height) / gradStep;
            const f32 dz = (hZ - geo.height) / gradStep;
            const f32 slope = std::hypot(dx, dz) + ((rv.inRavine || rv.inSinkhole) ? rv.wallFactor01 * 1.4f : 0.0f);
            const f32 aspectZ = (slope > 0.05f) ? (-dz / std::sqrt(dx * dx + dz * dz + 1.0f)) : 0.0f;
            const ResolvedClimate clim = resolveClimate(
                *noise_, geo, effH, hUpwind, slope, aspectZ, ws, config_.seaLevelY, wx, wz);
            const BiomeId biome = clim.biome;

            const bool steepCliff = (slope > 0.96f) || (ws.gorgeWallFactor > 0.35f);
            const bool isDryArid = (biome == BiomeId::Desert || biome == BiomeId::Badlands);

            LodSample s{};
            s.surfaceY = sy;
            s.forestDensity = (rv.inSulfideRim || rv.inRavine || rv.inSinkhole) ? 0.0f : clim.forestDens;
            s.temperature = clim.temp;
            s.biome = biome;
            s.waterPoolType = ws.poolType;
            s.isWater = ws.hasWater ? 1U : 0U;
            s.waterSurfaceY = ws.waterSurfaceY;
            s.waterDepth = ws.depth;
            s.waterFoam = ws.foam;
            s.canGrowTree = (!ws.hasWater && !steepCliff && !isDryArid && !rv.inSulfideRim &&
                             !rv.inRavine && !rv.inSinkhole &&
                             biome != BiomeId::SnowPeaks && biome != BiomeId::Ocean &&
                             biome != BiomeId::DeepOcean && biome != BiomeId::Beach && biome != BiomeId::Lake &&
                             sy > config_.seaLevelY) ? 1U : 0U;

            const glm::vec3 grassCol = SurfaceColumn::computeContinuousGrassTint(
                clim.temp, clim.moist, geo.weirdness, clim.forestDens, effH);

            if (ws.hasWater) {
                const glm::vec3 waterCol = SurfaceColumn::computeContinuousWaterTint(
                    clim.temp, clim.moist, geo.weirdness, ws.waterSurfaceY, ws.depth, biome, ws.poolType, rv.acidIntensity01);
                const glm::vec3 foamCol = (ws.poolType == WaterPoolType::SulfideAcid)
                    ? glm::vec3{0.84f, 0.88f, 0.42f}
                    : glm::vec3{0.82f, 0.85f, 0.86f};
                s.topColor = waterCol + (foamCol - waterCol) * (ws.foam * 0.72f);
                s.sideColor = ws.isWaterfall ? glm::vec3{0.78f, 0.82f, 0.84f} : waterCol * 0.85f;
            } else if (rv.inSulfideRim) {
                // Yellowstone travertine / sulfur crust / dark volcanic scoria apron
                if (rv.acidRimFactor01 > 0.65f) {
                    s.topColor = glm::vec3{0.76f, 0.72f, 0.24f}; // SulfurCrust
                    s.sideColor = glm::vec3{0.62f, 0.56f, 0.20f};
                } else if (rv.acidRimFactor01 > 0.30f) {
                    s.topColor = glm::vec3{0.78f, 0.68f, 0.50f}; // Travertine
                    s.sideColor = glm::vec3{0.64f, 0.52f, 0.36f};
                } else {
                    s.topColor = glm::vec3{0.22f, 0.21f, 0.22f}; // BasaltScoria
                    s.sideColor = glm::vec3{0.18f, 0.17f, 0.18f};
                }
            } else if (rv.inSinkhole) {
                s.topColor = glm::vec3{0.82f, 0.80f, 0.74f}; // Pale Chalk cenote wall
                s.sideColor = glm::vec3{0.70f, 0.68f, 0.62f};
            } else if (rv.inRavine || ws.gorgeWallFactor > 0.35f) {
                s.topColor = glm::vec3{0.34f, 0.36f, 0.40f}; // Dark Slate / Shale gorge & chasm walls
                s.sideColor = glm::vec3{0.28f, 0.29f, 0.32f};
            } else if (ws.pointBarFactor > 0.40f) {
                s.topColor = glm::vec3{0.70f, 0.66f, 0.54f}; // Sandy river-pebble point bar beach
                s.sideColor = glm::vec3{0.58f, 0.54f, 0.44f};
            } else if (biome == BiomeId::Beach) {
                if (clim.temp < 0.32f) {
                    s.topColor = glm::vec3{0.50f, 0.50f, 0.49f}; // Cold pebble/gravel beach
                    s.sideColor = glm::vec3{0.42f, 0.42f, 0.41f};
                } else if (clim.temp > 0.56f && clim.moist < 0.34f) {
                    s.topColor = glm::vec3{0.74f, 0.46f, 0.30f}; // Badlands red sand beach
                    s.sideColor = glm::vec3{0.62f, 0.38f, 0.24f};
                } else {
                    s.topColor = glm::vec3{0.82f, 0.76f, 0.58f}; // Warm golden sand beach
                    s.sideColor = glm::vec3{0.70f, 0.64f, 0.48f};
                }
            } else if (biome == BiomeId::Badlands) {
                const i32 foldOff = static_cast<i32>(noise_->strataFold.GetNoise(wx, wz) * 14.0f);
                const i32 band = (((sy + foldOff) % 14) + 14) % 14;
                if (band < 4) {
                    s.topColor = glm::vec3{0.66f, 0.36f, 0.24f};
                    s.sideColor = glm::vec3{0.58f, 0.30f, 0.20f};
                } else if (band < 8) {
                    s.topColor = glm::vec3{0.80f, 0.58f, 0.30f}; // OchreTerracotta
                    s.sideColor = glm::vec3{0.68f, 0.48f, 0.24f};
                } else if (band < 11) {
                    s.topColor = glm::vec3{0.74f, 0.50f, 0.30f};
                    s.sideColor = glm::vec3{0.64f, 0.42f, 0.24f};
                } else {
                    s.topColor = glm::vec3{0.56f, 0.28f, 0.20f};
                    s.sideColor = glm::vec3{0.48f, 0.23f, 0.17f};
                }
            } else if (biome == BiomeId::Desert) {
                s.topColor = steepCliff ? glm::vec3{0.74f, 0.65f, 0.48f} : glm::vec3{0.80f, 0.73f, 0.54f};
                s.sideColor = steepCliff ? glm::vec3{0.64f, 0.56f, 0.40f} : glm::vec3{0.70f, 0.63f, 0.45f};
            } else if (biome == BiomeId::RockyCoast) {
                s.topColor = steepCliff ? glm::vec3{0.28f, 0.30f, 0.33f} : grassCol * 0.70f;
                s.sideColor = glm::vec3{0.24f, 0.26f, 0.29f}; // Dark Basalt coastal sea-cliffs
            } else if (biome == BiomeId::SnowPeaks) {
                if (slope > 0.92f) {
                    s.topColor = (sy >= 155) ? glm::vec3{0.60f, 0.74f, 0.84f} : glm::vec3{0.46f, 0.44f, 0.43f};
                    s.sideColor = glm::vec3{0.36f, 0.35f, 0.36f};
                } else {
                    s.topColor = glm::vec3{0.86f, 0.89f, 0.93f};
                    s.sideColor = glm::vec3{0.52f, 0.52f, 0.54f};
                }
            } else if (steepCliff) {
                if (biome == BiomeId::Meadow || biome == BiomeId::FlowerValley || biome == BiomeId::TemperateForest) {
                    s.topColor = glm::vec3{0.60f, 0.59f, 0.55f}; // Limestone cliff
                    s.sideColor = glm::vec3{0.50f, 0.49f, 0.46f};
                } else if (biome == BiomeId::HighlandMoor || biome == BiomeId::AlpineTundra) {
                    s.topColor = glm::vec3{0.56f, 0.51f, 0.48f}; // Warm speckled Granite cliff
                    s.sideColor = glm::vec3{0.46f, 0.42f, 0.40f};
                } else if (biome == BiomeId::RedwoodForest || biome == BiomeId::Taiga) {
                    s.topColor = glm::vec3{0.34f, 0.40f, 0.32f}; // Mossy cliff
                    s.sideColor = glm::vec3{0.30f, 0.34f, 0.29f};
                } else {
                    s.topColor = glm::vec3{0.44f, 0.42f, 0.40f};
                    s.sideColor = glm::vec3{0.36f, 0.34f, 0.33f};
                }
            } else if (biome == BiomeId::HighlandMoor) {
                s.topColor = glm::vec3{0.42f, 0.43f, 0.29f}; // Heather moorland
                s.sideColor = glm::vec3{0.44f, 0.38f, 0.33f};
            } else if (biome == BiomeId::Swamp) {
                s.topColor = (sy <= config_.seaLevelY + 2) ? glm::vec3{0.26f, 0.24f, 0.21f} : grassCol * 0.72f;
                s.sideColor = glm::vec3{0.25f, 0.22f, 0.19f};
            } else {
                s.topColor = grassCol * 0.74f;
                s.sideColor = glm::vec3{0.40f, 0.32f, 0.24f};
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
        col.paddedHasWater.fill(0U);
        col.paddedWaterY.fill(-100.0f);
        col.paddedWaterDepth.fill(0.0f);
        col.paddedPoolType.fill(WaterPoolType::FreshWater);
        return col;
    }

    col.minSurfaceY = std::numeric_limits<i32>::max();
    col.maxSurfaceY = std::numeric_limits<i32>::min();
    col.maxSlope = 0.0f;
    col.hasOverhangZone = 0U;
    col.hasRavineZone = 0U;

    const i32 baseX = coord.x * kChunkSize;
    const i32 baseZ = coord.z * kChunkSize;

    // Pre-sample 18x18 macro heights once so slope, aspect, AND curvature (Laplacian) cost ZERO redundant calls!
    constexpr i32 kPad = kChunkSize + 2;
    std::array<f32, static_cast<std::size_t>(kPad * kPad)> padH{};
    std::array<MacroGeoSample, static_cast<std::size_t>(kChunkArea)> coreGeo{};

    for (i32 lz = -1; lz <= kChunkSize; ++lz) {
        for (i32 lx = -1; lx <= kChunkSize; ++lx) {
            const f32 wx = static_cast<f32>(baseX + lx);
            const f32 wz = static_cast<f32>(baseZ + lz);
            const MacroGeoSample geo = evalMacroGeo(*noise_, config_.mountainScale, wx, wz);
            padH[static_cast<std::size_t>((lx + 1) + (lz + 1) * kPad)] = geo.height;
            if (lx >= 0 && lx < kChunkSize && lz >= 0 && lz < kChunkSize) {
                coreGeo[SurfaceColumn::indexOf(lx, lz)] = geo;
            }
        }
    }

    // One upwind height reference per 4x4 sub-block (4x4 = 16 samples vs 256 -> 16x faster rain-shadow!)
    std::array<f32, 16U> upwindGrid{};
    for (i32 uz = 0; uz < 4; ++uz) {
        for (i32 ux = 0; ux < 4; ++ux) {
            const f32 wx = static_cast<f32>(baseX + ux * 4 + 2);
            const f32 wz = static_cast<f32>(baseZ + uz * 4 + 2);
            upwindGrid[static_cast<std::size_t>(ux + uz * 4)] =
                evalMacroGeo(*noise_, config_.mountainScale, wx - 84.0f, wz).height;
        }
    }

    auto hPad = [&](i32 lx, i32 lz) noexcept -> f32 {
        return padH[static_cast<std::size_t>((lx + 1) + (lz + 1) * kPad)];
    };

    for (i32 lz = 0; lz < kChunkSize; ++lz) {
        for (i32 lx = 0; lx < kChunkSize; ++lx) {
            const std::size_t idx = SurfaceColumn::indexOf(lx, lz);
            const f32 wx = static_cast<f32>(baseX + lx);
            const f32 wz = static_cast<f32>(baseZ + lz);
            const MacroGeoSample& geo = coreGeo[idx];
            const f32 rawHC = geo.height;
            const f32 hPX = hPad(lx + 1, lz);
            const f32 hMX = hPad(lx - 1, lz);
            const f32 hPZ = hPad(lx, lz + 1);
            const f32 hMZ = hPad(lx, lz - 1);

            WaterForceSample ws = hydrology_->sampleWaterWithCont(wx, wz, rawHC, geo.cont);
            const f32 riverInf = std::max({(ws.hasWater || ws.isInlandLake) ? 1.0f : 0.0f, ws.bankBlend, ws.riparianFactor});
            const RavineSample rv = ravines_.sampleColumn(wx, wz, rawHC, geo.cont, riverInf);

            f32 hC = (ws.bankBlend > 0.01f) ? ws.carvedBedY : rawHC;
            if (rv.inRavine || rv.inSinkhole || rv.inSulfidePool || rv.inSulfideRim) {
                col.hasRavineZone = 1U;
            }
            if (rv.inRavine || rv.inSinkhole || rv.inSulfidePool) {
                if (rv.hasNaturalBridge) {
                    // Keep walkable natural stone arch top in surfaceY while generateCubicChunk carves beneath!
                    hC = std::min(hC, rv.bridgeTopY);
                } else {
                    hC = std::min(hC, rv.floorY);
                }
            }

            // Combine ravine / cenote / sulfide pool water cleanly with river/ocean hydrology
            if (rv.hasPoolWater && (!ws.hasWater || rv.poolType == WaterPoolType::SulfideAcid || rv.inSinkhole)) {
                ws.hasWater = true;
                ws.waterSurfaceY = rv.poolWaterY;
                ws.depth = std::max(0.35f, rv.poolWaterY - hC);
                ws.poolType = rv.poolType;
                ws.foam = (rv.poolType == WaterPoolType::SulfideAcid)
                    ? (0.28f + 0.34f * rv.acidIntensity01)
                    : 0.14f;
                ws.flowVelocity = glm::vec3{0.06f, 0.0f, 0.04f};
            } else if (ws.hasWater && geo.cont < 0.035f && !ws.isRiver && !ws.isInlandLake && !ws.isPerchedLake) {
                ws.poolType = WaterPoolType::SaltWater;
            } else if (ws.hasWater && rv.inRavine && !rv.hasNaturalBridge && ws.waterSurfaceY > hC + 3.0f) {
                // Stream plunging over a ravine rim cascades down into the chasm floor!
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

            const f32 dx = (hPX - hMX) * 0.5f;
            const f32 dz = (hPZ - hMZ) * 0.5f;
            const f32 slope = std::hypot(dx, dz) + ((rv.inRavine || rv.inSinkhole) ? rv.wallFactor01 * 1.45f : 0.0f);
            const f32 curvature = rawHC - 0.25f * (hPX + hMX + hPZ + hMZ);
            const f32 aspectZ = (slope > 0.05f) ? (-dz / std::sqrt(dx * dx + dz * dz + 1.0f)) : 0.0f;

            const f32 hUpwind = upwindGrid[static_cast<std::size_t>((lx / 4) + (lz / 4) * 4)];
            const ResolvedClimate clim = resolveClimate(
                *noise_, geo, hC, hUpwind, slope, aspectZ, ws, config_.seaLevelY, wx, wz);

            col.surfaceY[idx] = sy;
            col.surfaceFloatY[idx] = hC;
            col.macroHeight[idx] = rawHC;
            col.surfaceIsSlab[idx] = (rv.inRavine || rv.inSinkhole) ? 0U : topIsSlab;
            col.slope[idx] = slope;
            col.curvature[idx] = curvature;
            col.aspectZ[idx] = aspectZ;
            col.temperature[idx] = clim.temp;
            col.moisture[idx] = clim.moist;
            col.weirdness[idx] = geo.weirdness;
            col.forestDensity[idx] = (rv.inSulfideRim || rv.inSulfidePool || rv.inRavine || rv.inSinkhole)
                ? 0.0f
                : clim.forestDens;
            col.biome[idx] = clim.biome;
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

            // Determine exact top surface block (depth == 0) so GrassSystem & TreeSystem NEVER spawn plants on rock/pebbles!
            const i32 wxI = baseX + lx;
            const i32 wzI = baseZ + lz;
            const u32 pHash = static_cast<u32>((wxI * 73856093) ^ (wzI * 19349663)) % 100U;
            const bool isRiverB = (col.isRiverBed[idx] != 0U);
            const bool isSteep = (slope > 0.96f) || (ws.gorgeWallFactor > 0.35f);
            const f32 bJit = noise_->detail.GetNoise(wx * 2.2f, wz * 2.2f);
            BlockId topId = BlockId::Grass;
            if (rv.inSulfideRim || rv.inSulfidePool || ws.poolType == WaterPoolType::SulfideAcid) {
                topId = (ws.poolType == WaterPoolType::SulfideAcid || rv.acidRimFactor01 > 0.68f)
                    ? ((pHash < 68U) ? BlockId::SulfurCrust : BlockId::Travertine)
                    : ((rv.acidRimFactor01 > 0.30f) ? BlockId::Travertine : BlockId::BasaltScoria);
            } else if (rv.inSinkhole) {
                topId = ws.hasWater ? BlockId::WetMossyCobble : BlockId::Chalk;
            } else if (rv.inRavine || ws.gorgeWallFactor > 0.35f) {
                topId = ws.hasWater ? BlockId::WetMossyCobble : BlockId::Slate;
            } else if (ws.hasWater) {
                if (clim.biome == BiomeId::DeepOcean) topId = BlockId::Basalt;
                else if (ws.isPlungePool) topId = BlockId::WetMossyCobble;
                else if (ws.isStream) topId = BlockId::RiverPebbles;
                else if (ws.pointBarFactor > 0.35f) topId = (pHash < 58U) ? BlockId::RiverPebbles : BlockId::Sand;
                else if (clim.biome == BiomeId::Swamp) topId = BlockId::Mud;
                else if (clim.biome == BiomeId::Desert) topId = BlockId::Sand;
                else if (slope > 0.70f) topId = BlockId::RiverPebbles;
                else if (clim.biome == BiomeId::Ocean) topId = (ws.depth < 12.0f) ? BlockId::Sand : BlockId::Gravel;
                else if (clim.biome == BiomeId::Lake || isRiverB) topId = (pHash < 42U) ? BlockId::RiverPebbles : ((pHash < 74U) ? BlockId::AlluvialSilt : BlockId::Clay);
                else topId = BlockId::RiverPebbles;
            } else if (clim.biome == BiomeId::Beach) {
                topId = (clim.temp < 0.32f) ? BlockId::RiverPebbles : BlockId::Sand;
            } else if (clim.biome == BiomeId::Badlands) {
                topId = BlockId::Terracotta;
            } else if (clim.biome == BiomeId::Desert) {
                topId = isSteep ? BlockId::Sandstone : BlockId::Sand;
            } else if (clim.biome == BiomeId::RockyCoast) {
                topId = (!isSteep && slope < 0.58f && sy > config_.seaLevelY + 6 && pHash >= 30U) ? BlockId::Grass : BlockId::Basalt;
            } else if (clim.biome == BiomeId::SnowPeaks) {
                topId = (slope < (0.88f - curvature * 0.35f + bJit * 0.14f)) ? BlockId::Snow : BlockId::Slate;
            } else if (isSteep) {
                topId = BlockId::Slate;
            } else if (sy > 55 && slope > 0.60f && curvature < -0.08f) {
                topId = BlockId::Scree;
            } else if (clim.biome == BiomeId::Swamp) {
                topId = (sy <= config_.seaLevelY + 2 || pHash < 42U) ? BlockId::Mud : BlockId::Grass;
            } else if (isRiverB || ws.pointBarFactor > 0.25f) {
                if (ws.isPlungePool) topId = BlockId::WetMossyCobble;
                else if (ws.pointBarFactor > 0.35f) topId = (pHash < 54U) ? BlockId::RiverPebbles : BlockId::Sand;
                else if (ws.isStream || slope > 0.68f) topId = BlockId::RiverPebbles;
                else topId = (pHash < 58U) ? BlockId::AlluvialSilt : BlockId::RiverPebbles;
            } else if (clim.biome == BiomeId::HighlandMoor) {
                topId = (curvature > 0.28f || slope > 0.72f) ? BlockId::Gravel : BlockId::HeatherGrass;
            } else if (clim.biome == BiomeId::AlpineTundra) {
                topId = (slope > 0.65f || curvature > 0.25f || pHash < 28U) ? BlockId::Gravel : BlockId::Grass;
            } else if (clim.biome == BiomeId::Savanna) {
                topId = (pHash < 28U || bJit < -0.45f) ? BlockId::DryDirt : BlockId::Grass;
            } else if (clim.biome == BiomeId::Taiga || clim.biome == BiomeId::RedwoodForest) {
                topId = (clim.forestDens > 0.44f && (pHash < 58U || bJit > 0.15f)) ? BlockId::Podzol : BlockId::Grass;
            } else {
                topId = BlockId::Grass;
            }
            col.surfaceBlock[idx] = topId;

            const std::size_t pIdx = SurfaceColumn::paddedIndexOf(lx, lz);
            col.paddedHasWater[pIdx] = col.hasWater[idx];
            col.paddedWaterY[pIdx] = ws.waterSurfaceY;
            col.paddedWaterDepth[pIdx] = ws.hasWater ? ws.depth : 0.0f;
            col.paddedPoolType[pIdx] = ws.poolType;

            col.minSurfaceY = std::min(col.minSurfaceY, sy);
            col.maxSurfaceY = std::max(col.maxSurfaceY, sy);
            col.maxSlope = std::max(col.maxSlope, slope);
            if (slope > 0.78f) {
                col.hasOverhangZone = 1U;
            }
        }
    }

    // Fill 1-cell padded border [-1..16] for seamless chunk-boundary water heights, pool types & tall waterfall curtains
    for (i32 lz = -1; lz <= kChunkSize; ++lz) {
        for (i32 lx = -1; lx <= kChunkSize; ++lx) {
            if (lx >= 0 && lx < kChunkSize && lz >= 0 && lz < kChunkSize) {
                continue;
            }
            const f32 wx = static_cast<f32>(baseX + lx);
            const f32 wz = static_cast<f32>(baseZ + lz);
            const MacroGeoSample bGeo = evalMacroGeo(*noise_, config_.mountainScale, wx, wz);
            WaterForceSample ws = hydrology_->sampleWaterWithCont(wx, wz, bGeo.height, bGeo.cont);
            const f32 riverInf = std::max({(ws.hasWater || ws.isInlandLake) ? 1.0f : 0.0f, ws.bankBlend, ws.riparianFactor});
            const RavineSample rv = ravines_.sampleColumn(wx, wz, bGeo.height, bGeo.cont, riverInf);
            if (rv.hasPoolWater && (!ws.hasWater || rv.poolType == WaterPoolType::SulfideAcid || rv.inSinkhole)) {
                ws.hasWater = true;
                ws.waterSurfaceY = rv.poolWaterY;
                ws.depth = std::max(0.35f, rv.poolWaterY - rv.floorY);
                ws.poolType = rv.poolType;
            } else if (ws.hasWater && bGeo.cont < 0.035f && !ws.isRiver && !ws.isInlandLake && !ws.isPerchedLake) {
                ws.poolType = WaterPoolType::SaltWater;
            }
            const std::size_t pIdx = SurfaceColumn::paddedIndexOf(lx, lz);
            col.paddedHasWater[pIdx] = ws.hasWater ? 1U : 0U;
            col.paddedWaterY[pIdx] = ws.waterSurfaceY;
            col.paddedWaterDepth[pIdx] = ws.hasWater ? ws.depth : 0.0f;
            col.paddedPoolType[pIdx] = ws.poolType;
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
            const BiomeId biome = column.biome[cIdx];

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
                const MacroGeoSample rGeo = evalMacroGeo(*noise_, config_.mountainScale, wxF, wzF);
                const WaterForceSample rWs = hydrology_->sampleWaterWithCont(wxF, wzF, macroH, rGeo.cont);
                const f32 rInf = std::max({(rWs.hasWater || rWs.isInlandLake) ? 1.0f : 0.0f, rWs.bankBlend, rWs.riparianFactor});
                rv = ravines_.sampleColumn(wxF, wzF, macroH, rGeo.cont, rInf);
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
            const i32 maxLocalY = std::min(kChunkSize - 1, effectiveTopY - baseY);
            if (maxLocalY < 0) {
                continue;
            }

            const bool steepCliff = (slope > 0.96f) || (gorgeWall > 0.35f);
            // Organic border jitter (+-7m spatial dither) softens block-type transitions at biome edges!
            const f32 borderJitter = noise_->detail.GetNoise(wxF * 2.2f, wzF * 2.2f);
            const i32 foldShift = static_cast<i32>(noise_->strataFold.GetNoise(wxF, wzF) * 14.0f);
            const u32 patchHash = static_cast<u32>((wxI * 73856093) ^ (wzI * 19349663)) % 100U;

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
                    if (depth == 0 && !steepCliff && !isOverhangRock && slope < 0.58f && wy > config_.seaLevelY + 6) {
                        id = (patchHash < 30U) ? BlockId::Scree : BlockId::Grass;
                    } else {
                        const i32 band = ((strataY % 12) + 12) % 12;
                        if (band < 6) id = BlockId::Basalt;
                        else if (band < 9) id = BlockId::Slate;
                        else id = BlockId::Chalk;
                    }
                } else if (biome == BiomeId::SnowPeaks) {
                    // Realistic slope- & curvature-driven snow retention + PackedGlacierIce cirques + natural dark alpine rock!
                    // Uses broad geological rock masses (no horizontal zebra stripes on tall 350m+ cliffs!)
                    const bool snowHolds = !isOverhangRock && (slope < (0.88f - curv * 0.35f + borderJitter * 0.14f));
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
                } else if (biome == BiomeId::Swamp) {
                    if (depth == 0) {
                        id = (surfY <= config_.seaLevelY + 2 || patchHash < 42U) ? BlockId::Mud : BlockId::Grass;
                    } else if (depth <= 2) {
                        id = (patchHash < 50U) ? BlockId::AlluvialSilt : BlockId::Clay;
                    } else {
                        id = BlockId::Shale;
                    }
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
                } else if (biome == BiomeId::HighlandMoor) {
                    // Rugged olive-heather moorland with exposed Granite/Limestone scree on convex ridges!
                    if (depth == 0) {
                        if (curv > 0.28f || slope > 0.72f) id = (patchHash < 55U) ? BlockId::Gravel : BlockId::Granite;
                        else if (borderJitter > -0.35f) id = BlockId::HeatherGrass;
                        else id = BlockId::Grass;
                    } else if (depth == 1) {
                        id = BlockId::Dirt;
                    } else if (depth <= 3) {
                        id = BlockId::Gravel;
                    } else {
                        id = (((strataY % 10) + 10) % 10 < 5) ? BlockId::Granite : BlockId::Limestone;
                    }
                } else if (biome == BiomeId::Savanna) {
                    if (depth == 0) id = (patchHash < 28U || borderJitter < -0.45f) ? BlockId::DryDirt : BlockId::Grass;
                    else if (depth <= 2) id = BlockId::DryDirt;
                    else if (depth <= 6) id = BlockId::Sandstone;
                    else id = BlockId::Stone;
                } else if (biome == BiomeId::Taiga || biome == BiomeId::RedwoodForest) {
                    if (depth == 0) {
                        if (fDens > 0.44f && (patchHash < 58U || borderJitter > 0.15f)) id = BlockId::Podzol;
                        else if (biome == BiomeId::RedwoodForest && patchHash < 78U) id = BlockId::ForestLitter;
                        else id = BlockId::Grass;
                    } else if (depth == 1) {
                        id = BlockId::Dirt;
                    } else if (depth <= 3) {
                        id = BlockId::Subsoil;
                    } else if (depth == 4) {
                        id = BlockId::MossyStone;
                    } else {
                        id = (((strataY % 10) + 10) % 10 < 4) ? BlockId::Granite : BlockId::Stone;
                    }
                } else if (biome == BiomeId::TemperateForest || biome == BiomeId::AutumnForest) {
                    if (depth == 0) {
                        const u32 litterThresh = (biome == BiomeId::AutumnForest) ? 62U : 42U;
                        id = (fDens > 0.48f && patchHash < litterThresh) ? BlockId::ForestLitter : BlockId::Grass;
                    } else if (depth == 1) {
                        id = BlockId::Dirt;
                    } else if (depth <= 3) {
                        id = BlockId::Subsoil;
                    } else if (depth <= 6) {
                        id = BlockId::Limestone;
                    } else {
                        id = BlockId::Stone;
                    }
                } else if (biome == BiomeId::AlpineTundra) {
                    if (depth == 0) {
                        if (slope > 0.65f || curv > 0.25f || patchHash < 28U) id = BlockId::Gravel;
                        else if (patchHash < 52U) id = BlockId::HeatherGrass;
                        else id = BlockId::Grass;
                    } else if (depth <= 2) {
                        id = BlockId::Gravel;
                    } else {
                        id = (((strataY % 10) + 10) % 10 < 5) ? BlockId::Granite : BlockId::Stone;
                    }
                } else {
                    // Meadow & FlowerValley
                    if (depth == 0) id = BlockId::Grass;
                    else if (depth == 1) id = BlockId::Dirt;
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
            const MacroGeoSample g = evalMacroGeo(*noise_, config_.mountainScale, static_cast<f32>(wx), static_cast<f32>(wz));
            const WaterForceSample ws = hydrology_->sampleWater(static_cast<f32>(wx), static_cast<f32>(wz), g.height);
            const RavineSample rv = ravines_.sampleColumn(static_cast<f32>(wx), static_cast<f32>(wz), g.height, g.cont, ws.bankBlend);
            outH = (ws.bankBlend > 0.01f) ? ws.carvedBedY : g.height;
            outWetOrBank = ws.hasWater || (ws.bankBlend > 0.06f) || (outH <= static_cast<f32>(config_.seaLevelY)) ||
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
