#pragma once

#include "core/Types.hpp"

#include <glm/vec3.hpp>

#include <array>
#include <string>
#include <vector>

namespace voxel {

enum class ToolKind : u8 {
    None = 0,
    FlintKnife = 1,
    FlintAxe = 2,
    MetalAxe = 3,
    MetalPickaxe = 4,
    MetalShovel = 5,
    MetalHoe = 6,
    MetalSword = 7,
    Cobblestone = 8,
    Stick = 9,
    Flint = 10,
    Firestarter = 11,
    FlintAndSteel = 12,
    TorchUnlit = 13,
    TorchLit = 14,
    CopperNugget = 15,
    FishingRod = 16,
    RawFish = 17,
    Paintbrush = 18,
    WildBerry = 19,
    WildMushroom = 20,
    WildHerb = 21,
};

inline constexpr u8 kMaxToolKind = static_cast<u8>(ToolKind::WildHerb);

/// Metal / Alloy material enum designed for future smelting & alloy mixing.
/// All 5 metal tools (Axe, Pickaxe, Shovel, Hoe, Sword) share the exact same
/// 3D model & icon geometry and are dynamically recolored by `metalMaterialInfo(metal)`.
enum class MetalType : u8 {
    Flint = 0,
    Copper = 1,
    TinBronze = 2,
    BismuthBronze = 3,
    BlackBronze = 4,
    Iron = 5,
    MeteoriticIron = 6,
    Steel = 7,
};

inline constexpr std::array<MetalType, 7> kAllMetals{{
    MetalType::Copper,
    MetalType::TinBronze,
    MetalType::BismuthBronze,
    MetalType::BlackBronze,
    MetalType::Iron,
    MetalType::MeteoriticIron,
    MetalType::Steel,
}};

inline constexpr std::array<ToolKind, 5> kMetalToolKinds{{
    ToolKind::MetalAxe,
    ToolKind::MetalPickaxe,
    ToolKind::MetalShovel,
    ToolKind::MetalHoe,
    ToolKind::MetalSword,
}};

struct MetalMaterialInfo {
    const char* name = "FLINT";
    glm::vec3 bladeColor{0.36f, 0.38f, 0.40f};
    glm::vec3 edgeHighlight{0.62f, 0.64f, 0.66f};
    u8 tier = 1U;
    u16 durability = 60U;
    f32 speedMultiplier = 1.0f;
};

[[nodiscard]] constexpr MetalMaterialInfo metalMaterialInfo(MetalType metal) noexcept {
    switch (metal) {
        case MetalType::Flint:
            return {"FLINT", {0.34f, 0.36f, 0.39f}, {0.60f, 0.62f, 0.65f}, 1U, 64U, 1.0f};
        case MetalType::Copper:
            return {"COPPER", {0.82f, 0.44f, 0.24f}, {0.96f, 0.64f, 0.42f}, 2U, 220U, 1.45f};
        case MetalType::TinBronze:
            return {"TIN BRONZE", {0.80f, 0.64f, 0.28f}, {0.95f, 0.82f, 0.46f}, 3U, 420U, 1.85f};
        case MetalType::BismuthBronze:
            return {"BISMUTH BRONZE", {0.54f, 0.66f, 0.36f}, {0.74f, 0.84f, 0.54f}, 3U, 460U, 1.80f};
        case MetalType::BlackBronze:
            return {"BLACK BRONZE", {0.36f, 0.30f, 0.44f}, {0.58f, 0.48f, 0.66f}, 3U, 520U, 2.00f};
        case MetalType::Iron:
            return {"IRON", {0.68f, 0.71f, 0.75f}, {0.88f, 0.90f, 0.94f}, 4U, 880U, 2.40f};
        case MetalType::MeteoriticIron:
            return {"METEORITIC IRON", {0.74f, 0.84f, 0.95f}, {0.92f, 0.97f, 1.00f}, 4U, 1100U, 2.65f};
        case MetalType::Steel:
            return {"STEEL", {0.44f, 0.52f, 0.62f}, {0.70f, 0.79f, 0.88f}, 5U, 1800U, 3.10f};
    }
    return {"FLINT", {0.34f, 0.36f, 0.39f}, {0.60f, 0.62f, 0.65f}, 1U, 64U, 1.0f};
}

[[nodiscard]] constexpr const char* toolKindName(ToolKind kind) noexcept {
    switch (kind) {
        case ToolKind::FlintKnife:   return "KNIFE";
        case ToolKind::FlintAxe:     return "AXE";
        case ToolKind::MetalAxe:     return "AXE";
        case ToolKind::MetalPickaxe: return "PICKAXE";
        case ToolKind::MetalShovel:  return "SHOVEL";
        case ToolKind::MetalHoe:     return "HOE";
        case ToolKind::MetalSword:   return "SWORD";
        case ToolKind::Cobblestone:   return "COBBLESTONE";
        case ToolKind::Stick:         return "STICK";
        case ToolKind::Flint:         return "FLINT";
        case ToolKind::Firestarter:   return "WOODEN FIRESTARTER";
        case ToolKind::FlintAndSteel: return "FLINT AND STEEL";
        case ToolKind::TorchUnlit:    return "UNLIT TORCH";
        case ToolKind::TorchLit:      return "LIT TORCH";
        case ToolKind::CopperNugget:  return "COPPER NUGGET";
        case ToolKind::FishingRod:    return "SIMPLE FISHING ROD";
        case ToolKind::RawFish:       return "RAW FISH";
        case ToolKind::Paintbrush:    return "PAINTBRUSH";
        case ToolKind::WildBerry:     return "WILD BERRIES";
        case ToolKind::WildMushroom:  return "WILD MUSHROOM";
        case ToolKind::WildHerb:      return "WILD HERBS";
        case ToolKind::None:          break;
    }
    return "";
}

[[nodiscard]] constexpr bool isEdibleFoodItem(ToolKind kind) noexcept {
    return kind == ToolKind::WildBerry || kind == ToolKind::WildMushroom || kind == ToolKind::WildHerb;
}

[[nodiscard]] constexpr f32 edibleFoodRestore(ToolKind kind) noexcept {
    switch (kind) {
        case ToolKind::WildBerry:    return 14.0f;
        case ToolKind::WildMushroom: return 16.0f;
        case ToolKind::WildHerb:     return 12.0f;
        default:                     return 0.0f;
    }
}

[[nodiscard]] constexpr bool isResourceItem(ToolKind kind) noexcept {
    return kind == ToolKind::Cobblestone || kind == ToolKind::Stick ||
           kind == ToolKind::Flint || kind == ToolKind::CopperNugget ||
           kind == ToolKind::RawFish || isEdibleFoodItem(kind);
}

[[nodiscard]] constexpr bool isFlintOnlyTool(ToolKind kind) noexcept {
    return kind == ToolKind::FlintKnife || kind == ToolKind::FlintAxe;
}

[[nodiscard]] constexpr bool isFireStarterTool(ToolKind kind) noexcept {
    return kind == ToolKind::Firestarter || kind == ToolKind::FlintAndSteel;
}

[[nodiscard]] constexpr bool isTorchTool(ToolKind kind) noexcept {
    return kind == ToolKind::TorchUnlit || kind == ToolKind::TorchLit;
}

[[nodiscard]] constexpr bool isSpecialFixedNameTool(ToolKind kind) noexcept {
    return isFireStarterTool(kind) || isTorchTool(kind) || kind == ToolKind::FishingRod || kind == ToolKind::Paintbrush;
}

[[nodiscard]] constexpr bool isBackHolsterTool(ToolKind kind) noexcept {
    return kind == ToolKind::FlintKnife || kind == ToolKind::FlintAxe ||
           kind == ToolKind::MetalAxe || kind == ToolKind::MetalPickaxe ||
           kind == ToolKind::MetalShovel || kind == ToolKind::MetalHoe ||
           kind == ToolKind::MetalSword || kind == ToolKind::FishingRod;
}

/// Wind- & shelter-aware friction firestarter duration (2.4s sheltered -> ~5.0s windy open hilltop).
[[nodiscard]] constexpr f32 computeFirestarterDurationSec(f32 windSpeedMs, f32 shelter01) noexcept {
    const f32 s = (shelter01 < 0.0f) ? 0.0f : ((shelter01 > 1.0f) ? 1.0f : shelter01);
    const f32 w = (windSpeedMs < 0.0f) ? 0.0f : ((windSpeedMs > 18.0f) ? 18.0f : windSpeedMs);
    const f32 exposedWind = w * (1.0f - 0.75f * s);
    const f32 raw = 3.2f + exposedWind * 0.14f - s * 0.75f;
    return (raw < 2.4f) ? 2.4f : ((raw > 5.2f) ? 5.2f : raw);
}

[[nodiscard]] constexpr bool isMetalTool(ToolKind kind) noexcept {
    return kind == ToolKind::MetalAxe || kind == ToolKind::MetalPickaxe ||
           kind == ToolKind::MetalShovel || kind == ToolKind::MetalHoe ||
           kind == ToolKind::MetalSword;
}

/// Number of two-handed axe blows required to fell a tree (3-5 hits based on axe material tier!).
[[nodiscard]] constexpr u8 axeChopsToFell(MetalType metal) noexcept {
    switch (metal) {
        case MetalType::Flint:          return 5U; // Flint Axe: 5 chops
        case MetalType::Copper:
        case MetalType::TinBronze:
        case MetalType::BismuthBronze:
        case MetalType::BlackBronze:    return 4U; // Copper & Bronze Axes: 4 chops
        case MetalType::Iron:
        case MetalType::MeteoriticIron:
        case MetalType::Steel:          return 3U; // Iron & Steel Axes: 3 chops
    }
    return 5U;
}

/// Thickness-scaled axe blows required to fell a tree based on both axe tier and trunk girth!
/// Thin saplings take slightly fewer blows (2-4), standard slender trunks (~0.45m radius) take
/// the base count (3-5), and thick old-growth trunks / giant redwoods take substantially longer
/// (up to 19-32 blows) so massive trunks genuinely feel heavy and rewarding to fell.
[[nodiscard]] constexpr u8 axeChopsToFell(MetalType metal, f32 baseTrunkRadius) noexcept {
    const f32 base = static_cast<f32>(axeChopsToFell(metal));
    const f32 r = (baseTrunkRadius < 0.16f) ? 0.16f : ((baseTrunkRadius > 3.0f) ? 3.0f : baseTrunkRadius);
    constexpr f32 kRefRadius = 0.45f;
    const f32 ratio = r / kRefRadius;
    f32 mul = 1.0f;
    if (ratio < 1.0f) {
        mul = 0.45f + 0.55f * ratio;
    } else {
        const f32 d = ratio - 1.0f;
        mul = 1.0f + 1.15f * d + 0.18f * d * d;
        if (mul > 6.4f) {
            mul = 6.4f;
        }
    }
    const i32 rounded = static_cast<i32>(base * mul + 0.5f);
    if (rounded < 2) {
        return 2U;
    }
    if (rounded > 40) {
        return 40U;
    }
    return static_cast<u8>(rounded);
}

/// Number of overhead pickaxe blows required to break a hard stone/brick/ice block (3-5 hits by tier!).
[[nodiscard]] constexpr u8 pickaxeHitsToBreak(MetalType metal) noexcept {
    switch (metal) {
        case MetalType::Flint:
        case MetalType::Copper:         return 5U; // Copper Pickaxe: 5 hits
        case MetalType::TinBronze:
        case MetalType::BismuthBronze:
        case MetalType::BlackBronze:    return 4U; // Bronze Pickaxes: 4 hits
        case MetalType::Iron:
        case MetalType::MeteoriticIron:
        case MetalType::Steel:          return 3U; // Iron / Meteoritic Iron / Steel: 3 hits
    }
    return 5U;
}

/// Number of shovel digs required to break soft earth/sand/gravel/mud/snow blocks (1-3 hits by tier!).
[[nodiscard]] constexpr u8 shovelHitsToBreak(MetalType metal) noexcept {
    switch (metal) {
        case MetalType::Flint:
        case MetalType::Copper:         return 3U; // Copper Shovel: 3 scoops
        case MetalType::TinBronze:
        case MetalType::BismuthBronze:
        case MetalType::BlackBronze:    return 2U; // Bronze Shovels: 2 scoops
        case MetalType::Iron:
        case MetalType::MeteoriticIron:
        case MetalType::Steel:          return 1U; // Iron / Meteoritic Iron / Steel: 1 crisp scoop
    }
    return 3U;
}

[[nodiscard]] constexpr bool isStoneMaterialBlock(BlockId id) noexcept {
    switch (baseBlock(id)) {
        case BlockId::Stone:
        case BlockId::DeepStone:
        case BlockId::Granite:
        case BlockId::Basalt:
        case BlockId::Limestone:
        case BlockId::Sandstone:
        case BlockId::RedSandstone:
        case BlockId::Terracotta:
        case BlockId::OchreTerracotta:
        case BlockId::MossyStone:
        case BlockId::StoneBrick:
        case BlockId::CrackedStoneBrick:
        case BlockId::Ice:
        case BlockId::CopperOre:
        case BlockId::Slate:
        case BlockId::Shale:
        case BlockId::Chalk:
        case BlockId::PackedGlacierIce:
        case BlockId::WetMossyCobble:
        case BlockId::SulfurCrust:
        case BlockId::Travertine:
        case BlockId::BasaltScoria:
        case BlockId::SaltCrust:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] constexpr bool isSoftEarthMaterialBlock(BlockId id) noexcept {
    switch (baseBlock(id)) {
        case BlockId::Grass:
        case BlockId::Dirt:
        case BlockId::Subsoil:
        case BlockId::Gravel:
        case BlockId::Sand:
        case BlockId::RedSand:
        case BlockId::Clay:
        case BlockId::Mud:
        case BlockId::Snow:
        case BlockId::Podzol:
        case BlockId::ForestLitter:
        case BlockId::DryDirt:
        case BlockId::HeatherGrass:
        case BlockId::Farmland:
        case BlockId::RiverPebbles:
        case BlockId::AlluvialSilt:
        case BlockId::Scree:
        case BlockId::VolcanicAsh:
            return true;
        default:
            return false;
    }
}

/// Number of bare-hand hits required to break a block in Survival mode.
/// Returns 0 when the block CANNOT be mined without a Pickaxe (all Stone/Rock/Brick/Ice blocks).
[[nodiscard]] constexpr u8 survivalBareHandHitsToBreak(BlockId id) noexcept {
    if (!isSolidBlock(id) || isStoneMaterialBlock(id)) {
        return 0U; // Requires Pickaxe in Survival!
    }
    const BlockId b = baseBlock(id);
    if (b == BlockId::OakLeaves || b == BlockId::PineLeaves || b == BlockId::AutumnLeaves) {
        return 2U;
    }
    if (isSoftEarthMaterialBlock(id)) {
        return 6U; // Diggable by hand, takes noticeable effort (~2.4s) vs 1-3 hits with Shovel!
    }
    if (isLogBlock(id) || b == BlockId::OakPlanks || b == BlockId::PinePlanks || b == BlockId::Scaffold) {
        return 7U;
    }
    return 5U;
}

/// Unified Hotbar / Creative Inventory entry: holds EITHER a Voxel Block/Slab OR a Flint/Metal Tool.
struct HotbarItem {
    BlockId block = BlockId::Air;
    ToolKind tool = ToolKind::None;
    MetalType metal = MetalType::Flint;
    u16 count = 0U;

    [[nodiscard]] constexpr bool isTool() const noexcept { return tool != ToolKind::None && !isResourceItem(tool) && count > 0U; }
    [[nodiscard]] constexpr bool isResource() const noexcept { return isResourceItem(tool) && count > 0U; }
    [[nodiscard]] constexpr bool isBlock() const noexcept { return tool == ToolKind::None && isSolidBlock(block) && count > 0U; }
    [[nodiscard]] constexpr bool isEmpty() const noexcept { return !isTool() && !isResource() && !isBlock(); }

    [[nodiscard]] constexpr u16 maxStackSize() const noexcept {
        if (tool == ToolKind::TorchUnlit || tool == ToolKind::RawFish) {
            return 16U;
        }
        if (isEdibleFoodItem(tool)) {
            return 32U;
        }
        return isTool() ? 1U : 64U;
    }

    [[nodiscard]] constexpr bool sameItemKind(const HotbarItem& o) const noexcept {
        if (isEmpty() || o.isEmpty()) {
            return false;
        }
        if (isTool() && o.isTool()) {
            return tool == o.tool && (isSpecialFixedNameTool(tool) || metal == o.metal);
        }
        if (isResource() && o.isResource()) {
            return tool == o.tool;
        }
        if (isBlock() && o.isBlock()) {
            return baseBlock(block) == baseBlock(o.block);
        }
        return false;
    }

    [[nodiscard]] static constexpr HotbarItem fromBlock(BlockId id, u16 qty = 1U) noexcept {
        if (!isSolidBlock(id) || qty == 0U) {
            return HotbarItem{};
        }
        return HotbarItem{id, ToolKind::None, MetalType::Flint, qty};
    }

    [[nodiscard]] static constexpr HotbarItem fromTool(ToolKind k, MetalType m, u16 qty = 1U) noexcept {
        if (k == ToolKind::None || isResourceItem(k) || qty == 0U) {
            return HotbarItem{};
        }
        const MetalType effM = (isFlintOnlyTool(k) || isSpecialFixedNameTool(k)) ? MetalType::Flint : m;
        const u16 maxQ = (k == ToolKind::TorchUnlit) ? 16U : 1U;
        return HotbarItem{BlockId::Air, k, effM, (qty > maxQ) ? maxQ : qty};
    }

    [[nodiscard]] static constexpr HotbarItem fromResource(ToolKind k, u16 qty = 1U) noexcept {
        if (!isResourceItem(k) || qty == 0U) {
            return HotbarItem{};
        }
        return HotbarItem{BlockId::Air, k, MetalType::Flint, qty};
    }

    [[nodiscard]] std::string displayName() const {
        if (isResource() || isSpecialFixedNameTool(tool)) {
            return toolKindName(tool);
        }
        if (isTool()) {
            const MetalMaterialInfo mi = metalMaterialInfo(isFlintOnlyTool(tool) ? MetalType::Flint : metal);
            return std::string(mi.name) + " " + toolKindName(tool);
        }
        if (isBlock()) {
            std::string n = blockName(block);
            if (isTopSlab(block)) n += " TOP SLAB";
            else if (isBottomSlab(block)) n += " SLAB";
            else if (isWall(block)) n += " WALL";
            else if (isPillar(block)) n += " PILLAR";
            else if (isVertSlab(block)) n += " VERT SLAB";
            else if (isTopStair(block)) n += " TOP STAIR";
            else if (isStair(block)) n += " STAIR";
            else if (isRoof(block)) n += " ROOF";
            return n;
        }
        return "";
    }

    [[nodiscard]] constexpr bool operator==(const HotbarItem&) const noexcept = default;
};

/// Category tabs for the Creative Catalog overlay.
enum class CreativeCategory : u8 {
    All = 0,
    Tools = 1,
    Building = 2,
    Stone = 3,
    Nature = 4,
    Items = 5,
};

inline constexpr std::size_t kCreativeCategoryCount = 6U;

[[nodiscard]] constexpr const char* creativeCategoryName(CreativeCategory cat) noexcept {
    switch (cat) {
        case CreativeCategory::All:      return "ALL";
        case CreativeCategory::Tools:    return "TOOLS";
        case CreativeCategory::Building: return "BUILDING";
        case CreativeCategory::Stone:    return "STONE";
        case CreativeCategory::Nature:   return "NATURE";
        case CreativeCategory::Items:    return "ITEMS";
    }
    return "ALL";
}

/// Classifies any Creative Catalog item into one of the 5 specific tabs (never returns `All`).
[[nodiscard]] constexpr CreativeCategory creativeCategoryOf(const HotbarItem& item) noexcept {
    if (item.isResource()) {
        return CreativeCategory::Items;
    }
    if (item.isTool()) {
        return CreativeCategory::Tools;
    }
    if (item.isBlock()) {
        const BlockId b = baseBlock(item.block);
        if (isLogBlock(b)) {
            return CreativeCategory::Building;
        }
        switch (b) {
            case BlockId::StoneBrick:
            case BlockId::CrackedStoneBrick:
            case BlockId::OakPlanks:
            case BlockId::PinePlanks:
            case BlockId::Scaffold:
                return CreativeCategory::Building;

            case BlockId::Stone:
            case BlockId::DeepStone:
            case BlockId::Granite:
            case BlockId::Basalt:
            case BlockId::Limestone:
            case BlockId::Sandstone:
            case BlockId::RedSandstone:
            case BlockId::Terracotta:
            case BlockId::OchreTerracotta:
            case BlockId::MossyStone:
            case BlockId::Ice:
            case BlockId::CopperOre:
            case BlockId::Slate:
            case BlockId::Shale:
            case BlockId::Chalk:
            case BlockId::Scree:
            case BlockId::PackedGlacierIce:
            case BlockId::WetMossyCobble:
            case BlockId::SulfurCrust:
            case BlockId::Travertine:
            case BlockId::BasaltScoria:
            case BlockId::SaltCrust:
            case BlockId::VolcanicAsh:
                return CreativeCategory::Stone;

            default:
                return CreativeCategory::Nature;
        }
    }
    return CreativeCategory::Items;
}

/// Returns the complete Creative catalog list: all solid blocks + 2 Flint tools + 5 Metal tools across all metals.
[[nodiscard]] inline std::vector<HotbarItem> buildAllCreativeItems() {
    std::vector<HotbarItem> out;
    out.reserve(static_cast<std::size_t>(kMaxBlockId) + 2U + kMetalToolKinds.size() * kAllMetals.size());

    // 1) Flint Tools, Fire-Starting Gear, Torches & Foraged Natural Materials
    out.push_back(HotbarItem::fromTool(ToolKind::FlintKnife, MetalType::Flint));
    out.push_back(HotbarItem::fromTool(ToolKind::FlintAxe, MetalType::Flint));
    out.push_back(HotbarItem::fromTool(ToolKind::Firestarter, MetalType::Flint));
    out.push_back(HotbarItem::fromTool(ToolKind::FlintAndSteel, MetalType::Flint));
    out.push_back(HotbarItem::fromTool(ToolKind::TorchUnlit, MetalType::Flint));
    out.push_back(HotbarItem::fromTool(ToolKind::TorchLit, MetalType::Flint));
    out.push_back(HotbarItem::fromTool(ToolKind::FishingRod, MetalType::Flint));
    out.push_back(HotbarItem::fromTool(ToolKind::Paintbrush, MetalType::Flint));
    out.push_back(HotbarItem::fromResource(ToolKind::RawFish, 1U));
    out.push_back(HotbarItem::fromResource(ToolKind::WildBerry, 1U));
    out.push_back(HotbarItem::fromResource(ToolKind::WildMushroom, 1U));
    out.push_back(HotbarItem::fromResource(ToolKind::WildHerb, 1U));
    out.push_back(HotbarItem::fromResource(ToolKind::Cobblestone, 1U));
    out.push_back(HotbarItem::fromResource(ToolKind::Flint, 1U));
    out.push_back(HotbarItem::fromResource(ToolKind::Stick, 1U));
    out.push_back(HotbarItem::fromResource(ToolKind::CopperNugget, 1U));

    // 2) Metal Tools (shared 5 models recolored by MetalType: Copper -> Steel)
    for (const MetalType m : kAllMetals) {
        for (const ToolKind tk : kMetalToolKinds) {
            out.push_back(HotbarItem::fromTool(tk, m));
        }
    }

    // 3) All Voxel Blocks
    for (u8 id = 1U; id <= kMaxBlockId; ++id) {
        out.push_back(HotbarItem::fromBlock(static_cast<BlockId>(id)));
    }
    return out;
}

/// Smart Auto-Holster assignment mapping up to 2 Hotbar tool slots to the player's back.
/// Preserves existing shoulder assignments while valid so holstered tools never jump sides.
struct BackHolsterAssignment {
    static constexpr std::size_t kNone = static_cast<std::size_t>(-1);
    std::array<std::size_t, 2> hotbarSlot{{kNone, kNone}};
};

[[nodiscard]] inline BackHolsterAssignment resolveSmartBackHolsterSlots(
    const std::array<HotbarItem, 9>& slots,
    const BackHolsterAssignment& prev) noexcept {
    BackHolsterAssignment out = prev;

    for (std::size_t b = 0U; b < 2U; ++b) {
        const std::size_t s = out.hotbarSlot[b];
        if (s >= slots.size() || !slots[s].isTool() || !isBackHolsterTool(slots[s].tool)) {
            out.hotbarSlot[b] = BackHolsterAssignment::kNone;
        }
    }
    if (out.hotbarSlot[0] == out.hotbarSlot[1]) {
        out.hotbarSlot[1] = BackHolsterAssignment::kNone;
    }

    for (std::size_t b = 0U; b < 2U; ++b) {
        if (out.hotbarSlot[b] != BackHolsterAssignment::kNone) {
            continue;
        }
        const std::size_t other = out.hotbarSlot[1U - b];
        for (std::size_t s = 0U; s < slots.size(); ++s) {
            if (s != other && slots[s].isTool() && isBackHolsterTool(slots[s].tool)) {
                out.hotbarSlot[b] = s;
                break;
            }
        }
    }
    return out;
}

} // namespace voxel
