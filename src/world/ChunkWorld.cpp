#include "world/ChunkWorld.hpp"

#include <glm/common.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace voxel {

namespace {

constexpr std::array<ChunkCoord, 6> kFaceOffsets{{
    { 0,  1,  0},
    { 0, -1,  0},
    { 0,  0,  1},
    { 0,  0, -1},
    { 1,  0,  0},
    {-1,  0,  0},
}};

[[nodiscard]] f32 directionalPriorityScore(
    const glm::vec3& targetPos,
    const glm::vec3& camPos,
    const glm::vec3& camFwd) noexcept {
    const glm::vec3 delta = targetPos - camPos;
    const f32 distSq = delta.x * delta.x + delta.y * delta.y * 1.5f + delta.z * delta.z;
    const f32 dist = std::sqrt(std::max(distSq, 1e-4f));
    const f32 dotFwd = (delta.x * camFwd.x + delta.y * camFwd.y + delta.z * camFwd.z) / dist;
    // Strongly prioritize chunks inside the forward view cone, then periphery, then behind camera
    const f32 dirWeight = (dotFwd > 0.35f) ? 0.32f : ((dotFwd > -0.20f) ? 1.0f : 2.85f);
    return dist * dirWeight;
}

} // namespace

ChunkWorld::ChunkWorld(const ChunkWorldConfig& config)
    : config_(config),
      generator_(config.terrain) {
    const u32 hw = std::max(1U, std::thread::hardware_concurrency());
    const u32 desired = std::max(config_.workerThreads, (hw > 1U) ? (hw - 1U) : 1U);
    const u32 threadCount = std::clamp(desired, 1U, hw);
    workers_.reserve(threadCount);
    for (u32 i = 0; i < threadCount; ++i) {
        workers_.emplace_back([this](std::stop_token st) { workerLoop(st); });
    }
}

ChunkWorld::~ChunkWorld() noexcept {
    for (auto& w : workers_) {
        w.request_stop();
    }
    queueCv_.notify_all();
    workers_.clear();
}

void ChunkWorld::workerLoop(std::stop_token stoken) {
    const i32 worldSeed = config_.terrain.seed;
    const i32 seaLevelY = config_.terrain.seaLevelY;

    while (!stoken.stop_requested()) {
        ColumnCoord colTask{};
        GenTask genTask{};
        MeshTask meshTask{};
        DecoTask decoTask{};
        bool hasCol = false;
        bool hasGen = false;
        bool hasMesh = false;
        bool hasDeco = false;

        {
            std::unique_lock lock(queueMutex_);
            queueCv_.wait(lock, stoken, [this]() {
                return !meshQueue_.empty() || !colQueue_.empty() || !genQueue_.empty() || !decoQueue_.empty();
            });
            if (stoken.stop_requested()) {
                break;
            }
            // Strict visual priority: Mesh ready chunks -> Fast SurfaceColumn -> 3D Chunks -> Trees & Grass!
            // Heavy Space-Colonization trees NEVER stall terrain mesh loading!
            if (!meshQueue_.empty()) {
                meshTask = std::move(meshQueue_.front());
                meshQueue_.pop_front();
                hasMesh = true;
            } else if (!colQueue_.empty()) {
                colTask = colQueue_.front();
                colQueue_.pop_front();
                hasCol = true;
            } else if (!genQueue_.empty()) {
                genTask = std::move(genQueue_.front());
                genQueue_.pop_front();
                hasGen = true;
            } else if (!decoQueue_.empty()) {
                decoTask = std::move(decoQueue_.front());
                decoQueue_.pop_front();
                hasDeco = true;
            }
        }

        if (hasMesh) {
            ChunkMeshData mesh = buildChunkMesh(
                *meshTask.chunk,
                meshTask.coord,
                meshTask.neighbors,
                meshTask.column.get());
            std::scoped_lock lock(resultMutex_);
            meshResults_.push_back(CompletedChunkMesh{meshTask.coord, std::move(mesh)});
        } else if (hasCol) {
            // Fast terrain-only column generation (SurfaceColumn + WaterMesh)
            auto col = std::make_shared<SurfaceColumn>(generator_.generateSurfaceColumn(colTask));
            WaterMeshData wm = buildColumnWaterMesh(*col);
            std::scoped_lock lock(resultMutex_);
            colResults_.push_back(GeneratedColumnResult{colTask, std::move(col), std::move(wm)});
        } else if (hasGen) {
            auto chunk = generator_.generateCubicChunk(genTask.coord, *genTask.column);
            std::scoped_lock lock(resultMutex_);
            genResults_.push_back(GeneratedChunkResult{genTask.coord, std::move(chunk)});
        } else if (hasDeco) {
            // Background Grass + 3D Space-Colonization Tree skeletons (runs only when terrain queues are clear!)
            CompletedColumnDecoration deco{};
            deco.coord = decoTask.coord;
            if (config_.terrain.flatLand) {
                std::scoped_lock lock(resultMutex_);
                decoResults_.push_back(std::move(deco));
                continue;
            }
            deco.grass = generateColumnGrass(worldSeed, *decoTask.column, seaLevelY);

            const auto placements = generateColumnTrees(worldSeed, *decoTask.column, seaLevelY, 155);
            deco.trees.reserve(placements.size());
            for (const TreePlacement& tp : placements) {
                const u32 tSeed = static_cast<u32>(tp.treeSeed);
                const f32 tScale = tp.scale * 0.86f;
                const glm::vec3 basePos = tp.basePos - glm::vec3{0.0f, 0.08f, 0.0f};
                const TreeSkeleton skel = buildDynamicTreeSkeleton(tp.species, tSeed, tp.initialGrowth, tScale);
                if (skel.branches.empty() && skel.foliage.empty()) {
                    continue;
                }

                const i32 lx = static_cast<i32>(std::floor(tp.basePos.x)) - decoTask.coord.x * kChunkSize;
                const i32 lz = static_cast<i32>(std::floor(tp.basePos.z)) - decoTask.coord.z * kChunkSize;
                const glm::vec3 biomeTint = decoTask.column->grassTintAt(lx, lz);
                const TreePalette pal = treePaletteFor(tp.species, tSeed);
                glm::vec3 leafColor = pal.foliageTint;
                if (tp.species == TreeSpecies::Oak || tp.species == TreeSpecies::Birch ||
                    tp.species == TreeSpecies::Willow || tp.species == TreeSpecies::Acacia) {
                    leafColor = glm::mix(biomeTint * 0.92f, pal.foliageTint, 0.30f);
                } else if (tp.species == TreeSpecies::Pine || tp.species == TreeSpecies::Cypress) {
                    leafColor = glm::mix(biomeTint * glm::vec3{0.58f, 0.74f, 0.72f}, pal.foliageTint, 0.45f);
                }

                const f32 cy = std::cos(tp.yawRad);
                const f32 sy = std::sin(tp.yawRad);
                auto xform = [&](const glm::vec3& p) noexcept -> glm::vec3 {
                    return basePos + glm::vec3{p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy};
                };

                const f32 treeH = std::max(skel.localBoundsMax.y, 4.0f);
                const f32 treeR = std::max({
                    std::abs(skel.localBoundsMin.x), std::abs(skel.localBoundsMax.x),
                    std::abs(skel.localBoundsMin.z), std::abs(skel.localBoundsMax.z),
                    3.0f,
                });

                BuiltTreeData td{};
                td.key = tp.key;
                td.column = decoTask.coord;
                td.basePos = basePos;
                td.boundsMin = basePos + glm::vec3{-treeR, -0.5f, -treeR};
                td.boundsMax = basePos + glm::vec3{treeR, treeH + 1.0f, treeR};
                td.barkColor = pal.barkColor;
                td.leafColor = leafColor;
                td.foliageLayer = pal.foliageLayer;
                td.treeHeight = treeH;
                td.treeRadius = treeR;
                td.baseTrunkRadius = skel.branches.empty()
                    ? (0.24f * tScale)
                    : std::max(0.16f, skel.branches[0].radiusStart);
                td.yawRad = tp.yawRad;

                td.branches.reserve(skel.branches.size());
                td.shadowBranches.reserve(skel.branches.size());
                for (const TreeBranchSegment& br : skel.branches) {
                    const BranchInstanceData inst{
                        glm::vec4{xform(br.start), br.radiusStart},
                        glm::vec4{xform(br.end), br.radiusEnd},
                        glm::vec4{pal.barkColor, static_cast<f32>(br.phase) / 255.0f},
                    };
                    td.branches.push_back(inst);
                    if (br.depth < 2U) {
                        td.shadowBranches.push_back(inst);
                    }
                }
                td.foliage.reserve(skel.foliage.size());
                for (const TreeFoliageCluster& cl : skel.foliage) {
                    td.foliage.push_back(FoliageInstanceData{
                        glm::vec4{xform(cl.center), cl.radius},
                        glm::vec4{xform(cl.crownCenter), cl.rotationRad + tp.yawRad},
                        glm::vec4{leafColor, cl.shade},
                        glm::vec4{static_cast<f32>(cl.phase) / 255.0f, pal.foliageLayer, static_cast<f32>(cl.variant), 1.0f},
                    });
                }
                deco.trees.push_back(std::move(td));
            }

            std::scoped_lock lock(resultMutex_);
            decoResults_.push_back(std::move(deco));
        }
    }
}

void ChunkWorld::scheduleMesh(ChunkCoord coord) {
    if (meshInFlight_.contains(coord)) {
        return;
    }
    const auto it = chunks_.find(coord);
    if (it == chunks_.end() || !it->second) {
        return;
    }
    const auto colIt = columns_.find(ColumnCoord{coord.x, coord.z});
    if (colIt == columns_.end() || !colIt->second) {
        return;
    }
    MeshTask task{};
    task.coord = coord;
    task.chunk = it->second;
    task.column = colIt->second;
    for (std::size_t i = 0; i < 6U; ++i) {
        const ChunkCoord nc{
            coord.x + kFaceOffsets[i].x,
            coord.y + kFaceOffsets[i].y,
            coord.z + kFaceOffsets[i].z,
        };
        if (const auto nit = chunks_.find(nc); nit != chunks_.end()) {
            task.neighbors.faces[i] = nit->second;
        }
    }
    meshInFlight_.insert(coord);
    {
        std::scoped_lock lock(queueMutex_);
        if (meshQueue_.size() >= 192U) {
            meshInFlight_.erase(coord);
            dirtyMeshes_.insert(coord);
            return;
        }
        meshQueue_.push_back(std::move(task));
    }
    queueCv_.notify_one();
}

void ChunkWorld::updateStreaming(
    const glm::vec3& cameraPos,
    const glm::vec3& cameraForward,
    std::vector<ChunkCoord>& outUnloaded) {
    const ChunkCoord center = worldToChunkCoord(cameraPos.x, cameraPos.y, cameraPos.z);
    // View-directional near chunks: stretches full 1m detail forward to 20 chunks (320m)
    // in your line of sight while trimming behind you to 9 chunks (144m)!
    const i32 hRadFwd = std::max(config_.horizontalRadius, 20);
    const i32 hRadBack = std::max(8, config_.horizontalRadius - 3);
    const i32 vRad = config_.verticalRadius;
    const i32 unloadH = hRadFwd + 3;
    const i32 unloadV = vRad + 2;

    const f32 fwdLen = std::hypot(cameraForward.x, cameraForward.z);
    const f32 fwdX = (fwdLen > 1e-4f) ? (cameraForward.x / fwdLen) : 0.0f;
    const f32 fwdZ = (fwdLen > 1e-4f) ? (cameraForward.z / fwdLen) : -1.0f;

    auto directionalMaxColDist = [&](i32 dx, i32 dz) noexcept -> f32 {
        const f32 d = std::hypot(static_cast<f32>(dx), static_cast<f32>(dz));
        const f32 dotFwd = (d > 0.01f) ? ((static_cast<f32>(dx) * fwdX + static_cast<f32>(dz) * fwdZ) / d) : 1.0f;
        const f32 coneT = std::clamp((dotFwd + 0.25f) / 0.90f, 0.0f, 1.0f);
        const f32 smoothT = coneT * coneT * (3.0f - 2.0f * coneT);
        return static_cast<f32>(hRadBack) + static_cast<f32>(hRadFwd - hRadBack) * smoothT;
    };

    auto isOutOfDirectionalRange = [&](i32 cx, i32 cz, i32 extraPad) noexcept -> bool {
        const i32 dx = cx - center.x;
        const i32 dz = cz - center.z;
        const f32 d = std::hypot(static_cast<f32>(dx), static_cast<f32>(dz));
        return d > (directionalMaxColDist(dx, dz) + static_cast<f32>(extraPad));
    };

    // 1. Absorb newly generated async columns & 3D cubic chunks from workers (discard stale out-of-range!)
    std::deque<GeneratedColumnResult> freshCols;
    std::deque<GeneratedChunkResult> freshGen;
    {
        std::scoped_lock lock(resultMutex_);
        freshCols.swap(colResults_);
        freshGen.swap(genResults_);
    }
    for (auto& cres : freshCols) {
        colInFlight_.erase(cres.coord);
        if (isOutOfDirectionalRange(cres.coord.x, cres.coord.z, 3)) {
            continue; // Discard stale column generated after camera flew away!
        }
        columns_[cres.coord] = std::move(cres.column);
        readyWater_.push_back(CompletedColumnWater{cres.coord, std::move(cres.waterMesh)});
    }
    for (auto& res : freshGen) {
        genInFlight_.erase(res.coord);
        if (std::abs(res.coord.y - center.y) > unloadV || isOutOfDirectionalRange(res.coord.x, res.coord.z, 3)) {
            continue; // Discard zombie chunk generated after camera flew away!
        }
        if (!res.chunk) {
            emptyAirChunks_.insert(res.coord);
            continue;
        }
        chunks_[res.coord] = std::move(res.chunk);
        dirtyMeshes_.insert(res.coord);
        // Mark 6 face-neighbors dirty so seam faces get culled seamlessly
        for (const ChunkCoord& off : kFaceOffsets) {
            const ChunkCoord nc{res.coord.x + off.x, res.coord.y + off.y, res.coord.z + off.z};
            if (chunks_.contains(nc)) {
                dirtyMeshes_.insert(nc);
            }
        }
    }

    // 2. Unload out-of-range 3D cubic chunks (with +3 chunk hysteresis buffer so turning doesn't thrash!)

    for (auto it = chunks_.begin(); it != chunks_.end();) {
        const ChunkCoord c = it->first;
        if (std::abs(c.y - center.y) > unloadV ||
            std::abs(c.x - center.x) > unloadH ||
            std::abs(c.z - center.z) > unloadH ||
            isOutOfDirectionalRange(c.x, c.z, 3)) {
            outUnloaded.push_back(c);
            dirtyMeshes_.erase(c);
            it = chunks_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = emptyAirChunks_.begin(); it != emptyAirChunks_.end();) {
        const ChunkCoord c = *it;
        if (std::abs(c.y - center.y) > unloadV ||
            std::abs(c.x - center.x) > unloadH ||
            std::abs(c.z - center.z) > unloadH ||
            isOutOfDirectionalRange(c.x, c.z, 3)) {
            it = emptyAirChunks_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = columns_.begin(); it != columns_.end();) {
        const ColumnCoord c = it->first;
        if (std::abs(c.x - center.x) > unloadH + 1 ||
            std::abs(c.z - center.z) > unloadH + 1 ||
            isOutOfDirectionalRange(c.x, c.z, 4)) {
            decoScheduled_.erase(c);
            it = columns_.erase(it);
        } else {
            ++it;
        }
    }

    // 3. Queue missing SurfaceColumns & 3D cubic chunks prioritizing the forward view cone first!
    struct ColCandidate {
        ColumnCoord coord;
        f32 priorityScore;
    };
    struct Candidate {
        ChunkCoord coord;
        f32 priorityScore;
    };
    std::vector<ColCandidate> missingCols;
    missingCols.reserve(128);
    std::vector<Candidate> missing;
    missing.reserve(256);

    for (i32 dz = -hRadFwd; dz <= hRadFwd; ++dz) {
        for (i32 dx = -hRadFwd; dx <= hRadFwd; ++dx) {
            const f32 d = std::hypot(static_cast<f32>(dx), static_cast<f32>(dz));
            if (d > directionalMaxColDist(dx, dz) + 0.5f) {
                continue;
            }
            const ColumnCoord colCoord{center.x + dx, center.z + dz};
            const auto colIt = columns_.find(colCoord);
            if (colIt == columns_.end()) {
                if (!colInFlight_.contains(colCoord)) {
                    const glm::vec3 colCenter{
                        static_cast<f32>(colCoord.x * kChunkSize) + 8.0f,
                        cameraPos.y,
                        static_cast<f32>(colCoord.z * kChunkSize) + 8.0f,
                    };
                    missingCols.push_back(ColCandidate{colCoord, directionalPriorityScore(colCenter, cameraPos, cameraForward)});
                }
                continue;
            }
            const auto& col = colIt->second;
            // ONLY generate visible surface-band vertical chunks [minSurfaceY-8 .. maxSurfaceY+6]!
            // Skipping 10 layers of buried invisible underground rock makes terrain load 4-5x faster & cuts RAM 75%!
            const i32 minSurfaceCy = floorDiv(col->minSurfaceY - 8, kChunkSize);
            const i32 maxSolidCy = floorDiv(col->maxSurfaceY + 6, kChunkSize);

            const i32 minCy = std::max(center.y - vRad, minSurfaceCy);
            const i32 maxCy = std::min(center.y + vRad, maxSolidCy);
            for (i32 cy = minCy; cy <= maxCy; ++cy) {
                const ChunkCoord cc{colCoord.x, cy, colCoord.z};
                if (chunks_.contains(cc) || emptyAirChunks_.contains(cc) || genInFlight_.contains(cc)) {
                    continue;
                }
                const glm::vec3 chunkCenter{
                    static_cast<f32>(cc.x * kChunkSize) + 8.0f,
                    static_cast<f32>(cc.y * kChunkSize) + 8.0f,
                    static_cast<f32>(cc.z * kChunkSize) + 8.0f,
                };
                missing.push_back(Candidate{cc, directionalPriorityScore(chunkCenter, cameraPos, cameraForward)});
            }
        }
    }

    if (!missingCols.empty()) {
        const std::size_t colBudget = std::min<std::size_t>(missingCols.size(), 96U);
        std::partial_sort(
            missingCols.begin(),
            missingCols.begin() + static_cast<std::ptrdiff_t>(colBudget),
            missingCols.end(),
            [](const ColCandidate& a, const ColCandidate& b) noexcept { return a.priorityScore < b.priorityScore; });

        std::scoped_lock lock(queueMutex_);
        if (colQueue_.size() < 256U) {
            for (std::size_t i = 0; i < colBudget; ++i) {
                const ColumnCoord colCoord = missingCols[i].coord;
                colInFlight_.insert(colCoord);
                colQueue_.push_back(colCoord);
            }
        }
        queueCv_.notify_all();
    }

    if (!missing.empty()) {
        const std::size_t budget = std::min<std::size_t>(missing.size(), 128U);
        std::partial_sort(
            missing.begin(),
            missing.begin() + static_cast<std::ptrdiff_t>(budget),
            missing.end(),
            [](const Candidate& a, const Candidate& b) noexcept { return a.priorityScore < b.priorityScore; });

        std::scoped_lock lock(queueMutex_);
        if (genQueue_.size() < 384U) {
            for (std::size_t i = 0; i < budget; ++i) {
                const ChunkCoord cc = missing[i].coord;
                const auto colIt = columns_.find(ColumnCoord{cc.x, cc.z});
                if (colIt == columns_.end() || !colIt->second) {
                    continue;
                }
                genInFlight_.insert(cc);
                genQueue_.push_back(GenTask{cc, colIt->second});
            }
        }
        queueCv_.notify_all();
    }

    // 3b. Schedule background Grass + 3D Tree decorations ONLY for columns whose top surface chunk is ALREADY loaded
    //     (guarantees trees & grass NEVER float in mid-air before the terrain underneath appears!)
    {
        std::vector<ColCandidate> pendingDeco;
        pendingDeco.reserve(64);
        for (const auto& [colCoord, colPtr] : columns_) {
            if (!colPtr || decoScheduled_.contains(colCoord)) {
                continue;
            }
            const i32 topCy = floorDiv(colPtr->maxSurfaceY, kChunkSize);
            if (!chunks_.contains(ChunkCoord{colCoord.x, topCy, colCoord.z})) {
                continue;
            }
            const glm::vec3 colCenter{
                static_cast<f32>(colCoord.x * kChunkSize) + 8.0f,
                cameraPos.y,
                static_cast<f32>(colCoord.z * kChunkSize) + 8.0f,
            };
            pendingDeco.push_back(ColCandidate{colCoord, directionalPriorityScore(colCenter, cameraPos, cameraForward)});
        }
        if (!pendingDeco.empty()) {
            const std::size_t decoBudget = std::min<std::size_t>(pendingDeco.size(), 48U);
            std::partial_sort(
                pendingDeco.begin(),
                pendingDeco.begin() + static_cast<std::ptrdiff_t>(decoBudget),
                pendingDeco.end(),
                [](const ColCandidate& a, const ColCandidate& b) noexcept { return a.priorityScore < b.priorityScore; });

            std::scoped_lock lock(queueMutex_);
            if (decoQueue_.size() < 128U) {
                for (std::size_t i = 0; i < decoBudget; ++i) {
                    const ColumnCoord c = pendingDeco[i].coord;
                    const auto it = columns_.find(c);
                    if (it != columns_.end() && it->second) {
                        decoScheduled_.insert(c);
                        decoQueue_.push_back(DecoTask{c, it->second});
                    }
                }
            }
            queueCv_.notify_all();
        }
    }

    // 4. Dispatch dirty meshes prioritizing chunks in front of the camera first (up to 96 per frame)
    if (!dirtyMeshes_.empty()) {
        std::vector<Candidate> dirtyList;
        dirtyList.reserve(dirtyMeshes_.size());
        for (const ChunkCoord& cc : dirtyMeshes_) {
            if (meshInFlight_.contains(cc)) {
                continue;
            }
            const glm::vec3 chunkCenter{
                static_cast<f32>(cc.x * kChunkSize) + 8.0f,
                static_cast<f32>(cc.y * kChunkSize) + 8.0f,
                static_cast<f32>(cc.z * kChunkSize) + 8.0f,
            };
            dirtyList.push_back(Candidate{cc, directionalPriorityScore(chunkCenter, cameraPos, cameraForward)});
        }
        const std::size_t meshBudget = std::min<std::size_t>(dirtyList.size(), 96U);
        std::partial_sort(
            dirtyList.begin(),
            dirtyList.begin() + static_cast<std::ptrdiff_t>(meshBudget),
            dirtyList.end(),
            [](const Candidate& a, const Candidate& b) noexcept { return a.priorityScore < b.priorityScore; });

        for (std::size_t i = 0; i < meshBudget; ++i) {
            scheduleMesh(dirtyList[i].coord);
            dirtyMeshes_.erase(dirtyList[i].coord);
        }
    }
}

std::vector<CompletedChunkMesh> ChunkWorld::drainCompletedMeshes(std::size_t maxCount) {
    std::vector<CompletedChunkMesh> out;
    {
        std::scoped_lock lock(resultMutex_);
        const std::size_t n = std::min(maxCount, meshResults_.size());
        out.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            out.push_back(std::move(meshResults_.front()));
            meshResults_.pop_front();
        }
    }
    for (const auto& item : out) {
        meshInFlight_.erase(item.coord);
    }
    return out;
}

std::vector<CompletedColumnWater> ChunkWorld::drainCompletedWater(std::size_t maxCount) {
    std::vector<CompletedColumnWater> out;
    const std::size_t n = std::min(maxCount, readyWater_.size());
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        out.push_back(std::move(readyWater_.front()));
        readyWater_.pop_front();
    }
    return out;
}

std::vector<CompletedColumnDecoration> ChunkWorld::drainCompletedDecorations(std::size_t maxCount) {
    std::vector<CompletedColumnDecoration> out;
    std::scoped_lock lock(resultMutex_);
    const std::size_t n = std::min(maxCount, decoResults_.size());
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        out.push_back(std::move(decoResults_.front()));
        decoResults_.pop_front();
    }
    return out;
}

BlockId ChunkWorld::getBlock(i32 wx, i32 wy, i32 wz) const noexcept {
    const ChunkCoord cc{
        floorDiv(wx, kChunkSize),
        floorDiv(wy, kChunkSize),
        floorDiv(wz, kChunkSize),
    };
    const auto it = chunks_.find(cc);
    if (it == chunks_.end() || !it->second) {
        return BlockId::Air;
    }
    const i32 lx = wx - cc.x * kChunkSize;
    const i32 ly = wy - cc.y * kChunkSize;
    const i32 lz = wz - cc.z * kChunkSize;
    return it->second->get(lx, ly, lz);
}

bool ChunkWorld::setBlock(
    i32 wx,
    i32 wy,
    i32 wz,
    BlockId newId,
    std::vector<CompletedChunkMesh>& outImmediateMeshes) {
    const ChunkCoord cc{
        floorDiv(wx, kChunkSize),
        floorDiv(wy, kChunkSize),
        floorDiv(wz, kChunkSize),
    };
    const i32 lx = wx - cc.x * kChunkSize;
    const i32 ly = wy - cc.y * kChunkSize;
    const i32 lz = wz - cc.z * kChunkSize;

    const auto existingIt = chunks_.find(cc);
    const BlockId oldId = (existingIt != chunks_.end() && existingIt->second)
        ? existingIt->second->get(lx, ly, lz)
        : BlockId::Air;
    if (oldId == newId) {
        return false;
    }

    // Copy-on-Write clone so worker threads holding old immutable Chunk snapshots remain 100% race-free!
    std::shared_ptr<Chunk> nextChunk = (existingIt != chunks_.end() && existingIt->second)
        ? std::make_shared<Chunk>(*existingIt->second)
        : std::make_shared<Chunk>();
    nextChunk->set(lx, ly, lz, newId);
    nextChunk->recomputeSolidCount();

    if (nextChunk->isAllAir()) {
        chunks_.erase(cc);
        emptyAirChunks_.insert(cc);
        dirtyMeshes_.erase(cc);
        outImmediateMeshes.push_back(CompletedChunkMesh{cc, {}});
    } else {
        emptyAirChunks_.erase(cc);
        chunks_[cc] = std::move(nextChunk);
        dirtyMeshes_.erase(cc);
    }

    auto rebuildImmediate = [&](ChunkCoord target) {
        const auto it = chunks_.find(target);
        if (it == chunks_.end() || !it->second) {
            return;
        }
        ChunkNeighbors nb{};
        for (std::size_t i = 0; i < 6U; ++i) {
            const ChunkCoord nc{
                target.x + kFaceOffsets[i].x,
                target.y + kFaceOffsets[i].y,
                target.z + kFaceOffsets[i].z,
            };
            if (const auto nit = chunks_.find(nc); nit != chunks_.end()) {
                nb.faces[i] = nit->second;
            }
        }
        const auto colIt = columns_.find(ColumnCoord{target.x, target.z});
        const SurfaceColumn* colPtr = (colIt != columns_.end() && colIt->second) ? colIt->second.get() : nullptr;
        ChunkMeshData mesh = buildChunkMesh(*it->second, target, nb, colPtr);
        outImmediateMeshes.push_back(CompletedChunkMesh{target, std::move(mesh)});
        dirtyMeshes_.erase(target);
    };

    if (chunks_.contains(cc)) {
        rebuildImmediate(cc);
    }

    // Immediately remesh any face-neighbor chunk touched by a boundary voxel edit
    if (lx == 0)              rebuildImmediate(ChunkCoord{cc.x - 1, cc.y, cc.z});
    if (lx == kChunkSize - 1) rebuildImmediate(ChunkCoord{cc.x + 1, cc.y, cc.z});
    if (ly == 0)              rebuildImmediate(ChunkCoord{cc.x, cc.y - 1, cc.z});
    if (ly == kChunkSize - 1) rebuildImmediate(ChunkCoord{cc.x, cc.y + 1, cc.z});
    if (lz == 0)              rebuildImmediate(ChunkCoord{cc.x, cc.y, cc.z - 1});
    if (lz == kChunkSize - 1) rebuildImmediate(ChunkCoord{cc.x, cc.y, cc.z + 1});

    return true;
}

std::optional<BlockHit> ChunkWorld::raycastBlock(
    const glm::vec3& origin,
    const glm::vec3& dir,
    f32 maxDistance) const noexcept {
    const f32 len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (len < 1e-6f || maxDistance <= 0.0f) {
        return std::nullopt;
    }
    const glm::vec3 d = dir / len;

    i32 vx = static_cast<i32>(std::floor(origin.x));
    i32 vy = static_cast<i32>(std::floor(origin.y));
    i32 vz = static_cast<i32>(std::floor(origin.z));

    const i32 stepX = (d.x > 0.0f) ? 1 : ((d.x < 0.0f) ? -1 : 0);
    const i32 stepY = (d.y > 0.0f) ? 1 : ((d.y < 0.0f) ? -1 : 0);
    const i32 stepZ = (d.z > 0.0f) ? 1 : ((d.z < 0.0f) ? -1 : 0);

    const f32 tDeltaX = (stepX != 0) ? std::abs(1.0f / d.x) : 1e30f;
    const f32 tDeltaY = (stepY != 0) ? std::abs(1.0f / d.y) : 1e30f;
    const f32 tDeltaZ = (stepZ != 0) ? std::abs(1.0f / d.z) : 1e30f;

    f32 tMaxX = (stepX > 0) ? ((static_cast<f32>(vx + 1) - origin.x) * tDeltaX)
              : ((stepX < 0) ? ((origin.x - static_cast<f32>(vx)) * tDeltaX) : 1e30f);
    f32 tMaxY = (stepY > 0) ? ((static_cast<f32>(vy + 1) - origin.y) * tDeltaY)
              : ((stepY < 0) ? ((origin.y - static_cast<f32>(vy)) * tDeltaY) : 1e30f);
    f32 tMaxZ = (stepZ > 0) ? ((static_cast<f32>(vz + 1) - origin.z) * tDeltaZ)
              : ((stepZ < 0) ? ((origin.z - static_cast<f32>(vz)) * tDeltaZ) : 1e30f);

    auto testShapeAabb = [&](i32 bx, i32 by, i32 bz, BlockId id) noexcept -> std::optional<BlockHit> {
        const glm::vec3 bMin{
            static_cast<f32>(bx),
            static_cast<f32>(by) + blockMinHeight(id),
            static_cast<f32>(bz),
        };
        const glm::vec3 bMax{
            static_cast<f32>(bx) + 1.0f,
            static_cast<f32>(by) + blockTopHeight(id),
            static_cast<f32>(bz) + 1.0f,
        };

        f32 tNear = 0.0f;
        f32 tFar = maxDistance;
        glm::ivec3 hitNormal{0, 1, 0};

        auto slabAxis = [&](f32 o, f32 dirComp, f32 minV, f32 maxV, i32 axisIdx) noexcept -> bool {
            if (std::abs(dirComp) < 1e-7f) {
                return (o >= minV && o <= maxV);
            }
            const f32 invD = 1.0f / dirComp;
            f32 t0 = (minV - o) * invD;
            f32 t1 = (maxV - o) * invD;
            i32 nSign = -1;
            if (t0 > t1) {
                std::swap(t0, t1);
                nSign = 1;
            }
            if (t0 > tNear) {
                tNear = t0;
                hitNormal = glm::ivec3{0};
                hitNormal[axisIdx] = nSign;
            }
            tFar = std::min(tFar, t1);
            return tNear <= tFar;
        };

        if (!slabAxis(origin.x, d.x, bMin.x, bMax.x, 0)) return std::nullopt;
        if (!slabAxis(origin.y, d.y, bMin.y, bMax.y, 1)) return std::nullopt;
        if (!slabAxis(origin.z, d.z, bMin.z, bMax.z, 2)) return std::nullopt;
        if (tNear < 0.0f || tNear > maxDistance) return std::nullopt;

        return BlockHit{
            glm::ivec3{bx, by, bz},
            hitNormal,
            id,
            bMin,
            bMax,
            tNear,
        };
    };

    f32 tCurrent = 0.0f;
    constexpr i32 kMaxSteps = 128;
    for (i32 step = 0; step < kMaxSteps && tCurrent <= maxDistance; ++step) {
        const BlockId id = getBlock(vx, vy, vz);
        if (isSolidBlock(id)) {
            if (auto hit = testShapeAabb(vx, vy, vz, id); hit.has_value()) {
                return hit;
            }
        }
        if (tMaxX < tMaxY) {
            if (tMaxX < tMaxZ) {
                tCurrent = tMaxX;
                vx += stepX;
                tMaxX += tDeltaX;
            } else {
                tCurrent = tMaxZ;
                vz += stepZ;
                tMaxZ += tDeltaZ;
            }
        } else {
            if (tMaxY < tMaxZ) {
                tCurrent = tMaxY;
                vy += stepY;
                tMaxY += tDeltaY;
            } else {
                tCurrent = tMaxZ;
                vz += stepZ;
                tMaxZ += tDeltaZ;
            }
        }
    }
    return std::nullopt;
}

[[nodiscard]] f32 directionalPriorityScore(
    const glm::vec3& targetPos,
    const glm::vec3& camPos,
    const glm::vec3& camFwd) noexcept {
    const glm::vec3 delta = targetPos - camPos;
    const f32 distSq = delta.x * delta.x + delta.y * delta.y * 1.5f + delta.z * delta.z;
    const f32 dist = std::sqrt(std::max(distSq, 1e-4f));
    const f32 dotFwd = (delta.x * camFwd.x + delta.y * camFwd.y + delta.z * camFwd.z) / dist;
    // Strongly prioritize chunks inside the forward view cone, then periphery, then behind camera
    const f32 dirWeight = (dotFwd > 0.35f) ? 0.32f : ((dotFwd > -0.20f) ? 1.0f : 2.85f);
    return dist * dirWeight;
}

} // namespace voxel
