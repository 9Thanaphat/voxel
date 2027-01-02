#include "world/LodWorld.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace voxel {

namespace {

constexpr f32 kTwoPi = 6.28318530717958647692f;

[[nodiscard]] inline u64 hashLodTree(i32 wx, i32 wz) noexcept {
    u64 h = ((static_cast<u64>(static_cast<u32>(wx)) << 32U) | static_cast<u64>(static_cast<u32>(wz))) ^
            0x9E3779B97F4A7C15ULL;
    h = (h ^ (h >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    h = (h ^ (h >> 27U)) * 0x94D049BB133111EBULL;
    return h ^ (h >> 31U);
}

void pushQuad(
    LodMeshData& mesh,
    const LodVertex& v0,
    const LodVertex& v1,
    const LodVertex& v2,
    const LodVertex& v3,
    bool flipDiag = false) {
    const u32 base = static_cast<u32>(mesh.vertices.size());
    mesh.vertices.push_back(v0);
    mesh.vertices.push_back(v1);
    mesh.vertices.push_back(v2);
    mesh.vertices.push_back(v3);
    if (!flipDiag) {
        mesh.indices.push_back(base + 0U);
        mesh.indices.push_back(base + 1U);
        mesh.indices.push_back(base + 2U);
        mesh.indices.push_back(base + 0U);
        mesh.indices.push_back(base + 2U);
        mesh.indices.push_back(base + 3U);
    } else {
        mesh.indices.push_back(base + 0U);
        mesh.indices.push_back(base + 1U);
        mesh.indices.push_back(base + 3U);
        mesh.indices.push_back(base + 1U);
        mesh.indices.push_back(base + 2U);
        mesh.indices.push_back(base + 3U);
    }
}

void pushFlatQuad(
    LodMeshData& mesh,
    const glm::vec3& p0,
    const glm::vec3& p1,
    const glm::vec3& p2,
    const glm::vec3& p3,
    const glm::vec3& normal,
    const glm::vec3& color,
    const glm::vec3& waterMeta,
    const glm::vec4& detailMeta) {
    pushQuad(
        mesh,
        LodVertex{p0, normal, color, waterMeta, detailMeta},
        LodVertex{p1, normal, color, waterMeta, detailMeta},
        LodVertex{p2, normal, color, waterMeta, detailMeta},
        LodVertex{p3, normal, color, waterMeta, detailMeta});
}

void emitLodTreeImpostor(
    LodMeshData& mesh,
    const LodSample& cur,
    i32 level,
    i32 cx,
    i32 cz,
    i32 originWx,
    i32 originWz,
    i32 step,
    f32 x0,
    f32 z0,
    f32 topY,
    LodTreeQuality quality,
    f32& maxY) {
    if (quality == LodTreeQuality::Off || cur.canGrowTree == 0U) {
        return;
    }
    if (level > 2 || (quality == LodTreeQuality::Low && level > 1)) {
        return;
    }
    const i32 cellStride = (quality == LodTreeQuality::High) ? 2 : 3;
    if ((cx % cellStride != 0) || (cz % cellStride != 0)) {
        return;
    }

    const u64 h = hashLodTree(originWx + cx * step, originWz + cz * step);
    const f32 r0 = static_cast<f32>(h & 0xFFFFU) / 65535.0f;
    const f32 r1 = static_cast<f32>((h >> 16U) & 0xFFFFU) / 65535.0f;
    const f32 r2 = static_cast<f32>((h >> 32U) & 0xFFFFU) / 65535.0f;

    const f32 woodT = std::clamp((cur.forestDensity - 0.22f) / 0.44f, 0.0f, 1.0f);
    f32 spawnP = 0.06f + woodT * ((level == 1) ? 0.56f : 0.68f);
    if (quality == LodTreeQuality::Low) {
        spawnP *= 0.65f;
    }
    if (cur.biome == BiomeId::Savanna || cur.biome == BiomeId::MediterraneanChaparral) spawnP *= 0.30f;
    else if (cur.biome == BiomeId::SteppePrairie || cur.biome == BiomeId::PolarTundra || cur.biome == BiomeId::ChalkCliffs) spawnP *= 0.10f;
    else if (cur.biome == BiomeId::AlpineTundra || cur.biome == BiomeId::HighlandMoor) spawnP *= 0.20f;
    else if (cur.biome == BiomeId::RockyCoast) spawnP *= 0.24f;
    else if (cur.biome == BiomeId::FlowerValley) spawnP *= 0.40f;
    else if (cur.biome == BiomeId::RedwoodForest || cur.biome == BiomeId::TropicalRainforest ||
             cur.biome == BiomeId::BambooForest) spawnP = std::min(0.88f, spawnP * 1.32f);
    if (r0 >= spawnP) {
        return;
    }

    TreeSpecies species = TreeSpecies::Oak;
    bool isConifer = false;
    if (cur.biome == BiomeId::RedwoodForest) {
        species = TreeSpecies::Redwood;
        isConifer = true;
    } else if (cur.biome == BiomeId::TropicalRainforest) {
        species = (r1 < 0.78f) ? TreeSpecies::JungleGiant : TreeSpecies::Palm;
    } else if (cur.biome == BiomeId::BambooForest) {
        species = TreeSpecies::Bamboo;
        isConifer = true;
    } else if (cur.biome == BiomeId::MangroveSwamp) {
        species = TreeSpecies::Mangrove;
    } else if (cur.biome == BiomeId::DesertOasis) {
        species = TreeSpecies::Palm;
    } else if (cur.biome == BiomeId::CherryBlossomGrove) {
        species = TreeSpecies::Sakura;
    } else if (cur.biome == BiomeId::BirchForest) {
        species = TreeSpecies::Birch;
    } else if (cur.biome == BiomeId::MediterraneanChaparral) {
        species = (r1 < 0.55f) ? TreeSpecies::Cypress : TreeSpecies::Oak;
        isConifer = (species == TreeSpecies::Cypress);
    } else if (cur.biome == BiomeId::KarstPeaks) {
        species = (r1 < 0.50f) ? TreeSpecies::Oak : TreeSpecies::Bamboo;
    } else if (cur.biome == BiomeId::Taiga || cur.biome == BiomeId::AlpineTundra ||
               cur.biome == BiomeId::PolarTundra || cur.biome == BiomeId::HighlandMoor ||
               cur.biome == BiomeId::RockyCoast) {
        species = TreeSpecies::Pine;
        isConifer = true;
    } else if (cur.biome == BiomeId::Savanna) {
        species = TreeSpecies::Acacia;
    } else if (cur.biome == BiomeId::Swamp) {
        species = (r1 < 0.52f) ? TreeSpecies::Cypress : TreeSpecies::Willow;
        isConifer = (species == TreeSpecies::Cypress);
    } else if (cur.biome == BiomeId::AutumnForest) {
        species = (r1 < 0.55f) ? TreeSpecies::Maple : TreeSpecies::Birch;
    } else if (cur.biome == BiomeId::FlowerValley) {
        species = (r2 > 0.58f) ? TreeSpecies::Sakura : ((r1 < 0.5f) ? TreeSpecies::Birch : TreeSpecies::Oak);
    } else {
        if (cur.temperature < 0.40f || r1 < 0.26f) {
            species = TreeSpecies::Pine;
            isConifer = true;
        } else if (r1 < 0.50f) {
            species = TreeSpecies::Birch;
        } else if (r2 > 0.84f) {
            species = TreeSpecies::Maple;
        } else {
            species = TreeSpecies::Oak;
        }
    }

    f32 treeScale = (level == 1) ? (1.05f + r2 * 0.55f) : (1.28f + r2 * 0.68f);
    if (species == TreeSpecies::Redwood) {
        treeScale *= 1.55f;
    }

    const f32 stepF = static_cast<f32>(step);
    const f32 tx = x0 + stepF * (0.20f + r1 * 0.60f);
    const f32 tz = z0 + stepF * (0.20f + r2 * 0.60f);
    const f32 treeH = (isConifer ? 11.0f : 8.2f) * treeScale;
    const f32 crownR = (isConifer ? 2.6f : 3.2f) * treeScale;

    glm::vec3 leafCol{0.28f, 0.44f, 0.22f};
    if (species == TreeSpecies::Acacia) {
        leafCol = glm::vec3{0.46f + r1 * 0.08f, 0.48f + r2 * 0.06f, 0.24f};
    } else if (species == TreeSpecies::Maple) {
        leafCol = (r1 < 0.50f) ? glm::vec3{0.72f, 0.30f, 0.18f} : glm::vec3{0.80f, 0.52f, 0.22f};
    } else if (species == TreeSpecies::Sakura) {
        leafCol = glm::vec3{0.34f + r1 * 0.06f, 0.52f + r2 * 0.05f, 0.26f}; // Season shader tints Sakura pink in Spring!
    } else if (species == TreeSpecies::Birch) {
        leafCol = glm::vec3{0.36f + r1 * 0.07f, 0.52f + r2 * 0.06f, 0.24f};
    } else if (species == TreeSpecies::Cypress || species == TreeSpecies::Willow) {
        leafCol = glm::vec3{0.22f + r1 * 0.05f, 0.36f + r2 * 0.06f, 0.23f};
    } else if (isConifer) {
        leafCol = glm::vec3{0.18f + r1 * 0.05f, 0.32f + r2 * 0.06f, 0.20f};
    } else {
        leafCol = glm::vec3{0.28f + r1 * 0.08f, 0.44f + r2 * 0.08f, 0.22f};
    }

    mesh.trees.push_back(LodTreeImpostor{
        glm::vec3{tx, topY - 0.35f, tz},
        treeH,
        crownR,
        leafCol,
        isConifer ? 1.0f : 0.0f,
        r1 * kTwoPi,
        species,
    });
    maxY = std::max(maxY, topY + treeH);
}

} // namespace

LodMeshData buildLodTileMesh(
    const TerrainGenerator& generator,
    LodTileKey key,
    LodBuildOptions options) {
    LodMeshData mesh{};
    const i32 step = lodStepBlocks(key.level);
    const i32 tileSize = lodTileWorldSize(key.level);
    const i32 originWx = key.tx * tileSize;
    const i32 originWz = key.tz * tileSize;
    const f32 stepF = static_cast<f32>(step);

    // Sample a (kLodTileCells + 3) padded grid covering [-1 .. kLodTileCells + 1]
    // so both smooth vertex-corner heights/normals AND stepped skirts have exact neighbors!
    const i32 padCount = kLodTileCells + 3;
    std::vector<LodSample> grid;
    generator.sampleLodGrid(
        originWx - step,
        originWz - step,
        step,
        padCount,
        grid);

    auto sampleAt = [&](i32 cx, i32 cz) noexcept -> const LodSample& {
        return grid[static_cast<std::size_t>((cx + 1) + (cz + 1) * padCount)];
    };

    f32 minY = std::numeric_limits<f32>::max();
    f32 maxY = std::numeric_limits<f32>::lowest();

    // Gentle vertical tier bias avoids z-fighting across overlapping LOD transition bands
    const f32 yBias = -0.08f * static_cast<f32>(key.level);
    const f32 waterBias = -0.015f * static_cast<f32>(key.level - 1);

    auto cellTopY = [&](const LodSample& s) noexcept -> f32 {
        if (s.isWater != 0U) {
            return s.waterSurfaceY + waterBias;
        }
        return static_cast<f32>(s.surfaceY + 1) + yBias;
    };

    auto makeDetailMeta = [&](const LodSample& s, f32 slope01) noexcept -> glm::vec4 {
        const f32 isAcid = (s.isWater != 0U && s.waterPoolType == WaterPoolType::SulfideAcid) ? 1.0f : 0.0f;
        return glm::vec4{s.forestDensity, s.temperature, std::clamp(slope01, 0.0f, 1.0f), isAcid};
    };

    if (options.style == LodStyle::Smooth) {
        // -------------------------------------------------------------------
        // HIGH-CRAFT SMOOTH SCULPTED HEIGHTFIELD LOD
        // - Smoothly averaged corner heights & central-difference normals on dry terrain
        // - Razor-flat horizontal water quads (ZERO water climbing up hillsides!)
        // - Outer edge skirts seal every LOD 1..5 transition crack-free!
        // -------------------------------------------------------------------
        const i32 vCount = kLodTileCells + 1;
        std::vector<f32> cornerY(static_cast<std::size_t>(vCount * vCount), 0.0f);
        std::vector<glm::vec3> cornerN(static_cast<std::size_t>(vCount * vCount), glm::vec3{0.0f, 1.0f, 0.0f});
        std::vector<glm::vec3> cornerCol(static_cast<std::size_t>(vCount * vCount), glm::vec3{0.4f});
        std::vector<f32> cornerForest(static_cast<std::size_t>(vCount * vCount), 0.0f);
        std::vector<f32> cornerTemp(static_cast<std::size_t>(vCount * vCount), 0.5f);

        auto vIdx = [](i32 vx, i32 vz) noexcept -> std::size_t {
            return static_cast<std::size_t>(vz * (kLodTileCells + 1) + vx);
        };

        // 1. Evaluate continuous dry-ground vertex heights & blended biome attributes on the (33 x 33) corner lattice
        for (i32 vz = 0; vz < vCount; ++vz) {
            for (i32 vx = 0; vx < vCount; ++vx) {
                f32 drySumY = 0.0f;
                glm::vec3 dryColSum{0.0f};
                f32 dryForestSum = 0.0f;
                f32 dryTempSum = 0.0f;
                i32 dryCnt = 0;

                f32 allSumY = 0.0f;
                glm::vec3 allColSum{0.0f};
                f32 allTempSum = 0.0f;
                f32 minWaterY = std::numeric_limits<f32>::max();
                bool anyWater = false;

                for (i32 dz = -1; dz <= 0; ++dz) {
                    for (i32 dx = -1; dx <= 0; ++dx) {
                        const LodSample& s = sampleAt(vx + dx, vz + dz);
                        const f32 sy = static_cast<f32>(s.surfaceY + 1) + yBias;
                        allSumY += sy;
                        allColSum += s.topColor;
                        allTempSum += s.temperature;
                        if (s.isWater == 0U) {
                            drySumY += sy;
                            dryColSum += s.topColor;
                            dryForestSum += s.forestDensity;
                            dryTempSum += s.temperature;
                            ++dryCnt;
                        } else {
                            anyWater = true;
                            minWaterY = std::min(minWaterY, s.waterSurfaceY + waterBias);
                        }
                    }
                }

                const std::size_t idx = vIdx(vx, vz);
                if (dryCnt == 4) {
                    cornerY[idx] = drySumY * 0.25f;
                    cornerCol[idx] = dryColSum * 0.25f;
                    cornerForest[idx] = dryForestSum * 0.25f;
                    cornerTemp[idx] = dryTempSum * 0.25f;
                } else if (dryCnt > 0) {
                    // Shoreline corner: gently dip right into the water plane so dry land meets water cleanly!
                    const f32 inv = 1.0f / static_cast<f32>(dryCnt);
                    const f32 dryAvg = drySumY * inv;
                    const f32 dipTarget = anyWater ? std::min(dryAvg, minWaterY - 0.18f) : dryAvg;
                    cornerY[idx] = (dryCnt >= 3) ? (dryAvg * 0.55f + dipTarget * 0.45f) : dipTarget;
                    cornerCol[idx] = dryColSum * inv;
                    cornerForest[idx] = dryForestSum * inv;
                    cornerTemp[idx] = dryTempSum * inv;
                } else {
                    cornerY[idx] = allSumY * 0.25f;
                    cornerCol[idx] = allColSum * 0.25f;
                    cornerForest[idx] = 0.0f;
                    cornerTemp[idx] = allTempSum * 0.25f;
                }
            }
        }

        // 2. Smooth central-difference vertex normals across the full padded grid (seamless across tile borders!)
        auto paddedDryY = [&](i32 vx, i32 vz) noexcept -> f32 {
            if (vx >= 0 && vx < vCount && vz >= 0 && vz < vCount) {
                return cornerY[vIdx(vx, vz)];
            }
            const i32 cx = std::clamp(vx, 0, kLodTileCells);
            const i32 cz = std::clamp(vz, 0, kLodTileCells);
            return static_cast<f32>(sampleAt(cx, cz).surfaceY + 1) + yBias;
        };

        for (i32 vz = 0; vz < vCount; ++vz) {
            for (i32 vx = 0; vx < vCount; ++vx) {
                const f32 hL = paddedDryY(vx - 1, vz);
                const f32 hR = paddedDryY(vx + 1, vz);
                const f32 hD = paddedDryY(vx, vz - 1);
                const f32 hU = paddedDryY(vx, vz + 1);
                const f32 dx = (hR - hL) / (2.0f * stepF);
                const f32 dz = (hU - hD) / (2.0f * stepF);
                cornerN[vIdx(vx, vz)] = glm::normalize(glm::vec3{-dx, 1.0f, -dz});
            }
        }

        mesh.vertices.reserve(static_cast<std::size_t>(kLodTileCells * kLodTileCells * 4 + kLodTileCells * 16));
        mesh.indices.reserve(static_cast<std::size_t>(kLodTileCells * kLodTileCells * 6 + kLodTileCells * 24));

        const f32 skirtDrop = std::max(14.0f, stepF * 2.5f);

        for (i32 cz = 0; cz < kLodTileCells; ++cz) {
            for (i32 cx = 0; cx < kLodTileCells; ++cx) {
                const LodSample& cur = sampleAt(cx, cz);
                const f32 x0 = static_cast<f32>(originWx + cx * step);
                const f32 z0 = static_cast<f32>(originWz + cz * step);
                const f32 x1 = x0 + stepF;
                const f32 z1 = z0 + stepF;

                if (cur.isWater != 0U) {
                    const f32 wy = cur.waterSurfaceY + waterBias;
                    const glm::vec3 wMeta{1.0f, cur.waterDepth, cur.waterFoam};
                    const glm::vec4 dMeta = makeDetailMeta(cur, 0.0f);
                    minY = std::min(minY, wy);
                    maxY = std::max(maxY, wy);
                    pushFlatQuad(
                        mesh,
                        glm::vec3{x0, wy, z1},
                        glm::vec3{x1, wy, z1},
                        glm::vec3{x1, wy, z0},
                        glm::vec3{x0, wy, z0},
                        glm::vec3{0.0f, 1.0f, 0.0f},
                        cur.topColor,
                        wMeta,
                        dMeta);
                    continue;
                }

                const std::size_t i00 = vIdx(cx,     cz);
                const std::size_t i10 = vIdx(cx + 1, cz);
                const std::size_t i11 = vIdx(cx + 1, cz + 1);
                const std::size_t i01 = vIdx(cx,     cz + 1);

                const f32 y00 = cornerY[i00];
                const f32 y10 = cornerY[i10];
                const f32 y11 = cornerY[i11];
                const f32 y01 = cornerY[i01];
                const f32 avgY = 0.25f * (y00 + y10 + y11 + y01);
                minY = std::min({minY, y00, y10, y11, y01});
                maxY = std::max({maxY, y00, y10, y11, y01});

                auto makeLandVert = [&](f32 px, f32 pz, std::size_t vi) noexcept -> LodVertex {
                    const glm::vec3 n = cornerN[vi];
                    const f32 slope01 = std::clamp(1.0f - n.y, 0.0f, 1.0f);
                    // Blend smooth corner biome tint with cell's exact rock/snow color on steep cliffs
                    const glm::vec3 blendedCol = glm::mix(cornerCol[vi], cur.topColor, 0.45f);
                    const glm::vec3 finalCol = glm::mix(blendedCol, cur.sideColor, std::clamp(slope01 * 2.2f, 0.0f, 0.85f));
                    return LodVertex{
                        glm::vec3{px, cornerY[vi], pz},
                        n,
                        finalCol,
                        glm::vec3{0.0f},
                        glm::vec4{cornerForest[vi], cornerTemp[vi], slope01, 0.0f},
                    };
                };

                const LodVertex v01 = makeLandVert(x0, z1, i01);
                const LodVertex v11 = makeLandVert(x1, z1, i11);
                const LodVertex v10 = makeLandVert(x1, z0, i10);
                const LodVertex v00 = makeLandVert(x0, z0, i00);

                // Split along the flatter diagonal to keep mountain ridges and valley floors crisp
                const bool flipDiag = std::abs(y01 - y10) > std::abs(y00 - y11);
                pushQuad(mesh, v01, v11, v10, v00, flipDiag);

                // Volumetric distant trees for LOD 1..2 (rendered by Renderer via pushLayeredLodTree!)
                emitLodTreeImpostor(mesh, cur, key.level, cx, cz, originWx, originWz, step, x0, z0, avgY, options.treeQuality, maxY);

                // Outer tile-border skirts prevent any hairline cracks between LOD tiers (1<->2<->3<->4<->5)!
                const glm::vec4 skirtMeta = makeDetailMeta(cur, 0.85f);
                if (cz == kLodTileCells - 1) {
                    const f32 b0 = y01 - skirtDrop;
                    const f32 b1 = y11 - skirtDrop;
                    minY = std::min({minY, b0, b1});
                    pushFlatQuad(mesh, {x0, b0, z1}, {x1, b1, z1}, {x1, y11, z1}, {x0, y01, z1}, {0.0f, 0.0f, 1.0f}, cur.sideColor, glm::vec3{0.0f}, skirtMeta);
                }
                if (cz == 0) {
                    const f32 b0 = y00 - skirtDrop;
                    const f32 b1 = y10 - skirtDrop;
                    minY = std::min({minY, b0, b1});
                    pushFlatQuad(mesh, {x1, b1, z0}, {x0, b0, z0}, {x0, y00, z0}, {x1, y10, z0}, {0.0f, 0.0f, -1.0f}, cur.sideColor, glm::vec3{0.0f}, skirtMeta);
                }
                if (cx == kLodTileCells - 1) {
                    const f32 b0 = y10 - skirtDrop;
                    const f32 b1 = y11 - skirtDrop;
                    minY = std::min({minY, b0, b1});
                    pushFlatQuad(mesh, {x1, b1, z1}, {x1, b0, z0}, {x1, y10, z0}, {x1, y11, z1}, {1.0f, 0.0f, 0.0f}, cur.sideColor, glm::vec3{0.0f}, skirtMeta);
                }
                if (cx == 0) {
                    const f32 b0 = y00 - skirtDrop;
                    const f32 b1 = y01 - skirtDrop;
                    minY = std::min({minY, b0, b1});
                    pushFlatQuad(mesh, {x0, b0, z0}, {x0, b1, z1}, {x0, y01, z1}, {x0, y00, z0}, {-1.0f, 0.0f, 0.0f}, cur.sideColor, glm::vec3{0.0f}, skirtMeta);
                }
            }
        }
    } else {
        // -------------------------------------------------------------------
        // CLASSIC VOXEL-STEPPED LOD (switchable in Graphics Options!)
        // -------------------------------------------------------------------
        mesh.vertices.reserve(static_cast<std::size_t>(kLodTileCells * kLodTileCells * 6));
        mesh.indices.reserve(static_cast<std::size_t>(kLodTileCells * kLodTileCells * 9));

        const f32 rimDropF = std::max(10.0f, stepF * 2.0f);
        for (i32 cz = 0; cz < kLodTileCells; ++cz) {
            for (i32 cx = 0; cx < kLodTileCells; ++cx) {
                const LodSample& cur = sampleAt(cx, cz);
                const f32 x0 = static_cast<f32>(originWx + cx * step);
                const f32 z0 = static_cast<f32>(originWz + cz * step);
                const f32 x1 = x0 + stepF;
                const f32 z1 = z0 + stepF;
                const f32 topY = cellTopY(cur);
                const glm::vec3 wMeta = (cur.isWater != 0U)
                    ? glm::vec3{1.0f, cur.waterDepth, cur.waterFoam}
                    : glm::vec3{0.0f};
                const glm::vec4 topMeta = makeDetailMeta(cur, 0.0f);
                const glm::vec4 sideMeta = makeDetailMeta(cur, 0.90f);

                minY = std::min(minY, topY);
                maxY = std::max(maxY, topY);

                emitLodTreeImpostor(mesh, cur, key.level, cx, cz, originWx, originWz, step, x0, z0, topY, options.treeQuality, maxY);

                // Top face (+Y, CCW)
                pushFlatQuad(
                    mesh,
                    glm::vec3{x0, topY, z1},
                    glm::vec3{x1, topY, z1},
                    glm::vec3{x1, topY, z0},
                    glm::vec3{x0, topY, z0},
                    glm::vec3{0.0f, 1.0f, 0.0f},
                    cur.topColor,
                    wMeta,
                    topMeta);

                const bool isOuterX0 = (cx == 0) && (cur.isWater == 0U);
                const bool isOuterX1 = (cx == kLodTileCells - 1) && (cur.isWater == 0U);
                const bool isOuterZ0 = (cz == 0) && (cur.isWater == 0U);
                const bool isOuterZ1 = (cz == kLodTileCells - 1) && (cur.isWater == 0U);

                {
                    const f32 nTopY = cellTopY(sampleAt(cx, cz + 1));
                    const f32 botY = isOuterZ1 ? std::min(nTopY, topY - rimDropF) : nTopY;
                    if (botY < topY - 0.05f) {
                        minY = std::min(minY, botY);
                        pushFlatQuad(mesh, {x0, botY, z1}, {x1, botY, z1}, {x1, topY, z1}, {x0, topY, z1}, {0.0f, 0.0f, 1.0f}, cur.sideColor, wMeta, sideMeta);
                    }
                }
                {
                    const f32 nTopY = cellTopY(sampleAt(cx, cz - 1));
                    const f32 botY = isOuterZ0 ? std::min(nTopY, topY - rimDropF) : nTopY;
                    if (botY < topY - 0.05f) {
                        minY = std::min(minY, botY);
                        pushFlatQuad(mesh, {x1, botY, z0}, {x0, botY, z0}, {x0, topY, z0}, {x1, topY, z0}, {0.0f, 0.0f, -1.0f}, cur.sideColor, wMeta, sideMeta);
                    }
                }
                {
                    const f32 nTopY = cellTopY(sampleAt(cx + 1, cz));
                    const f32 botY = isOuterX1 ? std::min(nTopY, topY - rimDropF) : nTopY;
                    if (botY < topY - 0.05f) {
                        minY = std::min(minY, botY);
                        pushFlatQuad(mesh, {x1, botY, z1}, {x1, botY, z0}, {x1, topY, z0}, {x1, topY, z1}, {1.0f, 0.0f, 0.0f}, cur.sideColor, wMeta, sideMeta);
                    }
                }
                {
                    const f32 nTopY = cellTopY(sampleAt(cx - 1, cz));
                    const f32 botY = isOuterX0 ? std::min(nTopY, topY - rimDropF) : nTopY;
                    if (botY < topY - 0.05f) {
                        minY = std::min(minY, botY);
                        pushFlatQuad(mesh, {x0, botY, z0}, {x0, botY, z1}, {x0, topY, z1}, {x0, topY, z0}, {-1.0f, 0.0f, 0.0f}, cur.sideColor, wMeta, sideMeta);
                    }
                }
            }
        }
    }

    mesh.boundsMin = glm::vec3{static_cast<f32>(originWx), minY, static_cast<f32>(originWz)};
    mesh.boundsMax = glm::vec3{static_cast<f32>(originWx + tileSize), maxY, static_cast<f32>(originWz + tileSize)};
    return mesh;
}

LodWorld::LodWorld(
    const TerrainConfig& terrainConfig,
    u32 workerThreads,
    std::shared_ptr<RiverHydrologyCache> sharedHydrology,
    std::shared_ptr<ContinentWorld> sharedContinents)
    : generator_(terrainConfig, std::move(sharedHydrology), std::move(sharedContinents)) {
    const u32 hw = std::max(1U, std::thread::hardware_concurrency());
    const u32 count = std::clamp(workerThreads, 1U, hw);
    workers_.reserve(count);
    for (u32 i = 0; i < count; ++i) {
        workers_.emplace_back([this](std::stop_token st) { workerLoop(st); });
    }
}

LodWorld::~LodWorld() noexcept {
    for (auto& w : workers_) {
        w.request_stop();
    }
    queueCv_.notify_all();
    workers_.clear();
}

void LodWorld::workerLoop(std::stop_token stoken) {
    while (!stoken.stop_requested()) {
        BuildTask task{};
        {
            std::unique_lock lock(queueMutex_);
            queueCv_.wait(lock, stoken, [this]() { return !taskQueue_.empty(); });
            if (stoken.stop_requested()) {
                break;
            }
            task = taskQueue_.front();
            taskQueue_.pop_front();
        }

        LodMeshData mesh = buildLodTileMesh(generator_, task.key, task.options);
        std::scoped_lock lock(resultMutex_);
        completedQueue_.push_back(CompletedLodTile{task.key, task.generation, std::move(mesh)});
    }
}

void LodWorld::clearAllTiles(std::vector<LodTileKey>& outUnloaded) {
    ++activeGeneration_;
    for (const LodTileKey& key : loadedTiles_) {
        outUnloaded.push_back(key);
    }
    loadedTiles_.clear();
    inFlight_.clear();
    {
        std::scoped_lock lock(queueMutex_);
        taskQueue_.clear();
    }
    {
        std::scoped_lock lock(resultMutex_);
        completedQueue_.clear();
    }
}

void LodWorld::updateStreaming(
    const glm::vec3& cameraPos,
    const glm::vec3& cameraForward,
    f32 nearChunkRadiusMeters,
    std::vector<LodTileKey>& outUnloaded) {
    updateStreaming(cameraPos, cameraForward, nearChunkRadiusMeters, 6000.0f, activeOptions_, outUnloaded);
}

void LodWorld::updateStreaming(
    const glm::vec3& cameraPos,
    const glm::vec3& cameraForward,
    f32 nearChunkRadiusMeters,
    f32 lodHorizonMeters,
    LodBuildOptions buildOptions,
    std::vector<LodTileKey>& outUnloaded) {
    if (buildOptions != activeOptions_) {
        activeOptions_ = buildOptions;
        clearAllTiles(outUnloaded);
    }

    const f32 horizonM = std::clamp(lodHorizonMeters, 1500.0f, 10000.0f);
    const f32 nearM = std::max(128.0f, nearChunkRadiusMeters);
    const f32 scale = horizonM / 6000.0f;

    // 5 concentric LOD rings dynamically scaled to the user's chosen LOD Horizon (1.5 km .. 10.0 km)!
    struct DirectionalLodRing {
        i32 level = 1;
        f32 minDist = 0.0f;
        f32 maxDistFwd = 640.0f;
        f32 maxDistBack = 420.0f;
        f32 minDotFwd = -1.0f;
    };
    const f32 r1Max = std::clamp(std::max(nearM * 1.95f, 520.0f * std::sqrt(scale)), 440.0f, 920.0f);
    const f32 r2Max = std::clamp(1450.0f * std::pow(scale, 0.75f), 850.0f, 2200.0f);
    const f32 r3Max = std::clamp(2900.0f * std::pow(scale, 0.88f), 1400.0f, 4400.0f);
    const f32 r4Max = std::clamp(4600.0f * scale, 1500.0f, 7000.0f);
    const f32 r5Max = horizonM;

    const std::array<DirectionalLodRing, 5> rings{{
        {1,            0.0f, std::min(r1Max, horizonM), std::min(r1Max * 0.72f, horizonM), -1.0f},
        {2,  r1Max * 0.82f,  std::min(r2Max, horizonM), std::min(r2Max * 0.62f, horizonM), -1.0f},
        {3,  r2Max * 0.84f,  std::min(r3Max, horizonM), std::min(r3Max * 0.56f, horizonM), -0.40f},
        {4,  r3Max * 0.86f,  std::min(r4Max, horizonM), std::min(r4Max * 0.50f, horizonM), -0.10f},
        {5,  r4Max * 0.88f,  r5Max,                     std::min(r5Max * 0.45f, horizonM),  0.10f},
    }};

    const f32 fwdLen = std::hypot(cameraForward.x, cameraForward.z);
    const f32 fwdX = (fwdLen > 1e-4f) ? (cameraForward.x / fwdLen) : 0.0f;
    const f32 fwdZ = (fwdLen > 1e-4f) ? (cameraForward.z / fwdLen) : -1.0f;

    std::unordered_set<LodTileKey, LodTileKeyHash> desired;
    desired.reserve(512);

    struct Candidate {
        LodTileKey key;
        f32 priorityScore;
    };
    std::vector<Candidate> missing;
    missing.reserve(256);

    for (const DirectionalLodRing& ring : rings) {
        if (ring.level > 1 && ring.minDist >= horizonM - 64.0f) {
            continue;
        }
        const i32 tileSize = lodTileWorldSize(ring.level);
        const f32 halfTile = static_cast<f32>(tileSize) * 0.5f;
        const i32 centerTx = floorDiv(static_cast<i32>(std::floor(cameraPos.x)), tileSize);
        const i32 centerTz = floorDiv(static_cast<i32>(std::floor(cameraPos.z)), tileSize);
        const i32 tileRad = static_cast<i32>(std::ceil(ring.maxDistFwd / static_cast<f32>(tileSize))) + 1;

        for (i32 dz = -tileRad; dz <= tileRad; ++dz) {
            for (i32 dx = -tileRad; dx <= tileRad; ++dx) {
                const i32 tx = centerTx + dx;
                const i32 tz = centerTz + dz;
                const f32 cx = static_cast<f32>(tx * tileSize) + halfTile;
                const f32 cz = static_cast<f32>(tz * tileSize) + halfTile;
                const f32 relX = cx - cameraPos.x;
                const f32 relZ = cz - cameraPos.z;
                const f32 d = std::hypot(relX, relZ);
                const f32 dotFwd = (d > 1.0f) ? ((relX * fwdX + relZ * fwdZ) / d) : 1.0f;

                if (dotFwd < ring.minDotFwd) {
                    continue;
                }
                const f32 coneT = std::clamp((dotFwd + 0.25f) / 0.85f, 0.0f, 1.0f);
                const f32 smoothT = coneT * coneT * (3.0f - 2.0f * coneT);
                const f32 effMaxDist = ring.maxDistBack + (ring.maxDistFwd - ring.maxDistBack) * smoothT;
                const f32 effMinDist = (ring.level <= 1)
                    ? 0.0f
                    : (ring.minDist * (0.50f + 0.50f * coneT));

                if (d + halfTile < effMinDist || d - halfTile > effMaxDist) {
                    continue;
                }
                const LodTileKey key{ring.level, tx, tz};
                desired.insert(key);
                if (!loadedTiles_.contains(key) && !inFlight_.contains(key)) {
                    const f32 dirWeight = (dotFwd > 0.35f) ? 0.22f : ((dotFwd > -0.15f) ? 1.0f : 3.2f);
                    missing.push_back(Candidate{key, d * dirWeight});
                }
            }
        }
    }

    // Unload tiles outside all active rings
    for (auto it = loadedTiles_.begin(); it != loadedTiles_.end();) {
        if (!desired.contains(*it)) {
            outUnloaded.push_back(*it);
            it = loadedTiles_.erase(it);
        } else {
            ++it;
        }
    }

    if (!missing.empty()) {
        const std::size_t budget = std::min<std::size_t>(missing.size(), 20U);
        std::partial_sort(
            missing.begin(),
            missing.begin() + static_cast<std::ptrdiff_t>(budget),
            missing.end(),
            [](const Candidate& a, const Candidate& b) noexcept { return a.priorityScore < b.priorityScore; });

        std::scoped_lock lock(queueMutex_);
        if (taskQueue_.size() < 64U) {
            for (std::size_t i = 0; i < budget; ++i) {
                const LodTileKey key = missing[i].key;
                inFlight_.insert(key);
                taskQueue_.push_back(BuildTask{key, activeOptions_, activeGeneration_});
            }
        }
        queueCv_.notify_all();
    }
}

std::vector<CompletedLodTile> LodWorld::drainCompletedTiles(std::size_t maxCount) {
    std::vector<CompletedLodTile> out;
    std::scoped_lock lock(resultMutex_);
    out.reserve(std::min(maxCount, completedQueue_.size()));
    while (!completedQueue_.empty() && out.size() < maxCount) {
        CompletedLodTile item = std::move(completedQueue_.front());
        completedQueue_.pop_front();
        if (item.generation != activeGeneration_) {
            continue; // Discard stale tile from before an options/style change!
        }
        inFlight_.erase(item.key);
        loadedTiles_.insert(item.key);
        out.push_back(std::move(item));
    }
    return out;
}

} // namespace voxel
