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
constexpr std::size_t kMaxDynamicCells = 4096U;
constexpr u16 kMaxCanalDist = 24U; // Up to 24-block sea-level canal that still drains cleanly when dammed!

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
    // If the broken block was INSIDE existing Macro Water (e.g. removing a block placed in a river/lake),
    // only wake already-active adjacent dynamic cells — never leak outward past the natural shoreline!
    const WaterForceSample selfWs = sampleMacroWater(static_cast<f32>(pos.x) + 0.5f, static_cast<f32>(pos.z) + 0.5f);
    if (selfWs.hasWater && static_cast<f32>(pos.y) <= selfWs.waterSurfaceY - 0.05f) {
        for (const glm::ivec3& d : kAllDirs) {
            if (cells_.contains(pos + d)) {
                enqueue(pos + d);
            }
        }
        return;
    }

    bool shouldWake = false;
    for (const glm::ivec3& d : kAllDirs) {
        const glm::ivec3 np = pos + d;
        if (cells_.contains(np)) {
            shouldWake = true;
            break;
        }
        if (d.y >= 0 && isWaterPassable(sampleBlock(np.x, np.y, np.z))) {
            const WaterForceSample nws = sampleMacroWater(static_cast<f32>(np.x) + 0.5f, static_cast<f32>(np.z) + 0.5f);
            if (nws.hasWater && static_cast<f32>(np.y) <= nws.waterSurfaceY - 0.05f) {
                shouldWake = true;
                break;
            }
        }
    }
    if (shouldWake) {
        enqueue(pos);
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
        //    Only sea-level oceans/lowland lakes grant long flat canal pressure (`canalDist = 0`);
        //    highland perched lakes & mountain rivers spill out naturally with 7-block slope decay!
        bool directMacroFeed = false;
        for (const glm::ivec3& d : kHorizDirs) {
            const glm::ivec3 np = pos + d;
            if (!isWaterPassable(sampleBlock(np.x, np.y, np.z))) {
                continue;
            }
            if (cells_.contains(np)) {
                continue;
            }
            const WaterForceSample nws = sampleMacroWater(static_cast<f32>(np.x) + 0.5f, static_cast<f32>(np.z) + 0.5f);
            if (nws.hasWater && static_cast<f32>(pos.y) <= nws.waterSurfaceY - 0.05f) {
                directMacroFeed = true;
                nextLevel = 8U;
                const bool isSeaLevelFeed = (nws.waterSurfaceY <= static_cast<f32>(seaLevelY) + 1.5f);
                nextCanalDist = isSeaLevelFeed ? 0U : 65535U;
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
                    nextCanalDist = 65535U;
                    nextFalling = true;
                    refSurfY = uws.waterSurfaceY;
                }
            }
        }

        // 2. Check Dynamic Water directly above (3D Waterfall!)
        //    Falling waterfall columns NEVER carry flat canal pressure across cliffs/mid-air!
        if (!directMacroFeed) {
            if (const auto upIt = cells_.find(pos + glm::ivec3{0, 1, 0}); upIt != cells_.end() && upIt->second.level > 0U) {
                nextLevel = 8U;
                nextFalling = true;
                nextCanalDist = 65535U;
                refSurfY = upIt->second.macroSurfY;
            }
        }

        // 3. Check 4 Horizontal Dynamic Water neighbors (Sea-level canal propagation + 7-block slope spread!)
        //    A neighbor only spreads horizontally into `pos` if THAT neighbor is supported below
        //    (solid floor or non-falling full water) — water in mid-air falls straight down!
        if (!directMacroFeed) {
            for (const glm::ivec3& d : kHorizDirs) {
                const glm::ivec3 np = pos + d;
                const auto nit = cells_.find(np);
                if (nit == cells_.end() || nit->second.level == 0U) {
                    continue;
                }
                const Cell& nc = nit->second;
                const glm::ivec3 nDown = np + glm::ivec3{0, -1, 0};
                const bool nSolidBelow = !isWaterPassable(sampleBlock(nDown.x, nDown.y, nDown.z));
                const auto nDownIt = cells_.find(nDown);
                const bool nFullWaterBelow = (nDownIt != cells_.end() && nDownIt->second.level >= 8U && !nDownIt->second.falling);
                if (!nSolidBelow && !nFullWaterBelow) {
                    continue; // Neighbor is falling in mid-air: never fan out horizontally!
                }

                // Sea-level canal mode: only follow non-falling neighbors strictly closer to the ocean feeder
                const bool closerToSource = (prevLevel == 0U) || (nc.canalDist < prevCanalDist);
                const bool canalEligible =
                    closerToSource &&
                    !nc.falling &&
                    (nc.canalDist < kMaxCanalDist) &&
                    (static_cast<f32>(pos.y) <= static_cast<f32>(seaLevelY) + 0.35f);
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
                const bool downPassable = isWaterPassable(sampleBlock(downPos.x, downPos.y, downPos.z));
                if (downPassable) {
                    enqueue(downPos);
                }
                // Spread horizontally ONLY when resting on solid ground OR non-falling full water below!
                const auto downIt = cells_.find(downPos);
                const bool fullStaticBelow = (downIt != cells_.end() && downIt->second.level >= 8U && !downIt->second.falling);
                if (!downPassable || fullStaticBelow) {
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

        const auto cellTopY = [&](const glm::ivec3& p, const Cell& c) noexcept -> f32 {
            const bool abv = cells_.contains(p + glm::ivec3{0, 1, 0});
            return static_cast<f32>(p.y) + (abv ? 1.0f : levelSurfaceOffset(c.level, c.falling));
        };

        // Smooth corner-averaged top surface heights so adjacent dynamic water cells join seamlessly!
        auto cornerTopY = [&](i32 vx, i32 vz) noexcept -> f32 {
            f32 sum = 0.0f;
            i32 cnt = 0;
            for (i32 dz = -1; dz <= 0; ++dz) {
                for (i32 dx = -1; dx <= 0; ++dx) {
                    const glm::ivec3 np{vx + dx, bp.y, vz + dz};
                    if (const auto nit = cells_.find(np); nit != cells_.end()) {
                        sum += cellTopY(np, nit->second);
                        ++cnt;
                    }
                }
            }
            return (cnt > 0) ? (sum / static_cast<f32>(cnt)) : topY;
        };

        const f32 depth = std::max(0.35f, topY - y0);
        const f32 foam = cell.falling ? 0.58f : ((cell.level <= 3U) ? 0.24f : 0.08f);

        // Top water surface quad (only if not covered by water directly above)
        if (!hasAbove) {
            const f32 h00 = cornerTopY(bp.x,     bp.z);
            const f32 h10 = cornerTopY(bp.x + 1, bp.z);
            const f32 h11 = cornerTopY(bp.x + 1, bp.z + 1);
            const f32 h01 = cornerTopY(bp.x,     bp.z + 1);
            const glm::vec3 p01{x0, h01, z1};
            const glm::vec3 p11{x1, h11, z1};
            const glm::vec3 p10{x1, h10, z0};
            const glm::vec3 p00{x0, h00, z0};
            const glm::vec3 n = glm::normalize(glm::cross(p11 - p01, p00 - p01));
            pushQuad(
                mesh,
                WaterVertex{p01, n, flow, depth, foam, canalTint, glm::vec4{0.0f}},
                WaterVertex{p11, n, flow, depth, foam, canalTint, glm::vec4{0.0f}},
                WaterVertex{p10, n, flow, depth, foam, canalTint, glm::vec4{0.0f}},
                WaterVertex{p00, n, flow, depth, foam, canalTint, glm::vec4{0.0f}});
        }

        // Exposed outer vertical side curtains ONLY (strictly cull interior faces between adjacent water cells!)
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
            f32 bottomY = y0;
            if (const auto nit = cells_.find(np); nit != cells_.end()) {
                const f32 nTopY = cellTopY(np, nit->second);
                if (nTopY >= topY - 0.02f) {
                    return; // Interior face fully covered by neighboring water -> NEVER draw waffle walls!
                }
                bottomY = std::max(y0, nTopY);
            }
            const f32 sideFoam = cell.falling ? 0.72f : 0.35f;
            const glm::vec2 fallFlow{0.0f, 4.5f};
            pushQuad(
                mesh,
                WaterVertex{{bA.x, bottomY, bA.z}, n, fallFlow, depth, sideFoam, canalTint, glm::vec4{0.0f}},
                WaterVertex{{bB.x, bottomY, bB.z}, n, fallFlow, depth, sideFoam, canalTint, glm::vec4{0.0f}},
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
