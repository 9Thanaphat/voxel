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
                meshTask.column.get(),
                meshTask.skipWorldBlock);
            std::scoped_lock lock(resultMutex_);
            meshResults_.push_back(PendingMeshResult{meshTask.coord, meshTask.version, std::move(mesh)});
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
                const f32 tScale = tp.scale * 1.05f;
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
                td.species = tp.species;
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
                td.trunkHeight = std::max(2.4f, skel.trunkColliderHeight);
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
                        glm::vec4{
                            static_cast<f32>(cl.phase) / 255.0f,
                            pal.foliageLayer,
                            static_cast<f32>(cl.variant),
                            static_cast<f32>(static_cast<u8>(tp.species))},
                    });
                }
                deco.trees.push_back(std::move(td));
            }

            std::vector<TreeStickAnchor> stickAnchors;
            stickAnchors.reserve(deco.trees.size());
            for (const BuiltTreeData& td : deco.trees) {
                stickAnchors.push_back(TreeStickAnchor{
                    td.key,
                    td.basePos,
                    td.baseTrunkRadius,
                    td.treeRadius,
                    td.barkColor,
                });
            }
            deco.groundProps = generateColumnGroundProps(static_cast<u32>(worldSeed), *decoTask.column, stickAnchors, seaLevelY);

            std::scoped_lock lock(resultMutex_);
            decoResults_.push_back(std::move(deco));
        }
    }
}

bool ChunkWorld::scheduleMesh(ChunkCoord coord) {
    const auto it = chunks_.find(coord);
    if (it == chunks_.end() || !it->second) {
        return true; // Chunk no longer loaded -> safe to remove from dirtyMeshes_
    }
    if (meshInFlight_.contains(coord)) {
        return false; // Wait for in-flight mesh to complete; keep dirty so fresh neighbors get meshed!
    }
    const auto colIt = columns_.find(ColumnCoord{coord.x, coord.z});
    if (colIt == columns_.end() || !colIt->second) {
        return false; // Column temporarily absent -> retry next frame
    }
    MeshTask task{};
    task.coord = coord;
    task.version = chunkVersions_[coord];
    task.chunk = it->second;
    task.column = colIt->second;
    task.skipWorldBlock = carvedVisualBlock_;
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
    {
        std::scoped_lock lock(queueMutex_);
        if (meshQueue_.size() >= 256U) {
            return false; // Queue full -> keep in dirtyMeshes_ and retry next frame (NEVER drop!)
        }
        meshInFlight_.insert(coord);
        meshQueue_.push_back(std::move(task));
    }
    queueCv_.notify_one();
    return true;
}

void ChunkWorld::updateStreaming(
    const glm::vec3& cameraPos,
    const glm::vec3& cameraForward,
    std::vector<ChunkCoord>& outUnloaded) {
    const ChunkCoord center = worldToChunkCoord(cameraPos.x, cameraPos.y, cameraPos.z);
    // View-directional near chunks: stretches full 1m detail forward in your line of sight
    // while dynamically respecting the user's Render Distance setting (8..24 chunks)!
    const i32 hRadFwd = std::clamp(config_.horizontalRadius + 4, 10, 28);
    const i32 hRadBack = std::max(6, config_.horizontalRadius - 3);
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
        // Overlay any persistent player block edits saved for this chunk (even in sky/underground chunks!)
        if (const auto edIt = blockEdits_.find(res.coord); edIt != blockEdits_.end() && !edIt->second.empty()) {
            auto patched = res.chunk ? std::make_shared<Chunk>(*res.chunk) : std::make_shared<Chunk>();
            for (const auto& [localIdx, bid] : edIt->second) {
                const i32 ly = static_cast<i32>(localIdx / static_cast<u16>(kChunkSize * kChunkSize));
                const i32 rem = static_cast<i32>(localIdx % static_cast<u16>(kChunkSize * kChunkSize));
                const i32 lz = rem / kChunkSize;
                const i32 lx = rem % kChunkSize;
                patched->set(lx, ly, lz, bid);
            }
            patched->recomputeSolidCount();
            res.chunk = patched->isAllAir() ? nullptr : std::move(patched);
        }
        // Overlay any persistent snow-pad accumulation saved for this chunk
        if (res.chunk) {
            if (const auto spIt = snowPadEdits_.find(res.coord); spIt != snowPadEdits_.end() && !spIt->second.empty()) {
                auto patched = std::make_shared<Chunk>(*res.chunk);
                for (const auto& [localIdx, lvl] : spIt->second) {
                    const i32 ly = static_cast<i32>(localIdx / static_cast<u16>(kChunkSize * kChunkSize));
                    const i32 rem = static_cast<i32>(localIdx % static_cast<u16>(kChunkSize * kChunkSize));
                    const i32 lz = rem / kChunkSize;
                    const i32 lx = rem % kChunkSize;
                    if (isSolidBlock(patched->get(lx, ly, lz)) && lvl > 0U) {
                        patched->setSnowLevel(lx, ly, lz, lvl);
                    }
                }
                res.chunk = std::move(patched);
            }
        }
        if (!res.chunk) {
            emptyAirChunks_.insert(res.coord);
            continue;
        }
        chunks_[res.coord] = std::move(res.chunk);
        chunkVersions_[res.coord] = ++nextChunkVersion_;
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
            chunkVersions_.erase(c);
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
            // ONLY generate visible surface-band vertical chunks [minSurfaceY-8 .. maxSurfaceY+6],
            // automatically expanded to include any player-edited sky towers or deep mines!
            i32 minSurfaceCy = floorDiv(col->minSurfaceY - 8, kChunkSize);
            i32 maxSolidCy = floorDiv(col->maxSurfaceY + 6, kChunkSize);
            if (const auto rngIt = editedColCyRange_.find(colCoord); rngIt != editedColCyRange_.end()) {
                minSurfaceCy = std::min(minSurfaceCy, rngIt->second.first);
                maxSolidCy = std::max(maxSolidCy, rngIt->second.second);
            }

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
            if (meshInFlight_.contains(cc) || !columns_.contains(ColumnCoord{cc.x, cc.z})) {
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
            if (scheduleMesh(dirtyList[i].coord)) {
                dirtyMeshes_.erase(dirtyList[i].coord);
            } else {
                break; // Mesh queue full -> keep all remaining dirty chunks queued for next frame!
            }
        }
    }
}

std::vector<CompletedChunkMesh> ChunkWorld::drainCompletedMeshes(std::size_t maxCount) {
    std::vector<PendingMeshResult> raw;
    {
        std::scoped_lock lock(resultMutex_);
        const std::size_t n = std::min(maxCount, meshResults_.size());
        raw.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            raw.push_back(std::move(meshResults_.front()));
            meshResults_.pop_front();
        }
    }
    std::vector<CompletedChunkMesh> out;
    out.reserve(raw.size());
    for (auto& item : raw) {
        meshInFlight_.erase(item.coord);
        // Reject zombie meshes from chunks already unloaded, or stale pre-edit meshes!
        const auto vit = chunkVersions_.find(item.coord);
        if (vit == chunkVersions_.end() || vit->second != item.version || !chunks_.contains(item.coord)) {
            continue;
        }
        out.push_back(CompletedChunkMesh{item.coord, std::move(item.mesh)});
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

u8 ChunkWorld::getSnowLevel(i32 wx, i32 wy, i32 wz) const noexcept {
    const ChunkCoord cc{
        floorDiv(wx, kChunkSize),
        floorDiv(wy, kChunkSize),
        floorDiv(wz, kChunkSize),
    };
    const auto it = chunks_.find(cc);
    if (it == chunks_.end() || !it->second) {
        return 0U;
    }
    const i32 lx = wx - cc.x * kChunkSize;
    const i32 ly = wy - cc.y * kChunkSize;
    const i32 lz = wz - cc.z * kChunkSize;
    return it->second->getSnowLevel(lx, ly, lz);
}

bool ChunkWorld::isSkyExposed(i32 wx, i32 wy, i32 wz) const noexcept {
    const i32 cx = floorDiv(wx, kChunkSize);
    const i32 cz = floorDiv(wz, kChunkSize);
    const i32 lx = wx - cx * kChunkSize;
    const i32 lz = wz - cz * kChunkSize;

    // Determine upper loaded chunk Y bound for this column (terrain + any player builds above!)
    i32 topCy = floorDiv(wy + 64, kChunkSize);
    const ColumnCoord col{cx, cz};
    if (const auto cit = columns_.find(col); cit != columns_.end() && cit->second) {
        topCy = std::max(topCy, floorDiv(cit->second->maxSurfaceY, kChunkSize) + 2);
    }
    if (const auto eit = editedColCyRange_.find(col); eit != editedColCyRange_.end()) {
        topCy = std::max(topCy, eit->second.second);
    }

    const i32 startY = wy + 1;
    const i32 startCy = floorDiv(startY, kChunkSize);
    const i32 maxCheckCy = std::min(topCy, startCy + 8); // Up to +128m overhead roof check
    for (i32 cy = startCy; cy <= maxCheckCy; ++cy) {
        const auto it = chunks_.find(ChunkCoord{cx, cy, cz});
        if (it == chunks_.end() || !it->second) {
            continue;
        }
        const Chunk& ch = *it->second;
        const i32 ly0 = (cy == startCy) ? (startY - cy * kChunkSize) : 0;
        for (i32 ly = ly0; ly < kChunkSize; ++ly) {
            if (isSolidBlock(ch.get(lx, ly, lz))) {
                return false;
            }
        }
    }
    return true;
}

std::optional<i32> ChunkWorld::findHighestSolidY(i32 wx, i32 wz, i32 minY, i32 maxY) const noexcept {
    if (minY > maxY) {
        return std::nullopt;
    }
    const i32 cx = floorDiv(wx, kChunkSize);
    const i32 cz = floorDiv(wz, kChunkSize);
    const i32 lx = wx - cx * kChunkSize;
    const i32 lz = wz - cz * kChunkSize;
    const i32 topCy = floorDiv(maxY, kChunkSize);
    const i32 botCy = floorDiv(minY, kChunkSize);

    for (i32 cy = topCy; cy >= botCy; --cy) {
        const auto it = chunks_.find(ChunkCoord{cx, cy, cz});
        if (it == chunks_.end() || !it->second) {
            continue;
        }
        const Chunk& ch = *it->second;
        const i32 yHi = std::min(kChunkSize - 1, maxY - cy * kChunkSize);
        const i32 yLo = std::max(0, minY - cy * kChunkSize);
        for (i32 ly = yHi; ly >= yLo; --ly) {
            if (isSolidBlock(ch.get(lx, ly, lz))) {
                return cy * kChunkSize + ly;
            }
        }
    }
    return std::nullopt;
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

    // Record sparse persistent delta so unloading/reloading chunks or saving the world retains this edit 100%!
    const u16 localIdx = static_cast<u16>((ly * kChunkSize + lz) * kChunkSize + lx);
    blockEdits_[cc][localIdx] = newId;
    if (newId == BlockId::Air) {
        if (const auto spIt = snowPadEdits_.find(cc); spIt != snowPadEdits_.end()) {
            spIt->second.erase(localIdx);
            if (spIt->second.empty()) snowPadEdits_.erase(spIt);
        }
    }
    const ColumnCoord editCol{cc.x, cc.z};
    if (const auto rngIt = editedColCyRange_.find(editCol); rngIt != editedColCyRange_.end()) {
        rngIt->second.first = std::min(rngIt->second.first, cc.y);
        rngIt->second.second = std::max(rngIt->second.second, cc.y);
    } else {
        editedColCyRange_.emplace(editCol, std::pair<i32, i32>{cc.y, cc.y});
    }

    // Copy-on-Write clone so worker threads holding old immutable Chunk snapshots remain 100% race-free!
    std::shared_ptr<Chunk> nextChunk = (existingIt != chunks_.end() && existingIt->second)
        ? std::make_shared<Chunk>(*existingIt->second)
        : std::make_shared<Chunk>();
    nextChunk->set(lx, ly, lz, newId);
    nextChunk->recomputeSolidCount();

    if (nextChunk->isAllAir()) {
        chunks_.erase(cc);
        chunkVersions_.erase(cc);
        emptyAirChunks_.insert(cc);
        dirtyMeshes_.erase(cc);
        outImmediateMeshes.push_back(CompletedChunkMesh{cc, {}});
    } else {
        emptyAirChunks_.erase(cc);
        chunks_[cc] = std::move(nextChunk);
        chunkVersions_[cc] = ++nextChunkVersion_;
        dirtyMeshes_.erase(cc);
    }

    auto rebuildImmediate = [&](ChunkCoord target) {
        const auto it = chunks_.find(target);
        if (it == chunks_.end() || !it->second) {
            return;
        }
        chunkVersions_[target] = ++nextChunkVersion_;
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
        ChunkMeshData mesh = buildChunkMesh(*it->second, target, nb, colPtr, carvedVisualBlock_);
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

    // Placing any solid block on top of a snow-covered block cleanly clears the buried snow pad underneath
    if (isSolidBlock(newId) && getSnowLevel(wx, wy - 1, wz) > 0U) {
        (void)setSnowLevel(wx, wy - 1, wz, 0U, outImmediateMeshes, false);
    }

    return true;
}

bool ChunkWorld::setSnowLevel(
    i32 wx,
    i32 wy,
    i32 wz,
    u8 newLevel,
    std::vector<CompletedChunkMesh>& outImmediateMeshes,
    bool promoteFullBlockAt100) {
    const std::vector<SavedSnowPad> one{{wx, wy, wz, newLevel}};
    const std::size_t beforeMeshes = outImmediateMeshes.size();
    const u8 prev = getSnowLevel(wx, wy, wz);
    applySnowPadBatch(one, outImmediateMeshes, promoteFullBlockAt100);
    return (outImmediateMeshes.size() > beforeMeshes) || (getSnowLevel(wx, wy, wz) != prev);
}

void ChunkWorld::applySnowPadBatch(
    const std::vector<SavedSnowPad>& updates,
    std::vector<CompletedChunkMesh>& outImmediateMeshes,
    bool promoteFullBlockAt100) {
    if (updates.empty()) {
        return;
    }

    struct PendingPromote {
        i32 x = 0;
        i32 y = 0;
        i32 z = 0;
    };
    std::vector<PendingPromote> promotions;
    std::unordered_map<ChunkCoord, std::shared_ptr<Chunk>, ChunkCoordHash> clonedChunks;
    std::unordered_set<ChunkCoord, ChunkCoordHash> touchedMeshes;

    for (const SavedSnowPad& u : updates) {
        const ChunkCoord cc{
            floorDiv(u.x, kChunkSize),
            floorDiv(u.y, kChunkSize),
            floorDiv(u.z, kChunkSize),
        };
        const auto chIt = chunks_.find(cc);
        if (chIt == chunks_.end() || !chIt->second) {
            continue;
        }
        const i32 lx = u.x - cc.x * kChunkSize;
        const i32 ly = u.y - cc.y * kChunkSize;
        const i32 lz = u.z - cc.z * kChunkSize;

        std::shared_ptr<Chunk>& editCh = clonedChunks[cc];
        if (!editCh) {
            editCh = std::make_shared<Chunk>(*chIt->second);
        }
        const BlockId hostId = editCh->get(lx, ly, lz);
        const u8 clamped = std::min<u8>(u.level, Chunk::kMaxSnowLevel);
        if (!isSolidBlock(hostId)) {
            if (clamped == 0U && editCh->setSnowLevel(lx, ly, lz, 0U)) {
                touchedMeshes.insert(cc);
            }
            continue;
        }

        // Choice 1A: Full solid block reaching 100% (10/10) with Air above promotes into a real BlockId::Snow at y+1!
        const bool canPromoteFull =
            promoteFullBlockAt100 &&
            clamped >= Chunk::kMaxSnowLevel &&
            isFullBlock(hostId) &&
            !isHalfYShifted(hostId) &&
            !isTilledFarmland(hostId) &&
            !isScaffold(hostId) &&
            !isSolidBlock(getBlock(u.x, u.y + 1, u.z));

        const u16 localIdx = static_cast<u16>((ly * kChunkSize + lz) * kChunkSize + lx);
        if (canPromoteFull) {
            if (editCh->setSnowLevel(lx, ly, lz, 0U)) {
                touchedMeshes.insert(cc);
            }
            if (const auto spIt = snowPadEdits_.find(cc); spIt != snowPadEdits_.end()) {
                spIt->second.erase(localIdx);
                if (spIt->second.empty()) snowPadEdits_.erase(spIt);
            }
            promotions.push_back(PendingPromote{u.x, u.y + 1, u.z});
            continue;
        }

        if (!editCh->setSnowLevel(lx, ly, lz, clamped)) {
            continue;
        }
        if (clamped > 0U) {
            snowPadEdits_[cc][localIdx] = clamped;
        } else if (const auto spIt = snowPadEdits_.find(cc); spIt != snowPadEdits_.end()) {
            spIt->second.erase(localIdx);
            if (spIt->second.empty()) snowPadEdits_.erase(spIt);
        }

        touchedMeshes.insert(cc);
        // Horizontal boundary snow pads affect neighbor seam culling!
        if (lx == 0)              touchedMeshes.insert(ChunkCoord{cc.x - 1, cc.y, cc.z});
        if (lx == kChunkSize - 1) touchedMeshes.insert(ChunkCoord{cc.x + 1, cc.y, cc.z});
        if (lz == 0)              touchedMeshes.insert(ChunkCoord{cc.x, cc.y, cc.z - 1});
        if (lz == kChunkSize - 1) touchedMeshes.insert(ChunkCoord{cc.x, cc.y, cc.z + 1});
    }

    // Commit COW cloned chunks into canonical world map
    for (auto& [cc, chPtr] : clonedChunks) {
        chunks_[cc] = std::move(chPtr);
        chunkVersions_[cc] = ++nextChunkVersion_;
    }

    // Apply any 100%-promoted real BlockId::Snow full blocks (each updates chunk & neighbors cleanly)
    std::unordered_set<ChunkCoord, ChunkCoordHash> alreadyRebuilt;
    for (const PendingPromote& pr : promotions) {
        const std::size_t prevN = outImmediateMeshes.size();
        (void)setBlock(pr.x, pr.y, pr.z, BlockId::Snow, outImmediateMeshes);
        for (std::size_t i = prevN; i < outImmediateMeshes.size(); ++i) {
            alreadyRebuilt.insert(outImmediateMeshes[i].coord);
        }
    }

    for (const ChunkCoord& target : touchedMeshes) {
        if (alreadyRebuilt.contains(target)) {
            continue;
        }
        const auto it = chunks_.find(target);
        if (it == chunks_.end() || !it->second) {
            continue;
        }
        chunkVersions_[target] = ++nextChunkVersion_;
        ChunkNeighbors nb{};
        for (std::size_t i = 0U; i < 6U; ++i) {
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
        ChunkMeshData mesh = buildChunkMesh(*it->second, target, nb, colPtr, carvedVisualBlock_);
        outImmediateMeshes.push_back(CompletedChunkMesh{target, std::move(mesh)});
        dirtyMeshes_.erase(target);
    }
}

void ChunkWorld::loadSnowPads(const std::vector<SavedSnowPad>& pads) {
    for (const SavedSnowPad& sp : pads) {
        const u8 lvl = std::min<u8>(sp.level, Chunk::kMaxSnowLevel);
        if (lvl == 0U) continue;
        const ChunkCoord cc{
            floorDiv(sp.x, kChunkSize),
            floorDiv(sp.y, kChunkSize),
            floorDiv(sp.z, kChunkSize),
        };
        const i32 lx = sp.x - cc.x * kChunkSize;
        const i32 ly = sp.y - cc.y * kChunkSize;
        const i32 lz = sp.z - cc.z * kChunkSize;
        const u16 localIdx = static_cast<u16>((ly * kChunkSize + lz) * kChunkSize + lx);
        snowPadEdits_[cc][localIdx] = lvl;
        if (const auto it = chunks_.find(cc); it != chunks_.end() && it->second) {
            auto patched = std::make_shared<Chunk>(*it->second);
            if (isSolidBlock(patched->get(lx, ly, lz)) && patched->setSnowLevel(lx, ly, lz, lvl)) {
                chunks_[cc] = std::move(patched);
                chunkVersions_[cc] = ++nextChunkVersion_;
                dirtyMeshes_.insert(cc);
            }
        }
    }
}

std::vector<SavedSnowPad> ChunkWorld::exportSnowPads() const {
    std::vector<SavedSnowPad> out;
    std::size_t total = 0U;
    for (const auto& [cc, map] : snowPadEdits_) {
        total += map.size();
    }
    out.reserve(total);
    for (const auto& [cc, map] : snowPadEdits_) {
        const i32 bx = cc.x * kChunkSize;
        const i32 by = cc.y * kChunkSize;
        const i32 bz = cc.z * kChunkSize;
        for (const auto& [localIdx, lvl] : map) {
            if (lvl == 0U) continue;
            const i32 ly = static_cast<i32>(localIdx / static_cast<u16>(kChunkSize * kChunkSize));
            const i32 rem = static_cast<i32>(localIdx % static_cast<u16>(kChunkSize * kChunkSize));
            const i32 lz = rem / kChunkSize;
            const i32 lx = rem % kChunkSize;
            out.push_back(SavedSnowPad{bx + lx, by + ly, bz + lz, lvl});
        }
    }
    return out;
}

void ChunkWorld::loadBlockEdits(const std::vector<SavedBlockEdit>& edits) {
    for (const SavedBlockEdit& e : edits) {
        const ChunkCoord cc{
            floorDiv(e.x, kChunkSize),
            floorDiv(e.y, kChunkSize),
            floorDiv(e.z, kChunkSize),
        };
        const i32 lx = e.x - cc.x * kChunkSize;
        const i32 ly = e.y - cc.y * kChunkSize;
        const i32 lz = e.z - cc.z * kChunkSize;
        const u16 localIdx = static_cast<u16>((ly * kChunkSize + lz) * kChunkSize + lx);
        blockEdits_[cc][localIdx] = e.block;
        const ColumnCoord editCol{cc.x, cc.z};
        if (const auto rngIt = editedColCyRange_.find(editCol); rngIt != editedColCyRange_.end()) {
            rngIt->second.first = std::min(rngIt->second.first, cc.y);
            rngIt->second.second = std::max(rngIt->second.second, cc.y);
        } else {
            editedColCyRange_.emplace(editCol, std::pair<i32, i32>{cc.y, cc.y});
        }
        emptyAirChunks_.erase(cc);
        if (const auto it = chunks_.find(cc); it != chunks_.end() && it->second) {
            auto patched = std::make_shared<Chunk>(*it->second);
            patched->set(lx, ly, lz, e.block);
            patched->recomputeSolidCount();
            if (patched->isAllAir()) {
                chunks_.erase(cc);
                chunkVersions_.erase(cc);
                emptyAirChunks_.insert(cc);
            } else {
                chunks_[cc] = std::move(patched);
                chunkVersions_[cc] = ++nextChunkVersion_;
                dirtyMeshes_.insert(cc);
            }
        }
    }
}

std::vector<SavedBlockEdit> ChunkWorld::exportBlockEdits() const {
    std::vector<SavedBlockEdit> out;
    std::size_t total = 0U;
    for (const auto& [cc, map] : blockEdits_) {
        total += map.size();
    }
    out.reserve(total);
    for (const auto& [cc, map] : blockEdits_) {
        const i32 bx = cc.x * kChunkSize;
        const i32 by = cc.y * kChunkSize;
        const i32 bz = cc.z * kChunkSize;
        for (const auto& [localIdx, bid] : map) {
            const i32 ly = static_cast<i32>(localIdx / static_cast<u16>(kChunkSize * kChunkSize));
            const i32 rem = static_cast<i32>(localIdx % static_cast<u16>(kChunkSize * kChunkSize));
            const i32 lz = rem / kChunkSize;
            const i32 lx = rem % kChunkSize;
            out.push_back(SavedBlockEdit{bx + lx, by + ly, bz + lz, bid});
        }
    }
    return out;
}

void ChunkWorld::setCarvedVisualBlock(
    std::optional<glm::ivec3> worldPos,
    std::vector<CompletedChunkMesh>& outImmediateMeshes) {
    if (carvedVisualBlock_ == worldPos) {
        return;
    }
    const std::optional<glm::ivec3> prevPos = carvedVisualBlock_;
    carvedVisualBlock_ = worldPos;

    std::unordered_set<ChunkCoord, ChunkCoordHash> toRebuild;
    auto markAffected = [&](const glm::ivec3& p) {
        const ChunkCoord cc{
            floorDiv(p.x, kChunkSize),
            floorDiv(p.y, kChunkSize),
            floorDiv(p.z, kChunkSize),
        };
        const i32 lx = p.x - cc.x * kChunkSize;
        const i32 ly = p.y - cc.y * kChunkSize;
        const i32 lz = p.z - cc.z * kChunkSize;
        toRebuild.insert(cc);
        if (lx == 0)              toRebuild.insert(ChunkCoord{cc.x - 1, cc.y, cc.z});
        if (lx == kChunkSize - 1) toRebuild.insert(ChunkCoord{cc.x + 1, cc.y, cc.z});
        if (ly == 0)              toRebuild.insert(ChunkCoord{cc.x, cc.y - 1, cc.z});
        if (ly == kChunkSize - 1) toRebuild.insert(ChunkCoord{cc.x, cc.y + 1, cc.z});
        if (lz == 0)              toRebuild.insert(ChunkCoord{cc.x, cc.y, cc.z - 1});
        if (lz == kChunkSize - 1) toRebuild.insert(ChunkCoord{cc.x, cc.y, cc.z + 1});
    };

    if (prevPos.has_value()) {
        markAffected(*prevPos);
    }
    if (carvedVisualBlock_.has_value()) {
        markAffected(*carvedVisualBlock_);
    }

    for (const ChunkCoord target : toRebuild) {
        const auto it = chunks_.find(target);
        if (it == chunks_.end() || !it->second) {
            continue;
        }
        chunkVersions_[target] = ++nextChunkVersion_;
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
        ChunkMeshData mesh = buildChunkMesh(*it->second, target, nb, colPtr, carvedVisualBlock_);
        outImmediateMeshes.push_back(CompletedChunkMesh{target, std::move(mesh)});
        dirtyMeshes_.erase(target);
    }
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

    auto intersectBox = [&](
        const glm::vec3& bMin,
        const glm::vec3& bMax,
        f32& outTNear,
        f32& outTFar,
        glm::ivec3& outNormal) noexcept -> bool {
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

        if (!slabAxis(origin.x, d.x, bMin.x, bMax.x, 0)) return false;
        if (!slabAxis(origin.y, d.y, bMin.y, bMax.y, 1)) return false;
        if (!slabAxis(origin.z, d.z, bMin.z, bMax.z, 2)) return false;
        if (tNear < 0.0f || tNear > maxDistance) return false;
        outTNear = tNear;
        outTFar = tFar;
        outNormal = hitNormal;
        return true;
    };

    auto testShapeAabb = [&](i32 bx, i32 by, i32 bz, BlockId id) noexcept -> std::optional<BlockHit> {
        const glm::vec3 voxelBase{static_cast<f32>(bx), static_cast<f32>(by), static_cast<f32>(bz)};

        // 1) Sub-box shapes: Roof (4-tier voxel stepped + auto hip/valley), Wall, Pillar, Stair, Full, Slab, VertSlab
        BlockBoxList boxes{};
        if (isRoof(id)) {
            const CornerKind ck = resolveDirectionalCorner(
                id,
                getBlock(bx, by, bz - 1),
                getBlock(bx, by, bz + 1),
                getBlock(bx - 1, by, bz),
                getBlock(bx + 1, by, bz));
            boxes = resolveRoofCollisionBoxes(id, ck);
        } else if (isWall(id)) {
            boxes = resolveWallBoxes(
                id,
                getBlock(bx, by, bz - 1),
                getBlock(bx, by, bz + 1),
                getBlock(bx - 1, by, bz),
                getBlock(bx + 1, by, bz));
        } else if (isPillar(id)) {
            boxes = resolvePillarBoxes(
                id,
                getBlock(bx, by, bz - 1),
                getBlock(bx, by, bz + 1),
                getBlock(bx - 1, by, bz),
                getBlock(bx + 1, by, bz));
        } else if (isStair(id)) {
            const CornerKind ck = resolveDirectionalCorner(
                id,
                getBlock(bx, by, bz - 1),
                getBlock(bx, by, bz + 1),
                getBlock(bx - 1, by, bz),
                getBlock(bx + 1, by, bz));
            boxes = resolveStairCollisionBoxes(id, ck);
        } else {
            boxes.push(blockLocalBounds(id));
        }

        f32 bestT = maxDistance + 1.0f;
        glm::ivec3 bestNormal{0, 1, 0};
        glm::vec3 unionMin{1e9f};
        glm::vec3 unionMax{-1e9f};
        for (u8 i = 0U; i < boxes.count; ++i) {
            const BlockLocalBounds& bb = boxes.boxes[i];
            const glm::vec3 sbMin = voxelBase + glm::vec3{bb.minX, bb.minY, bb.minZ};
            const glm::vec3 sbMax = voxelBase + glm::vec3{bb.maxX, bb.maxY, bb.maxZ};
            unionMin = glm::min(unionMin, sbMin);
            unionMax = glm::max(unionMax, sbMax);
            f32 tN = 0.0f, tF = 0.0f;
            glm::ivec3 nrm{0, 1, 0};
            if (intersectBox(sbMin, sbMax, tN, tF, nrm) && tN < bestT) {
                bestT = tN;
                bestNormal = nrm;
            }
        }
        if (bestT > maxDistance) {
            return std::nullopt;
        }
        return BlockHit{
            glm::ivec3{bx, by, bz},
            bestNormal,
            id,
            unionMin,
            unionMax,
            bestT,
        };
    };

    std::optional<BlockHit> bestHit;
    f32 tCurrent = 0.0f;
    constexpr i32 kMaxSteps = 128;
    for (i32 step = 0; step < kMaxSteps && tCurrent <= maxDistance; ++step) {
        if (bestHit.has_value() && tCurrent > bestHit->distance + 1e-4f) {
            return bestHit;
        }
        const BlockId id = getBlock(vx, vy, vz);
        if (isSolidBlock(id)) {
            if (auto hit = testShapeAabb(vx, vy, vz, id); hit.has_value()) {
                if (!bestHit.has_value() || hit->distance < bestHit->distance) {
                    bestHit = hit;
                }
            }
        }
        // Half-Y-shifted blocks stored at (vx, vy + 1, vz) protrude -0.5m down into [vy + 0.5 .. vy + 1.0]
        const BlockId aboveId = getBlock(vx, vy + 1, vz);
        if (isHalfYShifted(aboveId)) {
            if (auto hit = testShapeAabb(vx, vy + 1, vz, aboveId); hit.has_value()) {
                if (!bestHit.has_value() || hit->distance < bestHit->distance) {
                    bestHit = hit;
                }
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
    return bestHit;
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
