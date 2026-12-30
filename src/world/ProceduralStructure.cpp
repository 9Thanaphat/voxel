#include "world/ProceduralStructure.hpp"

#include <algorithm>
#include <cmath>

namespace voxel {

namespace {

[[nodiscard]] u64 splitMix64(u64 x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31U);
}

[[nodiscard]] BlockId pickStoneTone(
    const StructureBuildContext& ctx,
    i32 x,
    i32 y,
    i32 z,
    bool preferDarkBase) noexcept {
    const auto& pal = ctx.rules.palette;
    const f32 r = ctx.seed.float01(x, y, z, 101U);
    if (preferDarkBase) {
        // Piers & ground foundation footings: heavy dark foundation stone + base stone brick
        if (r < 0.72f) return pal.stoneDark;
        return pal.stoneMid;
    }
    // Above-ground walls & bastions: crisp StoneBrick with subtle CrackedStoneBrick weathering
    if (r < 0.85f) return pal.stoneMid;
    return pal.stoneCracked;
}

/// Helper computing the 4 clamped corner bastion footprints for a MedievalCastle zone.
struct CastleLayout {
    i32 x0 = 0;
    i32 x1 = 0;
    i32 z0 = 0;
    i32 z1 = 0;
    i32 baseY = 1;
    i32 towerSz = 4;
    i32 wallH = 5;
    i32 towerH = 8;
    bool valid = false;

    [[nodiscard]] bool inCornerTower(i32 x, i32 z) const noexcept {
        const bool inLeft = (x >= x0 && x < x0 + towerSz);
        const bool inRight = (x > x1 - towerSz && x <= x1);
        const bool inFront = (z >= z0 && z < z0 + towerSz);
        const bool inBack = (z > z1 - towerSz && z <= z1);
        return (inLeft || inRight) && (inFront || inBack);
    }

    [[nodiscard]] bool onTowerPerimeter(i32 x, i32 z) const noexcept {
        if (!inCornerTower(x, z)) {
            return false;
        }
        const i32 lx = (x < x0 + towerSz) ? (x - x0) : (x - (x1 - towerSz + 1));
        const i32 lz = (z < z0 + towerSz) ? (z - z0) : (z - (z1 - towerSz + 1));
        return lx == 0 || lx == towerSz - 1 || lz == 0 || lz == towerSz - 1;
    }

    [[nodiscard]] bool onCurtainWall(i32 x, i32 z) const noexcept {
        if (inCornerTower(x, z)) {
            return false;
        }
        const bool onX = (x == x0 + 1 || x == x1 - 1) && (z >= z0 + 1 && z <= z1 - 1);
        const bool onZ = (z == z0 + 1 || z == z1 - 1) && (x >= x0 + 1 && x <= x1 - 1);
        return onX || onZ;
    }

    [[nodiscard]] bool onCurtainWalkway(i32 x, i32 z) const noexcept {
        if (inCornerTower(x, z)) {
            return false;
        }
        const bool innerX = (x == x0 + 2 || x == x1 - 2) && (z >= z0 + 2 && z <= z1 - 2);
        const bool innerZ = (z == z0 + 2 || z == z1 - 2) && (x >= x0 + 2 && x <= x1 - 2);
        return innerX || innerZ;
    }
};

[[nodiscard]] CastleLayout computeCastleLayout(const StructureBuildContext& ctx) noexcept {
    CastleLayout lay{};
    const glm::ivec3 mn = ctx.stroke.minCorner();
    const glm::ivec3 mx = ctx.stroke.maxCorner();
    lay.x0 = mn.x;
    lay.x1 = mx.x;
    lay.z0 = mn.z;
    lay.z1 = mx.z;
    lay.baseY = mn.y;

    const i32 spanX = lay.x1 - lay.x0 + 1;
    const i32 spanZ = lay.z1 - lay.z0 + 1;
    if (spanX < 6 || spanZ < 6) {
        lay.valid = false;
        return lay;
    }

    lay.towerSz = std::clamp(ctx.rules.castle.towerSize, 3, std::min(spanX, spanZ) / 2);
    lay.wallH = std::max(3, ctx.rules.castle.wallHeight);
    lay.towerH = lay.wallH + std::max(2, ctx.rules.castle.towerExtraHeight);
    lay.valid = true;
    return lay;
}

/// Polyline / Polygon Uniform-Thickness Castle Layout (used when `stroke.waypoints.size() >= 2`).
struct PolyCastleLayout {
    struct Segment {
        glm::vec2 a{0.0f};
        glm::vec2 b{0.0f};
        f32 length = 0.0f;
    };

    std::vector<glm::ivec2> nodes;
    std::vector<Segment> segments;
    bool closedLoop = false;
    i32 baseY = 1;
    i32 minX = 0;
    i32 maxX = 0;
    i32 minZ = 0;
    i32 maxZ = 0;
    i32 towerHalf = 2;
    f32 wallHalf = 1.0f;
    i32 wallH = 5;
    i32 towerH = 8;
    bool valid = false;

    [[nodiscard]] f32 distToSegment(const glm::vec2& p, const Segment& s, f32* outT = nullptr) const noexcept {
        const glm::vec2 ab = s.b - s.a;
        const f32 lenSq = ab.x * ab.x + ab.y * ab.y;
        if (lenSq < 1e-5f) {
            if (outT) *outT = 0.0f;
            const glm::vec2 d = p - s.a;
            return std::sqrt(d.x * d.x + d.y * d.y);
        }
        const f32 t = std::clamp(((p.x - s.a.x) * ab.x + (p.y - s.a.y) * ab.y) / lenSq, 0.0f, 1.0f);
        if (outT) *outT = t;
        const glm::vec2 proj = s.a + ab * t;
        const glm::vec2 d = p - proj;
        return std::sqrt(d.x * d.x + d.y * d.y);
    }

    [[nodiscard]] bool inAnyTower(i32 x, i32 z) const noexcept {
        for (const glm::ivec2& n : nodes) {
            if (std::abs(x - n.x) <= towerHalf && std::abs(z - n.y) <= towerHalf) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool onAnyTowerPerimeter(i32 x, i32 z) const noexcept {
        bool inT = false;
        bool onEdge = false;
        for (const glm::ivec2& n : nodes) {
            const i32 dx = std::abs(x - n.x);
            const i32 dz = std::abs(z - n.y);
            if (dx <= towerHalf && dz <= towerHalf) {
                inT = true;
                if (dx == towerHalf || dz == towerHalf) {
                    onEdge = true;
                }
            }
        }
        if (!inT) {
            return false;
        }
        // Only perimeter if not strictly inside another overlapping tower
        for (const glm::ivec2& n : nodes) {
            if (std::abs(x - n.x) < towerHalf && std::abs(z - n.y) < towerHalf) {
                return false;
            }
        }
        return onEdge;
    }

    [[nodiscard]] bool isTowerCornerQuoin(i32 x, i32 z) const noexcept {
        for (const glm::ivec2& n : nodes) {
            if (std::abs(x - n.x) == towerHalf && std::abs(z - n.y) == towerHalf) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool onUniformWall(i32 x, i32 z) const noexcept {
        if (inAnyTower(x, z)) {
            return false;
        }
        const glm::vec2 p{static_cast<f32>(x) + 0.5f, static_cast<f32>(z) + 0.5f};
        for (const Segment& s : segments) {
            if (distToSegment(p, s) <= wallHalf) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool pointInPolygon(f32 px, f32 pz) const noexcept {
        if (!closedLoop || nodes.size() < 3U) {
            return false;
        }
        bool inside = false;
        const std::size_t n = nodes.size();
        for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
            const f32 xi = static_cast<f32>(nodes[i].x) + 0.5f;
            const f32 zi = static_cast<f32>(nodes[i].y) + 0.5f;
            const f32 xj = static_cast<f32>(nodes[j].x) + 0.5f;
            const f32 zj = static_cast<f32>(nodes[j].y) + 0.5f;
            const bool intersect = ((zi > pz) != (zj > pz)) &&
                                   (px < (xj - xi) * (pz - zi) / ((zj - zi) + 1e-7f) + xi);
            if (intersect) {
                inside = !inside;
            }
        }
        return inside;
    }
};

[[nodiscard]] PolyCastleLayout computePolyCastleLayout(const StructureBuildContext& ctx) {
    PolyCastleLayout lay{};
    if (ctx.stroke.waypoints.size() < 2U) {
        return lay;
    }
    lay.baseY = ctx.stroke.waypoints.front().y;
    lay.closedLoop = ctx.stroke.closedLoop && (ctx.stroke.waypoints.size() >= 3U);
    lay.towerHalf = std::clamp(ctx.rules.castle.towerSize / 2, 1, 3);
    lay.wallHalf = std::max(0.65f, static_cast<f32>(std::clamp(ctx.rules.castle.wallThickness, 1, 4)) * 0.5f + 0.15f);
    lay.wallH = std::max(3, ctx.rules.castle.wallHeight);
    lay.towerH = lay.wallH + std::max(2, ctx.rules.castle.towerExtraHeight);

    lay.minX = ctx.stroke.waypoints.front().x;
    lay.maxX = lay.minX;
    lay.minZ = ctx.stroke.waypoints.front().z;
    lay.maxZ = lay.minZ;
    lay.nodes.reserve(ctx.stroke.waypoints.size());
    for (const glm::ivec3& wp : ctx.stroke.waypoints) {
        lay.nodes.push_back(glm::ivec2{wp.x, wp.z});
        lay.minX = std::min(lay.minX, wp.x);
        lay.maxX = std::max(lay.maxX, wp.x);
        lay.minZ = std::min(lay.minZ, wp.z);
        lay.maxZ = std::max(lay.maxZ, wp.z);
    }
    const i32 pad = lay.towerHalf + static_cast<i32>(std::ceil(lay.wallHalf)) + 2;
    lay.minX -= pad;
    lay.maxX += pad;
    lay.minZ -= pad;
    lay.maxZ += pad;

    const std::size_t n = lay.nodes.size();
    for (std::size_t i = 0; i + 1 < n; ++i) {
        const glm::vec2 a{static_cast<f32>(lay.nodes[i].x) + 0.5f, static_cast<f32>(lay.nodes[i].y) + 0.5f};
        const glm::vec2 b{static_cast<f32>(lay.nodes[i + 1].x) + 0.5f, static_cast<f32>(lay.nodes[i + 1].y) + 0.5f};
        const glm::vec2 d = b - a;
        lay.segments.push_back(PolyCastleLayout::Segment{a, b, std::sqrt(d.x * d.x + d.y * d.y)});
    }
    if (lay.closedLoop) {
        const glm::vec2 a{static_cast<f32>(lay.nodes.back().x) + 0.5f, static_cast<f32>(lay.nodes.back().y) + 0.5f};
        const glm::vec2 b{static_cast<f32>(lay.nodes.front().x) + 0.5f, static_cast<f32>(lay.nodes.front().y) + 0.5f};
        const glm::vec2 d = b - a;
        lay.segments.push_back(PolyCastleLayout::Segment{a, b, std::sqrt(d.x * d.x + d.y * d.y)});
    }
    lay.valid = !lay.segments.empty();
    return lay;
}

// ============================================================================
// Shared Polygon / Rectangle Zone Footprint (used by Farmland & Village)
// ============================================================================
struct ZoneAreaLayout {
    std::vector<glm::ivec2> poly;
    bool usePoly = false;
    i32 minX = 0;
    i32 maxX = 0;
    i32 minZ = 0;
    i32 maxZ = 0;
    i32 baseY = 1;
    i32 centerX = 0;
    i32 centerZ = 0;
    bool valid = false;

    [[nodiscard]] bool contains(i32 x, i32 z) const noexcept {
        if (x < minX || x > maxX || z < minZ || z > maxZ) {
            return false;
        }
        if (!usePoly) {
            return true;
        }
        const f32 px = static_cast<f32>(x) + 0.5f;
        const f32 pz = static_cast<f32>(z) + 0.5f;
        bool inside = false;
        const std::size_t n = poly.size();
        for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
            const f32 xi = static_cast<f32>(poly[i].x) + 0.5f;
            const f32 zi = static_cast<f32>(poly[i].y) + 0.5f;
            const f32 xj = static_cast<f32>(poly[j].x) + 0.5f;
            const f32 zj = static_cast<f32>(poly[j].y) + 0.5f;
            const bool hit = ((zi > pz) != (zj > pz)) &&
                             (px < (xj - xi) * (pz - zi) / ((zj - zi) + 1e-7f) + xi);
            if (hit) {
                inside = !inside;
            }
        }
        return inside;
    }

    [[nodiscard]] bool onBorder(i32 x, i32 z) const noexcept {
        if (!contains(x, z)) {
            return false;
        }
        return !contains(x + 1, z) || !contains(x - 1, z) || !contains(x, z + 1) || !contains(x, z - 1);
    }

    [[nodiscard]] bool containsRect(i32 x0, i32 z0, i32 x1, i32 z1) const noexcept {
        for (i32 z = z0; z <= z1; ++z) {
            for (i32 x = x0; x <= x1; ++x) {
                if (!contains(x, z)) {
                    return false;
                }
            }
        }
        return true;
    }
};

[[nodiscard]] ZoneAreaLayout computeZoneArea(const StructureBuildContext& ctx, i32 minSpan = 5) {
    ZoneAreaLayout out{};
    if (ctx.stroke.waypoints.size() >= 3U) {
        out.usePoly = true;
        out.baseY = ctx.stroke.waypoints.front().y;
        out.minX = out.maxX = ctx.stroke.waypoints.front().x;
        out.minZ = out.maxZ = ctx.stroke.waypoints.front().z;
        out.poly.reserve(ctx.stroke.waypoints.size());
        for (const glm::ivec3& wp : ctx.stroke.waypoints) {
            out.poly.push_back(glm::ivec2{wp.x, wp.z});
            out.minX = std::min(out.minX, wp.x);
            out.maxX = std::max(out.maxX, wp.x);
            out.minZ = std::min(out.minZ, wp.z);
            out.maxZ = std::max(out.maxZ, wp.z);
        }
    } else if (ctx.stroke.waypoints.size() == 2U) {
        const glm::ivec3& a = ctx.stroke.waypoints[0];
        const glm::ivec3& b = ctx.stroke.waypoints[1];
        out.baseY = a.y;
        out.minX = std::min(a.x, b.x);
        out.maxX = std::max(a.x, b.x);
        out.minZ = std::min(a.z, b.z);
        out.maxZ = std::max(a.z, b.z);
    } else {
        const glm::ivec3 mn = ctx.stroke.minCorner();
        const glm::ivec3 mx = ctx.stroke.maxCorner();
        out.baseY = mn.y;
        out.minX = mn.x;
        out.maxX = mx.x;
        out.minZ = mn.z;
        out.maxZ = mx.z;
    }
    const i32 sx = out.maxX - out.minX + 1;
    const i32 sz = out.maxZ - out.minZ + 1;
    out.centerX = (out.minX + out.maxX) / 2;
    out.centerZ = (out.minZ + out.maxZ) / 2;
    out.valid = (sx >= minSpan && sz >= minSpan);
    return out;
}

// ============================================================================
// TOOL #2: FARMLAND (Terraced Rice Paddy, Irrigation Ditch, Fence & Tool Shed)
// ============================================================================
struct FarmlandShedRect {
    bool active = false;
    i32 x0 = 0, x1 = 0, z0 = 0, z1 = 0;
    [[nodiscard]] bool contains(i32 x, i32 z) const noexcept {
        return active && x >= x0 && x <= x1 && z >= z0 && z <= z1;
    }
};

[[nodiscard]] FarmlandShedRect planFarmlandShed(const ZoneAreaLayout& area, const FarmlandRuleSet& cfg) noexcept {
    FarmlandShedRect s{};
    if (!cfg.addToolShed) {
        return s;
    }
    if ((area.maxX - area.minX + 1) < 11 || (area.maxZ - area.minZ + 1) < 11) {
        return s;
    }
    // Try placing a 4x4 timber tool shed inside one interior corner of the field
    const std::array<glm::ivec2, 4> candidates{{
        {area.minX + 2, area.minZ + 2},
        {area.maxX - 5, area.minZ + 2},
        {area.minX + 2, area.maxZ - 5},
        {area.maxX - 5, area.maxZ - 5},
    }};
    for (const glm::ivec2& c : candidates) {
        if (area.containsRect(c.x, c.y, c.x + 3, c.y + 3)) {
            s.active = true;
            s.x0 = c.x; s.x1 = c.x + 3;
            s.z0 = c.y; s.z1 = c.y + 3;
            break;
        }
    }
    return s;
}

void runFarmlandPass1(StructureBuildContext& ctx) {
    const ZoneAreaLayout area = computeZoneArea(ctx, 5);
    if (!area.valid) return;
    const auto& cfg = ctx.rules.farmland;
    const auto& pal = ctx.rules.palette;

    for (i32 z = area.minZ; z <= area.maxZ; ++z) {
        for (i32 x = area.minX; x <= area.maxX; ++x) {
            if (!area.contains(x, z)) continue;
            const bool border = area.onBorder(x, z);
            const i32 maxDrop = border ? std::max(2, cfg.maxTerraceDrop) : std::min(6, cfg.maxTerraceDrop);
            for (i32 dy = 1; dy <= maxDrop; ++dy) {
                const i32 py = area.baseY - dy;
                const BlockId existing = ctx.queryTerrain ? ctx.queryTerrain(x, py, z) : BlockId::Air;
                if (isSolidBlock(existing)) break;
                const BlockId b = border ? pickStoneTone(ctx, x, py, z, dy >= 2) : pal.stoneDark;
                ctx.set(x, py, z, b, border ? StructureCellTag::PierSupport : StructureCellTag::Foundation);
            }
        }
    }
}

void runFarmlandPass2(StructureBuildContext& ctx) {
    const ZoneAreaLayout area = computeZoneArea(ctx, 5);
    if (!area.valid) return;
    const auto& cfg = ctx.rules.farmland;
    const auto& pal = ctx.rules.palette;
    const FarmlandShedRect shed = planFarmlandShed(area, cfg);
    const i32 furrowMod = std::max(3, cfg.furrowSpacing);

    for (i32 z = area.minZ; z <= area.maxZ; ++z) {
        for (i32 x = area.minX; x <= area.maxX; ++x) {
            if (!area.contains(x, z)) continue;

            // Clear overhead vegetation/terrain bumps inside the field
            for (i32 dy = 1; dy <= 5; ++dy) {
                if (ctx.queryTerrain && isSolidBlock(ctx.queryTerrain(x, area.baseY + dy, z))) {
                    ctx.eraseToAir(x, area.baseY + dy, z, StructureCellTag::FarmlandPlot);
                }
            }

            const bool border = area.onBorder(x, z);
            if (border) {
                // Stone terrace rim + wooden post-and-rail perimeter fence
                ctx.set(x, area.baseY, z, pickStoneTone(ctx, x, area.baseY, z, true), StructureCellTag::Foundation);
                if (cfg.addFencePerimeter) {
                    const bool isPost = (((x - area.minX) + (z - area.minZ)) % 3) == 0;
                    ctx.set(
                        x,
                        area.baseY + 1,
                        z,
                        isPost ? pal.woodDark : makeSlab(pal.woodLight),
                        StructureCellTag::Fence);
                }
                continue;
            }

            if (shed.contains(x, z)) {
                ctx.set(x, area.baseY, z, pal.woodLight, StructureCellTag::HouseFloor);
                continue;
            }

            // Walkable plank bunds separating rice paddies every `furrowMod` rows
            const bool isBund = (std::abs(z - area.centerZ) % furrowMod == 0) && (z != area.centerZ);
            if (isBund) {
                ctx.set(x, area.baseY, z, makeSlab(pal.woodLight), StructureCellTag::Walkway);
            } else {
                ctx.set(x, area.baseY, z, BlockId::Farmland, StructureCellTag::FarmlandPlot);
            }
        }
    }

    // Build compact timber Tool Shed in corner (4x4 with overhanging Basalt roof)
    if (shed.active) {
        for (i32 dy = 1; dy <= 3; ++dy) {
            ctx.set(shed.x0, area.baseY + dy, shed.z0, pal.woodDark, StructureCellTag::HouseWall);
            ctx.set(shed.x1, area.baseY + dy, shed.z0, pal.woodDark, StructureCellTag::HouseWall);
            ctx.set(shed.x0, area.baseY + dy, shed.z1, pal.woodDark, StructureCellTag::HouseWall);
            ctx.set(shed.x1, area.baseY + dy, shed.z1, pal.woodDark, StructureCellTag::HouseWall);
        }
        // Solid back & side plank walls, open front facing field center
        for (i32 x = shed.x0 + 1; x < shed.x1; ++x) {
            ctx.set(x, area.baseY + 1, shed.z0, pal.woodLight, StructureCellTag::HouseWall);
            ctx.set(x, area.baseY + 2, shed.z0, pal.woodLight, StructureCellTag::HouseWall);
        }
        for (i32 z = shed.z0 + 1; z < shed.z1; ++z) {
            ctx.set(shed.x0, area.baseY + 1, z, pal.woodLight, StructureCellTag::HouseWall);
            ctx.set(shed.x0, area.baseY + 2, z, pal.woodLight, StructureCellTag::HouseWall);
        }
        // Overhanging dark slate shed roof
        for (i32 z = shed.z0 - 1; z <= shed.z1 + 1; ++z) {
            for (i32 x = shed.x0 - 1; x <= shed.x1 + 1; ++x) {
                const bool highSide = (z <= shed.z0 + 1);
                ctx.set(
                    x,
                    area.baseY + (highSide ? 4 : 3),
                    z,
                    highSide ? makeSlab(pal.roof) : makeTopSlab(pal.roof),
                    StructureCellTag::Roof);
            }
        }
    }
}

void runFarmlandPass3(StructureBuildContext& ctx) {
    const ZoneAreaLayout area = computeZoneArea(ctx, 5);
    if (!area.valid) return;
    const auto& cfg = ctx.rules.farmland;
    const auto& pal = ctx.rules.palette;
    const FarmlandShedRect shed = planFarmlandShed(area, cfg);

    // 1) Open wooden gate on the border closest to roadEntriesXZ (or front -Z center)
    glm::ivec2 gateTarget{area.centerX, area.minZ};
    if (!ctx.stroke.roadEntriesXZ.empty()) {
        gateTarget = ctx.stroke.roadEntriesXZ.front();
    }
    i32 bestGateDist = 1 << 28;
    glm::ivec2 gatePos{area.centerX, area.minZ};
    for (i32 z = area.minZ; z <= area.maxZ; ++z) {
        for (i32 x = area.minX; x <= area.maxX; ++x) {
            if (!area.onBorder(x, z)) continue;
            const i32 d = (x - gateTarget.x) * (x - gateTarget.x) + (z - gateTarget.y) * (z - gateTarget.y);
            if (d < bestGateDist) {
                bestGateDist = d;
                gatePos = {x, z};
            }
        }
    }
    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            const i32 gx = gatePos.x + dx;
            const i32 gz = gatePos.y + dz;
            if (area.onBorder(gx, gz) && (std::abs(dx) + std::abs(dz) <= 1)) {
                ctx.eraseToAir(gx, area.baseY + 1, gz, StructureCellTag::GateOpening);
                ctx.set(gx, area.baseY, gz, makeSlab(pal.stoneMid), StructureCellTag::Walkway);
            }
        }
    }

    // 2) Central stone-lined irrigation canal & water basin
    if (cfg.addIrrigationDitch && (area.maxX - area.minX + 1) >= 8) {
        for (i32 x = area.minX + 2; x <= area.maxX - 2; ++x) {
            if (!area.contains(x, area.centerZ) || area.onBorder(x, area.centerZ) || shed.contains(x, area.centerZ)) {
                continue;
            }
            ctx.set(x, area.baseY, area.centerZ, makeSlab(pal.stoneDark), StructureCellTag::Irrigation);
            ctx.eraseToAir(x, area.baseY + 1, area.centerZ, StructureCellTag::Irrigation);
        }
        // Stone irrigation cistern at center
        for (i32 dz = -1; dz <= 1; ++dz) {
            for (i32 dx = -1; dx <= 1; ++dx) {
                const i32 cx = area.centerX + dx;
                const i32 cz = area.centerZ + dz;
                if (!area.contains(cx, cz) || area.onBorder(cx, cz) || shed.contains(cx, cz)) continue;
                if (dx == 0 && dz == 0) {
                    ctx.set(cx, area.baseY, cz, makeSlab(pal.stoneDark), StructureCellTag::Irrigation);
                } else if (std::abs(dx) + std::abs(dz) == 1) {
                    ctx.set(cx, area.baseY, cz, pal.stoneMid, StructureCellTag::Irrigation);
                }
            }
        }
    }

    // 3) Emit live 10-Stage Rice CropSpawnIntents on every plowed Farmland cell!
    if (cfg.plantRiceCrops) {
        for (const auto& [pos, cell] : ctx.staged) {
            if (pos.y != area.baseY || cell.tag != StructureCellTag::FarmlandPlot ||
                baseBlock(cell.block) != BlockId::Farmland) {
                continue;
            }
            // Leave ~6% organic fallow spots so paddies feel hand-tended
            if (ctx.seed.float01(pos.x, pos.y, pos.z, 511U) < 0.06f) {
                continue;
            }
            const u8 stage = cfg.randomizeStages
                ? static_cast<u8>(ctx.seed.rangeInt(pos.x, pos.y, pos.z, 3, 8, 521U))
                : 0U;
            const f32 moist = cfg.addIrrigationDitch
                ? (82.0f + ctx.seed.float01(pos.x, pos.y, pos.z, 523U) * 14.0f)
                : (64.0f + ctx.seed.float01(pos.x, pos.y, pos.z, 523U) * 16.0f);
            ctx.cropSpawns.push_back(CropSpawnIntent{pos, stage, moist});
        }
    }
}

void runFarmlandPass4(StructureBuildContext& ctx) {
    const ZoneAreaLayout area = computeZoneArea(ctx, 5);
    if (!area.valid) return;
    const auto& pal = ctx.rules.palette;
    const FarmlandShedRect shed = planFarmlandShed(area, ctx.rules.farmland);

    // Moss creep on terrace stones & irrigation edges
    for (auto& [pos, cell] : ctx.staged) {
        if (!isSolidBlock(cell.block)) continue;
        if (cell.tag == StructureCellTag::PierSupport ||
            cell.tag == StructureCellTag::Foundation ||
            cell.tag == StructureCellTag::Irrigation) {
            const BlockId b = baseBlock(cell.block);
            if (b == pal.stoneDark || b == pal.stoneMid || b == pal.stoneLight) {
                if (ctx.seed.float01(pos.x, pos.y, pos.z, 577U) < 0.24f) {
                    cell.block = isSlab(cell.block) ? makeSlab(pal.moss) : pal.moss;
                }
            }
        }
    }

    // Spawn a firewood LogPile beside the Tool Shed
    if (shed.active) {
        const glm::ivec3 pilePos{shed.x1 + 1, area.baseY + 1, shed.z0 + 1};
        if (area.contains(pilePos.x, pilePos.z) && !area.onBorder(pilePos.x, pilePos.z)) {
            ctx.set(pilePos.x, area.baseY, pilePos.z, pal.stoneMid, StructureCellTag::Prop);
            ctx.propSpawns.push_back(PropSpawnIntent{PropSpawnIntent::Kind::LogPileOak, pilePos, false});
        }
    }
}

// ============================================================================
// TOOL #3: MEDIEVAL VILLAGE (Road Spine, Central Plaza & Auto-Oriented Houses)
// ============================================================================
struct VillageHouseLot {
    i32 x0 = 0, x1 = 0;
    i32 z0 = 0, z1 = 0;
    i32 wallH = 4;
    bool twoStory = false;
    bool hasChimney = false;
    u8 roofStyle = 0U;   // 0=Basalt slate, 1=PineLog wood shingles, 2=OchreTerracotta
    i32 doorDir = 0;     // 0=-Z, 1=+Z, 2=-X, 3=+X (always faces nearest road!)
    glm::ivec2 doorXZ{0};
};

struct VillageLayoutPlan {
    ZoneAreaLayout area{};
    bool mainRoadAlongX = true;
    bool hasCrossRoad = false;
    i32 plazaHalf = 3;
    std::vector<VillageHouseLot> houses;
};

[[nodiscard]] VillageLayoutPlan planVillageLayout(const StructureBuildContext& ctx) {
    VillageLayoutPlan vp{};
    vp.area = computeZoneArea(ctx, 14);
    if (!vp.area.valid) return vp;

    const auto& cfg = ctx.rules.village;
    const i32 spanX = vp.area.maxX - vp.area.minX + 1;
    const i32 spanZ = vp.area.maxZ - vp.area.minZ + 1;
    vp.mainRoadAlongX = (spanX >= spanZ);

    // Cross-Stroke Context: if a Castle stroke exists nearby, align main road axis toward the Castle!
    if (ctx.existingStrokes != nullptr) {
        const glm::vec2 myC{static_cast<f32>(vp.area.centerX), static_cast<f32>(vp.area.centerZ)};
        f32 bestDistSq = 180.0f * 180.0f;
        for (const ZoneStroke& other : *ctx.existingStrokes) {
            if (other.strokeId == ctx.stroke.strokeId || other.kind != StructureKind::MedievalCastle) {
                continue;
            }
            const glm::vec2 d = other.centerXZ() - myC;
            const f32 d2 = d.x * d.x + d.y * d.y;
            if (d2 < bestDistSq) {
                bestDistSq = d2;
                vp.mainRoadAlongX = (std::abs(d.x) >= std::abs(d.y));
            }
        }
    }

    vp.hasCrossRoad = (std::min(spanX, spanZ) >= 24);
    vp.plazaHalf = (std::min(spanX, spanZ) >= 22) ? 3 : 2;

    const i32 roadHalf = std::max(1, cfg.roadWidth / 2);
    auto overlapsRoadOrPlaza = [&](i32 x0, i32 z0, i32 x1, i32 z1) noexcept -> bool {
        if (cfg.addCentralPlaza) {
            const i32 px0 = vp.area.centerX - vp.plazaHalf - 1;
            const i32 px1 = vp.area.centerX + vp.plazaHalf + 1;
            const i32 pz0 = vp.area.centerZ - vp.plazaHalf - 1;
            const i32 pz1 = vp.area.centerZ + vp.plazaHalf + 1;
            if (!(x1 < px0 || x0 > px1 || z1 < pz0 || z0 > pz1)) return true;
        }
        if (vp.mainRoadAlongX) {
            if (!(z1 < vp.area.centerZ - roadHalf - 1 || z0 > vp.area.centerZ + roadHalf + 1)) return true;
            if (vp.hasCrossRoad && !(x1 < vp.area.centerX - roadHalf - 1 || x0 > vp.area.centerX + roadHalf + 1)) return true;
        } else {
            if (!(x1 < vp.area.centerX - roadHalf - 1 || x0 > vp.area.centerX + roadHalf + 1)) return true;
            if (vp.hasCrossRoad && !(z1 < vp.area.centerZ - roadHalf - 1 || z0 > vp.area.centerZ + roadHalf + 1)) return true;
        }
        return false;
    };

    auto overlapsExistingHouse = [&](i32 x0, i32 z0, i32 x1, i32 z1) noexcept -> bool {
        const i32 pad = std::max(2, cfg.houseSpacing);
        for (const VillageHouseLot& h : vp.houses) {
            if (!(x1 + pad < h.x0 || x0 - pad > h.x1 || z1 + pad < h.z0 || z0 - pad > h.z1)) {
                return true;
            }
        }
        return false;
    };

    // Organic deterministic lot packing on both sides of the main road spine
    const i32 step = std::max(6, cfg.minHouseSize + 2);
    const i32 roadEdgeOffset = roadHalf + 3;
    const i32 minH = std::clamp(cfg.minHouseSize, 5, 8);
    const i32 maxH = std::clamp(cfg.maxHouseSize, minH, 10);

    if (vp.mainRoadAlongX) {
        for (i32 side : {-1, 1}) {
            for (i32 sx = vp.area.minX + 2; sx <= vp.area.maxX - minH - 1; sx += 2) {
                const i32 w = ctx.seed.rangeInt(sx, vp.area.baseY, side, minH, maxH, 701U);
                const i32 d = ctx.seed.rangeInt(sx, vp.area.baseY, side, minH, std::min(maxH, 8), 709U);
                const i32 x0 = sx;
                const i32 x1 = x0 + w - 1;
                const i32 z0 = (side < 0) ? (vp.area.centerZ - roadEdgeOffset - d + 1) : (vp.area.centerZ + roadEdgeOffset);
                const i32 z1 = z0 + d - 1;

                if (!vp.area.containsRect(x0 - 1, z0 - 1, x1 + 1, z1 + 1)) continue;
                if (overlapsRoadOrPlaza(x0, z0, x1, z1) || overlapsExistingHouse(x0, z0, x1, z1)) continue;

                VillageHouseLot lot{};
                lot.x0 = x0; lot.x1 = x1;
                lot.z0 = z0; lot.z1 = z1;
                lot.twoStory = (w >= 7 && d >= 6) && (ctx.seed.float01(x0, 0, z0, 719U) < 0.55f);
                lot.wallH = lot.twoStory ? 6 : 4;
                lot.hasChimney = (ctx.seed.float01(x0, 1, z0, 727U) < 0.72f);
                const f32 rf = ctx.seed.float01(x0, 2, z0, 733U);
                lot.roofStyle = (cfg.allowVarietyAccents && rf > 0.65f) ? ((rf > 0.88f) ? 2U : 1U) : 0U;
                lot.doorDir = (side < 0) ? 1 : 0; // North side opens +Z toward road; South side opens -Z
                lot.doorXZ = glm::ivec2{(x0 + x1) / 2, (side < 0) ? z1 : z0};
                vp.houses.push_back(lot);
                sx += step - 2;
            }
        }
    } else {
        for (i32 side : {-1, 1}) {
            for (i32 sz = vp.area.minZ + 2; sz <= vp.area.maxZ - minH - 1; sz += 2) {
                const i32 d = ctx.seed.rangeInt(side, vp.area.baseY, sz, minH, maxH, 701U);
                const i32 w = ctx.seed.rangeInt(side, vp.area.baseY, sz, minH, std::min(maxH, 8), 709U);
                const i32 z0 = sz;
                const i32 z1 = z0 + d - 1;
                const i32 x0 = (side < 0) ? (vp.area.centerX - roadEdgeOffset - w + 1) : (vp.area.centerX + roadEdgeOffset);
                const i32 x1 = x0 + w - 1;

                if (!vp.area.containsRect(x0 - 1, z0 - 1, x1 + 1, z1 + 1)) continue;
                if (overlapsRoadOrPlaza(x0, z0, x1, z1) || overlapsExistingHouse(x0, z0, x1, z1)) continue;

                VillageHouseLot lot{};
                lot.x0 = x0; lot.x1 = x1;
                lot.z0 = z0; lot.z1 = z1;
                lot.twoStory = (w >= 6 && d >= 7) && (ctx.seed.float01(x0, 0, z0, 719U) < 0.55f);
                lot.wallH = lot.twoStory ? 6 : 4;
                lot.hasChimney = (ctx.seed.float01(x0, 1, z0, 727U) < 0.72f);
                const f32 rf = ctx.seed.float01(x0, 2, z0, 733U);
                lot.roofStyle = (cfg.allowVarietyAccents && rf > 0.65f) ? ((rf > 0.88f) ? 2U : 1U) : 0U;
                lot.doorDir = (side < 0) ? 3 : 2; // West side opens +X toward road; East side opens -X
                lot.doorXZ = glm::ivec2{(side < 0) ? x1 : x0, (z0 + z1) / 2};
                vp.houses.push_back(lot);
                sz += step - 2;
            }
        }
    }
    return vp;
}

[[nodiscard]] bool isVillageRoadOrPlazaCell(const VillageLayoutPlan& vp, const VillageRuleSet& cfg, i32 x, i32 z) noexcept {
    if (!vp.area.contains(x, z)) return false;
    const i32 rh = std::max(1, cfg.roadWidth / 2);
    if (cfg.addCentralPlaza &&
        std::abs(x - vp.area.centerX) <= vp.plazaHalf &&
        std::abs(z - vp.area.centerZ) <= vp.plazaHalf) {
        return true;
    }
    if (vp.mainRoadAlongX) {
        if (std::abs(z - vp.area.centerZ) <= rh) return true;
        if (vp.hasCrossRoad && std::abs(x - vp.area.centerX) <= rh) return true;
    } else {
        if (std::abs(x - vp.area.centerX) <= rh) return true;
        if (vp.hasCrossRoad && std::abs(z - vp.area.centerZ) <= rh) return true;
    }
    return false;
}

void runVillagePass1(StructureBuildContext& ctx) {
    const VillageLayoutPlan vp = planVillageLayout(ctx);
    if (!vp.area.valid) return;
    const auto& cfg = ctx.rules.village;
    const i32 maxDrop = std::max(2, cfg.maxFoundationDrop);

    auto dropFoundation = [&](i32 x, i32 z, i32 depthCap) {
        for (i32 dy = 1; dy <= depthCap; ++dy) {
            const i32 py = vp.area.baseY - dy;
            const BlockId ex = ctx.queryTerrain ? ctx.queryTerrain(x, py, z) : BlockId::Air;
            if (isSolidBlock(ex)) break;
            ctx.set(x, py, z, pickStoneTone(ctx, x, py, z, true), StructureCellTag::PierSupport);
        }
    };

    // 1) Support road spine & central plaza
    for (i32 z = vp.area.minZ; z <= vp.area.maxZ; ++z) {
        for (i32 x = vp.area.minX; x <= vp.area.maxX; ++x) {
            if (isVillageRoadOrPlazaCell(vp, cfg, x, z)) {
                dropFoundation(x, z, std::min(10, maxDrop));
            }
        }
    }

    // 2) Full stone foundation plinths under every planned cottage
    for (const VillageHouseLot& h : vp.houses) {
        for (i32 z = h.z0; z <= h.z1; ++z) {
            for (i32 x = h.x0; x <= h.x1; ++x) {
                const bool edge = (x == h.x0 || x == h.x1 || z == h.z0 || z == h.z1);
                ctx.set(x, vp.area.baseY, z, edge ? pickStoneTone(ctx, x, vp.area.baseY, z, true) : ctx.rules.palette.woodLight,
                        edge ? StructureCellTag::Foundation : StructureCellTag::HouseFloor);
                if (edge) {
                    dropFoundation(x, z, maxDrop);
                } else {
                    dropFoundation(x, z, std::min(3, maxDrop));
                }
            }
        }
    }
}

void runVillagePass2(StructureBuildContext& ctx) {
    const VillageLayoutPlan vp = planVillageLayout(ctx);
    if (!vp.area.valid) return;
    const auto& cfg = ctx.rules.village;
    const auto& pal = ctx.rules.palette;
    const i32 baseY = vp.area.baseY;

    // 1) Pave Main Road, Cross Lane & Central Village Plaza
    for (i32 z = vp.area.minZ; z <= vp.area.maxZ; ++z) {
        for (i32 x = vp.area.minX; x <= vp.area.maxX; ++x) {
            if (!isVillageRoadOrPlazaCell(vp, cfg, x, z)) continue;
            for (i32 dy = 1; dy <= 4; ++dy) {
                if (ctx.queryTerrain && isSolidBlock(ctx.queryTerrain(x, baseY + dy, z))) {
                    ctx.eraseToAir(x, baseY + dy, z, StructureCellTag::Road);
                }
            }
            const bool isPlaza = cfg.addCentralPlaza &&
                                 std::abs(x - vp.area.centerX) <= vp.plazaHalf &&
                                 std::abs(z - vp.area.centerZ) <= vp.plazaHalf;
            const f32 r = ctx.seed.float01(x, baseY, z, 751U);
            BlockId pave = pal.stoneMid;
            if (isPlaza) {
                pave = (r < 0.35f) ? pal.stoneLight : pal.stoneMid;
            } else {
                pave = (r < 0.25f) ? pal.stoneDark : ((r < 0.80f) ? pal.stoneMid : pal.stoneLight);
            }
            ctx.set(x, baseY, z, makeSlab(pave), isPlaza ? StructureCellTag::Plaza : StructureCellTag::Road);
        }
    }

    // 2) Build every Medieval Tudor House (walls, timber framing, overhanging pitched roof, chimney!)
    for (const VillageHouseLot& h : vp.houses) {
        const i32 w = h.x1 - h.x0 + 1;
        const i32 d = h.z1 - h.z0 + 1;
        const BlockId roofBlk = (h.roofStyle == 1U) ? pal.roofAltWood
                              : ((h.roofStyle == 2U) ? pal.roofAltClay : pal.roof);

        // Clear interior air
        for (i32 dy = 1; dy <= h.wallH + 6; ++dy) {
            for (i32 z = h.z0; z <= h.z1; ++z) {
                for (i32 x = h.x0; x <= h.x1; ++x) {
                    if (ctx.queryTerrain && isSolidBlock(ctx.queryTerrain(x, baseY + dy, z))) {
                        ctx.eraseToAir(x, baseY + dy, z, StructureCellTag::HouseFloor);
                    }
                }
            }
        }

        // Walls (ground stone + timber frame + upper pale Limestone Tudor daub)
        for (i32 dy = 1; dy <= h.wallH; ++dy) {
            const i32 wy = baseY + dy;
            for (i32 z = h.z0; z <= h.z1; ++z) {
                for (i32 x = h.x0; x <= h.x1; ++x) {
                    const bool onX = (x == h.x0 || x == h.x1);
                    const bool onZ = (z == h.z0 || z == h.z1);
                    if (!onX && !onZ) {
                        if (h.twoStory && dy == 3) {
                            ctx.set(x, wy, z, pal.woodLight, StructureCellTag::HouseFloor);
                        }
                        continue;
                    }
                    const bool corner = onX && onZ;
                    const bool beam = corner || (dy == h.wallH) || (h.twoStory && dy == 3);
                    BlockId b = pal.stoneLight;
                    if (beam) {
                        b = pal.woodDark;
                    } else if (dy == 1 || (h.twoStory && dy == 2)) {
                        b = pickStoneTone(ctx, x, wy, z, false);
                    }
                    ctx.set(x, wy, z, b, StructureCellTag::HouseWall);
                }
            }
        }

        // Windows on side walls (avoiding corners)
        const i32 winY = baseY + 2;
        if (w >= 6) {
            const i32 mx = (h.x0 + h.x1) / 2;
            ctx.eraseToAir(mx, winY, h.z0, StructureCellTag::GateOpening);
            ctx.eraseToAir(mx, winY, h.z1, StructureCellTag::GateOpening);
            if (h.twoStory) {
                ctx.eraseToAir(mx, baseY + 5, h.z0, StructureCellTag::GateOpening);
                ctx.eraseToAir(mx, baseY + 5, h.z1, StructureCellTag::GateOpening);
            }
        }
        if (d >= 6) {
            const i32 mz = (h.z0 + h.z1) / 2;
            ctx.eraseToAir(h.x0, winY, mz, StructureCellTag::GateOpening);
            ctx.eraseToAir(h.x1, winY, mz, StructureCellTag::GateOpening);
        }

        // Carve road-facing recessed doorway (2 blocks tall) + OakLog lintel
        ctx.eraseToAir(h.doorXZ.x, baseY + 1, h.doorXZ.y, StructureCellTag::GateOpening);
        ctx.eraseToAir(h.doorXZ.x, baseY + 2, h.doorXZ.y, StructureCellTag::GateOpening);
        ctx.set(h.doorXZ.x, baseY + 3, h.doorXZ.y, pal.woodDark, StructureCellTag::HouseWall);
        ctx.set(h.doorXZ.x, baseY, h.doorXZ.y, pal.woodDark, StructureCellTag::HouseFloor);

        // Steep Pitched A-Frame Overhanging Roof (ridge along the longer dimension)
        const i32 roofY0 = baseY + h.wallH + 1;
        if (w >= d) {
            // Ridge runs along X, slopes down along Z (overhang 1 block on all sides!)
            const i32 steps = (d / 2) + 2;
            for (i32 s = 0; s < steps; ++s) {
                const i32 ry = roofY0 + s;
                const i32 lz = h.z0 - 1 + s;
                const i32 rz = h.z1 + 1 - s;
                if (lz > rz) break;
                // Gable fill at x0 and x1
                for (i32 gz = lz + 1; gz < rz; ++gz) {
                    if (gz >= h.z0 && gz <= h.z1) {
                        ctx.set(h.x0, ry, gz, (gz == (h.z0 + h.z1) / 2) ? pal.woodDark : pal.stoneLight, StructureCellTag::HouseWall);
                        ctx.set(h.x1, ry, gz, (gz == (h.z0 + h.z1) / 2) ? pal.woodDark : pal.stoneLight, StructureCellTag::HouseWall);
                    }
                }
                for (i32 rx = h.x0 - 1; rx <= h.x1 + 1; ++rx) {
                    const bool trim = (rx == h.x0 - 1 || rx == h.x1 + 1);
                    const BlockId b = trim ? pal.woodDark : roofBlk;
                    ctx.set(rx, ry, lz, (s == 0) ? makeSlab(b) : b, StructureCellTag::Roof);
                    ctx.set(rx, ry, rz, (s == 0) ? makeSlab(b) : b, StructureCellTag::Roof);
                    if (lz == rz) {
                        ctx.set(rx, ry, lz, makeSlab(pal.woodDark), StructureCellTag::Roof);
                    }
                }
            }
        } else {
            // Ridge runs along Z, slopes down along X
            const i32 steps = (w / 2) + 2;
            for (i32 s = 0; s < steps; ++s) {
                const i32 ry = roofY0 + s;
                const i32 lx = h.x0 - 1 + s;
                const i32 rx = h.x1 + 1 - s;
                if (lx > rx) break;
                for (i32 gx = lx + 1; gx < rx; ++gx) {
                    if (gx >= h.x0 && gx <= h.x1) {
                        ctx.set(gx, ry, h.z0, (gx == (h.x0 + h.x1) / 2) ? pal.woodDark : pal.stoneLight, StructureCellTag::HouseWall);
                        ctx.set(gx, ry, h.z1, (gx == (h.x0 + h.x1) / 2) ? pal.woodDark : pal.stoneLight, StructureCellTag::HouseWall);
                    }
                }
                for (i32 rz = h.z0 - 1; rz <= h.z1 + 1; ++rz) {
                    const bool trim = (rz == h.z0 - 1 || rz == h.z1 + 1);
                    const BlockId b = trim ? pal.woodDark : roofBlk;
                    ctx.set(lx, ry, rz, (s == 0) ? makeSlab(b) : b, StructureCellTag::Roof);
                    ctx.set(rx, ry, rz, (s == 0) ? makeSlab(b) : b, StructureCellTag::Roof);
                    if (lx == rx) {
                        ctx.set(lx, ry, rz, makeSlab(pal.woodDark), StructureCellTag::Roof);
                    }
                }
            }
        }

        // Tall Stone Chimney rising past the roofline
        if (h.hasChimney) {
            const i32 chX = (h.doorDir == 2) ? h.x1 : h.x0;
            const i32 chZ = (h.doorDir == 0) ? h.z1 : h.z0;
            const i32 topY = roofY0 + (std::min(w, d) / 2) + 2;
            for (i32 cy = baseY + 1; cy <= topY; ++cy) {
                ctx.set(chX, cy, chZ, (cy == topY) ? pal.stoneDark : pickStoneTone(ctx, chX, cy, chZ, false), StructureCellTag::Wall);
            }
        }
    }
}

void runVillagePass3(StructureBuildContext& ctx) {
    const VillageLayoutPlan vp = planVillageLayout(ctx);
    if (!vp.area.valid) return;
    const auto& cfg = ctx.rules.village;
    const auto& pal = ctx.rules.palette;
    const i32 baseY = vp.area.baseY;

    // 1) Connect every house front doorway straight to the road spine with a stone footpath
    for (const VillageHouseLot& h : vp.houses) {
        const glm::ivec2 step = (h.doorDir == 0) ? glm::ivec2{0, -1}
                              : ((h.doorDir == 1) ? glm::ivec2{0, 1}
                              : ((h.doorDir == 2) ? glm::ivec2{-1, 0} : glm::ivec2{1, 0}));
        glm::ivec2 cur = h.doorXZ + step;
        for (i32 k = 0; k < 6; ++k) {
            if (!vp.area.contains(cur.x, cur.y) || isVillageRoadOrPlazaCell(vp, cfg, cur.x, cur.y)) break;
            ctx.set(cur.x, baseY, cur.y, makeSlab(pal.stoneMid), StructureCellTag::Road);
            cur += step;
        }

        // Backyard mini rice/vegetable garden behind cottage
        if (cfg.addBackyardGardens) {
            const glm::ivec2 back = glm::ivec2{(h.x0 + h.x1) / 2, (h.z0 + h.z1) / 2} - step * ((std::min(h.x1 - h.x0, h.z1 - h.z0) / 2) + 2);
            if (vp.area.containsRect(back.x - 1, back.y - 1, back.x + 1, back.y + 1) &&
                !isVillageRoadOrPlazaCell(vp, cfg, back.x, back.y)) {
                for (i32 dz = -1; dz <= 1; ++dz) {
                    for (i32 dx = -1; dx <= 1; ++dx) {
                        const glm::ivec3 gp{back.x + dx, baseY, back.y + dz};
                        if (ctx.getTag(gp.x, gp.y, gp.z) != StructureCellTag::None) continue;
                        ctx.set(gp.x, gp.y, gp.z, BlockId::Farmland, StructureCellTag::Garden);
                        const u8 st = static_cast<u8>(ctx.seed.rangeInt(gp.x, gp.y, gp.z, 2, 7, 787U));
                        ctx.cropSpawns.push_back(CropSpawnIntent{gp, st, 78.0f});
                    }
                }
            }
        }
    }

    // 2) Central Village Plaza Well + Cozy Lit Village Square Campfire
    if (cfg.addCentralPlaza) {
        const i32 cx = vp.area.centerX;
        const i32 cz = vp.area.centerZ;
        for (i32 dz = -1; dz <= 1; ++dz) {
            for (i32 dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dz == 0) {
                    ctx.eraseToAir(cx, baseY + 1, cz, StructureCellTag::Plaza);
                    continue;
                }
                ctx.set(cx + dx, baseY + 1, cz + dz, makeSlab(pal.stoneMid), StructureCellTag::Prop);
            }
        }
        ctx.set(cx - 1, baseY + 2, cz, pal.woodDark, StructureCellTag::Prop);
        ctx.set(cx - 1, baseY + 3, cz, pal.woodDark, StructureCellTag::Prop);
        ctx.set(cx + 1, baseY + 2, cz, pal.woodDark, StructureCellTag::Prop);
        ctx.set(cx + 1, baseY + 3, cz, pal.woodDark, StructureCellTag::Prop);
        for (i32 dz = -1; dz <= 1; ++dz) {
            for (i32 dx = -1; dx <= 1; ++dx) {
                ctx.set(cx + dx, baseY + 4, cz + dz, makeSlab(pal.roof), StructureCellTag::Roof);
            }
        }
        // Lit village campfire on plaza edge
        const glm::ivec3 firePos{cx + vp.plazaHalf - 1, baseY + 1, cz + vp.plazaHalf - 1};
        ctx.propSpawns.push_back(PropSpawnIntent{PropSpawnIntent::Kind::CampfireLit, firePos, false});
    }
}

void runVillagePass4(StructureBuildContext& ctx) {
    const VillageLayoutPlan vp = planVillageLayout(ctx);
    if (!vp.area.valid) return;
    const auto& cfg = ctx.rules.village;
    const auto& pal = ctx.rules.palette;
    const i32 baseY = vp.area.baseY;

    // 1) Moss creep & subtle weathered stone bricks on foundations & chimneys
    for (auto& [pos, cell] : ctx.staged) {
        if (!isSolidBlock(cell.block)) continue;
        const BlockId b = baseBlock(cell.block);
        if (b != pal.stoneDark && b != pal.stoneMid && b != pal.stoneLight) continue;
        if ((cell.tag == StructureCellTag::PierSupport || cell.tag == StructureCellTag::Foundation) && pos.y <= baseY + 1) {
            if (ctx.seed.float01(pos.x, pos.y, pos.z, 811U) < 0.22f) {
                cell.block = isSlab(cell.block) ? makeSlab(pal.moss) : pal.moss;
            }
        }
    }

    // 2) Wooden Street Lantern Posts along the main road
    if (cfg.addStreetLanterns) {
        const i32 rh = std::max(1, cfg.roadWidth / 2) + 1;
        if (vp.mainRoadAlongX) {
            for (i32 x = vp.area.minX + 3; x <= vp.area.maxX - 3; x += 8) {
                if (std::abs(x - vp.area.centerX) <= vp.plazaHalf + 1) continue;
                const i32 lz = vp.area.centerZ + rh;
                if (vp.area.contains(x, lz) && ctx.getTag(x, baseY + 1, lz) == StructureCellTag::None) {
                    ctx.set(x, baseY + 1, lz, pal.woodDark, StructureCellTag::Prop);
                    ctx.set(x, baseY + 2, lz, pal.woodDark, StructureCellTag::Prop);
                    ctx.set(x, baseY + 3, lz, pal.woodDark, StructureCellTag::Prop);
                    ctx.set(x, baseY + 3, lz - 1, makeTopSlab(pal.stoneLight), StructureCellTag::Prop);
                }
            }
        } else {
            for (i32 z = vp.area.minZ + 3; z <= vp.area.maxZ - 3; z += 8) {
                if (std::abs(z - vp.area.centerZ) <= vp.plazaHalf + 1) continue;
                const i32 lx = vp.area.centerX + rh;
                if (vp.area.contains(lx, z) && ctx.getTag(lx, baseY + 1, z) == StructureCellTag::None) {
                    ctx.set(lx, baseY + 1, z, pal.woodDark, StructureCellTag::Prop);
                    ctx.set(lx, baseY + 2, z, pal.woodDark, StructureCellTag::Prop);
                    ctx.set(lx, baseY + 3, z, pal.woodDark, StructureCellTag::Prop);
                    ctx.set(lx - 1, baseY + 3, z, makeTopSlab(pal.stoneLight), StructureCellTag::Prop);
                }
            }
        }
    }

    // 3) Firewood stacks & optional hedge shrubs beside cottage corners
    for (std::size_t i = 0; i < vp.houses.size(); ++i) {
        const VillageHouseLot& h = vp.houses[i];
        const glm::ivec3 pile{h.x1 + 1, baseY + 1, h.z0 + 1};
        if (vp.area.contains(pile.x, pile.z) && ctx.getTag(pile.x, pile.y, pile.z) == StructureCellTag::None &&
            !isVillageRoadOrPlazaCell(vp, cfg, pile.x, pile.z)) {
            if (ctx.seed.float01(pile.x, pile.y, pile.z, 829U) < 0.60f) {
                ctx.propSpawns.push_back(PropSpawnIntent{
                    (i % 2U == 0U) ? PropSpawnIntent::Kind::LogPileOak : PropSpawnIntent::Kind::LogPileBirch,
                    pile,
                    false,
                });
            }
        }
        if (cfg.allowVarietyAccents) {
            const glm::ivec3 shrub{h.x0 - 1, baseY + 1, h.z1 - 1};
            if (vp.area.contains(shrub.x, shrub.z) && ctx.getTag(shrub.x, shrub.y, shrub.z) == StructureCellTag::None &&
                !isVillageRoadOrPlazaCell(vp, cfg, shrub.x, shrub.z)) {
                const BlockId leaf = (ctx.seed.float01(shrub.x, shrub.y, shrub.z, 853U) < 0.35f)
                    ? pal.shrubAutumn
                    : pal.shrubGreen;
                ctx.set(shrub.x, shrub.y, shrub.z, leaf, StructureCellTag::Prop);
            }
        }
    }
}

// ============================================================================
// PASS 1: Terrain & Support Check
// Drops stone piers / foundation footings down to solid ground when floating.
// ============================================================================
class TerrainSupportPass final : public IStructurePass {
public:
    [[nodiscard]] const char* name() const noexcept override { return "Pass1_TerrainSupport"; }

    void execute(StructureBuildContext& ctx) const override {
        if (ctx.stroke.kind == StructureKind::Farmland) {
            runFarmlandPass1(ctx);
            return;
        }
        if (ctx.stroke.kind == StructureKind::MedievalVillage) {
            runVillagePass1(ctx);
            return;
        }
        if (ctx.stroke.kind != StructureKind::MedievalCastle) {
            return;
        }
        const auto& cfg = ctx.rules.castle;
        const i32 spacing = std::max(2, cfg.pierSpacing);

        if (ctx.stroke.waypoints.size() >= 2U) {
            const PolyCastleLayout lay = computePolyCastleLayout(ctx);
            if (!lay.valid) {
                return;
            }
            for (i32 z = lay.minZ; z <= lay.maxZ; ++z) {
                for (i32 x = lay.minX; x <= lay.maxX; ++x) {
                    const bool isTowerEdge = lay.onAnyTowerPerimeter(x, z);
                    const bool isWall = lay.onUniformWall(x, z);
                    if (!isTowerEdge && !isWall) {
                        continue;
                    }
                    ctx.set(x, lay.baseY, z, pickStoneTone(ctx, x, lay.baseY, z, true), StructureCellTag::Foundation);
                    const bool needPier = isTowerEdge || (((std::abs(x) + std::abs(z)) % spacing) == 0);
                    if (!needPier) {
                        continue;
                    }
                    for (i32 dy = 1; dy <= cfg.maxPierDepth; ++dy) {
                        const i32 py = lay.baseY - dy;
                        const BlockId existing = ctx.queryTerrain ? ctx.queryTerrain(x, py, z) : BlockId::Air;
                        if (isSolidBlock(existing)) {
                            break;
                        }
                        ctx.set(x, py, z, pickStoneTone(ctx, x, py, z, true), StructureCellTag::PierSupport);
                    }
                }
            }
            return;
        }

        const CastleLayout lay = computeCastleLayout(ctx);
        if (!lay.valid) {
            return;
        }

        for (i32 z = lay.z0; z <= lay.z1; ++z) {
            for (i32 x = lay.x0; x <= lay.x1; ++x) {
                const bool isTowerEdge = lay.onTowerPerimeter(x, z);
                const bool isWall = lay.onCurtainWall(x, z);
                if (!isTowerEdge && !isWall) {
                    continue;
                }

                // Always place a 1-block solid stone foundation plinth at baseY
                ctx.set(x, lay.baseY, z, pickStoneTone(ctx, x, lay.baseY, z, true), StructureCellTag::Foundation);

                // Drop automatic stone piers under tower corners and spaced curtain wall columns
                const bool needPier = isTowerEdge ||
                                      ((std::abs(x - lay.x0) % spacing) == 0 && (z == lay.z0 + 1 || z == lay.z1 - 1)) ||
                                      ((std::abs(z - lay.z0) % spacing) == 0 && (x == lay.x0 + 1 || x == lay.x1 - 1));
                if (!needPier) {
                    continue;
                }

                for (i32 dy = 1; dy <= cfg.maxPierDepth; ++dy) {
                    const i32 py = lay.baseY - dy;
                    const BlockId existing = ctx.queryTerrain ? ctx.queryTerrain(x, py, z) : BlockId::Air;
                    if (isSolidBlock(existing)) {
                        break;
                    }
                    ctx.set(x, py, z, pickStoneTone(ctx, x, py, z, true), StructureCellTag::PierSupport);
                }
            }
        }
    }
};

// ============================================================================
// PASS 2: Structure Shell
// Builds Corner/Node Bastion Towers, Uniform-Thickness Connecting Curtain Walls,
// Timber Walkways, Battlement Merlons, and Optional Dark-Slate Turret Roofs.
// ============================================================================
class StructureShellPass final : public IStructurePass {
public:
    [[nodiscard]] const char* name() const noexcept override { return "Pass2_StructureShell"; }

    void execute(StructureBuildContext& ctx) const override {
        if (ctx.stroke.kind == StructureKind::Farmland) {
            runFarmlandPass2(ctx);
            return;
        }
        if (ctx.stroke.kind == StructureKind::MedievalVillage) {
            runVillagePass2(ctx);
            return;
        }
        if (ctx.stroke.kind != StructureKind::MedievalCastle) {
            return;
        }
        const auto& pal = ctx.rules.palette;
        const auto& cfg = ctx.rules.castle;
        const i32 merlonMod = std::max(2, cfg.merlonPeriod);

        if (ctx.stroke.waypoints.size() >= 2U) {
            const PolyCastleLayout lay = computePolyCastleLayout(ctx);
            if (!lay.valid) {
                return;
            }
            for (i32 z = lay.minZ; z <= lay.maxZ; ++z) {
                for (i32 x = lay.minX; x <= lay.maxX; ++x) {
                    // 1) Waypoint Bastion Towers
                    if (lay.inAnyTower(x, z)) {
                        const bool isEdge = lay.onAnyTowerPerimeter(x, z);
                        const bool isQuoin = lay.isTowerCornerQuoin(x, z);
                        ctx.set(x, lay.baseY, z, pal.stoneDark, StructureCellTag::Foundation);
                        if (!isEdge) {
                            ctx.set(x, lay.baseY + lay.wallH - 1, z, pal.woodLight, StructureCellTag::Walkway);
                            ctx.set(x, lay.baseY + lay.towerH - 1, z, pal.woodLight, StructureCellTag::Walkway);
                            continue;
                        }
                        for (i32 dy = 1; dy <= lay.towerH; ++dy) {
                            const i32 wy = lay.baseY + dy;
                            BlockId b = pickStoneTone(ctx, x, wy, z, false);
                            if (dy == lay.towerH) {
                                b = pal.stoneMid;
                            }
                            ctx.set(x, wy, z, b, StructureCellTag::Tower);
                        }
                        const i32 merlonY = lay.baseY + lay.towerH + 1;
                        if (isQuoin || (((std::abs(x + z)) % merlonMod) == 0)) {
                            ctx.set(x, merlonY, z, pal.stoneMid, StructureCellTag::Merlon);
                        } else {
                            ctx.set(x, merlonY, z, makeSlab(pal.stoneMid), StructureCellTag::Merlon);
                        }
                        continue;
                    }

                    // 2) Uniform-Thickness Curtain Walls (3-block rampart: outer battlement + clear walkable walkway!)
                    if (lay.onUniformWall(x, z)) {
                        const glm::vec2 p{static_cast<f32>(x) + 0.5f, static_cast<f32>(z) + 0.5f};
                        f32 minDistToCenter = 1e6f;
                        for (const auto& s : lay.segments) {
                            minDistToCenter = std::min(minDistToCenter, lay.distToSegment(p, s));
                        }

                        // Determine if this wall cell sits on the outer battlement edge
                        static constexpr std::array<glm::ivec2, 4> kN4{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
                        bool touchesOutside = false;
                        for (const glm::ivec2& d : kN4) {
                            const i32 nx = x + d.x;
                            const i32 nz = z + d.y;
                            if (!lay.onUniformWall(nx, nz) && !lay.inAnyTower(nx, nz)) {
                                if (!lay.closedLoop || !lay.pointInPolygon(static_cast<f32>(nx) + 0.5f, static_cast<f32>(nz) + 0.5f)) {
                                    touchesOutside = true;
                                    break;
                                }
                            }
                        }

                        // Keep the center/inner lane clear as a walkable timber rampart walkway at (baseY + wallH - 1)!
                        // Only the outer parapet rim rises to (baseY + wallH) + merlons at (baseY + wallH + 1).
                        const bool isParapetRim = touchesOutside && (minDistToCenter > 0.55f);
                        const i32 deckY = lay.baseY + lay.wallH - 1;

                        for (i32 dy = 1; dy <= lay.wallH - 2; ++dy) {
                            const i32 wy = lay.baseY + dy;
                            ctx.set(x, wy, z, pickStoneTone(ctx, x, wy, z, false), StructureCellTag::Wall);
                        }

                        if (isParapetRim) {
                            // Outer parapet wall rises 1 block above walkway + alternating StoneBrick merlons
                            ctx.set(x, deckY, z, pickStoneTone(ctx, x, deckY, z, false), StructureCellTag::Wall);
                            ctx.set(x, deckY + 1, z, pickStoneTone(ctx, x, deckY + 1, z, false), StructureCellTag::Wall);
                            if ((std::abs(x + z) % merlonMod) == 0) {
                                ctx.set(x, deckY + 2, z, pal.stoneMid, StructureCellTag::Merlon);
                            }
                        } else {
                            // Clear walkable rampart deck (2+ blocks headroom above!)
                            ctx.set(x, deckY, z, pal.woodLight, StructureCellTag::Walkway);
                            ctx.eraseToAir(x, deckY + 1, z, StructureCellTag::Walkway);
                            ctx.eraseToAir(x, deckY + 2, z, StructureCellTag::Walkway);
                        }
                    }
                }
            }

            // 3) Carve walk-through rampart doorways where each curtain wall meets a Bastion Tower!
            const i32 deckY = lay.baseY + lay.wallH - 1;
            for (const auto& seg : lay.segments) {
                if (seg.length < 2.0f) {
                    continue;
                }
                const glm::vec2 dir = (seg.b - seg.a) / seg.length;
                // Check both ends of the segment where it pierces the tower perimeter
                const std::array<glm::vec2, 2> endPts{{
                    seg.a + dir * static_cast<f32>(lay.towerHalf),
                    seg.b - dir * static_cast<f32>(lay.towerHalf),
                }};
                for (const glm::vec2& ep : endPts) {
                    const i32 ex = static_cast<i32>(std::floor(ep.x));
                    const i32 ez = static_cast<i32>(std::floor(ep.y));
                    for (i32 dz = -1; dz <= 1; ++dz) {
                        for (i32 dx = -1; dx <= 1; ++dx) {
                            const i32 wx = ex + dx;
                            const i32 wz = ez + dz;
                            const glm::vec2 p{static_cast<f32>(wx) + 0.5f, static_cast<f32>(wz) + 0.5f};
                            if (lay.onAnyTowerPerimeter(wx, wz) && lay.distToSegment(p, seg) <= 0.85f) {
                                ctx.set(wx, deckY, wz, pal.woodLight, StructureCellTag::Walkway);
                                ctx.eraseToAir(wx, deckY + 1, wz, StructureCellTag::GateOpening);
                                ctx.eraseToAir(wx, deckY + 2, wz, StructureCellTag::GateOpening);
                                ctx.set(wx, deckY + 3, wz, pal.woodDark, StructureCellTag::Tower);
                            }
                        }
                    }
                }
            }
            return;
        }

        const CastleLayout lay = computeCastleLayout(ctx);
        if (!lay.valid) {
            return;
        }

        for (i32 z = lay.z0; z <= lay.z1; ++z) {
            for (i32 x = lay.x0; x <= lay.x1; ++x) {
                // 1) Corner Bastion Towers
                if (lay.inCornerTower(x, z)) {
                    const bool isEdge = lay.onTowerPerimeter(x, z);
                    const bool isCornerQuoin = (x == lay.x0 || x == lay.x0 + lay.towerSz - 1 ||
                                                x == lay.x1 || x == lay.x1 - lay.towerSz + 1) &&
                                               (z == lay.z0 || z == lay.z0 + lay.towerSz - 1 ||
                                                z == lay.z1 || z == lay.z1 - lay.towerSz + 1);

                    // Tower interior timber floor decks (ground + parapet level + top deck)
                    ctx.set(x, lay.baseY, z, pal.stoneDark, StructureCellTag::Foundation);
                    if (!isEdge) {
                        ctx.set(x, lay.baseY + lay.wallH - 1, z, pal.woodLight, StructureCellTag::Walkway);
                        ctx.set(x, lay.baseY + lay.towerH - 1, z, pal.woodLight, StructureCellTag::Walkway);
                        continue;
                    }

                    for (i32 dy = 1; dy <= lay.towerH; ++dy) {
                        const i32 wy = lay.baseY + dy;
                        BlockId b = pickStoneTone(ctx, x, wy, z, dy <= 2);
                        if (isCornerQuoin && (dy % 2 == 0)) {
                            b = pal.stoneLight; // Classic medieval alternating corner quoins
                        } else if (dy == lay.towerH) {
                            b = pal.stoneLight; // Machicolation / crown trim
                        }
                        ctx.set(x, wy, z, b, StructureCellTag::Tower);
                    }

                    // Tower Battlement Merlons (or dark slate roof cap)
                    const i32 merlonY = lay.baseY + lay.towerH + 1;
                    if (!cfg.addCornerRoofs) {
                        const bool placeMerlon = isCornerQuoin || (((x + z) % merlonMod) == 0);
                        if (placeMerlon) {
                            ctx.set(x, merlonY, z, pal.stoneMid, StructureCellTag::Merlon);
                        } else {
                            ctx.set(x, merlonY, z, makeSlab(pal.stoneLight), StructureCellTag::Merlon);
                        }
                    }
                    continue;
                }

                // 2) Connecting Curtain Walls + Battlement Merlons
                if (lay.onCurtainWall(x, z)) {
                    for (i32 dy = 1; dy <= lay.wallH; ++dy) {
                        const i32 wy = lay.baseY + dy;
                        const BlockId b = (dy == lay.wallH)
                            ? pal.stoneLight
                            : pickStoneTone(ctx, x, wy, z, dy == 1);
                        ctx.set(x, wy, z, b, StructureCellTag::Wall);
                    }
                    // Alternating battlement merlons along wall top
                    const i32 merlonY = lay.baseY + lay.wallH + 1;
                    if (((x + z) % merlonMod) == 0) {
                        ctx.set(x, merlonY, z, pal.stoneMid, StructureCellTag::Merlon);
                    }
                    continue;
                }

                // 3) Inner Timber Parapet Walkway (with OakLog support corbels underneath)
                if (lay.onCurtainWalkway(x, z)) {
                    const i32 walkY = lay.baseY + lay.wallH - 1;
                    ctx.set(x, walkY, z, pal.woodLight, StructureCellTag::Walkway);
                    if (((x + z) % 3) == 0) {
                        ctx.set(x, walkY - 1, z, makeTopSlab(pal.woodDark), StructureCellTag::Walkway);
                    }
                }
            }
        }

        // Optional overhanging Basalt turret roofs on the 4 corner bastions
        if (cfg.addCornerRoofs) {
            const std::array<glm::ivec2, 4> origins{{
                {lay.x0, lay.z0},
                {lay.x1 - lay.towerSz + 1, lay.z0},
                {lay.x0, lay.z1 - lay.towerSz + 1},
                {lay.x1 - lay.towerSz + 1, lay.z1 - lay.towerSz + 1},
            }};
            for (const glm::ivec2& o : origins) {
                const i32 roofBaseY = lay.baseY + lay.towerH + 1;
                for (i32 layer = 0; layer <= lay.towerSz / 2 + 1; ++layer) {
                    const i32 xMin = o.x - 1 + layer;
                    const i32 xMax = o.x + lay.towerSz - layer;
                    const i32 zMin = o.y - 1 + layer;
                    const i32 zMax = o.y + lay.towerSz - layer;
                    if (xMin > xMax || zMin > zMax) {
                        break;
                    }
                    for (i32 rz = zMin; rz <= zMax; ++rz) {
                        for (i32 rx = xMin; rx <= xMax; ++rx) {
                            const BlockId rb = (layer == 0) ? makeSlab(pal.roof) : pal.roof;
                            ctx.set(rx, roofBaseY + layer, rz, rb, StructureCellTag::Roof);
                        }
                    }
                }
            }
        }
    }
};

// ============================================================================
// PASS 3: Context Rules
// - Opens arched timber-framed Gatehouse where a road intersects a curtain wall
//   (or centered on the front -Z wall by default).
// - Fills enclosed interior courtyard with cobblestone walkways & central well.
// ============================================================================
class ContextRulesPass final : public IStructurePass {
public:
    [[nodiscard]] const char* name() const noexcept override { return "Pass3_ContextRules"; }

    void execute(StructureBuildContext& ctx) const override {
        if (ctx.stroke.kind == StructureKind::Farmland) {
            runFarmlandPass3(ctx);
            return;
        }
        if (ctx.stroke.kind == StructureKind::MedievalVillage) {
            runVillagePass3(ctx);
            return;
        }
        if (ctx.stroke.kind != StructureKind::MedievalCastle) {
            return;
        }
        const auto& pal = ctx.rules.palette;
        const auto& cfg = ctx.rules.castle;

        if (ctx.stroke.waypoints.size() >= 2U) {
            const PolyCastleLayout lay = computePolyCastleLayout(ctx);
            if (!lay.valid) {
                return;
            }
            // 1) Carve an arched gatehouse at the midpoint of the longest wall segment
            std::size_t bestSeg = 0U;
            f32 bestLen = -1.0f;
            for (std::size_t i = 0; i < lay.segments.size(); ++i) {
                if (lay.segments[i].length > bestLen) {
                    bestLen = lay.segments[i].length;
                    bestSeg = i;
                }
            }
            if (bestLen >= static_cast<f32>(lay.towerHalf * 2 + cfg.gateWidth + 2)) {
                const auto& seg = lay.segments[bestSeg];
                const glm::vec2 mid = (seg.a + seg.b) * 0.5f;
                const glm::vec2 dir = (seg.b - seg.a) / std::max(seg.length, 1e-4f);
                const f32 halfW = static_cast<f32>(std::max(1, cfg.gateWidth)) * 0.5f;
                const i32 gateH = std::clamp(cfg.gateHeight, 2, lay.wallH - 1);

                for (i32 z = lay.minZ; z <= lay.maxZ; ++z) {
                    for (i32 x = lay.minX; x <= lay.maxX; ++x) {
                        if (!lay.onUniformWall(x, z)) {
                            continue;
                        }
                        const glm::vec2 p{static_cast<f32>(x) + 0.5f, static_cast<f32>(z) + 0.5f};
                        const glm::vec2 rel = p - mid;
                        const f32 along = std::abs(rel.x * dir.x + rel.y * dir.y);
                        const f32 perp = lay.distToSegment(p, seg);
                        if (perp <= lay.wallHalf + 0.5f && along <= halfW) {
                            for (i32 dy = 1; dy <= gateH; ++dy) {
                                ctx.eraseToAir(x, lay.baseY + dy, z, StructureCellTag::GateOpening);
                            }
                            ctx.set(x, lay.baseY + gateH + 1, z, pal.woodDark, StructureCellTag::Wall);
                            ctx.set(x, lay.baseY, z, pal.stoneDark, StructureCellTag::Courtyard);
                        } else if (perp <= lay.wallHalf + 0.5f && along <= halfW + 1.15f) {
                            for (i32 dy = 1; dy <= gateH + 1; ++dy) {
                                ctx.set(x, lay.baseY + dy, z, pal.woodDark, StructureCellTag::Wall);
                            }
                        }
                    }
                }
            }

            // 2) If closed loop, pave enclosed interior courtyard & place central well at centroid
            if (lay.closedLoop && cfg.fillCourtyard) {
                glm::vec2 centroid{0.0f};
                for (const glm::ivec2& n : lay.nodes) {
                    centroid += glm::vec2{static_cast<f32>(n.x), static_cast<f32>(n.y)};
                }
                centroid /= static_cast<f32>(lay.nodes.size());
                const i32 cx = static_cast<i32>(std::lround(centroid.x));
                const i32 cz = static_cast<i32>(std::lround(centroid.y));

                for (i32 z = lay.minZ; z <= lay.maxZ; ++z) {
                    for (i32 x = lay.minX; x <= lay.maxX; ++x) {
                        if (lay.inAnyTower(x, z) || lay.onUniformWall(x, z)) {
                            continue;
                        }
                        if (!lay.pointInPolygon(static_cast<f32>(x) + 0.5f, static_cast<f32>(z) + 0.5f)) {
                            continue;
                        }
                        if (std::abs(x - cx) <= 1 || std::abs(z - cz) <= 1) {
                            const BlockId pave = (ctx.seed.float01(x, lay.baseY, z, 303U) < 0.35f)
                                ? makeSlab(pal.stoneLight)
                                : makeSlab(pal.stoneMid);
                            ctx.set(x, lay.baseY, z, pave, StructureCellTag::Courtyard);
                        }
                    }
                }

                // Place central well if centroid is well inside the polygon
                bool wellFits = true;
                for (i32 dz = -2; dz <= 2 && wellFits; ++dz) {
                    for (i32 dx = -2; dx <= 2 && wellFits; ++dx) {
                        if (lay.inAnyTower(cx + dx, cz + dz) || lay.onUniformWall(cx + dx, cz + dz) ||
                            !lay.pointInPolygon(static_cast<f32>(cx + dx) + 0.5f, static_cast<f32>(cz + dz) + 0.5f)) {
                            wellFits = false;
                        }
                    }
                }
                if (wellFits) {
                    for (i32 dz = -1; dz <= 1; ++dz) {
                        for (i32 dx = -1; dx <= 1; ++dx) {
                            if (dx == 0 && dz == 0) {
                                ctx.eraseToAir(cx, lay.baseY + 1, cz, StructureCellTag::Courtyard);
                                continue;
                            }
                            ctx.set(cx + dx, lay.baseY + 1, cz + dz, makeSlab(pal.stoneMid), StructureCellTag::Prop);
                        }
                    }
                    ctx.set(cx - 1, lay.baseY + 2, cz, pal.woodDark, StructureCellTag::Prop);
                    ctx.set(cx - 1, lay.baseY + 3, cz, pal.woodDark, StructureCellTag::Prop);
                    ctx.set(cx + 1, lay.baseY + 2, cz, pal.woodDark, StructureCellTag::Prop);
                    ctx.set(cx + 1, lay.baseY + 3, cz, pal.woodDark, StructureCellTag::Prop);
                    for (i32 dz = -1; dz <= 1; ++dz) {
                        for (i32 dx = -1; dx <= 1; ++dx) {
                            ctx.set(cx + dx, lay.baseY + 4, cz + dz, makeSlab(pal.roof), StructureCellTag::Roof);
                        }
                    }
                }
            }
            return;
        }

        const CastleLayout lay = computeCastleLayout(ctx);
        if (!lay.valid) {
            return;
        }

        // 1) Gatehouse carving (either from roadEntriesXZ or default front wall center)
        std::vector<glm::ivec2> gates = ctx.stroke.roadEntriesXZ;
        if (gates.empty()) {
            gates.push_back(glm::ivec2{(lay.x0 + lay.x1) / 2, lay.z0 + 1});
        }

        const i32 halfW = std::max(1, cfg.gateWidth / 2);
        const i32 gateH = std::clamp(cfg.gateHeight, 2, lay.wallH - 1);

        for (const glm::ivec2& g : gates) {
            const bool onFrontOrBack = (std::abs(g.y - (lay.z0 + 1)) <= 2) || (std::abs(g.y - (lay.z1 - 1)) <= 2);
            if (onFrontOrBack) {
                const i32 wz = (std::abs(g.y - (lay.z0 + 1)) <= std::abs(g.y - (lay.z1 - 1)))
                    ? (lay.z0 + 1)
                    : (lay.z1 - 1);
                const i32 cx = std::clamp(g.x, lay.x0 + lay.towerSz + halfW, lay.x1 - lay.towerSz - halfW);
                if (cx - halfW < lay.x0 + lay.towerSz || cx + halfW > lay.x1 - lay.towerSz) {
                    continue;
                }
                for (i32 dx = -halfW; dx <= halfW; ++dx) {
                    for (i32 dy = 1; dy <= gateH; ++dy) {
                        // Arched upper corners with Limestone top slabs
                        if (dy == gateH && std::abs(dx) == halfW) {
                            ctx.set(cx + dx, lay.baseY + dy, wz, makeTopSlab(pal.stoneLight), StructureCellTag::Wall);
                        } else {
                            ctx.eraseToAir(cx + dx, lay.baseY + dy, wz, StructureCellTag::GateOpening);
                        }
                    }
                    // Timber portcullis lintel above gate
                    ctx.set(cx + dx, lay.baseY + gateH + 1, wz, pal.woodDark, StructureCellTag::Wall);
                    ctx.set(cx + dx, lay.baseY, wz, pal.stoneDark, StructureCellTag::Courtyard);
                }
                // Flanking timber gateposts
                for (i32 dy = 1; dy <= gateH + 1; ++dy) {
                    ctx.set(cx - halfW - 1, lay.baseY + dy, wz, pal.woodDark, StructureCellTag::Wall);
                    ctx.set(cx + halfW + 1, lay.baseY + dy, wz, pal.woodDark, StructureCellTag::Wall);
                }
            } else {
                const i32 wx = (std::abs(g.x - (lay.x0 + 1)) <= std::abs(g.x - (lay.x1 - 1)))
                    ? (lay.x0 + 1)
                    : (lay.x1 - 1);
                const i32 cz = std::clamp(g.y, lay.z0 + lay.towerSz + halfW, lay.z1 - lay.towerSz - halfW);
                if (cz - halfW < lay.z0 + lay.towerSz || cz + halfW > lay.z1 - lay.towerSz) {
                    continue;
                }
                for (i32 dz = -halfW; dz <= halfW; ++dz) {
                    for (i32 dy = 1; dy <= gateH; ++dy) {
                        if (dy == gateH && std::abs(dz) == halfW) {
                            ctx.set(wx, lay.baseY + dy, cz + dz, makeTopSlab(pal.stoneLight), StructureCellTag::Wall);
                        } else {
                            ctx.eraseToAir(wx, lay.baseY + dy, cz + dz, StructureCellTag::GateOpening);
                        }
                    }
                    ctx.set(wx, lay.baseY + gateH + 1, cz + dz, pal.woodDark, StructureCellTag::Wall);
                    ctx.set(wx, lay.baseY, cz + dz, pal.stoneDark, StructureCellTag::Courtyard);
                }
            }
        }

        // 2) Enclosed Courtyard Paving & Central Stone Well
        if (cfg.fillCourtyard) {
            const i32 ix0 = lay.x0 + 2;
            const i32 ix1 = lay.x1 - 2;
            const i32 iz0 = lay.z0 + 2;
            const i32 iz1 = lay.z1 - 2;
            const i32 midX = (lay.x0 + lay.x1) / 2;
            const i32 midZ = (lay.z0 + lay.z1) / 2;

            for (i32 z = iz0; z <= iz1; ++z) {
                for (i32 x = ix0; x <= ix1; ++x) {
                    if (lay.inCornerTower(x, z)) {
                        continue;
                    }
                    const bool onCrossPath = (std::abs(x - midX) <= 1) || (std::abs(z - midZ) <= 1);
                    if (onCrossPath) {
                        const BlockId pave = (ctx.seed.float01(x, lay.baseY, z, 303U) < 0.35f)
                            ? makeSlab(pal.stoneLight)
                            : makeSlab(pal.stoneMid);
                        ctx.set(x, lay.baseY, z, pave, StructureCellTag::Courtyard);
                    }
                }
            }

            // Central courtyard stone well if interior is roomy enough (>= 7x7)
            if ((ix1 - ix0) >= 6 && (iz1 - iz0) >= 6) {
                for (i32 dz = -1; dz <= 1; ++dz) {
                    for (i32 dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dz == 0) {
                            ctx.eraseToAir(midX, lay.baseY + 1, midZ, StructureCellTag::Courtyard);
                            continue;
                        }
                        ctx.set(midX + dx, lay.baseY + 1, midZ + dz, makeSlab(pal.stoneMid), StructureCellTag::Prop);
                    }
                }
                // Timber well posts + Basalt roof cap
                ctx.set(midX - 1, lay.baseY + 2, midZ, pal.woodDark, StructureCellTag::Prop);
                ctx.set(midX - 1, lay.baseY + 3, midZ, pal.woodDark, StructureCellTag::Prop);
                ctx.set(midX + 1, lay.baseY + 2, midZ, pal.woodDark, StructureCellTag::Prop);
                ctx.set(midX + 1, lay.baseY + 3, midZ, pal.woodDark, StructureCellTag::Prop);
                for (i32 dz = -1; dz <= 1; ++dz) {
                    for (i32 dx = -1; dx <= 1; ++dx) {
                        ctx.set(midX + dx, lay.baseY + 4, midZ + dz, makeSlab(pal.roof), StructureCellTag::Roof);
                    }
                }
            }
        }
    }
};

// ============================================================================
// PASS 4: Weathering & Props
// - Deterministic moss creep near base & piers (MossyStone)
// - Subtle stone edge chipping on merlons (bottom_slab)
// - Wooden supply crates/barrels (OakLog/BirchLog) inside courtyard corners
// ============================================================================
class WeatheringAndPropsPass final : public IStructurePass {
public:
    [[nodiscard]] const char* name() const noexcept override { return "Pass4_WeatheringAndProps"; }

    void execute(StructureBuildContext& ctx) const override {
        if (ctx.stroke.kind == StructureKind::Farmland) {
            runFarmlandPass4(ctx);
            return;
        }
        if (ctx.stroke.kind == StructureKind::MedievalVillage) {
            runVillagePass4(ctx);
            return;
        }
        if (ctx.stroke.kind != StructureKind::MedievalCastle) {
            return;
        }
        const auto& pal = ctx.rules.palette;
        const auto& cfg = ctx.rules.castle;
        const i32 baseY = (ctx.stroke.waypoints.size() >= 2U)
            ? ctx.stroke.waypoints.front().y
            : ctx.stroke.minCorner().y;

        // 1) Moss creep & subtle weathered merlon chipping (works for BOTH rect & polyline castles!)
        for (auto& [pos, cell] : ctx.staged) {
            if (!isSolidBlock(cell.block)) {
                continue;
            }
            const bool isStoneClass = (baseBlock(cell.block) == pal.stoneDark ||
                                       baseBlock(cell.block) == pal.stoneMid ||
                                       baseBlock(cell.block) == pal.stoneCracked ||
                                       baseBlock(cell.block) == pal.stoneLight);
            if (!isStoneClass) {
                continue;
            }

            if (cell.tag == StructureCellTag::PierSupport ||
                cell.tag == StructureCellTag::Foundation ||
                ((cell.tag == StructureCellTag::Wall || cell.tag == StructureCellTag::Tower) && pos.y <= baseY + 1)) {
                const f32 heightFactor = (pos.y <= baseY) ? 1.10f : 0.45f;
                if (ctx.seed.float01(pos.x, pos.y, pos.z, 401U) < cfg.mossChance * heightFactor) {
                    cell.block = isSlab(cell.block) ? makeSlab(pal.moss) : pal.moss;
                }
            } else if ((cell.tag == StructureCellTag::Wall || cell.tag == StructureCellTag::Tower) &&
                       baseBlock(cell.block) == pal.stoneMid && !isSlab(cell.block)) {
                // Subtle Pass 4 cracked stone brick weathering on upper walls
                if (ctx.seed.float01(pos.x, pos.y, pos.z, 419U) < 0.08f) {
                    cell.block = pal.stoneCracked;
                }
            } else if (cell.tag == StructureCellTag::Merlon && !isSlab(cell.block)) {
                if (ctx.seed.float01(pos.x, pos.y, pos.z, 409U) < cfg.chipChance) {
                    cell.block = makeSlab(pal.stoneCracked);
                }
            }
        }

        if (ctx.stroke.waypoints.size() >= 2U) {
            return;
        }
        const CastleLayout lay = computeCastleLayout(ctx);
        if (!lay.valid) {
            return;
        }

        // 2) Wooden crate/barrel prop clusters tucked against inner courtyard wall
        const std::array<glm::ivec2, 4> propSpots{{
            {lay.x0 + lay.towerSz, lay.z0 + 2},
            {lay.x1 - lay.towerSz, lay.z0 + 2},
            {lay.x0 + lay.towerSz, lay.z1 - 2},
            {lay.x1 - lay.towerSz, lay.z1 - 2},
        }};
        for (const glm::ivec2& sp : propSpots) {
            if (sp.x <= lay.x0 + 2 || sp.x >= lay.x1 - 2 || sp.y <= lay.z0 + 2 || sp.y >= lay.z1 - 2) {
                continue;
            }
            if (ctx.seed.float01(sp.x, lay.baseY + 1, sp.y, 433U) < 0.65f) {
                ctx.set(sp.x, lay.baseY + 1, sp.y, pal.woodDark, StructureCellTag::Prop);
                if (ctx.seed.float01(sp.x, lay.baseY + 2, sp.y, 439U) < 0.45f) {
                    ctx.set(sp.x, lay.baseY + 2, sp.y, makeSlab(pal.woodLight), StructureCellTag::Prop);
                }
            }
        }
    }
};

} // namespace

u32 StructureSeed::hashAt(i32 wx, i32 wy, i32 wz, u32 salt) const noexcept {
    u64 h = worldSeed ^ splitMix64(strokeId + 1ULL);
    h ^= splitMix64(static_cast<u64>(static_cast<u32>(wx)) * 73856093ULL);
    h ^= splitMix64(static_cast<u64>(static_cast<u32>(wy)) * 19349663ULL);
    h ^= splitMix64(static_cast<u64>(static_cast<u32>(wz)) * 83492791ULL);
    h ^= splitMix64(static_cast<u64>(salt) * 2654435761ULL);
    return static_cast<u32>(splitMix64(h) & 0xFFFFFFFFULL);
}

f32 StructureSeed::float01(i32 wx, i32 wy, i32 wz, u32 salt) const noexcept {
    return static_cast<f32>(hashAt(wx, wy, wz, salt) & 0x00FFFFFFU) / static_cast<f32>(0x01000000U);
}

i32 StructureSeed::rangeInt(i32 wx, i32 wy, i32 wz, i32 minVal, i32 maxVal, u32 salt) const noexcept {
    if (maxVal <= minVal) {
        return minVal;
    }
    const u32 span = static_cast<u32>(maxVal - minVal + 1);
    return minVal + static_cast<i32>(hashAt(wx, wy, wz, salt) % span);
}

void StructureBuildContext::set(i32 x, i32 y, i32 z, BlockId block, StructureCellTag tag) {
    staged[glm::ivec3{x, y, z}] = StagedVoxel{block, tag};
}

void StructureBuildContext::eraseToAir(i32 x, i32 y, i32 z, StructureCellTag tag) {
    staged[glm::ivec3{x, y, z}] = StagedVoxel{BlockId::Air, tag};
}

BlockId StructureBuildContext::getEffective(i32 x, i32 y, i32 z) const {
    if (const auto it = staged.find(glm::ivec3{x, y, z}); it != staged.end()) {
        return it->second.block;
    }
    return queryTerrain ? queryTerrain(x, y, z) : BlockId::Air;
}

StructureCellTag StructureBuildContext::getTag(i32 x, i32 y, i32 z) const noexcept {
    if (const auto it = staged.find(glm::ivec3{x, y, z}); it != staged.end()) {
        return it->second.tag;
    }
    return StructureCellTag::None;
}

ProceduralStructurePipeline::ProceduralStructurePipeline()
    : passes_{
          std::make_unique<TerrainSupportPass>(),
          std::make_unique<StructureShellPass>(),
          std::make_unique<ContextRulesPass>(),
          std::make_unique<WeatheringAndPropsPass>(),
      } {}

StructureBakeOutput ProceduralStructurePipeline::generateOutput(
    const ZoneStroke& stroke,
    const StructureRuleSet& rules,
    u64 worldSeed,
    const StructureBuildContext::TerrainQueryFn& queryTerrain,
    const std::vector<ZoneStroke>* existingStrokes) const {
    StructureBuildContext ctx{};
    ctx.stroke = stroke;
    ctx.rules = stroke.useCustomRules ? stroke.rulesOverride : rules;
    ctx.seed = StructureSeed{worldSeed, stroke.strokeId ^ splitMix64(stroke.seedOffset * 0x9E3779B97F4A7C15ULL)};
    ctx.queryTerrain = queryTerrain;
    ctx.existingStrokes = existingStrokes;

    for (const auto& pass : passes_) {
        if (pass) {
            pass->execute(ctx);
        }
    }

    StructureBakeOutput out{};
    out.voxels.reserve(ctx.staged.size());
    for (const auto& [pos, cell] : ctx.staged) {
        out.voxels.push_back(VoxelEdit{pos, cell.block});
    }
    std::sort(out.voxels.begin(), out.voxels.end(), [](const VoxelEdit& a, const VoxelEdit& b) noexcept {
        if (a.pos.y != b.pos.y) return a.pos.y < b.pos.y;
        if (a.pos.z != b.pos.z) return a.pos.z < b.pos.z;
        return a.pos.x < b.pos.x;
    });

    out.crops = std::move(ctx.cropSpawns);
    std::sort(out.crops.begin(), out.crops.end(), [](const CropSpawnIntent& a, const CropSpawnIntent& b) noexcept {
        if (a.soilPos.y != b.soilPos.y) return a.soilPos.y < b.soilPos.y;
        if (a.soilPos.z != b.soilPos.z) return a.soilPos.z < b.soilPos.z;
        return a.soilPos.x < b.soilPos.x;
    });
    out.props = std::move(ctx.propSpawns);
    return out;
}

std::vector<VoxelEdit> ProceduralStructurePipeline::generate(
    const ZoneStroke& stroke,
    const StructureRuleSet& rules,
    u64 worldSeed,
    const StructureBuildContext::TerrainQueryFn& queryTerrain) const {
    return generateOutput(stroke, rules, worldSeed, queryTerrain, nullptr).voxels;
}

std::size_t StructureHistory::commitStroke(
    const ZoneStroke& stroke,
    const std::vector<VoxelEdit>& edits,
    const GetBlockFn& getBlock,
    const SetBlockFn& setBlock) {
    StructureBakeOutput out{};
    out.voxels = edits;
    return commitOutput(stroke, out, getBlock, setBlock, nullptr);
}

std::size_t StructureHistory::commitOutput(
    const ZoneStroke& stroke,
    const StructureBakeOutput& output,
    const GetBlockFn& getBlock,
    const SetBlockFn& setBlock,
    const SideEffectApplyFn& applySideEffects) {
    BakedStrokeTransaction tx{};
    tx.stroke = stroke;
    tx.records.reserve(output.voxels.size());

    std::size_t changed = 0U;
    for (const VoxelEdit& e : output.voxels) {
        const BlockId prev = getBlock ? getBlock(e.pos.x, e.pos.y, e.pos.z) : BlockId::Air;
        if (prev == e.block) {
            continue;
        }
        if (setBlock && setBlock(e.pos.x, e.pos.y, e.pos.z, e.block)) {
            tx.records.push_back(VoxelUndoRecord{e.pos, prev, e.block});
            ++changed;
        }
    }

    tx.spawnedCrops = output.crops;
    tx.spawnedProps = output.props;
    if (applySideEffects && (!tx.spawnedCrops.empty() || !tx.spawnedProps.empty())) {
        applySideEffects(tx.spawnedCrops, tx.spawnedProps);
    }

    if (!tx.records.empty() || !tx.spawnedCrops.empty() || !tx.spawnedProps.empty()) {
        undoStack_.push_back(std::move(tx));
        redoStack_.clear();
    }
    return changed;
}

std::size_t StructureHistory::undo(
    const SetBlockFn& setBlock,
    const SideEffectRevertFn& revertSideEffects) {
    if (undoStack_.empty() || !setBlock) {
        return 0U;
    }
    BakedStrokeTransaction tx = std::move(undoStack_.back());
    undoStack_.pop_back();

    if (revertSideEffects && (!tx.spawnedCrops.empty() || !tx.spawnedProps.empty())) {
        revertSideEffects(tx.spawnedCrops, tx.spawnedProps);
    }

    std::size_t reverted = 0U;
    for (auto it = tx.records.rbegin(); it != tx.records.rend(); ++it) {
        if (setBlock(it->pos.x, it->pos.y, it->pos.z, it->before)) {
            ++reverted;
        }
    }
    redoStack_.push_back(std::move(tx));
    return reverted;
}

std::size_t StructureHistory::redo(
    const SetBlockFn& setBlock,
    const SideEffectApplyFn& applySideEffects) {
    if (redoStack_.empty() || !setBlock) {
        return 0U;
    }
    BakedStrokeTransaction tx = std::move(redoStack_.back());
    redoStack_.pop_back();

    std::size_t applied = 0U;
    for (const VoxelUndoRecord& rec : tx.records) {
        if (setBlock(rec.pos.x, rec.pos.y, rec.pos.z, rec.after)) {
            ++applied;
        }
    }
    if (applySideEffects && (!tx.spawnedCrops.empty() || !tx.spawnedProps.empty())) {
        applySideEffects(tx.spawnedCrops, tx.spawnedProps);
    }
    undoStack_.push_back(std::move(tx));
    return applied;
}

std::size_t StructureHistory::updateStrokeAt(
    std::size_t strokeIndex,
    const ZoneStroke& updatedStroke,
    const std::function<StructureBakeOutput(const ZoneStroke&)>& generateOutput,
    const GetBlockFn& getBlock,
    const SetBlockFn& setBlock,
    const SideEffectApplyFn& applySideEffects,
    const SideEffectRevertFn& revertSideEffects) {
    if (strokeIndex >= undoStack_.size() || !generateOutput || !setBlock) {
        return 0U;
    }

    // 1) Revert existing side-effects and voxels cleanly
    BakedStrokeTransaction& tx = undoStack_[strokeIndex];
    if (revertSideEffects && (!tx.spawnedCrops.empty() || !tx.spawnedProps.empty())) {
        revertSideEffects(tx.spawnedCrops, tx.spawnedProps);
    }
    for (auto it = tx.records.rbegin(); it != tx.records.rend(); ++it) {
        setBlock(it->pos.x, it->pos.y, it->pos.z, it->before);
    }

    // 2) Re-generate with the updated stroke (preserving strokeId -> deterministic seed!)
    const StructureBakeOutput newOut = generateOutput(updatedStroke);

    // 3) Re-apply and record fresh before/after diffs
    tx.stroke = updatedStroke;
    tx.records.clear();
    tx.records.reserve(newOut.voxels.size());

    std::size_t changed = 0U;
    for (const VoxelEdit& e : newOut.voxels) {
        const BlockId prev = getBlock ? getBlock(e.pos.x, e.pos.y, e.pos.z) : BlockId::Air;
        if (prev == e.block) {
            continue;
        }
        if (setBlock(e.pos.x, e.pos.y, e.pos.z, e.block)) {
            tx.records.push_back(VoxelUndoRecord{e.pos, prev, e.block});
            ++changed;
        }
    }
    tx.spawnedCrops = newOut.crops;
    tx.spawnedProps = newOut.props;
    if (applySideEffects && (!tx.spawnedCrops.empty() || !tx.spawnedProps.empty())) {
        applySideEffects(tx.spawnedCrops, tx.spawnedProps);
    }
    redoStack_.clear();
    return changed;
}

std::size_t StructureHistory::removeStrokeAt(
    std::size_t strokeIndex,
    const SetBlockFn& setBlock,
    const SideEffectRevertFn& revertSideEffects) {
    if (strokeIndex >= undoStack_.size() || !setBlock) {
        return 0U;
    }
    BakedStrokeTransaction tx = std::move(undoStack_[strokeIndex]);
    undoStack_.erase(undoStack_.begin() + static_cast<std::ptrdiff_t>(strokeIndex));

    if (revertSideEffects && (!tx.spawnedCrops.empty() || !tx.spawnedProps.empty())) {
        revertSideEffects(tx.spawnedCrops, tx.spawnedProps);
    }
    std::size_t reverted = 0U;
    for (auto it = tx.records.rbegin(); it != tx.records.rend(); ++it) {
        if (setBlock(it->pos.x, it->pos.y, it->pos.z, it->before)) {
            ++reverted;
        }
    }
    redoStack_.push_back(std::move(tx));
    return reverted;
}

std::vector<PlannedWorldSettlement> planWorldSettlementsInRegion(
    i32 regionX,
    i32 regionZ,
    u64 worldSeed,
    const std::function<i32(i32 wx, i32 wz)>& sampleSurfaceHeight,
    const std::function<BiomeId(f32 wx, f32 wz)>& sampleBiome,
    const std::function<bool(f32 wx, f32 wz)>& hasWaterAt) {
    std::vector<PlannedWorldSettlement> out;
    if (!sampleSurfaceHeight || !sampleBiome || !hasWaterAt) {
        return out;
    }

    auto isHabitableBiome = [](BiomeId b) noexcept -> bool {
        switch (b) {
            case BiomeId::Meadow:
            case BiomeId::FlowerValley:
            case BiomeId::TemperateForest:
            case BiomeId::AutumnForest:
            case BiomeId::Savanna:
            case BiomeId::Taiga:
            case BiomeId::HighlandMoor:
                return true;
            default:
                return false;
        }
    };

    const u64 regionKey = splitMix64(
        worldSeed ^
        (static_cast<u64>(static_cast<u32>(regionX)) * 73856093ULL) ^
        (static_cast<u64>(static_cast<u32>(regionZ)) * 83492791ULL));

    // Try 4 deterministic candidate anchors inside this 384m x 384m macro region
    for (u32 attempt = 0U; attempt < 4U; ++attempt) {
        const u64 h = splitMix64(regionKey + attempt * 0x9E3779B97F4A7C15ULL);
        const i32 ox = 48 + static_cast<i32>(h % static_cast<u64>(kSettlementRegionSize - 96));
        const i32 oz = 48 + static_cast<i32>((h >> 20U) % static_cast<u64>(kSettlementRegionSize - 96));
        const i32 cx = regionX * kSettlementRegionSize + ox;
        const i32 cz = regionZ * kSettlementRegionSize + oz;

        const BiomeId biome = sampleBiome(static_cast<f32>(cx), static_cast<f32>(cz));
        if (!isHabitableBiome(biome)) {
            continue;
        }

        // Sample 5x5 height grid across 28x28 footprint to evaluate terrain flatness & reject water/cliffs
        i32 minH = 10000;
        i32 maxH = -10000;
        i32 sumH = 0;
        bool wet = false;
        for (i32 dz = -14; dz <= 14 && !wet; dz += 7) {
            for (i32 dx = -14; dx <= 14; dx += 7) {
                const i32 sx = cx + dx;
                const i32 sz = cz + dz;
                if (hasWaterAt(static_cast<f32>(sx), static_cast<f32>(sz))) {
                    wet = true;
                    break;
                }
                const i32 sh = sampleSurfaceHeight(sx, sz);
                minH = std::min(minH, sh);
                maxH = std::max(maxH, sh);
                sumH += sh;
            }
        }
        if (wet || minH <= 2) {
            continue;
        }

        const i32 avgH = sumH / 25;
        const i32 slope = maxH - minH;
        const bool isHilltop = (avgH >= 32 && slope <= 11);
        const bool isGentleValley = (slope <= 8);
        if (!isHilltop && !isGentleValley) {
            continue;
        }

        PlannedWorldSettlement plan{};
        plan.regionX = regionX;
        plan.regionZ = regionZ;
        plan.anchorPos = glm::ivec3{cx, avgH, cz};

        const u64 baseStrokeId = 0x50000000ULL ^ (regionKey & 0x0FFFFFFFULL);
        const bool chooseCastle = isHilltop && ((h >> 40U) % 100U < 45U);

        if (chooseCastle) {
            plan.primaryKind = StructureKind::MedievalCastle;
            const i32 halfW = 9 + static_cast<i32>((h >> 48U) % 4U); // 18..24m hilltop keep
            const i32 baseY = maxH; // Sit flush on summit, Pass 1 automatically drops stone piers down slopes!
            ZoneStroke castle{};
            castle.strokeId = baseStrokeId;
            castle.kind = StructureKind::MedievalCastle;
            castle.closedLoop = true;
            castle.waypoints = {
                glm::ivec3{cx - halfW, baseY, cz - halfW},
                glm::ivec3{cx + halfW, baseY, cz - halfW},
                glm::ivec3{cx + halfW, baseY, cz + halfW},
                glm::ivec3{cx - halfW, baseY, cz + halfW},
            };
            plan.strokes.push_back(std::move(castle));
        } else {
            plan.primaryKind = StructureKind::MedievalVillage;
            const i32 halfW = 13 + static_cast<i32>((h >> 48U) % 4U); // 26..32m village
            const i32 halfD = 12 + static_cast<i32>((h >> 52U) % 4U);
            const i32 baseY = avgH + 1;

            ZoneStroke village{};
            village.strokeId = baseStrokeId;
            village.kind = StructureKind::MedievalVillage;
            village.startCorner = glm::ivec3{cx - halfW, baseY, cz - halfD};
            village.endCorner = glm::ivec3{cx + halfW, baseY, cz + halfD};
            plan.strokes.push_back(std::move(village));

            // Flanking Terraced Rice Farmland right beside the village outskirts!
            const i32 fx0 = cx + halfW + 4;
            const i32 fz0 = cz - 7;
            const i32 fH = sampleSurfaceHeight(fx0 + 7, cz);
            if (!hasWaterAt(static_cast<f32>(fx0 + 7), static_cast<f32>(cz)) && fH > 2 && std::abs(fH - avgH) <= 8) {
                ZoneStroke farm{};
                farm.strokeId = baseStrokeId + 1ULL;
                farm.kind = StructureKind::Farmland;
                farm.startCorner = glm::ivec3{fx0, fH, fz0};
                farm.endCorner = glm::ivec3{fx0 + 14, fH, fz0 + 14};
                farm.roadEntriesXZ.push_back(glm::ivec2{fx0, cz});
                plan.strokes.push_back(std::move(farm));
            }
        }

        out.push_back(std::move(plan));
        break; // At most 1 curated settlement per 384m region so the world feels organic & scenic!
    }

    return out;
}

} // namespace voxel
