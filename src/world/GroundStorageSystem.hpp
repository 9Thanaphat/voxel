#pragma once

#include "core/ToolItem.hpp"
#include "core/Types.hpp"
#include "world/ChunkWorld.hpp"

#include <glm/vec3.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace voxel {

enum class GroundPlacementMode : u8 {
    FloorQuadrant = 0, // Up to 4 items per block in a 2x2 floor/table/slab grid
    WallLean = 1,      // Up to 2 long tools/weapons leaning upright against a vertical wall face
    FloorPile = 2,     // Up to 16 stackable resources (Stick, Cobble, Flint, Copper Nugget) neatly piled
};

inline constexpr u8 kMaxGroundFloorPileCount = 16U;

[[nodiscard]] constexpr bool canPlaceItemOnGround(const HotbarItem& item) noexcept {
    return item.isTool() || item.isResource();
}

[[nodiscard]] constexpr bool canLeanToolAgainstWall(ToolKind tool) noexcept {
    switch (tool) {
        case ToolKind::FlintKnife:
        case ToolKind::FlintAxe:
        case ToolKind::MetalAxe:
        case ToolKind::MetalPickaxe:
        case ToolKind::MetalShovel:
        case ToolKind::MetalHoe:
        case ToolKind::MetalSword:
        case ToolKind::FishingRod:
        case ToolKind::Paintbrush:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] constexpr bool isStackableGroundResource(ToolKind tool) noexcept {
    switch (tool) {
        case ToolKind::Stick:
        case ToolKind::Cobblestone:
        case ToolKind::Flint:
        case ToolKind::CopperNugget:
        case ToolKind::WildBerry:
        case ToolKind::WildMushroom:
        case ToolKind::WildHerb:
            return true;
        default:
            return false;
    }
}

struct PlacedGroundItem {
    u64 id = 0ULL;
    glm::ivec3 cellPos{0};         // Air voxel occupied by this placed item
    glm::ivec3 supportPos{0};      // Primary supporting block (floor under item, or wall behind leaned tool)
    glm::ivec3 floorSupportPos{0}; // Floor block below cellPos (same as supportPos for floor; floor under leaned tool for WallLean)
    glm::ivec3 wallNormal{0, 1, 0};// {0,1,0} for floor; {±1,0,0} or {0,0,±1} outward wall normal for WallLean
    glm::vec3 worldPos{0.0f};      // World-space contact base position
    f32 yawRad = 0.0f;             // Orientation yaw on floor, or facing outward wallNormal for WallLean
    u8 slotIndex = 0U;             // 0..3 for 2x2 FloorQuadrant, 0..1 for Left/Right WallLean, 0 for FloorPile
    GroundPlacementMode mode = GroundPlacementMode::FloorQuadrant;
    HotbarItem item{};
    glm::vec3 paintTipColor{0.82f, 0.14f, 0.14f};
};

struct GroundPlacementPreview {
    bool valid = false;
    u64 addsToPileId = 0ULL;       // Non-zero when adding +1 into an existing FloorPile
    glm::ivec3 cellPos{0};
    glm::ivec3 supportPos{0};
    glm::ivec3 floorSupportPos{0};
    glm::ivec3 wallNormal{0, 1, 0};
    glm::vec3 worldPos{0.0f};
    f32 yawRad = 0.0f;
    u8 slotIndex = 0U;
    GroundPlacementMode mode = GroundPlacementMode::FloorQuadrant;
    glm::vec3 previewBoxMin{0.0f};
    glm::vec3 previewBoxMax{0.0f};
    const char* promptLabel = "";
    const char* failReason = "";
};

struct PlacedGroundItemHit {
    u64 id = 0ULL;
    std::size_t index = 0U;
    f32 distance = 0.0f;
    glm::vec3 boxMin{0.0f};
    glm::vec3 boxMax{0.0f};
};

/// Pure-CPU Vintage Story–style Ground Storage & Wall-Leaning Tool Manager (zero OpenGL / Vulkan / SDL headers).
class GroundStorageSystem {
public:
    using BlockQueryFn = std::function<BlockId(i32, i32, i32)>;
    using SurfaceTopYFn = std::function<f32(const glm::ivec3& blockPos, BlockId blockId)>;

    void clear() noexcept;

    /// Evaluates whether and where `heldItem` can be placed on the targeted block face (floor 2x2, 3D pile, or wall lean).
    [[nodiscard]] GroundPlacementPreview resolvePlacement(
        const BlockHit& hit,
        const glm::vec3& hitPoint,
        const HotbarItem& heldItem,
        f32 playerYawRad,
        const BlockQueryFn& blockFn,
        const SurfaceTopYFn& surfaceTopYFn) const;

    /// Commits a valid preview (either adding +1 to an existing pile or spawning a new placed item). Returns item id (0 on failure).
    u64 placeFromPreview(
        const GroundPlacementPreview& preview,
        const HotbarItem& heldItem,
        const glm::vec3& paintTipColor);

    /// Directly restores a saved item from WorldStorage.
    void restoreItem(const PlacedGroundItem& saved);

    /// Raycasts against all placed floor items, piles & wall-leaned tools with tight per-slot bounds.
    [[nodiscard]] std::optional<PlacedGroundItemHit> raycast(
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDistance) const noexcept;

    /// Takes 1 item (decrementing FloorPile by 1 or deleting a single item/leaned tool).
    [[nodiscard]] std::optional<HotbarItem> takeOneById(u64 id);

    /// Takes the entire stack/pile at `id` (e.g. Shift+F on a Stick/Cobble pile).
    [[nodiscard]] std::optional<HotbarItem> takeAllById(u64 id);

    /// Removes and returns all items that lose support when solid block `brokenBlockPos` is broken.
    [[nodiscard]] std::vector<HotbarItem> removeUnsupportedByBlock(const glm::ivec3& brokenBlockPos);

    /// Computes a tight world-space selection/raycast AABB for a placed item.
    static void computeItemBounds(
        const PlacedGroundItem& p,
        glm::vec3& outMin,
        glm::vec3& outMax) noexcept;

    [[nodiscard]] const PlacedGroundItem* findById(u64 id) const noexcept;
    [[nodiscard]] const std::vector<PlacedGroundItem>& items() const noexcept { return items_; }
    [[nodiscard]] bool empty() const noexcept { return items_.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return items_.size(); }

private:
    std::vector<PlacedGroundItem> items_;
    u64 nextId_ = 1ULL;
};

} // namespace voxel
