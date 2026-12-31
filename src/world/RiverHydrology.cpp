#include "world/RiverHydrology.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace voxel {

namespace {

[[nodiscard]] constexpr u64 splitMix64(u64 x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31U);
}

[[nodiscard]] inline u64 hash2D(i32 x, i32 z, u64 seed) noexcept {
    u64 h = seed ^ (static_cast<u64>(static_cast<u32>(x)) * 0xBF58476D1CE4E5B9ULL)
                 ^ (static_cast<u64>(static_cast<u32>(z)) * 0x94D049BB133111EBULL);
    return splitMix64(h);
}

[[nodiscard]] inline f32 hash01(u64 h) noexcept {
    return static_cast<f32>((h >> 40U) & 0xFFFFFFULL) / 16777215.0f;
}

[[nodiscard]] inline f32 smoothstep01(f32 t) noexcept {
    const f32 c = std::clamp(t, 0.0f, 1.0f);
    return c * c * (3.0f - 2.0f * c);
}

[[nodiscard]] inline f32 smoothstep(f32 e0, f32 e1, f32 x) noexcept {
    return smoothstep01((x - e0) / std::max(e1 - e0, 1e-5f));
}

/// C2 Quintic-interpolated 2D value noise in [0..1] (smooth first & second derivatives -> zero kinks in rivers!).
[[nodiscard]] inline f32 quinticNoise01(f32 x, f32 z, u64 seed) noexcept {
    const i32 ix = static_cast<i32>(std::floor(x));
    const i32 iz = static_cast<i32>(std::floor(z));
    const f32 fx = x - static_cast<f32>(ix);
    const f32 fz = z - static_cast<f32>(iz);
    const f32 u = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f);
    const f32 v = fz * fz * fz * (fz * (fz * 6.0f - 15.0f) + 10.0f);

    const f32 a = hash01(hash2D(ix,     iz,     seed));
    const f32 b = hash01(hash2D(ix + 1, iz,     seed));
    const f32 c = hash01(hash2D(ix,     iz + 1, seed));
    const f32 d = hash01(hash2D(ix + 1, iz + 1, seed));
    const f32 ab = a + (b - a) * u;
    const f32 cd = c + (d - c) * u;
    return ab + (cd - ab) * v;
}

[[nodiscard]] inline f32 quinticSigned(f32 x, f32 z, u64 seed) noexcept {
    return quinticNoise01(x, z, seed) * 2.0f - 1.0f;
}

/// Evaluates the 3-level domain-warped Main Continental River scalar field R_main(wx, wz) in [-1..1].
/// Zero-contour (R_main == 0) traces sweeping, natural S-curve rivers with ZERO 45/90-deg grid artifacts!
[[nodiscard]] inline f32 evalMainRiverField(f32 wx, f32 wz, u64 seed) noexcept {
    // Level 1: Broad continental valley sweeps (~1,450m wavelength)
    const f32 w1x = quinticSigned(wx * 0.00068f, wz * 0.00068f, seed ^ 0x243F6A8885A308D3ULL) * 220.0f;
    const f32 w1z = quinticSigned(wx * 0.00068f + 31.4f, wz * 0.00068f - 17.9f, seed ^ 0x13198A2E03707344ULL) * 220.0f;
    const f32 q1x = wx + w1x;
    const f32 q1z = wz + w1z;

    // Level 2: Classic meandering S-bends (~420m wavelength)
    const f32 w2x = quinticSigned(q1x * 0.00235f, q1z * 0.00235f, seed ^ 0xA4093822299F31D0ULL) * 56.0f;
    const f32 w2z = quinticSigned(q1x * 0.00235f - 19.2f, q1z * 0.00235f + 43.7f, seed ^ 0x082EFA98EC4E6C89ULL) * 56.0f;
    const f32 q2x = q1x + w2x;
    const f32 q2z = q1z + w2z;

    // Level 3: Gentle natural shoreline & bank waviness (~135m wavelength)
    const f32 w3x = quinticSigned(q2x * 0.0072f, q2z * 0.0072f, seed ^ 0x452821E638D01377ULL) * 12.0f;
    const f32 w3z = quinticSigned(q2x * 0.0072f + 11.3f, q2z * 0.0072f - 23.8f, seed ^ 0xBE5466CF34E90C6CULL) * 12.0f;

    // Primary continental river ridge-zero contour (~1,750m spacing between major rivers)
    return quinticSigned((q2x + w3x) * 0.00057f, (q2z + w3z) * 0.00057f, seed ^ 0x6A09E667F3BCC908ULL);
}

/// Evaluates the independent domain-warped Tributary Stream / Mountain Brook contour field R_trib(wx, wz).
[[nodiscard]] inline f32 evalTribRiverField(f32 wx, f32 wz, u64 seed) noexcept {
    // Rotate coordinate frame by 53 degrees so tributaries meet main rivers at natural branching angles!
    const f32 rx = wx * 0.6018f - wz * 0.7986f;
    const f32 rz = wx * 0.7986f + wz * 0.6018f;

    const f32 w1x = quinticSigned(rx * 0.00145f, rz * 0.00145f, seed ^ 0xBB67AE8584CAA73BULL) * 78.0f;
    const f32 w1z = quinticSigned(rx * 0.00145f + 22.7f, rz * 0.00145f - 15.3f, seed ^ 0x3C6EF372FE94F82BULL) * 78.0f;
    const f32 qx = rx + w1x;
    const f32 qz = rz + w1z;

    const f32 w2x = quinticSigned(qx * 0.0052f, qz * 0.0052f, seed ^ 0xA54FF53A5F1D36F1ULL) * 16.0f;
    const f32 w2z = quinticSigned(qx * 0.0052f - 9.4f, qz * 0.0052f + 18.6f, seed ^ 0x510E527FADE682D1ULL) * 16.0f;

    return quinticSigned((qx + w2x) * 0.00138f, (qz + w2z) * 0.00138f, seed ^ 0x9B05688C2B3E6C1FULL);
}

struct ContourHit {
    f32 signedDistM = 1e6f; // Signed Euclidean distance in meters (+right, -left)
    f32 distM = 1e6f;
    glm::vec2 tangent{1.0f, 0.0f}; // Unit flow tangent along contour
    f32 curvature = 0.0f;          // [-1..+1] signed bend curvature for Point-Bar vs Cutbank
};

template <typename FieldFn>
[[nodiscard]] inline ContourHit evaluateContour(FieldFn&& fn, f32 wx, f32 wz, f32 minGrad) noexcept {
    constexpr f32 kEps = 4.0f;
    const f32 fC  = fn(wx, wz);
    const f32 fPX = fn(wx + kEps, wz);
    const f32 fMX = fn(wx - kEps, wz);
    const f32 fPZ = fn(wx, wz + kEps);
    const f32 fMZ = fn(wx, wz - kEps);

    const f32 dFx = (fPX - fMX) / (2.0f * kEps);
    const f32 dFz = (fPZ - fMZ) / (2.0f * kEps);
    const f32 gradMag = std::hypot(dFx, dFz);
    const f32 safeGrad = std::max(gradMag, minGrad);

    ContourHit out{};
    out.signedDistM = fC / safeGrad;
    out.distM = std::abs(out.signedDistM);

    if (gradMag > 1e-6f) {
        const f32 nx = dFx / gradMag;
        const f32 nz = dFz / gradMag;
        out.tangent = glm::vec2{-nz, nx};

        // Approximate bend curvature from Laplacian of scalar field along tangent
        const f32 d2x = (fPX - 2.0f * fC + fMX) / (kEps * kEps);
        const f32 d2z = (fPZ - 2.0f * fC + fMZ) / (kEps * kEps);
        const f32 lap = d2x + d2z;
        out.curvature = std::clamp(lap / std::max(gradMag * 0.025f, 1e-5f), -1.0f, 1.0f);
    }
    return out;
}

} // namespace

RiverHydrologyCache::RiverHydrologyCache(
    f32 seaLevelY,
    HeightEvalFn heightEval,
    i32 worldSeed,
    ContEvalFn contEval)
    : seaLevelY_(seaLevelY),
      seed_(splitMix64(static_cast<u64>(static_cast<u32>(worldSeed)) ^ 0x5A8279996ED9EBA1ULL)),
      heightEval_(std::move(heightEval)),
      contEval_(std::move(contEval)) {}

WaterForceSample RiverHydrologyCache::sampleWater(f32 wx, f32 wz, f32 rawTerrainY) const {
    const f32 cont = contEval_
        ? contEval_(wx, wz)
        : std::clamp((rawTerrainY - seaLevelY_) / 45.0f, -0.5f, 0.8f);
    return sampleWaterWithCont(wx, wz, rawTerrainY, cont);
}

WaterForceSample RiverHydrologyCache::sampleWaterWithCont(
    f32 wx,
    f32 wz,
    f32 rawTerrainY,
    f32 cont) const noexcept {
    WaterForceSample out{};
    const f32 oceanSurfaceY = seaLevelY_ + 0.35f;

    // -------------------------------------------------------------------------
    // 1. MAIN CONTINENTAL MEANDERING RIVERS + INLAND LAKE SWELLS + DELTAS
    // -------------------------------------------------------------------------
    const f32 landMask = smoothstep(-0.04f, 0.015f, cont);
    f32 mainDistM = 1e6f;
    f32 mainHalfW = 12.0f;
    f32 mainWaterY = oceanSurfaceY;
    glm::vec2 mainFlowDir{1.0f, 0.0f};

    if (landMask > 0.01f) {
        const ContourHit mainHit = evaluateContour(
            [this](f32 x, f32 z) noexcept { return evalMainRiverField(x, z, seed_); },
            wx, wz, 0.00034f);
        mainDistM = mainHit.distM;

        // Orient flow tangent downhill toward lower continentalness (always flows TO the ocean!)
        mainFlowDir = mainHit.tangent;
        if (contEval_) {
            const f32 cFwd = contEval_(wx + mainFlowDir.x * 24.0f, wz + mainFlowDir.y * 24.0f);
            if (cFwd > cont) {
                mainFlowDir = -mainFlowDir;
            }
        }

        // Smooth continuous river width: 17-24m inland -> 26-44m mid-continent -> 48-68m coastal estuary/delta!
        const f32 coastProximity = 1.0f - smoothstep(0.01f, 0.62f, cont);
        const f32 widthVar = 0.82f + 0.36f * quinticNoise01(wx * 0.0017f, wz * 0.0017f, seed_ ^ 0x1F83D9ABULL);
        const f32 estuaryFlare = (1.0f - smoothstep(-0.01f, 0.06f, cont)) * 13.0f;
        const f32 baseHalfW = (8.5f + coastProximity * 13.5f) * widthVar + estuaryFlare;

        // Organic River-Fed Inland Basin Lake Swells (80..220m wide curved lakes along lowland valleys!)
        const f32 lakeNoise = quinticNoise01(wx * 0.00078f, wz * 0.00078f, seed_ ^ 0x5BE0CD19ULL);
        const f32 lakeSwell = smoothstep(0.66f, 0.86f, lakeNoise) *
                              smoothstep(0.04f, 0.16f, cont) *
                              (1.0f - smoothstep(62.0f, 125.0f, rawTerrainY));
        mainHalfW = (baseHalfW + lakeSwell * 64.0f) * landMask;
        const bool isLakeZone = (lakeSwell > 0.22f);

        // Silky-smooth longitudinal river water elevation (sea-level on lowlands, ultra-gentle rise deep inland)
        mainWaterY = oceanSurfaceY + smoothstep(0.32f, 0.88f, cont) * 8.0f;

        // Valley vs Gorge envelope: gentle wide floodplain in lowlands, steep dramatic River Gorge in high mountains!
        const f32 cutAboveWater = rawTerrainY - mainWaterY;
        const f32 gorgeStrength = smoothstep(26.0f, 68.0f, cutAboveWater);
        const f32 bankMargin = std::clamp(mainHalfW * 0.72f, 7.5f, 18.0f) * (1.0f - 0.38f * gorgeStrength);
        const f32 valleyMargin = std::clamp(mainHalfW * 2.5f + 32.0f, 44.0f, 108.0f) * (1.0f - 0.62f * gorgeStrength);
        const f32 totalOuterR = mainHalfW + bankMargin + valleyMargin;

        if (mainDistM < totalOuterR) {
            out.channelWidth = mainHalfW * 2.0f;
            out.riparianFactor = (1.0f - smoothstep(mainHalfW, mainHalfW + bankMargin + valleyMargin * 0.45f, mainDistM)) *
                                 (1.0f - 0.60f * gorgeStrength);

            // Natural wooded island inside wide inland lake swells or river deltas!
            f32 islandLift = 0.0f;
            if ((isLakeZone || estuaryFlare > 4.0f) && mainHalfW > 24.0f && mainDistM < mainHalfW * 0.56f) {
                const f32 islN = quinticNoise01(wx * 0.015f, wz * 0.015f, seed_ ^ 0x766A0ABBULL);
                const f32 centerMask = 1.0f - smoothstep(mainHalfW * 0.20f, mainHalfW * 0.56f, mainDistM);
                islandLift = smoothstep(0.62f, 0.82f, islN) * centerMask * 7.5f;
            }

            const f32 sideNorm = mainHit.signedDistM / std::max(mainHalfW, 1.0f);
            const f32 sideDot = sideNorm * mainHit.curvature; // >0 outer Cutbank, <0 inner Point Bar
            const f32 asymStrength = (1.0f - 0.70f * gorgeStrength) * (1.0f - 0.75f * lakeSwell);

            if (mainDistM <= mainHalfW) {
                const f32 thalwegShift = mainHit.curvature * 0.30f * asymStrength;
                const f32 uShifted = std::clamp(std::abs(sideNorm - thalwegShift) / (1.0f + std::abs(thalwegShift)), 0.0f, 1.0f);
                const f32 bedProfile = 1.0f - uShifted * uShifted;
                const f32 maxDepth = std::clamp(2.8f + mainHalfW * 0.22f + lakeSwell * 5.0f, 3.0f, 14.0f);
                const f32 targetBed = mainWaterY - std::max(0.55f, maxDepth * (0.28f + 0.72f * bedProfile)) + islandLift;

                out.carvedBedY = std::min(rawTerrainY, targetBed);
                out.bankBlend = (out.carvedBedY < rawTerrainY - 0.02f) ? 1.0f : 0.0f;

                if (out.carvedBedY < mainWaterY - 0.12f) {
                    out.hasWater = true;
                    out.isRiver = !isLakeZone;
                    out.isInlandLake = isLakeZone;
                    out.waterSurfaceY = mainWaterY;
                    out.depth = std::max(0.20f, mainWaterY - out.carvedBedY);
                    const f32 speed = isLakeZone
                        ? 0.25f
                        : std::clamp(1.2f + 1.4f * (1.0f - uShifted * uShifted) + gorgeStrength * 1.4f, 0.8f, 4.5f);
                    out.flowVelocity = glm::vec3{mainFlowDir.x * speed, 0.0f, mainFlowDir.y * speed};
                    out.dischargeQ = isLakeZone ? 0.0f : std::clamp(mainHalfW * maxDepth * speed * 1.15f, 18.0f, 950.0f);
                    out.hydraulicPowerKw = isLakeZone ? 0.0f : (9.81f * out.dischargeQ * 0.18f);
                    const f32 bankFoam = smoothstep(0.76f, 1.0f, mainDistM / std::max(mainHalfW, 1.0f)) * 0.26f;
                    const f32 rapidFoam = gorgeStrength * smoothstep(2.2f, 4.2f, speed) * 0.55f;
                    out.foam = std::clamp(std::max(bankFoam, rapidFoam), 0.0f, 1.0f);

                    if (!isLakeZone && sideDot < -0.15f && mainDistM > mainHalfW * 0.45f) {
                        out.pointBarFactor = smoothstep(-0.15f, -0.65f, sideDot) *
                                             smoothstep(mainHalfW * 0.45f, mainHalfW, mainDistM) * asymStrength;
                    }
                } else {
                    // Emergent island top inside lake/delta!
                    out.pointBarFactor = 0.45f;
                    out.riparianFactor = 1.0f;
                }
            } else if (mainDistM < mainHalfW + bankMargin) {
                const f32 bankT = (mainDistM - mainHalfW) / std::max(bankMargin, 0.5f);
                const bool isInnerPointBar = !isLakeZone && (sideDot < -0.18f) && (gorgeStrength < 0.45f);
                const f32 bt = isInnerPointBar
                    ? std::pow(smoothstep01(bankT), 1.60f)
                    : (gorgeStrength > 0.35f ? std::pow(smoothstep01(bankT), 0.65f) : smoothstep01(bankT));
                const f32 edgeY = mainWaterY + (isInnerPointBar ? 0.12f : 0.35f);
                const f32 shoulderY = std::min(
                    rawTerrainY,
                    mainWaterY + 2.6f + std::max(0.0f, rawTerrainY - (mainWaterY + 2.6f)) * (0.20f + 0.55f * gorgeStrength));
                const f32 bankY = edgeY + (shoulderY - edgeY) * bt;
                out.carvedBedY = std::min(rawTerrainY, bankY);
                out.bankBlend = (out.carvedBedY < rawTerrainY - 0.04f) ? (1.0f - bt * 0.55f) : 0.0f;
                if (isInnerPointBar) {
                    out.pointBarFactor = (1.0f - smoothstep01(bankT)) * smoothstep(-0.18f, -0.65f, sideDot) * asymStrength;
                }
                if (gorgeStrength > 0.15f && out.carvedBedY < rawTerrainY - 3.5f) {
                    out.gorgeWallFactor = gorgeStrength * (1.0f - bankT * 0.30f);
                }
            } else {
                const f32 vt = smoothstep01((mainDistM - (mainHalfW + bankMargin)) / std::max(valleyMargin, 1.0f));
                const f32 shoulderY = std::min(
                    rawTerrainY,
                    mainWaterY + 2.6f + std::max(0.0f, rawTerrainY - (mainWaterY + 2.6f)) * (0.20f + 0.55f * gorgeStrength));
                const f32 valleyY = shoulderY + (rawTerrainY - shoulderY) * vt;
                out.carvedBedY = std::min(rawTerrainY, valleyY);
                out.bankBlend = (out.carvedBedY < rawTerrainY - 0.06f) ? ((1.0f - vt) * 0.45f) : 0.0f;
                if (gorgeStrength > 0.22f && out.carvedBedY < rawTerrainY - 5.0f) {
                    out.gorgeWallFactor = gorgeStrength * (1.0f - vt) * 0.72f;
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 2. ORGANIC TAPERED TRIBUTARY STREAMS & MOUNTAIN BROOKS (ZERO blunt stubs!)
    //    Strictly inland (cont > 0.05 -> never runs perched along a coastal beach!)
    // -------------------------------------------------------------------------
    if (cont > 0.05f && rawTerrainY < seaLevelY_ + 112.0f && mainDistM < 420.0f) {
        const f32 corridorTaper = 1.0f - smoothstep(110.0f, 390.0f, mainDistM);
        const f32 altTaper = 1.0f - smoothstep(68.0f, 112.0f, rawTerrainY);
        const f32 coastTaper = smoothstep(0.05f, 0.14f, cont);
        const f32 tribStrength = corridorTaper * altTaper * coastTaper;

        if (tribStrength > 0.04f) {
            const ContourHit tribHit = evaluateContour(
                [this](f32 x, f32 z) noexcept { return evalTribRiverField(x, z, seed_); },
                wx, wz, 0.00075f);

            // Continuous headwater taper: shrinks smoothly to 0m so tributaries NEVER end in blunt stubs!
            const f32 tribHalfW = (1.1f + 3.9f * smoothstep(0.10f, 0.95f, tribStrength)) *
                                  smoothstep(0.04f, 0.36f, tribStrength);
            const f32 tribBank = std::clamp(tribHalfW * 1.45f + 2.5f, 3.0f, 11.0f);
            const f32 tribValley = tribBank * 2.2f;
            const f32 tribOuter = tribHalfW + tribBank + tribValley;

            if (tribHalfW > 0.65f && tribHit.distM < tribOuter) {
                // Smooth tributary water elevation anchored to mainWaterY at confluence, gently climbing away from it!
                const f32 headRise = smoothstep(mainHalfW + 25.0f, 360.0f, mainDistM) *
                                     std::clamp((rawTerrainY - mainWaterY) * 0.12f, 0.0f, 6.5f);
                const f32 tribWaterY = mainWaterY + headRise;

                // Orient tributary flow toward the main river!
                glm::vec2 tDir = tribHit.tangent;
                const f32 dPlus = std::abs(evalMainRiverField(wx + tDir.x * 16.0f, wz + tDir.y * 16.0f, seed_));
                const f32 dHere = std::abs(evalMainRiverField(wx, wz, seed_));
                if (dPlus > dHere) {
                    tDir = -tDir;
                }

                const f32 tRip = 1.0f - smoothstep(tribHalfW, tribOuter, tribHit.distM);
                out.riparianFactor = std::max(out.riparianFactor, tRip * 0.88f);

                if (tribHit.distM <= tribHalfW) {
                    const f32 u = tribHit.distM / std::max(tribHalfW, 0.5f);
                    const f32 tDepth = std::clamp(0.75f + tribHalfW * 0.34f, 0.70f, 2.6f);
                    const f32 tBed = tribWaterY - std::max(0.40f, tDepth * (0.35f + 0.65f * (1.0f - u * u)));
                    const f32 curBed = (out.bankBlend > 0.01f) ? out.carvedBedY : rawTerrainY;
                    out.carvedBedY = std::min(curBed, tBed);
                    out.bankBlend = (out.carvedBedY < rawTerrainY - 0.02f) ? 1.0f : out.bankBlend;

                    // Inside main river channel, main river keeps its smooth surface; outside, tributary owns it!
                    if (!out.hasWater) {
                        out.hasWater = true;
                        out.isRiver = true;
                        out.isStream = (tribHalfW <= 3.1f);
                        out.waterSurfaceY = tribWaterY;
                        out.depth = std::max(0.22f, tribWaterY - out.carvedBedY);
                        out.channelWidth = tribHalfW * 2.0f;
                        const f32 spd = std::clamp(1.3f + (1.0f - u * u) * 1.1f + (headRise * 0.08f), 1.0f, 3.8f);
                        out.flowVelocity = glm::vec3{tDir.x * spd, 0.0f, tDir.y * spd};
                        out.dischargeQ = std::clamp(tribHalfW * tDepth * spd * 1.05f, 1.2f, 42.0f);
                        out.hydraulicPowerKw = 9.81f * out.dischargeQ * 0.16f;
                        out.foam = std::clamp(smoothstep(0.72f, 1.0f, u) * 0.34f + (out.isStream ? 0.18f : 0.08f), 0.0f, 0.85f);
                    } else {
                        // Confluence zone: keep depth & blend foam smoothly with zero vertical step!
                        out.depth = std::max(out.depth, out.waterSurfaceY - out.carvedBedY);
                    }
                } else {
                    const f32 bt = smoothstep(tribHalfW, tribOuter, tribHit.distM);
                    const f32 targetBankY = tribWaterY + 0.30f + std::max(0.0f, rawTerrainY - (tribWaterY + 0.30f)) * bt;
                    const f32 curBed = (out.bankBlend > 0.01f) ? out.carvedBedY : rawTerrainY;
                    if (targetBankY < curBed) {
                        out.carvedBedY = targetBankY;
                        out.bankBlend = std::max(out.bankBlend, (1.0f - bt) * 0.72f);
                    }
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 3. GRID-FREE GLACIAL ALPINE TARNS (Highland cirque lakes 36..88m wide!)
    // -------------------------------------------------------------------------
    if (!out.hasWater && cont > 0.18f && rawTerrainY > seaLevelY_ + 40.0f && rawTerrainY < seaLevelY_ + 145.0f && mainDistM > 140.0f) {
        constexpr f32 kTarnCell = 640.0f;
        const i32 baseCx = static_cast<i32>(std::floor(wx / kTarnCell));
        const i32 baseCz = static_cast<i32>(std::floor(wz / kTarnCell));
        for (i32 dz = -1; dz <= 1 && !out.hasWater; ++dz) {
            for (i32 dx = -1; dx <= 1 && !out.hasWater; ++dx) {
                const i32 cx = baseCx + dx;
                const i32 cz = baseCz + dz;
                const u64 h = hash2D(cx, cz, seed_ ^ 0xA24BAED4963EE407ULL);
                if (hash01(h) > 0.24f) {
                    continue;
                }
                const f32 centerX = (static_cast<f32>(cx) + 0.24f + 0.52f * hash01(splitMix64(h ^ 0x11ULL))) * kTarnCell;
                const f32 centerZ = (static_cast<f32>(cz) + 0.24f + 0.52f * hash01(splitMix64(h ^ 0x22ULL))) * kTarnCell;
                const f32 rx = 18.0f + 22.0f * hash01(splitMix64(h ^ 0x33ULL));
                const f32 rz = 16.0f + 20.0f * hash01(splitMix64(h ^ 0x44ULL));
                const f32 relX = wx - centerX;
                const f32 relZ = wz - centerZ;
                const f32 maxR = std::max(rx, rz) + 28.0f;
                if (std::abs(relX) > maxR || std::abs(relZ) > maxR) {
                    continue;
                }
                // Check center terrain is in the highland cirque band (and relatively flat, not a sheer peak!)
                const f32 centerH = heightEval_ ? heightEval_(centerX, centerZ) : rawTerrainY;
                if (centerH < seaLevelY_ + 42.0f || centerH > seaLevelY_ + 135.0f) {
                    continue;
                }
                const f32 ang = hash01(splitMix64(h ^ 0x55ULL)) * 3.14159265f;
                const f32 ca = std::cos(ang);
                const f32 sa = std::sin(ang);
                const f32 lx = (relX * ca + relZ * sa) / rx;
                const f32 lz = (-relX * sa + relZ * ca) / rz;
                const f32 warp = quinticSigned(wx * 0.032f, wz * 0.032f, seed_ ^ 0xC1059ED8ULL) * 0.22f;
                const f32 rNorm = std::hypot(lx, lz) + warp;
                if (rNorm >= 1.55f) {
                    continue;
                }
                const f32 tarnWaterY = centerH - 1.5f;
                const f32 rimLiftY = tarnWaterY + 1.2f;
                if (rNorm < 1.0f) {
                    const f32 bowl = std::pow(1.0f - rNorm * rNorm, 0.55f);
                    const f32 maxD = 3.5f + 5.5f * hash01(splitMix64(h ^ 0x66ULL));
                    const f32 bedY = tarnWaterY - std::max(0.45f, maxD * bowl);
                    out.carvedBedY = std::min(rawTerrainY, bedY);
                    out.bankBlend = 1.0f;
                    out.hasWater = true;
                    out.isPerchedLake = true;
                    out.waterSurfaceY = tarnWaterY;
                    out.depth = std::max(0.25f, tarnWaterY - out.carvedBedY);
                    out.riparianFactor = 1.0f;
                    out.flowVelocity = glm::vec3{0.12f, 0.0f, 0.08f};
                    out.foam = (out.depth < 0.70f) ? (1.0f - out.depth / 0.70f) * 0.28f : 0.0f;
                } else {
                    // Gently grade outer cirque shore so tarn water ALWAYS sits neatly in a natural mountain bowl
                    const f32 t = smoothstep(1.0f, 1.55f, rNorm);
                    const f32 shoreY = rimLiftY + (rawTerrainY - rimLiftY) * t;
                    out.carvedBedY = shoreY;
                    out.bankBlend = (1.0f - t) * 0.85f;
                    out.riparianFactor = std::max(out.riparianFactor, (1.0f - t) * 0.80f);
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 4. SEA-LEVEL OCEAN & COASTAL BAYS (Seamless merger at oceanSurfaceY!)
    // -------------------------------------------------------------------------
    const f32 effBedY = (out.bankBlend > 0.01f) ? out.carvedBedY : rawTerrainY;
    if (effBedY < oceanSurfaceY - 0.10f) {
        if (!out.hasWater || out.waterSurfaceY <= oceanSurfaceY) {
            out.hasWater = true;
            out.waterSurfaceY = oceanSurfaceY;
            out.depth = std::max(0.15f, oceanSurfaceY - effBedY);
            if (!out.isRiver && !out.isInlandLake) {
                out.flowVelocity = glm::vec3{0.35f, 0.0f, 0.18f};
                out.dischargeQ = 0.0f;
                out.hydraulicPowerKw = 0.0f;
                out.foam = (out.depth < 0.85f) ? (1.0f - out.depth / 0.85f) * 0.45f : 0.0f;
                if (cont < 0.035f) {
                    out.poolType = WaterPoolType::SaltWater;
                }
            }
        }
    }

    return out;
}

} // namespace voxel
