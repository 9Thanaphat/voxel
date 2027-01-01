#pragma once

#include "core/ToolItem.hpp"
#include "core/Types.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace voxel {

inline constexpr std::size_t kHotbarSlotCount = 9U;
inline constexpr std::size_t kBackpackSlotCount = 27U; // 9x3 Minecraft-style Survival Backpack

enum class CraftIngredientMatch : u8 {
    ExactResource = 0,
    ExactBlock = 1,
    AnyLog = 2,
};

struct CraftIngredient {
    CraftIngredientMatch match = CraftIngredientMatch::ExactResource;
    ToolKind resource = ToolKind::None;
    BlockId block = BlockId::Air;
    u16 count = 0U;
    const char* label = "";
};

enum class CraftCategory : u8 {
    All = 0,
    Tools = 1,
    Materials = 2,
};

struct CraftRecipe {
    const char* name = "";
    CraftCategory category = CraftCategory::Tools;
    HotbarItem output{};
    f32 craftDurationSec = 2.0f;
    std::array<CraftIngredient, 3> ingredients{};
    u8 ingredientCount = 0U;
};

[[nodiscard]] constexpr CraftIngredient makeResourceIng(ToolKind res, u16 qty, const char* label) noexcept {
    return CraftIngredient{CraftIngredientMatch::ExactResource, res, BlockId::Air, qty, label};
}

[[nodiscard]] constexpr CraftIngredient makeBlockIng(BlockId blk, u16 qty, const char* label) noexcept {
    return CraftIngredient{CraftIngredientMatch::ExactBlock, ToolKind::None, blk, qty, label};
}

[[nodiscard]] constexpr CraftIngredient makeAnyLogIng(u16 qty, const char* label) noexcept {
    return CraftIngredient{CraftIngredientMatch::AnyLog, ToolKind::None, BlockId::Air, qty, label};
}

/// Starter Survival crafting recipes (Tools require a 2.0s hold-to-craft bar!).
inline constexpr std::array<CraftRecipe, 11> kSurvivalRecipes{{
    CraftRecipe{
        "FLINT KNIFE",
        CraftCategory::Tools,
        HotbarItem::fromTool(ToolKind::FlintKnife, MetalType::Flint),
        2.0f,
        {makeResourceIng(ToolKind::Flint, 1U, "FLINT"), makeResourceIng(ToolKind::Stick, 1U, "STICK"), {}},
        2U,
    },
    CraftRecipe{
        "FLINT AXE",
        CraftCategory::Tools,
        HotbarItem::fromTool(ToolKind::FlintAxe, MetalType::Flint),
        2.0f,
        {makeResourceIng(ToolKind::Flint, 2U, "FLINT"), makeResourceIng(ToolKind::Stick, 1U, "STICK"), {}},
        2U,
    },
    CraftRecipe{
        "WOODEN FIRESTARTER",
        CraftCategory::Tools,
        HotbarItem::fromTool(ToolKind::Firestarter, MetalType::Flint),
        2.0f,
        {makeResourceIng(ToolKind::Stick, 2U, "STICK"), {}, {}},
        1U,
    },
    CraftRecipe{
        "SIMPLE FISHING ROD",
        CraftCategory::Tools,
        HotbarItem::fromTool(ToolKind::FishingRod, MetalType::Flint),
        2.0f,
        {makeResourceIng(ToolKind::Stick, 3U, "STICK"), {}, {}},
        1U,
    },
    CraftRecipe{
        "PAINTBRUSH",
        CraftCategory::Tools,
        HotbarItem::fromTool(ToolKind::Paintbrush, MetalType::Flint),
        1.5f,
        {makeResourceIng(ToolKind::Stick, 1U, "STICK"), {}, {}},
        1U,
    },
    CraftRecipe{
        "UNLIT TORCH X2",
        CraftCategory::Tools,
        HotbarItem::fromTool(ToolKind::TorchUnlit, MetalType::Flint, 2U),
        1.5f,
        {makeResourceIng(ToolKind::Stick, 2U, "STICK"), makeAnyLogIng(1U, "ANY LOG"), {}},
        2U,
    },
    CraftRecipe{
        "STICK X4",
        CraftCategory::Materials,
        HotbarItem::fromResource(ToolKind::Stick, 4U),
        1.0f,
        {makeAnyLogIng(1U, "ANY LOG"), {}, {}},
        1U,
    },
    CraftRecipe{
        "OAK PLANKS X4",
        CraftCategory::Materials,
        HotbarItem::fromBlock(BlockId::OakPlanks, 4U),
        1.0f,
        {makeBlockIng(BlockId::OakLog, 1U, "OAK LOG"), {}, {}},
        1U,
    },
    CraftRecipe{
        "PINE PLANKS X4",
        CraftCategory::Materials,
        HotbarItem::fromBlock(BlockId::PinePlanks, 4U),
        1.0f,
        {makeBlockIng(BlockId::PineLog, 1U, "PINE LOG"), {}, {}},
        1U,
    },
    CraftRecipe{
        "SCAFFOLD X2",
        CraftCategory::Materials,
        HotbarItem::fromBlock(BlockId::Scaffold, 2U),
        1.5f,
        {makeResourceIng(ToolKind::Stick, 4U, "STICK"), {}, {}},
        1U,
    },
    CraftRecipe{
        "STONE BRICK X2",
        CraftCategory::Materials,
        HotbarItem::fromBlock(BlockId::StoneBrick, 2U),
        1.5f,
        {makeResourceIng(ToolKind::Cobblestone, 2U, "COBBLE"), {}, {}},
        1U,
    },
}};

[[nodiscard]] constexpr bool itemMatchesIngredient(const HotbarItem& slot, const CraftIngredient& ing) noexcept {
    if (slot.isEmpty() || ing.count == 0U) {
        return false;
    }
    switch (ing.match) {
        case CraftIngredientMatch::ExactResource:
            return slot.isResource() && slot.tool == ing.resource;
        case CraftIngredientMatch::ExactBlock:
            return slot.isBlock() && baseBlock(slot.block) == baseBlock(ing.block);
        case CraftIngredientMatch::AnyLog:
            return slot.isBlock() && isLogBlock(slot.block);
    }
    return false;
}

[[nodiscard]] inline u32 countCraftIngredient(
    const std::array<HotbarItem, kHotbarSlotCount>& hotbar,
    const std::array<HotbarItem, kBackpackSlotCount>& backpack,
    const CraftIngredient& ing) noexcept {
    u32 total = 0U;
    for (const HotbarItem& s : hotbar) {
        if (itemMatchesIngredient(s, ing)) {
            total += static_cast<u32>(s.count);
        }
    }
    for (const HotbarItem& s : backpack) {
        if (itemMatchesIngredient(s, ing)) {
            total += static_cast<u32>(s.count);
        }
    }
    return total;
}

/// Inserts `item` into Survival inventory (stacks onto matching Hotbar -> Backpack slots,
/// then fills preferred Hotbar slot -> empty Hotbar slot -> empty Backpack slot).
/// Returns true if at least 1 unit was placed (sets `outRemaining` to leftover count).
[[nodiscard]] inline bool addItemToSurvivalInventory(
    std::array<HotbarItem, kHotbarSlotCount>& hotbar,
    std::array<HotbarItem, kBackpackSlotCount>& backpack,
    const HotbarItem& item,
    std::size_t preferredHotbarSlot = 0U,
    u16* outRemaining = nullptr) noexcept {
    if (item.isEmpty()) {
        if (outRemaining != nullptr) *outRemaining = 0U;
        return false;
    }
    u16 remaining = item.count;
    const u16 maxStack = item.maxStackSize();

    auto mergePass = [&](auto& slots) noexcept {
        if (maxStack <= 1U || remaining == 0U) return;
        for (HotbarItem& s : slots) {
            if (s.sameItemKind(item) && s.count < maxStack) {
                const u16 room = static_cast<u16>(maxStack - s.count);
                const u16 add = std::min(room, remaining);
                s.count = static_cast<u16>(s.count + add);
                remaining = static_cast<u16>(remaining - add);
                if (remaining == 0U) return;
            }
        }
    };

    auto emptyPass = [&](auto& slots) noexcept {
        for (HotbarItem& s : slots) {
            if (remaining == 0U) return;
            if (s.isEmpty()) {
                HotbarItem placed = item;
                placed.count = std::min(remaining, maxStack);
                s = placed;
                remaining = static_cast<u16>(remaining - placed.count);
            }
        }
    };

    mergePass(hotbar);
    mergePass(backpack);
    if (remaining > 0U && preferredHotbarSlot < hotbar.size() && hotbar[preferredHotbarSlot].isEmpty()) {
        HotbarItem placed = item;
        placed.count = std::min(remaining, maxStack);
        hotbar[preferredHotbarSlot] = placed;
        remaining = static_cast<u16>(remaining - placed.count);
    }
    emptyPass(hotbar);
    emptyPass(backpack);

    if (outRemaining != nullptr) {
        *outRemaining = remaining;
    }
    return remaining < item.count;
}

[[nodiscard]] inline bool canCraftRecipe(
    const std::array<HotbarItem, kHotbarSlotCount>& hotbar,
    const std::array<HotbarItem, kBackpackSlotCount>& backpack,
    const CraftRecipe& recipe) noexcept {
    if (recipe.output.isEmpty() || recipe.ingredientCount == 0U) {
        return false;
    }
    for (u8 i = 0U; i < recipe.ingredientCount; ++i) {
        if (countCraftIngredient(hotbar, backpack, recipe.ingredients[i]) < recipe.ingredients[i].count) {
            return false;
        }
    }
    // Simulate consumption on copies to guarantee the output will fit cleanly without losing items!
    auto simHotbar = hotbar;
    auto simBackpack = backpack;
    for (u8 i = 0U; i < recipe.ingredientCount; ++i) {
        u16 need = recipe.ingredients[i].count;
        auto consumeFrom = [&](auto& slots) noexcept {
            for (HotbarItem& s : slots) {
                if (need == 0U) return;
                if (itemMatchesIngredient(s, recipe.ingredients[i])) {
                    const u16 take = std::min(need, s.count);
                    s.count = static_cast<u16>(s.count - take);
                    need = static_cast<u16>(need - take);
                    if (s.count == 0U) s = HotbarItem{};
                }
            }
        };
        consumeFrom(simBackpack);
        consumeFrom(simHotbar);
    }
    u16 rem = 0U;
    (void)addItemToSurvivalInventory(simHotbar, simBackpack, recipe.output, 0U, &rem);
    return rem == 0U;
}

/// Atomically consumes ingredients (Backpack first, then Hotbar) and adds `recipe.output`.
[[nodiscard]] inline bool executeCraftRecipe(
    std::array<HotbarItem, kHotbarSlotCount>& hotbar,
    std::array<HotbarItem, kBackpackSlotCount>& backpack,
    const CraftRecipe& recipe,
    std::size_t preferredHotbarSlot = 0U) noexcept {
    if (!canCraftRecipe(hotbar, backpack, recipe)) {
        return false;
    }
    for (u8 i = 0U; i < recipe.ingredientCount; ++i) {
        u16 need = recipe.ingredients[i].count;
        auto consumeFrom = [&](auto& slots) noexcept {
            for (HotbarItem& s : slots) {
                if (need == 0U) return;
                if (itemMatchesIngredient(s, recipe.ingredients[i])) {
                    const u16 take = std::min(need, s.count);
                    s.count = static_cast<u16>(s.count - take);
                    need = static_cast<u16>(need - take);
                    if (s.count == 0U) s = HotbarItem{};
                }
            }
        };
        consumeFrom(backpack);
        consumeFrom(hotbar);
    }
    u16 rem = 0U;
    return addItemToSurvivalInventory(hotbar, backpack, recipe.output, preferredHotbarSlot, &rem) && rem == 0U;
}

} // namespace voxel
