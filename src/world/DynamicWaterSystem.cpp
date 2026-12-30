#include "world/DynamicWaterSystem.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace voxel {

namespace {

constexpr f32 kTickIntervalSec = 1.0f / 8.0f; // 8 Hz crisp cellular water tick
constexpr std::size_t kMaxUpdatesPerTick = 256U;
constexpr std::size_t kMaxDynamicCells = 8192U;
constexpr u16 kMaxCanalDist = 48U; // Up to 48-block long sea/river-fed canal that still drains when dammed!

constexpr std::array<glm::ivec3, 4> kHorizDirs{{
    { 1, 0,  0},
    {-1, 0,  0},
    { 0, 0,  1},
    { 0, 0, -1},
}};

constexpr std::array<glm::ivec3, 6> kAllDirs{{
    { 1,  0,  0},
    {-1,  0,  0},
    { 0,  0,  1},
    { 0,  0, -1},
    { 0,  1,  0},
    { 0, -1,  0},
}};

[[nodiscard]] inline bool isWaterPassable(BlockId id) noexcept {
    return !isSolidBlock(id);
}

[[nodiscard]] inline f32 levelSurfaceOffset(u8 level, bool falling) noexcept {
    if (falling || level >= 8U) {
        return 0.92f;
    }
    return std::clamp(static_cast<f32>(level) / 8.5f, 0.12f, 0.88f);
}

void pushQuad(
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

void DynamicWaterSystem::clear() noexcept {
    cells_.clear();
    activeQueue_.clear();
    queuedSet_.clear();
    tickAccumSec_ = 0.0f;
    dirty_ = true;
}

void DynamicWaterSystem::enqueue(const glm::ivec3& pos) {
    if (queuedSet_.insert(pos).second) {
        activeQueue_.push_back(pos);
    }
}

void DynamicWaterSystem::enqueueWithNeighbors(const glm::ivec3& pos) {
    enqueue(pos);
    for (const glm::ivec3& d : kAllDirs) {
        enqueue(pos + d);
    }
}

void DynamicWaterSystem::onBlockBroken(
    const glm::ivec3& pos,
    const SampleBlockFn& sampleBlock,
    const SampleMacroWaterFn& sampleMacroWater) {
    if (!isWaterPassable(sampleBlock(pos.x, pos.y, pos.z))) {
        return;
    }
    bool shouldWake = false;
    // Check if this broken block itself lies below macro water OR touches macro/dynamic water!
    const WaterForceSample selfWs = sampleMacroWater(static_cast<f32>(pos.x) + 0.5f, static_cast<f32>(pos.z) + 0.5f);
    if (selfWs.hasWater && static_cast<f32>(pos.y) <= selfWs.waterSurfaceY) {
        shouldWake = true;
    }
    for (const glm::ivec3& d : kAllDirs) {
        const glm::ivec3 np = pos + d;
        if (cells_.contains(np)) {
            shouldWake = true;
            break;
        }
        if (d.y >= 0 && isWaterPassable(sampleBlock(np.x, np.y, np.z))) {
            const WaterForceSample nws = sampleMacroWater(static_cast<f32>(np.x) + 0.5f, static_cast<f32>(np.z) + 0.5f);
            if (nws.hasWater && static_cast<f32>(np.y) <= nws.waterSurfaceY + 0.15f) {
                shouldWake = true;
                break;
            }
        }
    }
    if (shouldWake) {
        enqueueWithNeighbors(pos);
    }
}

void DynamicWaterSystem::onBlockPlaced(const glm::ivec3& pos) {
    if (cells_.erase(pos) > 0U) {
        dirty_ = true;
    }
    // Wake neighbors so dammed downstream water drains cleanly!
    for (const glm::ivec3& d : kAllDirs) {
        if (cells_.contains(pos + d)) {
            enqueue(pos + d);
        }
    }
}

u8 DynamicWaterSystem::levelAt(const glm::ivec3& pos) const noexcept {
    const auto it = cells_.find(pos);
    return (it != cells_.end()) ? it->second.level : 0U;
}

DynamicWaterSystem::DynamicWaterSample DynamicWaterSystem::sampleWaterAt(const glm::vec3& pos) const noexcept {
    DynamicWaterSample out{};
    const glm::ivec3 bp{
        static_cast<i32>(std::floor(pos.x)),
        static_cast<i32>(std::floor(pos.y)),
        static_cast<i32>(std::floor(pos.z)),
    };
    const auto it = cells_.find(bp);
    if (it == cells_.end()) {
        return out;
    }
    const Cell& c = it->second;
    const bool hasAbove = cells_.contains(bp + glm::ivec3{0, 1, 0});
    const f32 surfY = hasAbove
        ? (static_cast<f32>(bp.y) + 1.0f)
        : (static_cast<f32>(bp.y) + levelSurfaceOffset(c.level, c.falling));
    if (pos.y <= surfY) {
        out.hasWater = true;
        out.surfaceY = surfY;
        out.depth = std::max(0.15f, surfY - pos.y);
        out.level = c.level;
    }
    return out;
}

void DynamicWaterSystem::step(
    f32 dt,
    const SampleBlockFn& sampleBlock,
    const SampleMacroWaterFn& sampleMacroWater,
    i32 seaLevelY) {
    if (activeQueue_.empty() || dt <= 0.0f) {
        return;
    }
    tickAccumSec_ += std::min(dt, 0.12f);
    if (tickAccumSec_ < kTickIntervalSec) {
        return;
    }
    tickAccumSec_ = std::fmod(tickAccumSec_, kTickIntervalSec);

    std::size_t processed = 0U;
    while (!activeQueue_.empty() && processed < kMaxUpdatesPerTick) {
        const glm::ivec3 pos = activeQueue_.front();
        activeQueue_.pop_front();
        queuedSet_.erase(pos);
        ++processed;

        if (!isWaterPassable(sampleBlock(pos.x, pos.y, pos.z))) {
            if (cells_.erase(pos) > 0U) {
                dirty_ = true;
                enqueueWithNeighbors(pos);
            }
            continue;
        }

        // Never duplicate cells that are already submerged inside Macro Ocean/River/Lake water!
        const WaterForceSample selfWs = sampleMacroWater(static_cast<f32>(pos.x) + 0.5f, static_cast<f32>(pos.z) + 0.5f);
        if (selfWs.hasWater && static_cast<f32>(pos.y) <= selfWs.waterSurfaceY - 0.05f) {
            if (cells_.erase(pos) > 0U) {
                dirty_ = true;
            }
            continue;
        }

        const auto prevIt = cells_.find(pos);
        const u8 prevLevel = (prevIt != cells_.end()) ? prevIt->second.level : 0U;
        const u16 prevCanalDist = (prevIt != cells_.end()) ? prevIt->second.canalDist : 65535U;
        const bool prevFalling = (prevIt != cells_.end()) ? prevIt->second.falling : false;

        u8 nextLevel = 0U;
        u16 nextCanalDist = 65535U;
        bool nextFalling = false;
        f32 refSurfY = static_cast<f32>(pos.y) + 0.92f;

        // 1. Check direct Macro Water feed (Ocean / River / Lake adjacent at or above `pos.y`)
        bool directMacroFeed = false;
        for (const glm::ivec3& d : kHorizDirs) {
            const glm::ivec3 np = pos + d;
            if (!isWaterPassable(sampleBlock(np.x, np.y, np.z))) {
                continue;
            }
            // Only treat a neighbor as a Macro Water feeder if it's NOT itself a dynamic-only cell
            if (cells_.contains(np)) {
                continue;
            }
            const WaterForceSample nws = sampleMacroWater(static_cast<f32>(np.x) + 0.5f, static_cast<f32>(np.z) + 0.5f);
            if (nws.hasWater && static_cast<f32>(pos.y) <= nws.waterSurfaceY - 0.05f) {
                directMacroFeed = true;
                nextLevel = 8U;
                nextCanalDist = 0U;
                refSurfY = nws.waterSurfaceY;
                break;
            }
        }
        // Also check Macro Water directly above `pos`
        if (!directMacroFeed) {
            const glm::ivec3 upPos = pos + glm::ivec3{0, 1, 0};
            if (isWaterPassable(sampleBlock(upPos.x, upPos.y, upPos.z)) && !cells_.contains(upPos)) {
                const WaterForceSample uws = sampleMacroWater(static_cast<f32>(upPos.x) + 0.5f, static_cast<f32>(upPos.z) + 0.5f);
                if (uws.hasWater && static_cast<f32>(upPos.y) <= uws.waterSurfaceY) {
                    directMacroFeed = true;
                    nextLevel = 8U;
                    nextCanalDist = 0U;
                    nextFalling = true;
                    refSurfY = uws.waterSurfaceY;
                }
            }
        }

        // 2. Check Dynamic Water directly above (3D Waterfall!)
        if (!directMacroFeed) {
            if (const auto upIt = cells_.find(pos + glm::ivec3{0, 1, 0}); upIt != cells_.end() && upIt->second.level > 0U) {
                nextLevel = 8U;
                nextFalling = true;
                refSurfY = upIt->second.macroSurfY;
                if (upIt->second.canalDist < kMaxCanalDist) {
                    nextCanalDist = static_cast<u16>(upIt->second.canalDist + 1U);
                }
            }
        }

        // 3. Check 4 Horizontal Dynamic Water neighbors (Canal propagation + 7-block slope spread!)
        if (!directMacroFeed) {
            for (const glm::ivec3& d : kHorizDirs) {
                const glm::ivec3 np = pos + d;
                const auto nit = cells_.find(np);
                if (nit == cells_.end() || nit->second.level == 0U) {
                    continue;
                }
                const Cell& nc = nit->second;
                // Sea/River-level canal mode: only follow neighbors strictly closer to the ocean feeder
                // (prevents Bellman-Ford count-to-infinity so dammed canals drain immediately!)
                const bool closerToSource = (prevLevel == 0U) || (nc.canalDist < prevCanalDist);
                const bool canalEligible =
                    closerToSource &&
                    (nc.canalDist < kMaxCanalDist) &&
                    (static_cast<f32>(pos.y) <= std::max(static_cast<f32>(seaLevelY) + 0.35f, nc.macroSurfY - 0.05f));
                if (canalEligible) {
                    const u16 candDist = static_cast<u16>(nc.canalDist + 1U);
                    if (candDist < nextCanalDist) {
                        nextCanalDist = candDist;
                        nextLevel = 8U;
                        refSurfY = nc.macroSurfY;
                    }
                } else if (nc.level > 1U) {
                    // Normal slope spread: decays by 1 per block (7 blocks per vertical step!)
                    const u8 candLevel = static_cast<u8>(nc.level - 1U);
                    if (candLevel > nextLevel) {
                        nextLevel = candLevel;
                        refSurfY = nc.macroSurfY;
                    }
                }
            }
        }

        // 4. Smooth draining when dammed (decay by 1 per tick instead of instant pop!)
        if (nextLevel < prevLevel && prevLevel > 0U) {
            nextLevel = static_cast<u8>(prevLevel - 1U);
            nextCanalDist = 65535U;
        }

        // 5. Commit state change & wake neighbors
        if (nextLevel == 0U) {
            if (prevLevel != 0U) {
                cells_.erase(pos);
                dirty_ = true;
                enqueueWithNeighbors(pos);
            }
        } else {
            const bool changed = (nextLevel != prevLevel) || (nextCanalDist != prevCanalDist) || (nextFalling != prevFalling);
            if (prevLevel == 0U && cells_.size() >= kMaxDynamicCells) {
                continue; // Respect memory/vertex cap
            }
            if (changed) {
                cells_[pos] = Cell{nextLevel, nextCanalDist, nextFalling, refSurfY};
                dirty_ = true;
                // Always wake cell below for 3D waterfalls!
                const glm::ivec3 downPos = pos + glm::ivec3{0, -1, 0};
                if (isWaterPassable(sampleBlock(downPos.x, downPos.y, downPos.z))) {
                    enqueue(downPos);
                }
                // Spread horizontally if resting on solid ground OR already full water below
                const bool canSpreadHoriz =
                    !isWaterPassable(sampleBlock(downPos.x, downPos.y, downPos.z)) ||
                    (levelAt(downPos) >= 8U) ||
                    (nextCanalDist < kMaxCanalDist);
                if (canSpreadHoriz) {
                    for (const glm::ivec3& d : kHorizDirs) {
                        enqueue(pos + d);
                    }
                }
                // If still draining, keep self active until settled!
                if (nextLevel < prevLevel) {
                    enqueue(pos);
                }
            }
        }
    }
}

WaterMeshData DynamicWaterSystem::buildMesh(const SampleBlockFn& sampleBlock) const {
    WaterMeshData mesh{};
    if (cells_.empty()) {
        return mesh;
    }

    mesh.vertices.reserve(cells_.size() * 8U);
    mesh.indices.reserve(cells_.size() * 12U);

    f32 minX = std::numeric_limits<f32>::max();
    f32 minY = std::numeric_limits<f32>::max();
    f32 minZ = std::numeric_limits<f32>::max();
    f32 maxX = std::numeric_limits<f32>::lowest();
    f32 maxY = std::numeric_limits<f32>::lowest();
    f32 maxZ = std::numeric_limits<f32>::lowest();

    const glm::vec3 canalTint{0.11f, 0.21f, 0.20f};

    for (const auto& [bp, cell] : cells_) {
        const f32 x0 = static_cast<f32>(bp.x);
        const f32 y0 = static_cast<f32>(bp.y);
        const f32 z0 = static_cast<f32>(bp.z);
        const f32 x1 = x0 + 1.0f;
        const f32 z1 = z0 + 1.0f;

        const bool hasAbove = cells_.contains(bp + glm::ivec3{0, 1, 0});
        const f32 topY = hasAbove ? (y0 + 1.0f) : (y0 + levelSurfaceOffset(cell.level, cell.falling));

        minX = std::min(minX, x0);
        minY = std::min(minY, y0);
        minZ = std::min(minZ, z0);
        maxX = std::max(maxX, x1);
        maxY = std::max(maxY, topY);
        maxZ = std::max(maxZ, z1);

        // Estimate local flow direction from neighbor level gradient for animated water ripples
        glm::vec2 flow{0.0f};
        for (const glm::ivec3& d : kHorizDirs) {
            const u8 nl = levelAt(bp + d);
            const f32 diff = static_cast<f32>(cell.level) - static_cast<f32>(nl);
            flow.x += static_cast<f32>(d.x) * diff;
            flow.y += static_cast<f32>(d.z) * diff;
        }
        const f32 fLen = glm::length(flow);
        if (fLen > 0.1f) {
            flow = (flow / fLen) * 2.2f;
        } else {
            flow = glm::vec2{0.4f, 0.2f};
        }

        const f32 depth = std::max(0.35f, topY - y0);
        const f32 foam = cell.falling ? 0.72f : ((cell.level <= 3U) ? 0.32f : 0.12f);

        // Top water surface quad (only if not covered by water directly above)
        if (!hasAbove) {
            const glm::vec3 n{0.0f, 1.0f, 0.0f};
            pushQuad(
                mesh,
                WaterVertex{{x0, topY, z1}, n, flow, depth, foam, canalTint, glm::vec4{0.0f}},
                WaterVertex{{x1, topY, z1}, n, flow, depth, foam, canalTint, glm::vec4{0.0f}},
                WaterVertex{{x1, topY, z0}, n, flow, depth, foam, canalTint, glm::vec4{0.0f}},
                WaterVertex{{x0, topY, z0}, n, flow, depth, foam, canalTint, glm::vec4{0.0f}});
        }

        // Exposed vertical side curtains (for 3D waterfalls & stepped canal drops!)
        auto emitSide = [&](const glm::ivec3& dir,
                            const glm::vec3& bA,
                            const glm::vec3& bB,
                            const glm::vec3& tB,
                            const glm::vec3& tA,
                            const glm::vec3& n) {
            const glm::ivec3 np = bp + dir;
            if (!isWaterPassable(sampleBlock(np.x, np.y, np.z))) {
                return; // Hidden against solid wall
            }
            const u8 nl = levelAt(np);
            if (nl >= cell.level && !cell.falling) {
                return;
            }
            const f32 sideFoam = cell.falling ? 0.90f : 0.55f;
            const glm::vec2 fallFlow{0.0f, 5.5f};
            pushQuad(
                mesh,
                WaterVertex{bA, n, fallFlow, depth, sideFoam, canalTint, glm::vec4{0.0f}},
                WaterVertex{bB, n, fallFlow, depth, sideFoam, canalTint, glm::vec4{0.0f}},
                WaterVertex{tB, n, fallFlow, depth, sideFoam, canalTint, glm::vec4{0.0f}},
                WaterVertex{tA, n, fallFlow, depth, sideFoam, canalTint, glm::vec4{0.0f}});
        };

        emitSide({ 0, 0,  1}, {x0, y0, z1}, {x1, y0, z1}, {x1, topY, z1}, {x0, topY, z1}, { 0.0f, 0.0f,  1.0f});
        emitSide({ 0, 0, -1}, {x1, y0, z0}, {x0, y0, z0}, {x0, topY, z0}, {x1, topY, z0}, { 0.0f, 0.0f, -1.0f});
        emitSide({ 1, 0,  0}, {x1, y0, z1}, {x1, y0, z0}, {x1, topY, z0}, {x1, topY, z1}, { 1.0f, 0.0f,  0.0f});
        emitSide({-1, 0,  0}, {x0, y0, z0}, {x0, y0, z1}, {x0, topY, z1}, {x0, topY, z0}, {-1.0f, 0.0f,  0.0f});
    }

    if (!mesh.empty()) {
        mesh.boundsMin = glm::vec3{minX, minY, minZ};
        mesh.boundsMax = glm::vec3{maxX, maxY, maxZ};
    }
    return mesh;
}

} // namespace voxel
