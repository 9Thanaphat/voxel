#pragma once

#include "core/Types.hpp"

#include <array>
#include <cstddef>

namespace voxel {

enum class BlueprintKind : u8 {
    Campfire = 0,
};

enum class MaterialCategory : u8 {
    Stone = 0,
    Log = 1,
};

struct BlueprintRequirement {
    MaterialCategory category = MaterialCategory::Stone;
    u8 required = 0U;
};

struct BlueprintDef {
    BlueprintKind kind = BlueprintKind::Campfire;
    const char* name = "CAMPFIRE";
    const char* recipeLabel = "4X STONE  +  4X LOG";
    u8 stonesRequired = 4U;
    u8 logsRequired = 4U;
};

inline constexpr std::array<BlueprintDef, 1> kBlueprints{{
    BlueprintDef{
        BlueprintKind::Campfire,
        "CAMPFIRE",
        "4X STONE  +  4X LOG",
        4U,
        4U,
    },
}};

[[nodiscard]] constexpr const BlueprintDef& blueprintDef(BlueprintKind kind) noexcept {
    const std::size_t idx = static_cast<std::size_t>(kind);
    return (idx < kBlueprints.size()) ? kBlueprints[idx] : kBlueprints[0];
}

[[nodiscard]] constexpr bool matchesMaterialCategory(BlockId id, MaterialCategory cat) noexcept {
    const BlockId b = baseBlock(id);
    if (cat == MaterialCategory::Stone) {
        return b == BlockId::Stone ||
               b == BlockId::DeepStone ||
               b == BlockId::Limestone ||
               b == BlockId::Granite ||
               b == BlockId::Basalt ||
               b == BlockId::MossyStone;
    }
    return isLogBlock(b);
}

} // namespace voxel
