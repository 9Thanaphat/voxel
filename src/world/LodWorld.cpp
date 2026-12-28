#include "world/LodWorld.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace voxel {

namespace {

struct LodRingSpec {
    i32 level = 1;
    f32 minDist = 0.0f;
    f32 maxDist = 256.0f;
};

void pushQuad(
    LodMeshData& mesh,
    const glm::vec3& p0,
    const glm::vec3& p1,
    const glm::vec3& p2,
    const glm::vec3& p3,
    const glm::vec3& normal,
    const glm::vec3& color,
    const glm::vec3& waterMeta = glm::vec3{0.0f}) {
    const u32 base = static_cast<u32>(mesh.vertices.size());
    mesh.vertices.push_back(LodVertex{p0, normal, color, waterMeta});
    mesh.vertices.push_back(LodVertex{p1, normal, color, waterMeta});
    mesh.vertices.push_back(LodVertex{p2, normal, color, waterMeta});
    mesh.vertices.push_back(LodVertex{p3, normal, color, waterMeta});
    mesh.indices.push_back(base + 0U);
    mesh.indices.push_back(base + 1U);
    mesh.indices.push_back(base + 2U);
    mesh.indices.push_back(base + 0U);
    mesh.indices.push_back(base + 2U);
    mesh.indices.push_back(base + 3U);
}

} // namespace

LodMeshData buildLodTileMesh(
    const TerrainGenerator& generator,
    LodTileKey key) {
    LodMeshData mesh{};
    const i32 step = lodStepBlocks(key.level);
    const i32 tileSize = lodTileWorldSize(key.level);
    const i32 originWx = key.tx * tileSize;
    const i32 originWz = key.tz * tileSize;

    // Sample a (kLodTileCells + 2) padded grid so boundary cliff skirts know exact neighbor heights!
    const i32 padCount = kLodTileCells + 2;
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

    mesh.vertices.reserve(static_cast<std::size_t>(kLodTileCells * kLodTileCells * 6));
    mesh.indices.reserve(static_cast<std::size_t>(kLodTileCells * kLodTileCells * 9));

    f32 minY = std::numeric_limits<f32>::max();
    f32 maxY = std::numeric_limits<f32>::lowest();
    const f32 stepF = static_cast<f32>(step);
    // Tiny vertical bias per LOD tier prevents any z-fighting on overlapping transition bands
    const f32 yBias = -0.12f * static_cast<f32>(key.level);
    // Tiny water bias only between LOD tiers (0.015m) keeps LOD water flush with exact near waterSurfaceY!
    const f32 waterBias = -0.015f * static_cast<f32>(key.level - 1);

    auto cellTopY = [&](const LodSample& s) noexcept -> f32 {
        if (s.isWater != 0U) {
            return s.waterSurfaceY + waterBias;
        }
        return static_cast<f32>(s.surfaceY + 1) + yBias;
    };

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

            minY = std::min(minY, topY);
            maxY = std::max(maxY, topY);

            // Voxel-Merged LOD Trees baked directly into LodMeshData (ZERO alpha overdraw, ZERO extra draw calls!)
            if ((key.level == 1 || key.level == 2) && cur.canGrowTree != 0U) {
                const i32 cellStride = 2;
                if ((cx % cellStride == 0) && (cz % cellStride == 0)) {
                    const u64 hKey = (static_cast<u64>(static_cast<u32>(originWx + cx * step)) << 32U) |
                                     static_cast<u64>(static_cast<u32>(originWz + cz * step));
                    u64 h = hKey ^ 0x9E3779B97F4A7C15ULL;
                    h = (h ^ (h >> 30U)) * 0xBF58476D1CE4E5B9ULL;
                    h = (h ^ (h >> 27U)) * 0x94D049BB133111EBULL;
                    h ^= (h >> 31U);
                    const f32 r0 = static_cast<f32>(h & 0xFFFFU) / 65535.0f;
                    const f32 r1 = static_cast<f32>((h >> 16U) & 0xFFFFU) / 65535.0f;
                    const f32 r2 = static_cast<f32>((h >> 32U) & 0xFFFFU) / 65535.0f;

                    const f32 woodT = std::clamp((cur.forestDensity - 0.24f) / 0.42f, 0.0f, 1.0f);
                    f32 spawnP = 0.05f + woodT * ((key.level == 1) ? 0.56f : 0.72f);
                    if (cur.biome == BiomeId::Savanna) spawnP *= 0.30f;
                    else if (cur.biome == BiomeId::AlpineTundra || cur.biome == BiomeId::HighlandMoor) spawnP *= 0.18f;
                    else if (cur.biome == BiomeId::RockyCoast) spawnP *= 0.24f;
                    else if (cur.biome == BiomeId::FlowerValley) spawnP *= 0.36f;
                    else if (cur.biome == BiomeId::RedwoodForest) spawnP = std::min(0.85f, spawnP * 1.25f);
                    if (r0 < spawnP) {
                        const bool isConifer = (cur.biome == BiomeId::Taiga || cur.biome == BiomeId::RedwoodForest ||
                                                cur.biome == BiomeId::AlpineTundra || cur.biome == BiomeId::HighlandMoor ||
                                                cur.biome == BiomeId::RockyCoast ||
                                                (cur.biome != BiomeId::Savanna && cur.biome != BiomeId::AutumnForest &&
                                                 cur.biome != BiomeId::FlowerValley && (cur.temperature < 0.40f || r1 < 0.35f)));
                        f32 treeScale = (key.level == 1) ? (0.95f + r2 * 0.55f) : (1.15f + r2 * 0.65f);
                        if (cur.biome == BiomeId::RedwoodForest) treeScale *= 1.35f;

                        const f32 cxTree = x0 + stepF * (0.25f + r1 * 0.50f);
                        const f32 czTree = z0 + stepF * (0.25f + r2 * 0.50f);
                        const f32 treeH = (isConifer ? 10.0f : 7.5f) * treeScale;
                        const f32 crownR = (isConifer ? 2.4f : 2.8f) * treeScale;

                        glm::vec3 leafCol{0.28f, 0.44f, 0.22f};
                        if (cur.biome == BiomeId::Savanna) {
                            leafCol = glm::vec3{0.48f + r1 * 0.08f, 0.48f + r2 * 0.06f, 0.24f};
                        } else if (cur.biome == BiomeId::AutumnForest) {
                            leafCol = (r1 < 0.50f) ? glm::vec3{0.72f, 0.30f, 0.18f} : glm::vec3{0.80f, 0.52f, 0.22f};
                        } else if (cur.biome == BiomeId::FlowerValley && r2 > 0.72f) {
                            leafCol = glm::vec3{0.84f, 0.62f, 0.70f}; // Pastel Sakura accent
                        } else if (cur.biome == BiomeId::Swamp) {
                            leafCol = glm::vec3{0.22f + r1 * 0.05f, 0.36f + r2 * 0.06f, 0.23f};
                        } else if (isConifer) {
                            leafCol = glm::vec3{0.18f + r1 * 0.05f, 0.32f + r2 * 0.06f, 0.20f};
                        } else if (r2 > 0.84f) {
                            leafCol = glm::vec3{0.62f, 0.36f, 0.18f}; // Occasional autumn maple/oak
                        } else {
                            leafCol = glm::vec3{0.28f + r1 * 0.08f, 0.44f + r2 * 0.08f, 0.22f};
                        }
                        const glm::vec3 barkCol = isConifer ? glm::vec3{0.34f, 0.22f, 0.14f} : glm::vec3{0.32f, 0.25f, 0.17f};

                        auto pushBox = [&](f32 bx0, f32 by0, f32 bz0, f32 bx1, f32 by1, f32 bz1, const glm::vec3& col) {
                            const glm::vec3 sideCol = col * 0.86f;
                            // +Y
                            pushQuad(mesh, {bx0, by1, bz1}, {bx1, by1, bz1}, {bx1, by1, bz0}, {bx0, by1, bz0}, {0, 1, 0}, col);
                            // +Z
                            pushQuad(mesh, {bx0, by0, bz1}, {bx1, by0, bz1}, {bx1, by1, bz1}, {bx0, by1, bz1}, {0, 0, 1}, sideCol);
                            // -Z
                            pushQuad(mesh, {bx1, by0, bz0}, {bx0, by0, bz0}, {bx0, by1, bz0}, {bx1, by1, bz0}, {0, 0, -1}, sideCol);
                            // +X
                            pushQuad(mesh, {bx1, by0, bz1}, {bx1, by0, bz0}, {bx1, by1, bz0}, {bx1, by1, bz1}, {1, 0, 0}, sideCol);
                            // -X
                            pushQuad(mesh, {bx0, by0, bz0}, {bx0, by0, bz1}, {bx0, by1, bz1}, {bx0, by1, bz0}, {-1, 0, 0}, sideCol);
                        };

                        // Trunk pillar
                        const f32 tr = std::max(0.45f, crownR * 0.22f);
                        pushBox(cxTree - tr, topY - 0.5f, czTree - tr, cxTree + tr, topY + treeH * 0.52f, czTree + tr, barkCol);

                        if (isConifer) {
                            // 2-tier stepped voxel conifer spire merged directly into LOD mesh!
                            const f32 rLow = crownR;
                            const f32 rTop = crownR * 0.55f;
                            pushBox(cxTree - rLow, topY + treeH * 0.28f, czTree - rLow, cxTree + rLow, topY + treeH * 0.68f, czTree + rLow, leafCol * 0.88f);
                            pushBox(cxTree - rTop, topY + treeH * 0.68f, czTree - rTop, cxTree + rTop, topY + treeH, czTree + rTop, leafCol * 1.06f);
                        } else {
                            // Rounded-stepped voxel broadleaf crown
                            const f32 rMain = crownR;
                            const f32 rCap = crownR * 0.65f;
                            pushBox(cxTree - rMain, topY + treeH * 0.44f, czTree - rMain, cxTree + rMain, topY + treeH * 0.84f, czTree + rMain, leafCol * 0.94f);
                            pushBox(cxTree - rCap, topY + treeH * 0.84f, czTree - rCap, cxTree + rCap, topY + treeH, czTree + rCap, leafCol * 1.08f);
                        }
                        maxY = std::max(maxY, topY + treeH);
                    }
                }
            }

            // Top face (+Y, CCW)
            pushQuad(
                mesh,
                glm::vec3{x0, topY, z1},
                glm::vec3{x1, topY, z1},
                glm::vec3{x1, topY, z0},
                glm::vec3{x0, topY, z0},
                glm::vec3{0.0f, 1.0f, 0.0f},
                cur.topColor,
                wMeta);

            // Vertical cliff skirts wherever neighbor is lower (skip dark outer rim skirts on flat ocean tiles!)
            const bool isOuterEdgeX0 = (cx == 0) && (cur.isWater == 0U);
            const bool isOuterEdgeX1 = (cx == kLodTileCells - 1) && (cur.isWater == 0U);
            const bool isOuterEdgeZ0 = (cz == 0) && (cur.isWater == 0U);
            const bool isOuterEdgeZ1 = (cz == kLodTileCells - 1) && (cur.isWater == 0U);
            const f32 rimDropF = static_cast<f32>(step * 2);

            // +Z face
            {
                const f32 nTopY = cellTopY(sampleAt(cx, cz + 1));
                const f32 botY = isOuterEdgeZ1 ? std::min(nTopY, topY - rimDropF) : nTopY;
                if (botY < topY - 0.05f) {
                    minY = std::min(minY, botY);
                    pushQuad(
                        mesh,
                        glm::vec3{x0, botY, z1},
                        glm::vec3{x1, botY, z1},
                        glm::vec3{x1, topY, z1},
                        glm::vec3{x0, topY, z1},
                        glm::vec3{0.0f, 0.0f, 1.0f},
                        cur.sideColor,
                        wMeta);
                }
            }
            // -Z face
            {
                const f32 nTopY = cellTopY(sampleAt(cx, cz - 1));
                const f32 botY = isOuterEdgeZ0 ? std::min(nTopY, topY - rimDropF) : nTopY;
                if (botY < topY - 0.05f) {
                    minY = std::min(minY, botY);
                    pushQuad(
                        mesh,
                        glm::vec3{x1, botY, z0},
                        glm::vec3{x0, botY, z0},
                        glm::vec3{x0, topY, z0},
                        glm::vec3{x1, topY, z0},
                        glm::vec3{0.0f, 0.0f, -1.0f},
                        cur.sideColor,
                        wMeta);
                }
            }
            // +X face
            {
                const f32 nTopY = cellTopY(sampleAt(cx + 1, cz));
                const f32 botY = isOuterEdgeX1 ? std::min(nTopY, topY - rimDropF) : nTopY;
                if (botY < topY - 0.05f) {
                    minY = std::min(minY, botY);
                    pushQuad(
                        mesh,
                        glm::vec3{x1, botY, z1},
                        glm::vec3{x1, botY, z0},
                        glm::vec3{x1, topY, z0},
                        glm::vec3{x1, topY, z1},
                        glm::vec3{1.0f, 0.0f, 0.0f},
                        cur.sideColor,
                        wMeta);
                }
            }
            // -X face
            {
                const f32 nTopY = cellTopY(sampleAt(cx - 1, cz));
                const f32 botY = isOuterEdgeX0 ? std::min(nTopY, topY - rimDropF) : nTopY;
                if (botY < topY - 0.05f) {
                    minY = std::min(minY, botY);
                    pushQuad(
                        mesh,
                        glm::vec3{x0, botY, z0},
                        glm::vec3{x0, botY, z1},
                        glm::vec3{x0, topY, z1},
                        glm::vec3{x0, topY, z0},
                        glm::vec3{-1.0f, 0.0f, 0.0f},
                        cur.sideColor,
                        wMeta);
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
    std::shared_ptr<RiverHydrologyCache> sharedHydrology)
    : generator_(terrainConfig, std::move(sharedHydrology)) {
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
        LodTileKey key{};
        {
            std::unique_lock lock(queueMutex_);
            queueCv_.wait(lock, stoken, [this]() { return !taskQueue_.empty(); });
            if (stoken.stop_requested()) {
                break;
            }
            key = taskQueue_.front();
            taskQueue_.pop_front();
        }

        LodMeshData mesh = buildLodTileMesh(generator_, key);
        std::scoped_lock lock(resultMutex_);
        completedQueue_.push_back(CompletedLodTile{key, std::move(mesh)});
    }
}

void LodWorld::updateStreaming(
    const glm::vec3& cameraPos,
    const glm::vec3& cameraForward,
    f32 nearChunkRadiusMeters,
    std::vector<LodTileKey>& outUnloaded) {
    (void)nearChunkRadiusMeters;
    // 5 concentric LOD rings with View-Directional Forward Stretching:
    // Directly ahead of camera -> stretches all the way to 8.8 km (LOD 5, 1024m tiles)!
    // Behind camera -> trims to ~40% radius so CPU/GPU stay focused on what you actually see!
    struct DirectionalLodRing {
        i32 level = 1;
        f32 minDist = 0.0f;
        f32 maxDistFwd = 560.0f;
        f32 maxDistBack = 320.0f;
        f32 minDotFwd = -1.0f; // > -1 restricts ultra-far tiers to the forward view cone
    };
    const std::array<DirectionalLodRing, 5> rings{{
        {1,    0.0f,  560.0f,  360.0f, -1.0f},
        {2,  480.0f, 1550.0f,  760.0f, -1.0f},
        {3, 1400.0f, 3200.0f, 1500.0f, -0.35f},
        {4, 2950.0f, 5600.0f, 2400.0f, -0.05f},
        {5, 5200.0f, 8800.0f, 3200.0f,  0.15f},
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
                // Smooth directional radius: full reach ahead, compact radius behind
                const f32 coneT = std::clamp((dotFwd + 0.25f) / 0.85f, 0.0f, 1.0f);
                const f32 effMaxDist = ring.maxDistBack + (ring.maxDistFwd - ring.maxDistBack) * (coneT * coneT * (3.0f - 2.0f * coneT));
                const f32 effMinDist = (ring.level <= 1)
                    ? 0.0f
                    : (ring.minDist * (0.48f + 0.52f * coneT));

                if (d + halfTile < effMinDist || d - halfTile > effMaxDist) {
                    continue;
                }
                const LodTileKey key{ring.level, tx, tz};
                desired.insert(key);
                if (!loadedTiles_.contains(key) && !inFlight_.contains(key)) {
                    const f32 dirWeight = (dotFwd > 0.35f) ? 0.25f : ((dotFwd > -0.15f) ? 1.0f : 3.2f);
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
        const std::size_t budget = std::min<std::size_t>(missing.size(), 16U);
        std::partial_sort(
            missing.begin(),
            missing.begin() + static_cast<std::ptrdiff_t>(budget),
            missing.end(),
            [](const Candidate& a, const Candidate& b) noexcept { return a.priorityScore < b.priorityScore; });

        std::scoped_lock lock(queueMutex_);
        if (taskQueue_.size() < 48U) {
            for (std::size_t i = 0; i < budget; ++i) {
                const LodTileKey key = missing[i].key;
                inFlight_.insert(key);
                taskQueue_.push_back(key);
            }
        }
        queueCv_.notify_all();
    }
}

std::vector<CompletedLodTile> LodWorld::drainCompletedTiles(std::size_t maxCount) {
    std::vector<CompletedLodTile> out;
    std::scoped_lock lock(resultMutex_);
    const std::size_t n = std::min(maxCount, completedQueue_.size());
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        CompletedLodTile item = std::move(completedQueue_.front());
        completedQueue_.pop_front();
        inFlight_.erase(item.key);
        loadedTiles_.insert(item.key);
        out.push_back(std::move(item));
    }
    return out;
}

} // namespace voxel
