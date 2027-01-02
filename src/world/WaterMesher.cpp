#include "world/WaterMesher.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace voxel {

namespace {

constexpr f32 kTwoPi = 6.28318530717958647692f;

[[nodiscard]] inline f32 smooth01(f32 e0, f32 e1, f32 x) noexcept {
    const f32 t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

void pushWaterQuad(
    WaterMeshData& mesh,
    const WaterVertex& v0,
    const WaterVertex& v1,
    const WaterVertex& v2,
    const WaterVertex& v3) {
    const u32 base = static_cast<u32>(mesh.vertices.size());
    mesh.vertices.push_back(v0);
    mesh.vertices.push_back(v1);
    mesh.vertices.push_back(v2);
    mesh.vertices.push_back(v3);
    mesh.indices.push_back(base + 0U);
    mesh.indices.push_back(base + 1U);
    mesh.indices.push_back(base + 2U);
    mesh.indices.push_back(base + 0U);
    mesh.indices.push_back(base + 2U);
    mesh.indices.push_back(base + 3U);
}

} // namespace

f32 evalOceanWaveHeight(
    const glm::vec2& worldXZ,
    f32 waterDepth,
    f32 oceanExposure,
    f32 timeSec,
    const glm::vec2& windDirXZ,
    f32 windSpeedMs) noexcept {
    if (oceanExposure <= 0.01f) {
        return 0.0f;
    }
    const f32 wLen = glm::length(windDirXZ);
    const glm::vec2 windDir = (wLen > 1e-4f) ? (windDirXZ / wLen) : glm::vec2{0.85f, 0.52f};
    const f32 windScale = std::clamp(windSpeedMs / 10.0f, 0.30f, 1.75f);
    const f32 shoalDamp = smooth01(0.35f, 16.0f, waterDepth);
    const f32 ampScale = oceanExposure * windScale * shoalDamp;
    if (ampScale <= 1e-4f) {
        return 0.0f;
    }

    // 4 fixed-compass wind-weighted Gerstner swells (exact match to assets/shaders/water.vert!)
    struct WaveSpec {
        glm::vec2 dir;
        f32 wavelength;
        f32 amp;
        f32 speed;
    };
    constexpr std::array<WaveSpec, 4> kWaves{{
        {{ 0.9239f,  0.3827f}, 38.0f, 0.58f, 1.20f},
        {{-0.3827f,  0.9239f}, 23.0f, 0.34f, 1.48f},
        {{-0.8315f, -0.5556f}, 12.5f, 0.18f, 1.82f},
        {{ 0.5556f, -0.8315f},  6.8f, 0.09f, 2.25f},
    }};

    f32 dispY = 0.0f;
    for (const WaveSpec& w : kWaves) {
        const f32 align = std::clamp(glm::dot(w.dir, windDir) * 0.5f + 0.5f, 0.0f, 1.0f);
        const f32 dirW = 0.28f + 0.72f * align * align;
        const f32 k = kTwoPi / w.wavelength;
        const f32 proj = glm::dot(w.dir, worldXZ);
        const f32 wrappedProj = proj - w.wavelength * std::floor(proj / w.wavelength);
        const f32 phase = wrappedProj * k - std::fmod(timeSec * w.speed, kTwoPi);
        dispY += (w.amp * ampScale * dirW) * std::sin(phase);
    }
    return dispY;
}

WaterMeshData buildColumnWaterMesh(const SurfaceColumn& column) {
    WaterMeshData mesh{};

    auto hasSaltNeighbor = [&](i32 lx, i32 lz) noexcept -> bool {
        for (const auto [ox, oz] : std::array<std::pair<i32, i32>, 4>{{{-1, 0}, {1, 0}, {0, -1}, {0, 1}}}) {
            const std::size_t pIdx = SurfaceColumn::paddedIndexOf(lx + ox, lz + oz);
            if (column.paddedHasWater[pIdx] != 0U &&
                column.paddedPoolType[pIdx] == WaterPoolType::SaltWater) {
                return true;
            }
        }
        return false;
    };

    auto isCoastalSwashCell = [&](i32 lx, i32 lz, std::size_t idx) noexcept -> bool {
        if (column.hasWater[idx] != 0U || column.isRiverBed[idx] != 0U) {
            return false;
        }
        const BiomeId b = column.biome[idx];
        const bool coastalBiome =
            (b == BiomeId::Beach || b == BiomeId::Ocean || b == BiomeId::RockyCoast);
        if (!coastalBiome || column.slope[idx] > 0.38f) {
            return false;
        }
        const BlockId sb = column.surfaceBlock[idx];
        if (sb == BlockId::Grass || sb == BlockId::Podzol || sb == BlockId::ForestLitter ||
            sb == BlockId::HeatherGrass || sb == BlockId::Dirt || sb == BlockId::Mud ||
            sb == BlockId::DryDirt || sb == BlockId::Snow) {
            return false;
        }
        // Keep swash strictly on the low wet sand/pebble edge directly touching open saltwater!
        if (!hasSaltNeighbor(lx, lz)) {
            return false;
        }
        const f32 topY = static_cast<f32>(column.surfaceY[idx]) +
                         ((column.surfaceIsSlab[idx] != 0U) ? 0.5f : 1.0f);
        return topY <= column.oceanSurfaceY + 0.22f &&
               column.macroHeight[idx] <= column.oceanSurfaceY + 0.48f;
    };

    bool anyWaterOrSwash = false;
    for (i32 lz = 0; lz < kChunkSize && !anyWaterOrSwash; ++lz) {
        for (i32 lx = 0; lx < kChunkSize; ++lx) {
            const std::size_t i = SurfaceColumn::indexOf(lx, lz);
            if (column.hasWater[i] != 0U || isCoastalSwashCell(lx, lz, i)) {
                anyWaterOrSwash = true;
                break;
            }
        }
    }
    if (!anyWaterOrSwash) {
        return mesh;
    }

    mesh.vertices.reserve(512);
    mesh.indices.reserve(768);

    const f32 baseX = static_cast<f32>(column.coord.x * kChunkSize);
    const f32 baseZ = static_cast<f32>(column.coord.z * kChunkSize);

    auto hasW = [&](i32 lx, i32 lz) noexcept -> bool {
        if (lx < -1 || lz < -1 || lx > kChunkSize || lz > kChunkSize) {
            return false;
        }
        return column.paddedHasWater[SurfaceColumn::paddedIndexOf(lx, lz)] != 0U;
    };

    auto waterYAt = [&](i32 lx, i32 lz) noexcept -> f32 {
        return column.paddedWaterY[SurfaceColumn::paddedIndexOf(lx, lz)];
    };

    auto waterDepthAt = [&](i32 lx, i32 lz) noexcept -> f32 {
        const i32 cx = std::clamp(lx, -1, kChunkSize);
        const i32 cz = std::clamp(lz, -1, kChunkSize);
        return column.paddedWaterDepth[SurfaceColumn::paddedIndexOf(cx, cz)];
    };

    auto macroHeightAt = [&](i32 lx, i32 lz) noexcept -> f32 {
        const i32 cx = std::clamp(lx, -1, kChunkSize);
        const i32 cz = std::clamp(lz, -1, kChunkSize);
        return column.paddedMacroHeight[SurfaceColumn::paddedIndexOf(cx, cz)];
    };

    auto terrainTopYAt = [&](i32 lx, i32 lz) noexcept -> f32 {
        const i32 cx = std::clamp(lx, -1, kChunkSize);
        const i32 cz = std::clamp(lz, -1, kChunkSize);
        return column.paddedTerrainTopY[SurfaceColumn::paddedIndexOf(cx, cz)];
    };

    // Height for dry beach swash run-up corners: hugs the low 0.5m coastal sand apron (+0.045m)
    // while clamping out higher 1.0m dry berm neighbors so the swash sheet stays silky flat & glitch-free!
    auto swashCornerY = [&](i32 vx, i32 vz) noexcept -> f32 {
        f32 maxApronTop = column.oceanSurfaceY - 0.02f;
        bool anyApron = false;
        for (i32 dz = -1; dz <= 0; ++dz) {
            for (i32 dx = -1; dx <= 0; ++dx) {
                const i32 cx = vx + dx;
                const i32 cz = vz + dz;
                if (!hasW(cx, cz)) {
                    const f32 ty = terrainTopYAt(cx, cz);
                    if (ty <= column.oceanSurfaceY + 0.35f) {
                        maxApronTop = std::max(maxApronTop, ty);
                        anyApron = true;
                    }
                }
            }
        }
        return anyApron ? std::max(column.oceanSurfaceY + 0.015f, maxApronTop + 0.020f) : (column.oceanSurfaceY + 0.015f);
    };

    // Watertight corner-averaged height across the 1-cell padded border:
    // Whenever all wet neighbors sharing a corner are within 2.50m (all rivers, rapids, chutes & lake mouths),
    // every quad at (vx, vz) computes the EXACT SAME value regardless of refY -> smooth sloped water, ZERO vertical steps!
    constexpr f32 kMaxSmoothDropM = 2.50f;
    auto cornerHeight = [&](i32 vx, i32 vz, f32 refY) noexcept -> f32 {
        f32 minW = std::numeric_limits<f32>::max();
        f32 maxW = std::numeric_limits<f32>::lowest();
        f32 sumAll = 0.0f;
        i32 cntAll = 0;
        for (i32 dz = -1; dz <= 0; ++dz) {
            for (i32 dx = -1; dx <= 0; ++dx) {
                const i32 cx = vx + dx;
                const i32 cz = vz + dz;
                if (!hasW(cx, cz)) {
                    continue;
                }
                const f32 wy = waterYAt(cx, cz);
                minW = std::min(minW, wy);
                maxW = std::max(maxW, wy);
                sumAll += wy;
                ++cntAll;
            }
        }
        if (cntAll == 0) {
            return refY;
        }
        if (maxW - minW <= kMaxSmoothDropM) {
            return sumAll / static_cast<f32>(cntAll);
        }
        // True tall cliff waterfall (> 2.50m drop): keep upper & lower tiers cleanly separated
        f32 sum = 0.0f;
        i32 cnt = 0;
        for (i32 dz = -1; dz <= 0; ++dz) {
            for (i32 dx = -1; dx <= 0; ++dx) {
                const i32 cx = vx + dx;
                const i32 cz = vz + dz;
                if (!hasW(cx, cz)) {
                    continue;
                }
                const f32 wy = waterYAt(cx, cz);
                if (std::abs(wy - refY) <= kMaxSmoothDropM * 0.85f) {
                    sum += wy;
                    ++cnt;
                }
            }
        }
        return (cnt > 0) ? (sum / static_cast<f32>(cnt)) : refY;
    };

    // Seamless corner-averaged depth using paddedWaterDepth (identical across adjacent quads & chunks!)
    // Dry bank neighbors contribute 0.0 so water depth feathers smoothly to 0 right at the shoreline.
    auto cornerDepth = [&](i32 vx, i32 vz) noexcept -> f32 {
        const f32 d00 = hasW(vx - 1, vz - 1) ? waterDepthAt(vx - 1, vz - 1) : 0.0f;
        const f32 d10 = hasW(vx,     vz - 1) ? waterDepthAt(vx,     vz - 1) : 0.0f;
        const f32 d01 = hasW(vx - 1, vz)     ? waterDepthAt(vx - 1, vz)     : 0.0f;
        const f32 d11 = hasW(vx,     vz)     ? waterDepthAt(vx,     vz)     : 0.0f;
        return 0.25f * (d00 + d10 + d01 + d11);
    };

    // Smooth vertex normal computed identically across shared corners & chunk boundaries
    auto cornerNormal = [&](i32 vx, i32 vz, f32 hC) noexcept -> glm::vec3 {
        auto hRaw = [&](i32 cx, i32 cz) noexcept -> f32 {
            if (hasW(cx, cz)) {
                const f32 wy = waterYAt(cx, cz);
                if (std::abs(wy - hC) <= kMaxSmoothDropM) {
                    return wy;
                }
            }
            return hC;
        };
        const f32 yL = 0.5f * (hRaw(vx - 1, vz - 1) + hRaw(vx - 1, vz));
        const f32 yR = 0.5f * (hRaw(vx,     vz - 1) + hRaw(vx,     vz));
        const f32 yD = 0.5f * (hRaw(vx - 1, vz - 1) + hRaw(vx,     vz - 1));
        const f32 yU = 0.5f * (hRaw(vx - 1, vz)     + hRaw(vx,     vz));
        return glm::normalize(glm::vec3{yL - yR, 1.0f, yD - yU});
    };

    // Smoothly average interior flow, foam & biome tint across wet cells sharing a corner
    struct CornerSurfaceAttrs {
        glm::vec2 flow{0.0f};
        f32 foam = 0.0f;
        glm::vec3 tint{0.18f, 0.42f, 0.48f};
    };
    auto cornerAttrs = [&](i32 vx, i32 vz, const glm::vec2& defFlow, f32 defFoam, const glm::vec3& defTint) noexcept -> CornerSurfaceAttrs {
        glm::vec2 fSum{0.0f};
        f32 foamSum = 0.0f;
        glm::vec3 tSum{0.0f};
        i32 cnt = 0;
        for (i32 dz = -1; dz <= 0; ++dz) {
            for (i32 dx = -1; dx <= 0; ++dx) {
                const i32 cx = vx + dx;
                const i32 cz = vz + dz;
                if (cx < 0 || cz < 0 || cx >= kChunkSize || cz >= kChunkSize) {
                    continue;
                }
                const std::size_t ci = SurfaceColumn::indexOf(cx, cz);
                if (column.hasWater[ci] == 0U) {
                    continue;
                }
                fSum += column.waterFlowXZ[ci];
                foamSum += column.waterFoam[ci];
                tSum += column.waterTintAt(cx, cz);
                ++cnt;
            }
        }
        if (cnt <= 0) {
            return CornerSurfaceAttrs{defFlow, defFoam, defTint};
        }
        const f32 inv = 1.0f / static_cast<f32>(cnt);
        return CornerSurfaceAttrs{fSum * inv, foamSum * inv, tSum * inv};
    };

    // Seamless C1 macro shoreline direction (+grad macroHeight -> straight UP the beach) & signedMacroDepth!
    // Using continuous macro terrain height eliminates voxel stair-step zigzags AND keeps waves parallel to curved bays.
    auto cornerWaveMeta = [&](i32 vx, i32 vz, f32 oceanExp) noexcept -> glm::vec4 {
        if (oceanExp <= 0.01f) {
            return glm::vec4{0.0f};
        }
        const f32 h00 = macroHeightAt(vx - 1, vz - 1);
        const f32 h10 = macroHeightAt(vx,     vz - 1);
        const f32 h01 = macroHeightAt(vx - 1, vz);
        const f32 h11 = macroHeightAt(vx,     vz);
        const f32 hV = 0.25f * (h00 + h10 + h01 + h11);

        const f32 gx = ((h10 + h11) - (h00 + h01)) * 0.5f;
        const f32 gz = ((h01 + h11) - (h00 + h10)) * 0.5f;
        glm::vec2 shoreDir{gx, gz};
        const f32 gLen = glm::length(shoreDir);
        if (gLen > 0.002f) {
            shoreDir /= gLen;
        } else {
            shoreDir = glm::vec2{0.0f};
        }

        // Signed macro depth (>0 offshore in ocean, 0 right at mean shoreline, <0 up on sloping beach sand)
        f32 signedMacroDepth = column.oceanSurfaceY - hV;
        // Fallback for synthetic test columns that only populated paddedWaterDepth without macro heights
        if (std::abs(h00) < 1e-5f && std::abs(h10) < 1e-5f && std::abs(h01) < 1e-5f && std::abs(h11) < 1e-5f) {
            const f32 d00 = waterDepthAt(vx - 1, vz - 1);
            const f32 d10 = waterDepthAt(vx,     vz - 1);
            const f32 d01 = waterDepthAt(vx - 1, vz);
            const f32 d11 = waterDepthAt(vx,     vz);
            signedMacroDepth = 0.25f * (d00 + d10 + d01 + d11);
        }
        return glm::vec4{shoreDir.x, shoreDir.y, oceanExp, signedMacroDepth};
    };

    f32 minY = std::numeric_limits<f32>::max();
    f32 maxY = std::numeric_limits<f32>::lowest();

    for (i32 lz = 0; lz < kChunkSize; ++lz) {
        for (i32 lx = 0; lx < kChunkSize; ++lx) {
            const std::size_t idx = SurfaceColumn::indexOf(lx, lz);
            const bool wetCell = (column.hasWater[idx] != 0U);
            const bool swashCell = (!wetCell && isCoastalSwashCell(lx, lz, idx));
            if (!wetCell && !swashCell) {
                continue;
            }

            if (swashCell) {
                // Dry coastal beach swash run-up skirt: thin terrain-hugging water sheet with negative depth
                // so real breaking beach waves physically surge UP onto the sand and recede back!
                const f32 x0 = baseX + static_cast<f32>(lx);
                const f32 z0 = baseZ + static_cast<f32>(lz);
                const f32 x1 = x0 + 1.0f;
                const f32 z1 = z0 + 1.0f;

                const f32 sy00 = swashCornerY(lx,     lz);
                const f32 sy10 = swashCornerY(lx + 1, lz);
                const f32 sy11 = swashCornerY(lx + 1, lz + 1);
                const f32 sy01 = swashCornerY(lx,     lz + 1);

                // Encode smooth horizontal distance inland into negative depth (-0.02 right at sea edge -> -0.58 near dry berm)
                // Any corner touching a raised dry berm (> ocean+0.25m, e.g. 1m grass/sand step) is clamped to -0.55 so
                // swash ALWAYS feathers cleanly to 0% before reaching dry land or grass!
                auto swashCornerSignedElev = [&](i32 vx, i32 vz) noexcept -> f32 {
                    bool touchesDryBerm = false;
                    for (i32 dz = -1; dz <= 0; ++dz) {
                        for (i32 dx = -1; dx <= 0; ++dx) {
                            const i32 cx = vx + dx;
                            const i32 cz = vz + dz;
                            if (!hasW(cx, cz) && terrainTopYAt(cx, cz) > column.oceanSurfaceY + 0.25f) {
                                touchesDryBerm = true;
                            }
                        }
                    }
                    if (touchesDryBerm) {
                        return -0.55f;
                    }
                    const f32 h00 = macroHeightAt(vx - 1, vz - 1);
                    const f32 h10 = macroHeightAt(vx,     vz - 1);
                    const f32 h01 = macroHeightAt(vx - 1, vz);
                    const f32 h11 = macroHeightAt(vx,     vz);
                    const f32 hV = 0.25f * (h00 + h10 + h01 + h11);
                    return std::min(-0.02f, column.oceanSurfaceY - hV - 0.10f);
                };
                const f32 sd00 = swashCornerSignedElev(lx,     lz);
                const f32 sd10 = swashCornerSignedElev(lx + 1, lz);
                const f32 sd11 = swashCornerSignedElev(lx + 1, lz + 1);
                const f32 sd01 = swashCornerSignedElev(lx,     lz + 1);

                const glm::vec3 nUp = glm::normalize(glm::vec3{(sy00 + sy01 - sy10 - sy11) * 0.5f, 1.0f, (sy00 + sy10 - sy01 - sy11) * 0.5f});
                const glm::vec3 swashTint{0.08f, 0.21f, 0.25f};
                constexpr f32 kSwashExp = 0.96f;

                const glm::vec4 wm00 = cornerWaveMeta(lx,     lz,     kSwashExp);
                const glm::vec4 wm10 = cornerWaveMeta(lx + 1, lz,     kSwashExp);
                const glm::vec4 wm11 = cornerWaveMeta(lx + 1, lz + 1, kSwashExp);
                const glm::vec4 wm01 = cornerWaveMeta(lx,     lz + 1, kSwashExp);

                minY = std::min({minY, sy00, sy10, sy11, sy01}) - 0.3f;
                maxY = std::max({maxY, sy00, sy10, sy11, sy01}) + 0.5f;

                pushWaterQuad(
                    mesh,
                    WaterVertex{glm::vec3{x0, sy01, z1}, nUp, glm::vec2{0.0f}, sd01, 0.0f, swashTint, wm01},
                    WaterVertex{glm::vec3{x1, sy11, z1}, nUp, glm::vec2{0.0f}, sd11, 0.0f, swashTint, wm11},
                    WaterVertex{glm::vec3{x1, sy10, z0}, nUp, glm::vec2{0.0f}, sd10, 0.0f, swashTint, wm10},
                    WaterVertex{glm::vec3{x0, sy00, z0}, nUp, glm::vec2{0.0f}, sd00, 0.0f, swashTint, wm00});
                continue;
            }

            const f32 refY = column.waterSurfaceY[idx];
            const f32 depth = column.waterDepth[idx];
            const f32 foam = column.waterFoam[idx];
            const glm::vec2 flow = column.waterFlowXZ[idx];
            const glm::vec3 wTint = column.waterTintAt(lx, lz);
            const BiomeId b = column.biome[idx];
            const f32 oceanExp = (b == BiomeId::DeepOcean) ? 1.0f
                : ((b == BiomeId::Ocean || b == BiomeId::Beach || b == BiomeId::RockyCoast) ? 0.92f : 0.0f);

            const f32 x0 = baseX + static_cast<f32>(lx);
            const f32 z0 = baseZ + static_cast<f32>(lz);
            const f32 x1 = x0 + 1.0f;
            const f32 z1 = z0 + 1.0f;

            const f32 y00 = cornerHeight(lx,     lz,     refY);
            const f32 y10 = cornerHeight(lx + 1, lz,     refY);
            const f32 y11 = cornerHeight(lx + 1, lz + 1, refY);
            const f32 y01 = cornerHeight(lx,     lz + 1, refY);

            const f32 d00 = cornerDepth(lx,     lz);
            const f32 d10 = cornerDepth(lx + 1, lz);
            const f32 d11 = cornerDepth(lx + 1, lz + 1);
            const f32 d01 = cornerDepth(lx,     lz + 1);

            const glm::vec3 n00 = cornerNormal(lx,     lz,     y00);
            const glm::vec3 n10 = cornerNormal(lx + 1, lz,     y10);
            const glm::vec3 n11 = cornerNormal(lx + 1, lz + 1, y11);
            const glm::vec3 n01 = cornerNormal(lx,     lz + 1, y01);

            const CornerSurfaceAttrs a00 = cornerAttrs(lx,     lz,     flow, foam, wTint);
            const CornerSurfaceAttrs a10 = cornerAttrs(lx + 1, lz,     flow, foam, wTint);
            const CornerSurfaceAttrs a11 = cornerAttrs(lx + 1, lz + 1, flow, foam, wTint);
            const CornerSurfaceAttrs a01 = cornerAttrs(lx,     lz + 1, flow, foam, wTint);

            const glm::vec4 wm00 = cornerWaveMeta(lx,     lz,     oceanExp);
            const glm::vec4 wm10 = cornerWaveMeta(lx + 1, lz,     oceanExp);
            const glm::vec4 wm11 = cornerWaveMeta(lx + 1, lz + 1, oceanExp);
            const glm::vec4 wm01 = cornerWaveMeta(lx,     lz + 1, oceanExp);

            minY = std::min({minY, y00, y10, y11, y01}) - (oceanExp > 0.1f ? 3.0f : 0.2f);
            maxY = std::max({maxY, y00, y10, y11, y01}) + (oceanExp > 0.1f ? 3.0f : 0.2f);

            const glm::vec3 p01{x0, y01, z1};
            const glm::vec3 p11{x1, y11, z1};
            const glm::vec3 p10{x1, y10, z0};
            const glm::vec3 p00{x0, y00, z0};

            auto boostSlopeFoam = [](f32 baseFoam, const glm::vec3& n) noexcept -> f32 {
                const f32 slopeAmt = std::clamp(1.0f - n.y, 0.0f, 1.0f);
                const f32 rapidSlope = std::max(0.0f, slopeAmt - 0.032f);
                return std::clamp(baseFoam + rapidSlope * 0.95f, 0.0f, 0.82f);
            };
            pushWaterQuad(
                mesh,
                WaterVertex{p01, n01, a01.flow, d01, boostSlopeFoam(a01.foam, n01), a01.tint, wm01},
                WaterVertex{p11, n11, a11.flow, d11, boostSlopeFoam(a11.foam, n11), a11.tint, wm11},
                WaterVertex{p10, n10, a10.flow, d10, boostSlopeFoam(a10.foam, n10), a10.tint, wm10},
                WaterVertex{p00, n00, a00.flow, d00, boostSlopeFoam(a00.foam, n00), a00.tint, wm00});

            // Vertical waterfall curtain quads ONLY for true steep cliff drops (> 2.50m); gentler drops slope smoothly!
            auto tryWaterfall = [&](i32 nx, i32 nz,
                                    const glm::vec3& topA,
                                    const glm::vec3& topB,
                                    const glm::vec3& faceN) {
                if (!hasW(nx, nz)) {
                    return;
                }
                const f32 ny = waterYAt(nx, nz);
                if (refY - ny <= kMaxSmoothDropM) {
                    return;
                }
                const glm::vec3 botA{topA.x, ny, topA.z};
                const glm::vec3 botB{topB.x, ny, topB.z};
                minY = std::min(minY, ny);
                const glm::vec2 fallFlow = (glm::length(flow) > 0.1f) ? (flow * 2.0f) : glm::vec2{0.0f, 6.0f};
                pushWaterQuad(
                    mesh,
                    WaterVertex{botA, faceN, fallFlow, depth, 0.95f, wTint, glm::vec4{0.0f}},
                    WaterVertex{botB, faceN, fallFlow, depth, 0.95f, wTint, glm::vec4{0.0f}},
                    WaterVertex{topB, faceN, fallFlow, depth, 0.92f, wTint, glm::vec4{0.0f}},
                    WaterVertex{topA, faceN, fallFlow, depth, 0.92f, wTint, glm::vec4{0.0f}});
            };

            tryWaterfall(lx, lz + 1, p01, p11, { 0.0f, 0.0f,  1.0f});
            tryWaterfall(lx, lz - 1, p10, p00, { 0.0f, 0.0f, -1.0f});
            tryWaterfall(lx + 1, lz, p11, p10, { 1.0f, 0.0f,  0.0f});
            tryWaterfall(lx - 1, lz, p00, p01, {-1.0f, 0.0f,  0.0f});
        }
    }

    if (!mesh.empty()) {
        mesh.boundsMin = glm::vec3{baseX, minY - 0.5f, baseZ};
        mesh.boundsMax = glm::vec3{baseX + static_cast<f32>(kChunkSize), maxY + 0.5f, baseZ + static_cast<f32>(kChunkSize)};
    }
    return mesh;
}

} // namespace voxel
