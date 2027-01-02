#include "world/GroundStorageSystem.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace voxel {

namespace {

constexpr f32 kPi = 3.14159265358979323846f;

[[nodiscard]] inline bool rayIntersectsAabb(
    const glm::vec3& orig,
    const glm::vec3& dir,
    const glm::vec3& bMin,
    const glm::vec3& bMax,
    f32 maxDist,
    f32& outT) noexcept {
    f32 tMin = 0.0f;
    f32 tMax = maxDist;
    for (int axis = 0; axis < 3; ++axis) {
        const f32 o = orig[axis];
        const f32 d = dir[axis];
        if (std::abs(d) < 1e-6f) {
            if (o < bMin[axis] || o > bMax[axis]) {
                return false;
            }
        } else {
            const f32 invD = 1.0f / d;
            f32 t0 = (bMin[axis] - o) * invD;
            f32 t1 = (bMax[axis] - o) * invD;
            if (t0 > t1) {
                std::swap(t0, t1);
            }
            tMin = std::max(tMin, t0);
            tMax = std::min(tMax, t1);
            if (tMin > tMax) {
                return false;
            }
        }
    }
    if (tMin < 0.0f || tMin > maxDist) {
        return false;
    }
    outT = tMin;
    return true;
}

[[nodiscard]] inline f32 deterministicJitter(i32 x, i32 y, i32 z, u8 slot) noexcept {
    u64 h = static_cast<u64>(static_cast<u32>(x)) * 73856093ULL ^
            static_cast<u64>(static_cast<u32>(y)) * 19349663ULL ^
            static_cast<u64>(static_cast<u32>(z)) * 83492791ULL ^
            (static_cast<u64>(slot) + 1ULL) * 2654435761ULL;
    h ^= h >> 33U;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33U;
    const f32 u01 = static_cast<f32>(h & 0xFFFFULL) / 65535.0f;
    return (u01 * 2.0f - 1.0f) * 0.08f; // Subtle +-4.5 deg organic placement angle
}

} // namespace

void GroundStorageSystem::clear() noexcept {
    items_.clear();
    nextId_ = 1ULL;
}

void GroundStorageSystem::computeItemBounds(
    const PlacedGroundItem& p,
    glm::vec3& outMin,
    glm::vec3& outMax) noexcept {
    if (p.mode == GroundPlacementMode::WallLean) {
        const f32 h = (p.item.tool == ToolKind::FishingRod) ? 1.12f
                    : ((p.item.tool == ToolKind::FlintKnife || p.item.tool == ToolKind::Paintbrush) ? 0.56f : 0.90f);
        const glm::vec3 n{
            static_cast<f32>(p.wallNormal.x),
            0.0f,
            static_cast<f32>(p.wallNormal.z),
        };
        const glm::vec3 center = p.worldPos - n * 0.08f + glm::vec3{0.0f, h * 0.5f, 0.0f};
        const glm::vec3 halfExt{0.18f, h * 0.5f, 0.18f};
        outMin = center - halfExt;
        outMax = center + halfExt;
        return;
    }

    if (p.mode == GroundPlacementMode::FloorPile) {
        const u8 cnt = std::clamp<u8>(static_cast<u8>(p.item.count), 1U, kMaxGroundFloorPileCount);
        const f32 layers = std::ceil(static_cast<f32>(cnt) / 4.0f);
        const f32 pileH = std::clamp(0.14f + layers * 0.10f, 0.18f, 0.62f);
        const f32 halfXZ = (cnt >= 4U) ? 0.36f : 0.24f;
        outMin = glm::vec3{p.worldPos.x - halfXZ, p.worldPos.y, p.worldPos.z - halfXZ};
        outMax = glm::vec3{p.worldPos.x + halfXZ, p.worldPos.y + pileH, p.worldPos.z + halfXZ};
        return;
    }

    // FloorQuadrant (single flat tool/item in a 2x2 sub-block slot)
    const bool isLong = canLeanToolAgainstWall(p.item.tool);
    const f32 halfXZ = isLong ? 0.24f : 0.18f;
    const f32 height = isLong ? 0.14f : 0.16f;
    outMin = glm::vec3{p.worldPos.x - halfXZ, p.worldPos.y, p.worldPos.z - halfXZ};
    outMax = glm::vec3{p.worldPos.x + halfXZ, p.worldPos.y + height, p.worldPos.z + halfXZ};
}

GroundPlacementPreview GroundStorageSystem::resolvePlacement(
    const BlockHit& hit,
    const glm::vec3& hitPoint,
    const HotbarItem& heldItem,
    f32 playerYawRad,
    const BlockQueryFn& blockFn,
    const SurfaceTopYFn& surfaceTopYFn) const {
    GroundPlacementPreview out{};
    if (!canPlaceItemOnGround(heldItem)) {
        out.failReason = "ITEM CANNOT BE PLACED ON GROUND";
        return out;
    }

    // =========================================================================
    // CASE A: Vertical Wall Side Face -> Lean Tool Upright Against Wall (2 slots: Left / Right)
    // =========================================================================
    if (hit.faceNormal.y == 0) {
        if (!canLeanToolAgainstWall(heldItem.tool)) {
            out.failReason = "ONLY TOOLS & WEAPONS CAN LEAN AGAINST WALLS";
            return out;
        }
        const glm::ivec3 cellPos = hit.blockPos + hit.faceNormal;
        if (isSolidBlock(blockFn(cellPos.x, cellPos.y, cellPos.z))) {
            out.failReason = "SPACE AGAINST WALL IS BLOCKED";
            return out;
        }
        // Require a solid floor (full block, slab, stair, etc.) directly beneath `cellPos`
        const glm::ivec3 floorPos = cellPos + glm::ivec3{0, -1, 0};
        const BlockId floorBlk = blockFn(floorPos.x, floorPos.y, floorPos.z);
        if (!isSolidBlock(floorBlk)) {
            out.failReason = "NEED SOLID FLOOR BELOW WALL TO LEAN TOOL";
            return out;
        }

        // Cannot lean a tool inside a cell that already holds a FloorPile
        for (const PlacedGroundItem& existing : items_) {
            if (existing.cellPos == cellPos && existing.mode == GroundPlacementMode::FloorPile) {
                out.failReason = "SPACE OCCUPIED BY RESOURCE PILE";
                return out;
            }
        }

        const f32 floorY = surfaceTopYFn(floorPos, floorBlk);
        const glm::vec3 n{
            static_cast<f32>(hit.faceNormal.x),
            0.0f,
            static_cast<f32>(hit.faceNormal.z),
        };
        const glm::vec3 tangent{-n.z, 0.0f, n.x};
        const glm::vec3 cellCenter{
            static_cast<f32>(cellPos.x) + 0.5f,
            floorY,
            static_cast<f32>(cellPos.z) + 0.5f,
        };
        const f32 hitAlongT = glm::dot(hitPoint - cellCenter, tangent);
        const u8 preferredSlot = (hitAlongT >= 0.0f) ? 1U : 0U;

        auto isWallSlotTaken = [&](u8 slotIdx) noexcept -> bool {
            for (const PlacedGroundItem& existing : items_) {
                if (existing.cellPos == cellPos &&
                    existing.mode == GroundPlacementMode::WallLean &&
                    existing.wallNormal == hit.faceNormal &&
                    existing.slotIndex == slotIdx) {
                    return true;
                }
            }
            return false;
        };

        u8 chosenSlot = preferredSlot;
        if (isWallSlotTaken(chosenSlot)) {
            const u8 altSlot = (chosenSlot == 0U) ? 1U : 0U;
            if (isWallSlotTaken(altSlot)) {
                out.failReason = "WALL SLOTS FULL (MAX 2 TOOLS PER WALL BLOCK)";
                return out;
            }
            chosenSlot = altSlot;
        }

        const f32 lateralSign = (chosenSlot == 0U) ? -1.0f : 1.0f;
        const f32 lateralOffset = lateralSign * 0.22f;
        // Wall surface sits at `cellCenter - 0.5 * n`. Place handle foot 0.21m out from wall along +n
        // so leaning ~14 degrees backward toward -n rests the tool head flush against the wall face!
        const glm::vec3 wallPlanePos = cellCenter - n * 0.5f;
        const f32 baseStandOff = (heldItem.tool == ToolKind::FishingRod) ? 0.25f
                               : ((heldItem.tool == ToolKind::FlintKnife || heldItem.tool == ToolKind::Paintbrush) ? 0.14f : 0.21f);
        const glm::vec3 worldPos = wallPlanePos + n * baseStandOff + tangent * lateralOffset;

        out.valid = true;
        out.cellPos = cellPos;
        out.supportPos = hit.blockPos;
        out.floorSupportPos = floorPos;
        out.wallNormal = hit.faceNormal;
        out.worldPos = worldPos;
        out.yawRad = std::atan2(n.x, n.z) + deterministicJitter(cellPos.x, cellPos.y, cellPos.z, chosenSlot) * 0.4f;
        out.slotIndex = chosenSlot;
        out.mode = GroundPlacementMode::WallLean;
        out.promptLabel = "LEAN AGAINST WALL";

        PlacedGroundItem tmp{};
        tmp.mode = GroundPlacementMode::WallLean;
        tmp.wallNormal = hit.faceNormal;
        tmp.worldPos = worldPos;
        tmp.item = heldItem;
        computeItemBounds(tmp, out.previewBoxMin, out.previewBoxMax);
        return out;
    }

    // =========================================================================
    // CASE B: Horizontal Floor / Top Face (normal.y == +1)
    // =========================================================================
    if (hit.faceNormal.y != 1) {
        out.failReason = "AIM AT FLOOR OR WALL TO PLACE ITEM";
        return out;
    }

    const glm::ivec3 cellPos = hit.blockPos + glm::ivec3{0, 1, 0};
    if (isSolidBlock(blockFn(cellPos.x, cellPos.y, cellPos.z))) {
        out.failReason = "SURFACE IS BLOCKED";
        return out;
    }
    const f32 surfaceY = surfaceTopYFn(hit.blockPos, hit.block);

    // Check existing occupants in `cellPos`
    const PlacedGroundItem* existingPile = nullptr;
    bool hasAnyQuadrantOrWall = false;
    std::array<bool, 4> quadUsed{{false, false, false, false}};
    for (const PlacedGroundItem& existing : items_) {
        if (existing.cellPos != cellPos) {
            continue;
        }
        if (existing.mode == GroundPlacementMode::FloorPile) {
            existingPile = &existing;
        } else {
            hasAnyQuadrantOrWall = true;
            if (existing.mode == GroundPlacementMode::FloorQuadrant && existing.slotIndex < 4U) {
                quadUsed[existing.slotIndex] = true;
            }
        }
    }

    // B1) Stackable Natural Resource Pile (Stick, Cobblestone, Flint, CopperNugget: up to 16 per block!)
    if (isStackableGroundResource(heldItem.tool)) {
        if (existingPile != nullptr) {
            if (existingPile->item.tool == heldItem.tool && existingPile->item.count < kMaxGroundFloorPileCount) {
                out.valid = true;
                out.addsToPileId = existingPile->id;
                out.cellPos = cellPos;
                out.supportPos = hit.blockPos;
                out.floorSupportPos = hit.blockPos;
                out.wallNormal = glm::ivec3{0, 1, 0};
                out.worldPos = existingPile->worldPos;
                out.yawRad = existingPile->yawRad;
                out.slotIndex = 0U;
                out.mode = GroundPlacementMode::FloorPile;
                out.promptLabel = "ADD TO PILE";
                PlacedGroundItem tmp = *existingPile;
                tmp.item.count = static_cast<u16>(std::min<u32>(kMaxGroundFloorPileCount, existingPile->item.count + 1U));
                computeItemBounds(tmp, out.previewBoxMin, out.previewBoxMax);
                return out;
            }
            out.failReason = (existingPile->item.tool == heldItem.tool)
                ? "RESOURCE PILE IS FULL (MAX 16)"
                : "DIFFERENT RESOURCE PILE HERE";
            return out;
        }

        if (!hasAnyQuadrantOrWall) {
            // Start a fresh centered 3D resource pile
            const glm::vec3 worldPos{
                static_cast<f32>(cellPos.x) + 0.5f,
                surfaceY,
                static_cast<f32>(cellPos.z) + 0.5f,
            };
            out.valid = true;
            out.cellPos = cellPos;
            out.supportPos = hit.blockPos;
            out.floorSupportPos = hit.blockPos;
            out.wallNormal = glm::ivec3{0, 1, 0};
            out.worldPos = worldPos;
            // Snap pile alignment cleanly to 90-degree cardinal axes (looks tidy for stick bundles!)
            out.yawRad = std::round(playerYawRad / (kPi * 0.5f)) * (kPi * 0.5f);
            out.slotIndex = 0U;
            out.mode = GroundPlacementMode::FloorPile;
            out.promptLabel = "PLACE RESOURCE PILE";
            PlacedGroundItem tmp{};
            tmp.mode = GroundPlacementMode::FloorPile;
            tmp.worldPos = worldPos;
            tmp.item = heldItem;
            tmp.item.count = 1U;
            computeItemBounds(tmp, out.previewBoxMin, out.previewBoxMax);
            return out;
        }
        // Cell already has a FloorQuadrant/WallLean item -> fall through to place in an open 2x2 corner!
    } else if (existingPile != nullptr) {
        out.failReason = "SPACE OCCUPIED BY RESOURCE PILE";
        return out;
    }

    // B2) 2x2 Floor Quadrant Slot (up to 4 items per block, snapped to exact ray-hit sub-quadrant!)
    const f32 fracX = hitPoint.x - std::floor(hitPoint.x);
    const f32 fracZ = hitPoint.z - std::floor(hitPoint.z);
    const u8 prefX = (fracX >= 0.5f) ? 1U : 0U;
    const u8 prefZ = (fracZ >= 0.5f) ? 1U : 0U;
    const u8 prefSlot = static_cast<u8>(prefZ * 2U + prefX);

    u8 chosenSlot = 255U;
    if (!quadUsed[prefSlot]) {
        chosenSlot = prefSlot;
    } else {
        for (u8 s = 0U; s < 4U; ++s) {
            if (!quadUsed[s]) {
                chosenSlot = s;
                break;
            }
        }
    }
    if (chosenSlot >= 4U) {
        out.failReason = "ALL 4 FLOOR SLOTS FULL";
        return out;
    }

    const f32 qx = ((chosenSlot & 1U) != 0U) ? 0.74f : 0.26f;
    const f32 qz = ((chosenSlot & 2U) != 0U) ? 0.74f : 0.26f;
    const glm::vec3 worldPos{
        static_cast<f32>(cellPos.x) + qx,
        surfaceY,
        static_cast<f32>(cellPos.z) + qz,
    };
    const f32 snappedYaw = std::round(playerYawRad / (kPi * 0.25f)) * (kPi * 0.25f) +
                           deterministicJitter(cellPos.x, cellPos.y, cellPos.z, chosenSlot);

    out.valid = true;
    out.cellPos = cellPos;
    out.supportPos = hit.blockPos;
    out.floorSupportPos = hit.blockPos;
    out.wallNormal = glm::ivec3{0, 1, 0};
    out.worldPos = worldPos;
    out.yawRad = snappedYaw;
    out.slotIndex = chosenSlot;
    out.mode = GroundPlacementMode::FloorQuadrant;
    out.promptLabel = "PLACE ON GROUND";

    PlacedGroundItem tmp{};
    tmp.mode = GroundPlacementMode::FloorQuadrant;
    tmp.worldPos = worldPos;
    tmp.item = heldItem;
    tmp.item.count = 1U;
    computeItemBounds(tmp, out.previewBoxMin, out.previewBoxMax);
    return out;
}

u64 GroundStorageSystem::placeFromPreview(
    const GroundPlacementPreview& preview,
    const HotbarItem& heldItem,
    const glm::vec3& paintTipColor) {
    if (!preview.valid || !canPlaceItemOnGround(heldItem)) {
        return 0ULL;
    }

    if (preview.addsToPileId != 0ULL) {
        for (PlacedGroundItem& p : items_) {
            if (p.id == preview.addsToPileId && p.mode == GroundPlacementMode::FloorPile &&
                p.item.tool == heldItem.tool && p.item.count < kMaxGroundFloorPileCount) {
                ++p.item.count;
                return p.id;
            }
        }
        return 0ULL;
    }

    PlacedGroundItem entry{};
    entry.id = nextId_++;
    entry.cellPos = preview.cellPos;
    entry.supportPos = preview.supportPos;
    entry.floorSupportPos = preview.floorSupportPos;
    entry.wallNormal = preview.wallNormal;
    entry.worldPos = preview.worldPos;
    entry.yawRad = preview.yawRad;
    entry.slotIndex = preview.slotIndex;
    entry.mode = preview.mode;
    entry.item = heldItem;
    entry.item.count = 1U;
    entry.paintTipColor = paintTipColor;
    items_.push_back(entry);
    return entry.id;
}

void GroundStorageSystem::restoreItem(const PlacedGroundItem& saved) {
    if (!canPlaceItemOnGround(saved.item)) {
        return;
    }
    PlacedGroundItem copy = saved;
    if (copy.id == 0ULL) {
        copy.id = nextId_++;
    } else {
        nextId_ = std::max(nextId_, copy.id + 1ULL);
    }
    if (copy.mode == GroundPlacementMode::FloorPile) {
        copy.item.count = std::clamp<u16>(copy.item.count, 1U, kMaxGroundFloorPileCount);
    } else {
        copy.item.count = 1U;
    }
    items_.push_back(copy);
}

std::optional<PlacedGroundItemHit> GroundStorageSystem::raycast(
    const glm::vec3& origin,
    const glm::vec3& dir,
    f32 maxDistance) const noexcept {
    if (items_.empty()) {
        return std::nullopt;
    }
    const f32 dLen = glm::length(dir);
    if (dLen < 1e-5f) {
        return std::nullopt;
    }
    const glm::vec3 unitDir = dir / dLen;
    std::optional<PlacedGroundItemHit> best;
    f32 bestT = maxDistance;

    for (std::size_t i = 0U; i < items_.size(); ++i) {
        glm::vec3 bMin{0.0f};
        glm::vec3 bMax{0.0f};
        computeItemBounds(items_[i], bMin, bMax);
        f32 t = 0.0f;
        if (rayIntersectsAabb(origin, unitDir, bMin, bMax, bestT, t)) {
            bestT = t;
            best = PlacedGroundItemHit{items_[i].id, i, t, bMin, bMax};
        }
    }
    return best;
}

std::optional<HotbarItem> GroundStorageSystem::takeOneById(u64 id) {
    for (std::size_t i = 0U; i < items_.size(); ++i) {
        if (items_[i].id != id) {
            continue;
        }
        HotbarItem single = items_[i].item;
        single.count = 1U;
        if (items_[i].mode == GroundPlacementMode::FloorPile && items_[i].item.count > 1U) {
            --items_[i].item.count;
        } else {
            items_[i] = items_.back();
            items_.pop_back();
        }
        return single;
    }
    return std::nullopt;
}

std::optional<HotbarItem> GroundStorageSystem::takeAllById(u64 id) {
    for (std::size_t i = 0U; i < items_.size(); ++i) {
        if (items_[i].id != id) {
            continue;
        }
        const HotbarItem taken = items_[i].item;
        items_[i] = items_.back();
        items_.pop_back();
        return taken;
    }
    return std::nullopt;
}

std::vector<HotbarItem> GroundStorageSystem::removeUnsupportedByBlock(const glm::ivec3& brokenBlockPos) {
    std::vector<HotbarItem> detached;
    for (std::size_t i = 0U; i < items_.size(); ) {
        if (items_[i].supportPos == brokenBlockPos || items_[i].floorSupportPos == brokenBlockPos) {
            detached.push_back(items_[i].item);
            items_[i] = items_.back();
            items_.pop_back();
        } else {
            ++i;
        }
    }
    return detached;
}

const PlacedGroundItem* GroundStorageSystem::findById(u64 id) const noexcept {
    for (const PlacedGroundItem& p : items_) {
        if (p.id == id) {
            return &p;
        }
    }
    return nullptr;
}

} // namespace voxel
