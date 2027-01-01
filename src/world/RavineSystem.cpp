#include "world/RavineSystem.hpp"

#include <algorithm>
#include <cmath>

namespace voxel {

namespace {

[[nodiscard]] constexpr u64 splitMix64(u64 x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31U);
}

[[nodiscard]] constexpr f32 hash01(u64 h) noexcept {
    return static_cast<f32>((h >> 40U) & 0xFFFFFFULL) / 16777215.0f;
}

[[nodiscard]] u64 cellHash(u64 seed, i32 cx, i32 cz, u64 salt) noexcept {
    const u64 k = (static_cast<u64>(static_cast<u32>(cx)) << 32U) |
                  static_cast<u64>(static_cast<u32>(cz));
    return splitMix64(seed ^ (k * 0x9E3779B97F4A7C15ULL) ^ salt);
}

[[nodiscard]] f32 smoothstep(f32 e0, f32 e1, f32 x) noexcept {
    const f32 t = std::clamp((x - e0) / std::max(e1 - e0, 1e-5f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

[[nodiscard]] f32 valueNoise2D(u64 seed, f32 x, f32 z) noexcept {
    const i32 ix = static_cast<i32>(std::floor(x));
    const i32 iz = static_cast<i32>(std::floor(z));
    const f32 fx = x - static_cast<f32>(ix);
    const f32 fz = z - static_cast<f32>(iz);
    const f32 u = fx * fx * (3.0f - 2.0f * fx);
    const f32 v = fz * fz * (3.0f - 2.0f * fz);

    const f32 a = hash01(cellHash(seed, ix, iz, 0x11A3ULL));
    const f32 b = hash01(cellHash(seed, ix + 1, iz, 0x11A3ULL));
    const f32 c = hash01(cellHash(seed, ix, iz + 1, 0x11A3ULL));
    const f32 d = hash01(cellHash(seed, ix + 1, iz + 1, 0x11A3ULL));

    return (a + (b - a) * u) + ((c + (d - c) * u) - (a + (b - a) * u)) * v;
}

[[nodiscard]] f32 signedNoise2D(u64 seed, f32 x, f32 z) noexcept {
    return valueNoise2D(seed, x, z) * 2.0f - 1.0f;
}

[[nodiscard]] f32 fbm2D(u64 seed, f32 x, f32 z, i32 octaves) noexcept {
    f32 sum = 0.0f;
    f32 amp = 0.5f;
    f32 freq = 1.0f;
    f32 norm = 0.0f;
    for (i32 i = 0; i < octaves; ++i) {
        sum += signedNoise2D(seed + static_cast<u64>(i) * 977ULL, x * freq, z * freq) * amp;
        norm += amp;
        freq *= 2.03f;
        amp *= 0.5f;
    }
    return (norm > 0.0f) ? (sum / norm) : 0.0f;
}

[[nodiscard]] f32 valueNoise3D(u64 seed, f32 x, f32 y, f32 z) noexcept {
    const i32 ix = static_cast<i32>(std::floor(x));
    const i32 iy = static_cast<i32>(std::floor(y));
    const i32 iz = static_cast<i32>(std::floor(z));
    const f32 fx = x - static_cast<f32>(ix);
    const f32 fy = y - static_cast<f32>(iy);
    const f32 fz = z - static_cast<f32>(iz);
    const f32 u = fx * fx * (3.0f - 2.0f * fx);
    const f32 v = fy * fy * (3.0f - 2.0f * fy);
    const f32 w = fz * fz * (3.0f - 2.0f * fz);

    auto h3 = [&](i32 px, i32 py, i32 pz) noexcept -> f32 {
        u64 k = seed ^ (static_cast<u64>(static_cast<u32>(px)) * 0x9E3779B97F4A7C15ULL);
        k = splitMix64(k ^ (static_cast<u64>(static_cast<u32>(py)) * 0xBF58476D1CE4E5B9ULL));
        k = splitMix64(k ^ (static_cast<u64>(static_cast<u32>(pz)) * 0x94D049BB133111EBULL));
        return hash01(k);
    };

    const f32 c000 = h3(ix, iy, iz);
    const f32 c100 = h3(ix + 1, iy, iz);
    const f32 c010 = h3(ix, iy + 1, iz);
    const f32 c110 = h3(ix + 1, iy + 1, iz);
    const f32 c001 = h3(ix, iy, iz + 1);
    const f32 c101 = h3(ix + 1, iy, iz + 1);
    const f32 c011 = h3(ix, iy + 1, iz + 1);
    const f32 c111 = h3(ix + 1, iy + 1, iz + 1);

    const f32 x00 = c000 + (c100 - c000) * u;
    const f32 x10 = c010 + (c110 - c010) * u;
    const f32 x01 = c001 + (c101 - c001) * u;
    const f32 x11 = c011 + (c111 - c011) * u;
    const f32 y0 = x00 + (x10 - x00) * v;
    const f32 y1 = x01 + (x11 - x01) * v;
    return y0 + (y1 - y0) * w;
}

} // namespace

RavineEvaluator::RavineEvaluator(i32 worldSeed, f32 seaLevelY) noexcept
    : seed_(splitMix64(static_cast<u64>(static_cast<u32>(worldSeed)) ^ 0x4C1F8E7B9A23D501ULL)),
      seaLevelY_(seaLevelY) {}

RavineSample RavineEvaluator::sampleColumn(
    f32 wx,
    f32 wz,
    f32 macroH,
    f32 cont,
    f32 riverInfluence01) const noexcept {
    RavineSample out{};

    // Strict inland guard: never punch ravines, sinkholes, or sulfide pools into open ocean or wet beaches
    if (cont < 0.08f || macroH < seaLevelY_ + 5.0f) {
        return out;
    }

    const f32 inlandMask = smoothstep(0.11f, 0.24f, cont) * smoothstep(seaLevelY_ + 6.0f, seaLevelY_ + 18.0f, macroH);

    // -------------------------------------------------------------------------
    // 1. FINITE WINDING TECTONIC CHASMS / RAVINES (cell-anchored open fissures)
    //    Uses a single-valued longitudinal meander vCenter(u) over finite length [-halfLen..+halfLen]
    //    so fissures ALWAYS have natural tapered endpoints and NEVER curl into closed O-rings/donuts!
    //    Natural stone bridges span 100% wall-to-wall across lateral width at fixed u stations
    //    so bridges are ALWAYS anchored into both cliff faces (zero floating rock discs!).
    // -------------------------------------------------------------------------
    if (inlandMask > 0.05f && riverInfluence01 < 0.35f) {
        const f32 riverFade = 1.0f - smoothstep(0.05f, 0.30f, riverInfluence01);
        constexpr f32 kRavineCell = 780.0f;
        const i32 baseCx = static_cast<i32>(std::floor(wx / kRavineCell));
        const i32 baseCz = static_cast<i32>(std::floor(wz / kRavineCell));

        for (i32 dz = -1; dz <= 1; ++dz) {
            for (i32 dx = -1; dx <= 1; ++dx) {
                const i32 cx = baseCx + dx;
                const i32 cz = baseCz + dz;
                const u64 h = cellHash(seed_, cx, cz, 0xA101C404ULL);
                if (hash01(h) > 0.36f) {
                    continue; // ~36% of 780m inland cells host an open-ended tectonic fissure
                }

                const f32 centerX = (static_cast<f32>(cx) + 0.18f + 0.64f * hash01(splitMix64(h ^ 0x11ULL))) * kRavineCell;
                const f32 centerZ = (static_cast<f32>(cz) + 0.18f + 0.64f * hash01(splitMix64(h ^ 0x22ULL))) * kRavineCell;
                const f32 halfLen = 90.0f + 75.0f * hash01(splitMix64(h ^ 0x33ULL)); // 180..330m total fissure length

                const f32 maxBound = halfLen + 64.0f;
                const f32 relX = wx - centerX;
                const f32 relZ = wz - centerZ;
                if (std::abs(relX) > maxBound || std::abs(relZ) > maxBound) {
                    continue;
                }

                const f32 theta = hash01(splitMix64(h ^ 0x44ULL)) * 3.14159265f;
                const f32 tx = std::cos(theta);
                const f32 tz = std::sin(theta);
                const f32 nx = -tz;
                const f32 nz = tx;

                const f32 u = relX * tx + relZ * tz;
                const f32 v = relX * nx + relZ * nz;
                if (std::abs(u) > halfLen + 12.0f) {
                    continue;
                }

                // Smoothly taper width & depth down to 0 at both fissure endpoints (open-ended scar!)
                const f32 absS = std::abs(u) / halfLen;
                const f32 endTaper = 1.0f - smoothstep(0.72f, 1.0f, absS);
                const f32 activeEnv = endTaper * inlandMask * riverFade;
                if (activeEnv <= 0.03f) {
                    continue;
                }

                // Single-valued S-curve meander along u (mathematically impossible to self-loop!)
                const f32 s = std::clamp(u / halfLen, -1.0f, 1.0f);
                const f32 amp1  = 14.0f + 18.0f * hash01(splitMix64(h ^ 0x55ULL));
                const f32 freq1 = 1.9f  + 1.4f  * hash01(splitMix64(h ^ 0x66ULL));
                const f32 ph1   = hash01(splitMix64(h ^ 0x77ULL)) * 6.2831853f;
                const f32 amp2  = 5.0f  + 8.0f  * hash01(splitMix64(h ^ 0x88ULL));
                const f32 freq2 = 4.3f  + 2.8f  * hash01(splitMix64(h ^ 0x99ULL));
                const f32 ph2   = hash01(splitMix64(h ^ 0xAAULL)) * 6.2831853f;

                const f32 vCenter = amp1 * std::sin(s * freq1 + ph1) + amp2 * std::sin(s * freq2 + ph2);
                const f32 dvdu = (amp1 * freq1 * std::cos(s * freq1 + ph1) +
                                  amp2 * freq2 * std::cos(s * freq2 + ph2)) / halfLen;
                const f32 wallJit = fbm2D(seed_ ^ 0xB202ULL, wx * 0.032f, wz * 0.032f, 2) * 2.2f;
                const f32 perpDist = std::abs(v - vCenter + wallJit) / std::sqrt(1.0f + dvdu * dvdu);

                // Variable half-width: ~5.2..11.0m -> 10.4..22m wide canyon, pinching cleanly at ends
                const f32 widthVar = 5.2f + 5.8f * valueNoise2D(seed_ ^ 0xC505ULL, wx * 0.012f, wz * 0.012f);
                const f32 halfW = widthVar * (0.30f + 0.70f * activeEnv);
                const f32 rimW = halfW * 1.48f;

                if (perpDist < rimW) {
                    const f32 rimNorm = perpDist / std::max(rimW, 1e-4f);
                    out.rimFactor01 = std::max(out.rimFactor01, 1.0f - smoothstep(0.55f, 1.0f, rimNorm));
                }

                if (perpDist >= halfW) {
                    continue;
                }

                const f32 normDist = perpDist / std::max(halfW, 1e-4f); // 0 = center, 1 = rim
                const f32 depthProfile = std::pow(1.0f - normDist * normDist, 0.56f);

                // Depth scales from 28m in lowlands up to 74m in highlands/mountains
                const f32 depthNoise = valueNoise2D(seed_ ^ 0xD606ULL, wx * 0.008f, wz * 0.008f);
                const f32 elevBonus = std::clamp((macroH - seaLevelY_ - 14.0f) * 0.34f, 0.0f, 30.0f);
                const f32 maxDepth = (28.0f + depthNoise * 18.0f + elevBonus) * (0.30f + 0.70f * activeEnv);
                const f32 rawCarve = maxDepth * depthProfile;

                // Subtle geological ledge quantization along ravine walls (every ~12m)
                const f32 stepM = 12.0f;
                const f32 ledgeFrac = std::fmod(rawCarve, stepM) / stepM;
                const f32 ledgeShelf = smoothstep(0.18f, 0.42f, ledgeFrac) * (1.0f - smoothstep(0.42f, 0.68f, ledgeFrac));
                const f32 carveDepth = std::max(0.0f, rawCarve - ledgeShelf * 1.6f * smoothstep(0.35f, 0.85f, normDist));

                // Wall-to-wall Natural Stone Arch Bridge anchored cleanly into BOTH cliff rims!
                bool hasBridge = false;
                f32 bTopY = macroH;
                f32 bBotY = macroH - 4.0f;
                if (maxDepth > 22.0f && endTaper > 0.72f) {
                    const f32 edgeWob = signedNoise2D(seed_ ^ 0xE707ULL, wx * 0.14f, wz * 0.14f) * 1.1f;
                    auto testBridge = [&](f32 uBridge, f32 halfSpanU) noexcept {
                        const f32 du = std::abs(u - uBridge);
                        if (du < halfSpanU + edgeWob) {
                            const f32 uNorm = std::clamp(du / std::max(halfSpanU, 1.0f), 0.0f, 1.0f);
                            const f32 sag = (1.0f - normDist * normDist) * 1.4f;
                            // Arch deck thickens solidly into cliff piers near normDist -> 1.0
                            const f32 archThick = 4.0f + 5.5f * (normDist * normDist) + (1.0f - uNorm * uNorm) * 1.2f;
                            hasBridge = true;
                            bTopY = macroH - sag * 0.35f;
                            bBotY = bTopY - archThick;
                        }
                    };
                    if (hash01(splitMix64(h ^ 0xBB01ULL)) < 0.68f) {
                        const f32 uB1 = (-0.28f + 0.56f * hash01(splitMix64(h ^ 0xBB02ULL))) * halfLen;
                        const f32 span1 = 4.5f + 2.8f * hash01(splitMix64(h ^ 0xBB03ULL));
                        testBridge(uB1, span1);
                    }
                    if (!hasBridge && halfLen > 120.0f && hash01(splitMix64(h ^ 0xCC01ULL)) < 0.28f) {
                        const f32 uB2 = (0.36f + 0.16f * hash01(splitMix64(h ^ 0xCC02ULL))) * halfLen;
                        const f32 span2 = 4.2f + 2.4f * hash01(splitMix64(h ^ 0xCC03ULL));
                        testBridge(uB2, span2);
                    }
                }

                if ((carveDepth > 2.0f || hasBridge) && carveDepth >= out.carveDepth) {
                    out.inRavine = true;
                    out.carveDepth = carveDepth;
                    out.floorY = macroH - carveDepth;
                    out.centerDistNorm = normDist;
                    out.wallFactor01 = smoothstep(0.18f, 0.88f, normDist);
                    out.hasNaturalBridge = hasBridge;
                    out.bridgeTopY = bTopY;
                    out.bridgeBottomY = bBotY;

                    // Chasm floor subterranean stream/pool if bottom drops low enough
                    const f32 waterNoise = valueNoise2D(seed_ ^ 0xF808ULL, wx * 0.008f, wz * 0.008f);
                    if (out.floorY < seaLevelY_ + 8.0f && normDist < 0.56f && waterNoise > 0.36f) {
                        const f32 baseWaterY = std::max(macroH - maxDepth + 2.4f, seaLevelY_ - 22.0f);
                        if (baseWaterY > out.floorY + 0.45f) {
                            out.hasPoolWater = true;
                            out.poolWaterY = baseWaterY;
                            out.poolType = WaterPoolType::FreshWater;
                        }
                    }
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 2. KARST SINKHOLES / CENOTES (18..34m oval shaft, 24..46m deep, emerald pool)
    //    Strictly deep inland (cont > 0.22, macroH > +18m) & far outside every river/stream riparian zone
    //    so a sinkhole NEVER slices a thin dirt wall beside a stream or ocean!
    // -------------------------------------------------------------------------
    if (!out.inRavine && cont > 0.22f && macroH > seaLevelY_ + 18.0f && macroH < 145.0f && riverInfluence01 < 0.08f) {
        const f32 riverClearFade = 1.0f - smoothstep(0.01f, 0.08f, riverInfluence01);
        constexpr f32 kSinkCell = 740.0f;
        const i32 baseCx = static_cast<i32>(std::floor(wx / kSinkCell));
        const i32 baseCz = static_cast<i32>(std::floor(wz / kSinkCell));

        for (i32 dz = -1; dz <= 1; ++dz) {
            for (i32 dx = -1; dx <= 1; ++dx) {
                const i32 cx = baseCx + dx;
                const i32 cz = baseCz + dz;
                const u64 h = cellHash(seed_, cx, cz, 0x51A4B7C3ULL);
                if (hash01(h) > 0.28f) {
                    continue; // ~28% of 740m inland cells host a cenote sinkhole
                }

                const f32 centerX = (static_cast<f32>(cx) + 0.22f + 0.56f * hash01(splitMix64(h ^ 0x11ULL))) * kSinkCell;
                const f32 centerZ = (static_cast<f32>(cz) + 0.22f + 0.56f * hash01(splitMix64(h ^ 0x22ULL))) * kSinkCell;
                const f32 rx = 9.0f + 7.5f * hash01(splitMix64(h ^ 0x33ULL));
                const f32 rz = 9.0f + 7.5f * hash01(splitMix64(h ^ 0x44ULL));
                const f32 ang = hash01(splitMix64(h ^ 0x55ULL)) * 3.14159265f;

                const f32 relX = wx - centerX;
                const f32 relZ = wz - centerZ;
                const f32 maxR = std::max(rx, rz) + 12.0f;
                if (std::abs(relX) > maxR || std::abs(relZ) > maxR) {
                    continue;
                }

                const f32 ca = std::cos(ang);
                const f32 sa = std::sin(ang);
                const f32 lx = (relX * ca + relZ * sa) / rx;
                const f32 lz = (-relX * sa + relZ * ca) / rz;
                const f32 edgeWarp = signedNoise2D(seed_ ^ 0x5566ULL, wx * 0.085f, wz * 0.085f) * 0.16f;
                const f32 rNorm = std::hypot(lx, lz) + edgeWarp;

                if (rNorm < 1.38f) {
                    out.rimFactor01 = std::max(out.rimFactor01, 1.0f - smoothstep(0.85f, 1.38f, rNorm));
                }
                if (rNorm < 1.0f) {
                    const f32 sinkDepth = (24.0f + 22.0f * hash01(splitMix64(h ^ 0x66ULL))) * riverClearFade;
                    const f32 shaftProfile = std::pow(1.0f - rNorm * rNorm, 0.34f); // Near-vertical limestone shaft
                    const f32 carve = sinkDepth * shaftProfile;
                    if (carve > out.carveDepth && carve > 3.0f) {
                        out.inSinkhole = true;
                        out.carveDepth = carve;
                        out.floorY = macroH - carve;
                        out.centerDistNorm = rNorm;
                        out.wallFactor01 = smoothstep(0.50f, 0.96f, rNorm);

                        // Emerald cenote pool at the bottom of the sinkhole (5..10m deep!)
                        const f32 poolDepth = 5.5f + 4.5f * hash01(splitMix64(h ^ 0x77ULL));
                        const f32 cenoteWaterY = (macroH - sinkDepth) + poolDepth;
                        if (cenoteWaterY > out.floorY + 0.5f) {
                            out.hasPoolWater = true;
                            out.poolWaterY = cenoteWaterY;
                            out.poolType = WaterPoolType::FreshWater;
                        }
                    }
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 3. GEOTHERMAL & SULFIDE ACID POOLS (Yellowstone/Iceland terraced acid basins)
    //    Occur in inland volcanic/highland/foothill pockets away from major rivers.
    // -------------------------------------------------------------------------
    if (!out.inSinkhole && cont > 0.10f && macroH < 175.0f && riverInfluence01 < 0.28f) {
        constexpr f32 kAcidCell = 760.0f;
        const i32 baseCx = static_cast<i32>(std::floor(wx / kAcidCell));
        const i32 baseCz = static_cast<i32>(std::floor(wz / kAcidCell));

        for (i32 dz = -1; dz <= 1; ++dz) {
            for (i32 dx = -1; dx <= 1; ++dx) {
                const i32 cx = baseCx + dx;
                const i32 cz = baseCz + dz;
                const u64 h = cellHash(seed_, cx, cz, 0x9F2C3D11ULL);
                if (hash01(h) > 0.28f) {
                    continue; // ~28% of inland 760m cells contain a geothermal sulfide pool complex
                }

                const f32 centerX = (static_cast<f32>(cx) + 0.20f + 0.60f * hash01(splitMix64(h ^ 0x101ULL))) * kAcidCell;
                const f32 centerZ = (static_cast<f32>(cz) + 0.20f + 0.60f * hash01(splitMix64(h ^ 0x202ULL))) * kAcidCell;
                const f32 rx = 6.5f + 8.5f * hash01(splitMix64(h ^ 0x303ULL)); // 13..30m diameter
                const f32 rz = 6.5f + 8.5f * hash01(splitMix64(h ^ 0x404ULL));
                const f32 ang = hash01(splitMix64(h ^ 0x505ULL)) * 3.14159265f;
                const f32 rimExtra = 6.0f + 5.0f * hash01(splitMix64(h ^ 0x606ULL));

                const f32 relX = wx - centerX;
                const f32 relZ = wz - centerZ;
                const f32 boundR = std::max(rx, rz) + rimExtra + 6.0f;
                if (std::abs(relX) > boundR || std::abs(relZ) > boundR) {
                    continue;
                }

                const f32 ca = std::cos(ang);
                const f32 sa = std::sin(ang);
                const f32 lx = (relX * ca + relZ * sa) / rx;
                const f32 lz = (-relX * sa + relZ * ca) / rz;
                const f32 warp = fbm2D(seed_ ^ 0x7711ULL, wx * 0.065f, wz * 0.065f, 2) * 0.24f;
                const f32 rNorm = std::hypot(lx, lz) + warp;

                const f32 rimOuterNorm = 1.0f + rimExtra / std::max(std::min(rx, rz), 4.0f);
                if (rNorm >= rimOuterNorm) {
                    continue;
                }

                // Pool water sits slightly recessed into a terraced travertine bowl
                const f32 baseRefY = out.inRavine ? out.floorY : macroH;
                const f32 rimWeight = 1.0f - smoothstep(0.95f, rimOuterNorm, rNorm);
                out.inSulfideRim = true;
                out.acidRimFactor01 = std::max(out.acidRimFactor01, rimWeight);
                out.acidIntensity01 = std::max(out.acidIntensity01, rimWeight * 0.45f);

                if (rNorm < 1.0f) {
                    const f32 poolDepth = 2.0f + 3.0f * hash01(splitMix64(h ^ 0x707ULL));
                    const f32 bowl = std::pow(1.0f - rNorm * rNorm, 0.55f);
                    const f32 localCarve = 0.85f + poolDepth * bowl;
                    const f32 poolFloor = baseRefY - localCarve;
                    const f32 poolSurfY = baseRefY - 0.55f;

                    out.inSulfidePool = true;
                    out.carveDepth = std::max(out.carveDepth, macroH - poolFloor);
                    out.floorY = poolFloor;
                    out.centerDistNorm = rNorm;
                    out.hasPoolWater = true;
                    out.poolWaterY = poolSurfY;
                    out.poolType = WaterPoolType::SulfideAcid;
                    out.acidIntensity01 = std::clamp(0.58f + 0.42f * bowl, 0.0f, 1.0f);
                }
            }
        }
    }

    return out;
}

bool RavineEvaluator::shouldCarve3D(
    i32 wx,
    i32 wy,
    i32 wz,
    f32 macroH,
    const RavineSample& s) const noexcept {
    if (!s.inRavine && !s.inSinkhole) {
        return false;
    }

    const f32 fy = static_cast<f32>(wy);
    if (fy <= s.floorY || fy > macroH + 1.0f) {
        return false;
    }

    // Natural stone bridge: preserve the arched rock deck between bridgeBottomY and bridgeTopY,
    // while carving the deep chasm cavity cleanly beneath it!
    if (s.hasNaturalBridge) {
        if (fy >= s.bridgeBottomY && fy <= s.bridgeTopY) {
            return false;
        }
    }

    const f32 depthBelowRim = std::max(0.0f, macroH - fy);
    const f32 totalDepth = std::max(1.0f, macroH - s.floorY);
    const f32 depthFrac = std::clamp(depthBelowRim / totalDepth, 0.0f, 1.0f);

    if (s.inRavine) {
        // Bell-shaped undercut: wider in the lower half of the chasm, plus organic 3D cliff roughness
        const f32 bellExpand = std::sin(depthFrac * 3.14159265f) * 0.14f;
        const f32 rock3D = (valueNoise3D(seed_ ^ 0x3D11ULL, static_cast<f32>(wx) * 0.09f, fy * 0.12f, static_cast<f32>(wz) * 0.09f) - 0.5f) * 0.24f;
        // Stepped cliff terraces every ~12m protrude slightly inward along the upper walls
        const f32 ledgePhase = std::fmod(depthBelowRim, 12.0f) / 12.0f;
        const f32 ledgeProtrude = (ledgePhase > 0.32f && ledgePhase < 0.52f) ? 0.08f : 0.0f;
        const f32 effThreshold = 1.0f + bellExpand + rock3D - ledgeProtrude;
        return s.centerDistNorm < effThreshold;
    }

    if (s.inSinkhole) {
        // Cenote overhang lip near the top + bell-shaped limestone dome widening near the water
        const f32 lipNarrow = (depthBelowRim < 4.5f) ? -0.10f * (1.0f - depthBelowRim / 4.5f) : 0.0f;
        const f32 chamberWiden = smoothstep(0.45f, 0.92f, depthFrac) * 0.18f;
        const f32 rock3D = (valueNoise3D(seed_ ^ 0x3D22ULL, static_cast<f32>(wx) * 0.10f, fy * 0.11f, static_cast<f32>(wz) * 0.10f) - 0.5f) * 0.16f;
        return s.centerDistNorm < (1.0f + lipNarrow + chamberWiden + rock3D);
    }

    return false;
}

} // namespace voxel
