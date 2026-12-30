#include "world/TerrainGenerator.hpp"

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
    f32 freq = 0.00115f; // ~870m macro massif wavelength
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
    n->warp.SetDomainWarpAmp(125.0f);
    n->warp.SetFrequency(0.0009f);
    n->warp.SetFractalType(FastNoiseLite::FractalType_DomainWarpProgressive);
    n->warp.SetFractalOctaves(2);

    n->cont.SetSeed(seed);
    n->cont.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->cont.SetFractalType(FastNoiseLite::FractalType_FBm);
    n->cont.SetFractalOctaves(4);
    n->cont.SetFrequency(0.000047f); // 3x planetary-scale oceans (~15-24km) & massive continents (~12-20km)!

    n->erosion.SetSeed(seed + 157);
    n->erosion.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->erosion.SetFractalType(FastNoiseLite::FractalType_FBm);
    n->erosion.SetFractalOctaves(3);
    n->erosion.SetFrequency(0.00082f);

    n->pv.SetSeed(seed + 101);
    n->pv.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->pv.SetFractalType(FastNoiseLite::FractalType_FBm);
    n->pv.SetFractalOctaves(3);
    n->pv.SetFrequency(0.00095f);

    n->detail.SetSeed(seed + 211);
    n->detail.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->detail.SetFractalType(FastNoiseLite::FractalType_FBm);
    n->detail.SetFractalOctaves(3);
    n->detail.SetFrequency(0.012f);

    n->temp.SetSeed(seed + 401);
    n->temp.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->temp.SetFrequency(0.00032f); // Huge ~2.2-3.2km macro Earth climate zones

    n->moist.SetSeed(seed + 503);
    n->moist.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->moist.SetFrequency(0.00035f);

    n->weirdness.SetSeed(seed + 577);
    n->weirdness.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    n->weirdness.SetFractalType(FastNoiseLite::FractalType_FBm);
    n->weirdness.SetFractalOctaves(2);
    n->weirdness.SetFrequency(0.00058f);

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

    // 1. Continentalness spline: 1,000m Deep Ocean abyssal trenches (<-0.35), Continental Shelf (-0.35..-0.02),
    //    Gentle Coastal Beaches (-0.02..+0.08), and Massive Continents (>=+0.08) with ~58% Broad Flat Plains!
    const f32 plainsMask = smoothstepF(0.38f, 0.54f, e);
    f32 baseH = 0.0f;
    if (c < -0.35f) {
        // Deep Ocean continental slope -> abyssal plain -> 1,000m Hadal Trench (-1000m .. -36m, exact C0 match!)
        const f32 t = smoothstepF(-0.92f, -0.35f, c);
        const f32 trench = smoothstepF(-0.68f, -0.94f, c) * 240.0f;
        baseH = -36.0f - std::pow(1.0f - t, 1.45f) * 724.0f - trench;
    } else if (c < -0.02f) {
        // Continental shelf gently rising from deep ocean (-36m .. -1.2m, exact C0 match!)
        const f32 t = smoothstepF(-0.35f, -0.02f, c);
        baseH = -36.0f + t * 34.8f;
    } else if (c < 0.08f) {
        // Gentle Coastal Beach & Shoreline margin (-1.2m .. +3.2m)
        const f32 t = smoothstepF(-0.02f, 0.08f, c);
        baseH = -1.2f + t * 4.4f;
    } else if (c < 0.40f) {
        // Continental lowlands, inland lakes, and sweeping walkable plains (Y ~ 3.2..12m)
        const f32 t = smoothstepF(0.08f, 0.40f, c);
        const f32 plainElev = 3.2f + t * 8.8f;
        const f32 hillElev = 3.2f + t * 20.8f;
        baseH = hillElev + (plainElev - hillElev) * plainsMask;
    } else {
        // Continental interior plateaus & foothills
        const f32 t = smoothstepF(0.40f, 0.92f, c);
        const f32 highPlain = 12.0f + t * 12.0f;
        const f32 highlandBase = 24.0f + t * 42.0f;
        baseH = highlandBase + (highPlain - highlandBase) * plainsMask;
    }

    // 2. Analytical Gradient-Weighted Eroded Mountain Massifs + Folded PV Valley Carve!
    //    Fast-path skip 5-octave erosion FBM on deep ocean & flat plains (identical output, ~2.5x faster!)
    const f32 inlandMask = smoothstepF(0.06f, 0.30f, c);
    const f32 coastBand = smoothstepF(-0.06f, 0.02f, c) * (1.0f - smoothstepF(0.08f, 0.18f, c));
    const f32 fjordW = coastBand * smoothstepF(0.18f, 0.48f, weird);
    out.fjordWeight = fjordW;

    f32 erodedRidge = 0.0f;
    f32 mountainH = 0.0f;
    if ((inlandMask > 0.001f && e < 0.56f) || fjordW > 0.001f) {
        erodedRidge = smoothstepF(0.10f, 0.66f, evalErodedMountainFbm(qx, qz, n.seed));
        if (inlandMask > 0.001f && e < 0.56f) {
            const f32 peakFactor = std::pow(smoothstepF(0.48f, 0.12f, e), 1.15f);
            const f32 pvLift = smoothstepF(-0.55f, 0.72f, pv);
            const f32 mountainShape = std::pow(erodedRidge, 1.15f) * (0.48f + 0.52f * pvLift);
            const f32 talusApron = smoothstepF(0.56f, 0.34f, e) * inlandMask * erodedRidge * 22.0f;
            mountainH = inlandMask * peakFactor * mountainShape * (mountainScale * 1.15f) + talusApron;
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

    // 3d. Swamp Flooded Bayou Hummocks & Shallow Channels
    const f32 swampW = (1.0f - smoothstepF(4.0f, 14.0f, h)) *
                       smoothstepF(-0.22f, 0.04f, c) *
                       smoothstepF(0.62f, 0.78f, rawMoist) *
                       smoothstepF(0.26f, 0.42f, rawTemp);
    if (swampW > 0.001f) {
        const f32 hummock = n.detail.GetNoise(wx * 1.6f, wz * 1.6f);
        const f32 bayouH = -0.75f + smoothstepF(-0.25f, 0.45f, hummock) * 2.65f;
        h = h + (bayouH - h) * (swampW * 0.78f);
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
    if (isWater) {
        if (isPerchedLake) {
            return BiomeId::Lake;
        }
        if (elevY <= seaF + 0.5f) {
            if (cont < -0.35f) {
                return BiomeId::DeepOcean;
            }
            // Entire ocean + shallow beach surf zone (cont < 0.12) is Ocean -> NEVER spawns Lake/lily-pads on ocean beaches!
            return (cont < 0.12f) ? BiomeId::Ocean : BiomeId::Lake;
        }
    }
    if (elevY >= 152.0f || (elevY >= 122.0f && temp < 0.24f)) {
        return BiomeId::SnowPeaks;
    }
    if (elevY >= 110.0f && temp < 0.48f) {
        return BiomeId::AlpineTundra;
    }
    // Dramatic Rocky Coast / Nordic Fjord sea cliffs overlooking true open Ocean
    if (!isWater && ((fjordWeight > 0.26f) || (cont < 0.04f && elevY > seaF + 4.5f && slope > 0.52f))) {
        return BiomeId::RockyCoast;
    }
    // Gentle Coastal Beaches along ocean bays & lowlands (climate-matched sand / gravel / red sand!)
    if (!isWater && cont < 0.09f && elevY <= seaF + 3.8f && slope < 0.46f && fjordWeight < 0.24f) {
        return BiomeId::Beach;
    }
    // Hot & arid regions: Badlands terraced mesas on highlands, wind-carved Desert Dunes in basins
    if (temp > 0.60f && moist < 0.29f) {
        return (elevY > 24.0f || slope > 0.52f) ? BiomeId::Badlands : BiomeId::Desert;
    }
    if (temp > 0.56f && moist < 0.37f && elevY > 34.0f) {
        return BiomeId::Badlands;
    }
    if (elevY <= seaF + 9.0f && moist > 0.67f && temp > 0.28f && slope < 0.45f) {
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
        geo.fjordWeight, ws.hasWater, ws.isPerchedLake, seaLevelY);
    return ResolvedClimate{temp, moist, fDens, biome};
}

} // namespace

TerrainGenerator::~TerrainGenerator() noexcept = default;

TerrainGenerator::TerrainGenerator(
    const TerrainConfig& config,
    std::shared_ptr<RiverHydrologyCache> sharedHydrology)
    : config_(config),
      noise_(buildNoiseCache(config.seed)),
      hydrology_(std::move(sharedHydrology)) {
    if (!hydrology_) {
        const auto noiseRef = noise_;
        const f32 scale = config_.mountainScale;
        hydrology_ = std::make_shared<RiverHydrologyCache>(
            static_cast<f32>(config_.seaLevelY),
            [noiseRef, scale](f32 wx, f32 wz) -> f32 {
                return evalMacroGeo(*noiseRef, scale, wx, wz).height;
            });
    }
}

WaterForceSample TerrainGenerator::sampleWaterForce(f32 wx, f32 wz) const {
    if (config_.flatLand) {
        return WaterForceSample{};
    }
    const f32 rawH = evalMacroGeo(*noise_, config_.mountainScale, wx, wz).height;
    return hydrology_->sampleWater(wx, wz, rawH);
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
            if (geo.cont < 0.10f || geo.height < 2.0f || geo.height > 44.0f) {
                continue;
            }
            const WaterForceSample ws = hydrology_->sampleWater(wx, wz, geo.height);
            if (ws.hasWater) {
                continue;
            }
            const f32 hX = evalMacroGeo(*noise_, config_.mountainScale, wx + 4.0f, wz).height;
            const f32 hZ = evalMacroGeo(*noise_, config_.mountainScale, wx, wz + 4.0f).height;
            const f32 slope = std::hypot(hX - geo.height, hZ - geo.height) * 0.25f;
            if (slope > 0.42f) {
                continue;
            }

            // Look in 8 compass directions at 260m & 440m for a towering mountain panorama + nearby water!
            f32 bestPeakElev = -100.0f;
            f32 bestPeakYaw = -45.0f;
            bool waterNearby = false;
            constexpr f32 kTwoPi = 6.28318530717958647692f;
            for (i32 dir = 0; dir < 8; ++dir) {
                const f32 ang = static_cast<f32>(dir) * (kTwoPi / 8.0f);
                const f32 dx = std::cos(ang);
                const f32 dz = std::sin(ang);
                // Check water nearby at 70m & 130m
                for (const f32 wr : {70.0f, 130.0f}) {
                    const f32 tx = wx + dx * wr;
                    const f32 tz = wz + dz * wr;
                    const f32 th = evalMacroGeo(*noise_, config_.mountainScale, tx, tz).height;
                    if (hydrology_->sampleWater(tx, tz, th).hasWater) {
                        waterNearby = true;
                    }
                }
                // Check mountain silhouette at 240m & 420m
                for (const f32 mr : {240.0f, 420.0f}) {
                    const f32 mh = evalMacroGeo(*noise_, config_.mountainScale, wx + dx * mr, wz + dz * mr).height;
                    if (mh > bestPeakElev) {
                        bestPeakElev = mh;
                        bestPeakYaw = std::atan2(dz, dx) * (180.0f / 3.14159265f);
                    }
                }
            }

            const f32 distPenalty = std::hypot(wx, wz) * 0.015f;
            const f32 flatBonus = (1.0f - slope) * 25.0f;
            const f32 waterBonus = waterNearby ? 45.0f : 0.0f;
            const f32 peakBonus = std::clamp(bestPeakElev - geo.height, 0.0f, 220.0f) * 1.1f;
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

            const WaterForceSample ws = hydrology_->sampleWater(wx, wz, geo.height);
            const f32 effH = (ws.bankBlend > 0.01f) ? ws.carvedBedY : geo.height;
            const i32 sy = static_cast<i32>(std::lround(ws.hasWater ? std::max(effH, ws.waterSurfaceY - 0.5f) : effH));
            const f32 dx = (hX - geo.height) / gradStep;
            const f32 dz = (hZ - geo.height) / gradStep;
            const f32 slope = std::hypot(dx, dz);
            const f32 aspectZ = (slope > 0.05f) ? (-dz / std::sqrt(dx * dx + dz * dz + 1.0f)) : 0.0f;
            const ResolvedClimate clim = resolveClimate(
                *noise_, geo, effH, hUpwind, slope, aspectZ, ws, config_.seaLevelY, wx, wz);
            const BiomeId biome = clim.biome;

            const bool steepCliff = (slope > 0.96f);
            const bool isDryArid = (biome == BiomeId::Desert || biome == BiomeId::Badlands);

            LodSample s{};
            s.surfaceY = sy;
            s.forestDensity = clim.forestDens;
            s.temperature = clim.temp;
            s.biome = biome;
            s.isWater = ws.hasWater ? 1U : 0U;
            s.waterSurfaceY = ws.waterSurfaceY;
            s.waterDepth = ws.depth;
            s.waterFoam = ws.foam;
            s.canGrowTree = (!ws.hasWater && !steepCliff && !isDryArid &&
                             biome != BiomeId::SnowPeaks && biome != BiomeId::Ocean &&
                             biome != BiomeId::DeepOcean && biome != BiomeId::Beach && biome != BiomeId::Lake &&
                             sy > config_.seaLevelY) ? 1U : 0U;

            const glm::vec3 grassCol = SurfaceColumn::computeContinuousGrassTint(
                clim.temp, clim.moist, geo.weirdness, clim.forestDens, effH);

            if (ws.hasWater) {
                const glm::vec3 waterCol = SurfaceColumn::computeContinuousWaterTint(
                    clim.temp, clim.moist, geo.weirdness, ws.waterSurfaceY, ws.depth, biome);
                const glm::vec3 foamCol{0.82f, 0.85f, 0.86f};
                s.topColor = waterCol + (foamCol - waterCol) * (ws.foam * 0.72f);
                s.sideColor = ws.isWaterfall ? glm::vec3{0.78f, 0.82f, 0.84f} : waterCol * 0.85f;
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
        col.surfaceY.fill(0);
        col.surfaceFloatY.fill(0.0f);
        col.surfaceIsSlab.fill(0U);
        col.slope.fill(0.0f);
        col.curvature.fill(0.0f);
        col.aspectZ.fill(0.0f);
        col.temperature.fill(0.55f);
        col.moisture.fill(0.52f);
        col.weirdness.fill(0.0f);
        col.forestDensity.fill(0.0f);
        col.biome.fill(BiomeId::Meadow);
        col.hasWater.fill(0U);
        col.isRiverBed.fill(0U);
        col.waterSurfaceY.fill(-100.0f);
        col.waterDepth.fill(0.0f);
        col.waterFoam.fill(0.0f);
        col.waterFlowXZ.fill(glm::vec2{0.0f});
        col.paddedHasWater.fill(0U);
        col.paddedWaterY.fill(-100.0f);
        return col;
    }

    col.minSurfaceY = std::numeric_limits<i32>::max();
    col.maxSurfaceY = std::numeric_limits<i32>::min();
    col.maxSlope = 0.0f;
    col.hasOverhangZone = 0U;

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

            const WaterForceSample ws = hydrology_->sampleWater(wx, wz, rawHC);
            const f32 hC = (ws.bankBlend > 0.01f) ? ws.carvedBedY : rawHC;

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
            const f32 slope = std::hypot(dx, dz);
            const f32 curvature = rawHC - 0.25f * (hPX + hMX + hPZ + hMZ);
            const f32 aspectZ = (slope > 0.05f) ? (-dz / std::sqrt(dx * dx + dz * dz + 1.0f)) : 0.0f;

            const f32 hUpwind = upwindGrid[static_cast<std::size_t>((lx / 4) + (lz / 4) * 4)];
            const ResolvedClimate clim = resolveClimate(
                *noise_, geo, hC, hUpwind, slope, aspectZ, ws, config_.seaLevelY, wx, wz);

            col.surfaceY[idx] = sy;
            col.surfaceFloatY[idx] = hC;
            col.surfaceIsSlab[idx] = topIsSlab;
            col.slope[idx] = slope;
            col.curvature[idx] = curvature;
            col.aspectZ[idx] = aspectZ;
            col.temperature[idx] = clim.temp;
            col.moisture[idx] = clim.moist;
            col.weirdness[idx] = geo.weirdness;
            col.forestDensity[idx] = clim.forestDens;
            col.biome[idx] = clim.biome;
            col.hasWater[idx] = ws.hasWater ? 1U : 0U;
            col.isRiverBed[idx] = (ws.isRiver || ws.bankBlend > 0.45f) ? 1U : 0U;
            col.waterSurfaceY[idx] = ws.waterSurfaceY;
            col.waterDepth[idx] = ws.depth;
            col.waterFoam[idx] = ws.foam;
            col.waterFlowXZ[idx] = glm::vec2{ws.flowVelocity.x, ws.flowVelocity.z};

            const std::size_t pIdx = SurfaceColumn::paddedIndexOf(lx, lz);
            col.paddedHasWater[pIdx] = col.hasWater[idx];
            col.paddedWaterY[pIdx] = ws.waterSurfaceY;
            col.paddedWaterDepth[pIdx] = ws.hasWater ? ws.depth : 0.0f;

            col.minSurfaceY = std::min(col.minSurfaceY, sy);
            col.maxSurfaceY = std::max(col.maxSurfaceY, sy);
            col.maxSlope = std::max(col.maxSlope, slope);
            if (slope > 0.78f) {
                col.hasOverhangZone = 1U;
            }
        }
    }

    // Fill 1-cell padded border [-1..16] for seamless chunk-boundary water heights & waterfall curtains
    for (i32 lz = -1; lz <= kChunkSize; ++lz) {
        for (i32 lx = -1; lx <= kChunkSize; ++lx) {
            if (lx >= 0 && lx < kChunkSize && lz >= 0 && lz < kChunkSize) {
                continue;
            }
            const f32 wx = static_cast<f32>(baseX + lx);
            const f32 wz = static_cast<f32>(baseZ + lz);
            const f32 rawH = hPad(lx, lz);
            const WaterForceSample ws = hydrology_->sampleWater(wx, wz, rawH);
            const std::size_t pIdx = SurfaceColumn::paddedIndexOf(lx, lz);
            col.paddedHasWater[pIdx] = ws.hasWater ? 1U : 0U;
            col.paddedWaterY[pIdx] = ws.waterSurfaceY;
            col.paddedWaterDepth[pIdx] = ws.hasWater ? ws.depth : 0.0f;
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
            const f32 temp = column.temperature[cIdx];
            const f32 moist = column.moisture[cIdx];
            const i32 wxI = baseX + lx;
            const i32 wzI = baseZ + lz;
            const f32 wxF = static_cast<f32>(wxI);
            const f32 wzF = static_cast<f32>(wzI);

            // Smooth continuous 3D cliff overhang amplitude purely from slope (ZERO discrete biome jumps!).
            // Flat ground (slope <= 0.78) always has overhangAmp == 0.0 -> never raises thin stone walls at borders!
            const f32 overhangAmp = (checkOverhangs && !submerged)
                ? (smoothstepF(0.78f, 1.55f, slope) * 4.5f)
                : 0.0f;
            const bool colOverhang = (overhangAmp > 0.05f);
            const i32 maxLocalY = std::min(kChunkSize - 1, surfY - baseY);
            if (maxLocalY < 0) {
                continue;
            }

            const bool steepCliff = (slope > 0.96f);
            // Organic border jitter (+-7m spatial dither) softens block-type transitions at biome edges!
            const f32 borderJitter = noise_->detail.GetNoise(wxF * 2.2f, wzF * 2.2f);
            const i32 foldShift = static_cast<i32>(noise_->strataFold.GetNoise(wxF, wzF) * 14.0f);
            const u32 patchHash = static_cast<u32>((wxI * 73856093) ^ (wzI * 19349663)) % 100U;

            for (i32 ly = 0; ly <= maxLocalY; ++ly) {
                const i32 wy = baseY + ly;
                const f32 dySurf = surfF - static_cast<f32>(wy);
                const i32 depth = surfY - wy;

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

                // 2. Underground Spaghetti Caverns + Discoverable Valley/Cliff Cave Mouths!
                if (mayHaveCaves && !submerged) {
                    // Allow caves to open naturally through steep cliffs above seaLevelY + 6,
                    // while staying deeply buried (depth >= 12) beneath flat meadows & lakes!
                    const bool allowCliffMouth = (slope > 0.78f && wy >= config_.seaLevelY + 6 && depth >= 1);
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

                // 3. 3D Folded Geological Strata & Biome-Accurate Surface Materials (30 Blocks!)
                const i32 strataY = wy + foldShift;
                BlockId id = BlockId::Stone;

                if (wy < -24 && !submerged) {
                    id = ((strataY & 7) < 3) ? BlockId::Basalt : BlockId::DeepStone;
                } else if (submerged) {
                    if (biome == BiomeId::DeepOcean) {
                        if (depth == 0) {
                            id = (patchHash < 40U) ? BlockId::Gravel : ((patchHash < 72U) ? BlockId::Basalt : BlockId::DeepStone);
                        } else {
                            id = ((strataY & 7) < 3) ? BlockId::Basalt : BlockId::DeepStone;
                        }
                    } else if (depth == 0) {
                        if (biome == BiomeId::Swamp) id = BlockId::Mud;
                        else if (biome == BiomeId::Desert) id = BlockId::Sand;
                        else if (slope > 0.70f) id = BlockId::Gravel;
                        else if (biome == BiomeId::Ocean) {
                            if (temp < 0.32f) id = (patchHash < 70U) ? BlockId::Gravel : BlockId::Sand;
                            else if (temp > 0.56f && moist < 0.34f) id = BlockId::RedSand;
                            else id = (column.waterDepth[cIdx] < 12.0f) ? BlockId::Sand : ((patchHash < 55U) ? BlockId::Gravel : BlockId::Clay);
                        } else if (biome == BiomeId::Lake || riverBed) id = (patchHash < 55U) ? BlockId::Clay : BlockId::Gravel;
                        else id = BlockId::Gravel;
                    } else if (depth <= 2) {
                        if (biome == BiomeId::Swamp) id = BlockId::Clay;
                        else if (biome == BiomeId::Ocean && column.waterDepth[cIdx] < 12.0f) id = BlockId::Sand;
                        else id = BlockId::Gravel;
                    } else {
                        id = (biome == BiomeId::Ocean) ? BlockId::Basalt : BlockId::Stone;
                    }
                } else if (biome == BiomeId::Beach) {
                    // Climate-matched coastal beaches: cold gravel, badlands red sand, or warm golden sand!
                    if (temp < 0.32f) {
                        id = (depth <= 2) ? ((patchHash < 68U) ? BlockId::Gravel : BlockId::Sand) : BlockId::Stone;
                    } else if (temp > 0.56f && moist < 0.34f) {
                        id = (depth <= 3) ? BlockId::RedSand : ((depth <= 6) ? BlockId::RedSandstone : BlockId::Stone);
                    } else {
                        id = (depth <= 3) ? BlockId::Sand : ((depth <= 6) ? BlockId::Sandstone : BlockId::Stone);
                    }
                } else if (biome == BiomeId::Badlands) {
                    // Folded multi-band mesas: Terracotta, OchreTerracotta, RedSandstone, Sandstone!
                    if (depth == 0 && !steepCliff && !isOverhangRock && slope < 0.62f) {
                        id = (patchHash < 52U) ? BlockId::RedSand : BlockId::Terracotta;
                    } else {
                        const i32 band = ((strataY % 14) + 14) % 14;
                        if (band < 4) id = BlockId::Terracotta;
                        else if (band < 7) id = BlockId::OchreTerracotta;
                        else if (band < 10) id = BlockId::RedSandstone;
                        else if (band < 12) id = BlockId::Sandstone;
                        else id = BlockId::Terracotta;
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
                    // Dramatic columnar dark Basalt & pale Limestone sea-cliffs!
                    if (depth == 0 && !steepCliff && !isOverhangRock && slope < 0.58f && wy > config_.seaLevelY + 6) {
                        id = (patchHash < 30U) ? BlockId::Gravel : BlockId::Grass;
                    } else {
                        const i32 band = ((strataY % 12) + 12) % 12;
                        if (band < 6) id = BlockId::Basalt;
                        else if (band < 9) id = BlockId::Stone;
                        else id = BlockId::Limestone;
                    }
                } else if (biome == BiomeId::SnowPeaks) {
                    // Realistic slope- & curvature-driven snow accumulation:
                    // Snow blankets flats & concave hollows; sheer cliffs expose dark Basalt/Granite/Ice!
                    const bool snowHolds = !isOverhangRock && (slope < (0.86f - curv * 0.35f + borderJitter * 0.14f));
                    if (!snowHolds) {
                        if (wy >= 158 && depth <= 3 && slope < 1.35f) {
                            id = BlockId::Ice;
                        } else {
                            const i32 band = ((strataY % 10) + 10) % 10;
                            id = (band < 4) ? BlockId::Granite : ((band < 7) ? BlockId::Stone : BlockId::Basalt);
                        }
                    } else if (depth == 0) {
                        id = BlockId::Snow;
                    } else if (depth <= 2) {
                        id = (wy >= 152) ? BlockId::Ice : BlockId::Gravel;
                    } else {
                        id = (((strataY % 10) + 10) % 10 < 5) ? BlockId::Granite : BlockId::Stone;
                    }
                } else if (steepCliff || isOverhangRock) {
                    const i32 band = ((strataY % 12) + 12) % 12;
                    if (biome == BiomeId::Meadow || biome == BiomeId::FlowerValley || biome == BiomeId::TemperateForest) {
                        id = (band < 6) ? BlockId::Limestone : BlockId::Stone;
                    } else if (biome == BiomeId::HighlandMoor || biome == BiomeId::AlpineTundra) {
                        id = (band < 5) ? BlockId::Granite : ((band < 9) ? BlockId::Stone : BlockId::Limestone);
                    } else if (biome == BiomeId::RedwoodForest || biome == BiomeId::Taiga) {
                        id = (depth <= 1 && patchHash < 58U) ? BlockId::MossyStone
                            : ((band < 5) ? BlockId::Granite : BlockId::Stone);
                    } else if (biome == BiomeId::Savanna) {
                        id = (depth <= 6) ? BlockId::Sandstone : BlockId::Stone;
                    } else {
                        id = (depth == 0 && slope < 1.40f) ? BlockId::Gravel : BlockId::Stone;
                    }
                } else if (biome == BiomeId::Swamp) {
                    if (depth == 0) {
                        id = (surfY <= config_.seaLevelY + 2 || patchHash < 42U) ? BlockId::Mud : BlockId::Grass;
                    } else if (depth <= 2) {
                        id = (patchHash < 50U) ? BlockId::Mud : BlockId::Clay;
                    } else {
                        id = BlockId::Stone;
                    }
                } else if (riverBed) {
                    if (depth == 0) id = (slope > 0.72f || patchHash < 42U) ? BlockId::Gravel : BlockId::Clay;
                    else if (depth <= 2) id = BlockId::Gravel;
                    else id = BlockId::Stone;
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
                }

                chunk->set(lx, ly, lz, id);
            }
        }
    }

    // 4. Deterministic Cross-Chunk Surface Landmarks (Natural Boulders & Fallen Mossy Logs)
    //    Only runs when this chunk vertically overlaps the surface band [minSurfaceY-2 .. maxSurfaceY+5]!
    if (baseY + kChunkSize >= column.minSurfaceY - 2 && baseY <= column.maxSurfaceY + 5) {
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

                const i32 clampLx = std::clamp(bWx - baseX, 0, kChunkSize - 1);
                const i32 clampLz = std::clamp(bWz - baseZ, 0, kChunkSize - 1);
                const std::size_t colIdx = SurfaceColumn::indexOf(clampLx, clampLz);
                const BiomeId bBiome = column.biome[colIdx];
                if (bBiome == BiomeId::Ocean || bBiome == BiomeId::Lake || bBiome == BiomeId::Desert || bBiome == BiomeId::SnowPeaks) {
                    continue;
                }
                const bool insideCol = (bWx >= baseX && bWx < baseX + kChunkSize && bWz >= baseZ && bWz < baseZ + kChunkSize);
                if (insideCol && column.hasWater[colIdx] != 0U) {
                    continue;
                }
                const i32 bSurfY = insideCol
                    ? column.surfaceY[colIdx]
                    : static_cast<i32>(std::floor(evalMacroGeo(*noise_, config_.mountainScale, static_cast<f32>(bWx), static_cast<f32>(bWz)).height));
                if (bSurfY + 4 < baseY || bSurfY - 2 >= baseY + kChunkSize) {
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
                        for (i32 oy = -1; oy <= yCeil; ++oy) {
                            const i32 cly = (bSurfY + oy) - baseY;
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
                            }
                        }
                    }
                }
            }
        }

        // 4b. Fallen Mossy Forest Logs (22m macro cell grid, horizontal 4-7 block trunks on gentle forest floors!)
        constexpr i32 kLogCell = 22;
        const i32 minLx = floorDiv(baseX - 7, kLogCell);
        const i32 maxLx = floorDiv(baseX + kChunkSize + 6, kLogCell);
        const i32 minLz = floorDiv(baseZ - 7, kLogCell);
        const i32 maxLz = floorDiv(baseZ + kChunkSize + 6, kLogCell);
        const u64 logSeed = static_cast<u64>(static_cast<u32>(config_.seed)) ^ 0x243F6A8885A308D3ULL;

        for (i32 cz = minLz; cz <= maxLz; ++cz) {
            for (i32 cx = minLx; cx <= maxLx; ++cx) {
                const u64 h0 = hash2U64(cx, cz, logSeed);
                if (hashTo01(h0) > 0.22f) {
                    continue;
                }
                const u64 h1 = hash2U64(cx, cz, logSeed ^ 0x082EFA98EC4E6C89ULL);
                const i32 lWx = cx * kLogCell + 4 + static_cast<i32>(h0 % static_cast<u64>(kLogCell - 8));
                const i32 lWz = cz * kLogCell + 4 + static_cast<i32>(h1 % static_cast<u64>(kLogCell - 8));
                const i32 logLen = 4 + static_cast<i32>((h1 >> 8U) % 4U); // 4..7 blocks
                const bool alongX = ((h1 >> 16U) & 1U) != 0U;

                const i32 endX = lWx + (alongX ? logLen : 0);
                const i32 endZ = lWz + (alongX ? 0 : logLen);
                if (endX < baseX || lWx >= baseX + kChunkSize ||
                    endZ < baseZ || lWz >= baseZ + kChunkSize) {
                    continue;
                }

                const i32 clampLx = std::clamp(lWx - baseX, 0, kChunkSize - 1);
                const i32 clampLz = std::clamp(lWz - baseZ, 0, kChunkSize - 1);
                const std::size_t colIdx = SurfaceColumn::indexOf(clampLx, clampLz);
                const BiomeId lBiome = column.biome[colIdx];
                BlockId logId = BlockId::Air;
                if (lBiome == BiomeId::Taiga) {
                    logId = BlockId::PineLog;
                } else if (lBiome == BiomeId::RedwoodForest) {
                    logId = BlockId::RedwoodLog;
                } else if (lBiome == BiomeId::TemperateForest) {
                    logId = (h0 & 1U) ? BlockId::OakLog : BlockId::BirchLog;
                } else if (lBiome == BiomeId::AutumnForest) {
                    logId = (h0 & 1U) ? BlockId::MapleLog : BlockId::BirchLog;
                } else {
                    continue;
                }

                const bool startInCol = (lWx >= baseX && lWx < baseX + kChunkSize && lWz >= baseZ && lWz < baseZ + kChunkSize);
                if (startInCol && column.hasWater[colIdx] != 0U) {
                    continue;
                }
                const f32 startH = startInCol
                    ? column.surfaceFloatY[colIdx]
                    : evalMacroGeo(*noise_, config_.mountainScale, static_cast<f32>(lWx), static_cast<f32>(lWz)).height;
                const bool endInCol = (endX >= baseX && endX < baseX + kChunkSize && endZ >= baseZ && endZ < baseZ + kChunkSize);
                const f32 lEndH = endInCol
                    ? column.surfaceFloatY[SurfaceColumn::indexOf(endX - baseX, endZ - baseZ)]
                    : evalMacroGeo(*noise_, config_.mountainScale, static_cast<f32>(endX), static_cast<f32>(endZ)).height;
                if (std::abs(lEndH - startH) > 1.35f) {
                    continue; // Only place fallen logs on reasonably flat forest ground!
                }

                const i32 logY = static_cast<i32>(std::floor(std::max(startH, lEndH))) + 1;
                const i32 cly = logY - baseY;
                if (cly < 0 || cly >= kChunkSize) {
                    continue;
                }
                for (i32 step = 0; step < logLen; ++step) {
                    const i32 clx = (lWx + (alongX ? step : 0)) - baseX;
                    const i32 clz = (lWz + (alongX ? 0 : step)) - baseZ;
                    if (clx >= 0 && clx < kChunkSize && clz >= 0 && clz < kChunkSize) {
                        if (!isSolidBlock(chunk->get(clx, cly, clz))) {
                            chunk->set(clx, cly, clz, logId);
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
