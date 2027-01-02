#pragma once

#include "core/Types.hpp"
#include "world/SurfaceColumn.hpp"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <cstddef>
#include <vector>

namespace voxel {

enum class GroundPropKind : u8 {
    Cobblestone = 0,
    Stick = 1,
    Flint = 2,
    CopperBit = 3,
    // 3D Volumetric Marine Coral Reef & Benthos Props (saltwater seabed only!)
    BrainCoral = 4,
    TableCoral = 5,
    TubeSponge = 6,
    GiantClam = 7,
    SeaUrchin = 8,
    Starfish = 9,
    // 3D Volumetric Real-World Terrestrial Flora Archetypes (42 species via PlantRegistry!)
    FloraBerryBush = 10,
    FloraCactusTall = 11,
    FloraCactusBarrel = 12,
    FloraMushroomCap = 13,
    FloraMushroomCluster = 14,
    FloraWoodyShrub = 15,
    FloraAgaveRosette = 16,
    FloraWildCrop = 17,
};

inline constexpr std::size_t kGroundPropVariants = 4U;
inline constexpr std::size_t kReefPropKindCount = 6U;
inline constexpr std::size_t kFloraPropKindCount = 8U;

[[nodiscard]] constexpr bool isReefPropKind(GroundPropKind kind) noexcept {
    return static_cast<u8>(kind) >= static_cast<u8>(GroundPropKind::BrainCoral) &&
           static_cast<u8>(kind) <= static_cast<u8>(GroundPropKind::Starfish);
}

[[nodiscard]] constexpr std::size_t reefPropKindIndex(GroundPropKind kind) noexcept {
    return static_cast<std::size_t>(static_cast<u8>(kind) - static_cast<u8>(GroundPropKind::BrainCoral));
}

[[nodiscard]] constexpr bool isFloraPropKind(GroundPropKind kind) noexcept {
    return static_cast<u8>(kind) >= static_cast<u8>(GroundPropKind::FloraBerryBush) &&
           static_cast<u8>(kind) <= static_cast<u8>(GroundPropKind::FloraWildCrop);
}

[[nodiscard]] constexpr std::size_t floraPropKindIndex(GroundPropKind kind) noexcept {
    return static_cast<std::size_t>(static_cast<u8>(kind) - static_cast<u8>(GroundPropKind::FloraBerryBush));
}

[[nodiscard]] constexpr bool isHardReefPropKind(GroundPropKind kind) noexcept {
    return kind == GroundPropKind::BrainCoral ||
           kind == GroundPropKind::TableCoral ||
           kind == GroundPropKind::GiantClam;
}

/// Pure-CPU deterministic surface prop (loose stone, stick, reef coral, or 3D terrestrial flora!).
struct GroundPropData {
    u64 key = 0ULL;
    glm::vec3 worldPos{0.0f};
    f32 yawRad = 0.0f;
    glm::vec3 scale{1.0f}; // Live rendered non-uniform proportions (modulated by FloraGrowthSystem!)
    glm::vec3 tint{1.0f};
    GroundPropKind kind = GroundPropKind::Cobblestone;
    u8 variant = 0U;            // [0..3] matching Blockbench cobble_0..3 / stick_0..3 groups
    u16 floraSpeciesId = 0xFFFFU; // Index into PlantRegistry (0..133) when isFloraPropKind(kind), else 0xFFFF
    f32 glowStrength = 0.0f;    // >0 for bioluminescent mushrooms (Mycena, Ghost Fungus, Sulfur Tuft)
    f32 swayWeight = 0.0f;      // Gentle wind sway for 3D bushes & wild crops (0 for stones/cacti/mushrooms)
    glm::vec3 baseScale{1.0f};  // Full-grown adult proportions (immutable baseline for live growth scaling)
    u8 growthStage = 4U;        // FloraGrowthStage (0=Sprout..4=Ripe, 5=Dormant)
    u8 fruitMode = 0U;          // 0=NonFlora/FullTint, 1=HideFruit(u>=0.5), 2=Flowering, 3=RipeFruit
    f32 growthProgress01 = 1.0f;// [0..1] progress within current stage
    bool regrowingAfterHarvest = false;
    f32 daysUntilRipe = 0.0f;
};

/// Compact 48-byte GPU instance payload for instanced ground prop rendering.
struct GroundPropGpuInstance {
    glm::vec4 posAndYaw{0.0f};                 // xyz = world pos, w = yawRad
    glm::vec4 scaleAndPad{1.0f, 1.0f, 1.0f, 0.0f}; // xyz = non-uniform scale, w = wind sway weight
    glm::vec4 tintAndPad{1.0f, 1.0f, 1.0f, 1.0f};  // xyz = RGB tint, w = 1.0 + emissive glow strength
};

/// Lightweight pure-CPU anchor describing a tree in a column so sticks spawn underneath its canopy.
struct TreeStickAnchor {
    u64 key = 0ULL;
    glm::vec3 basePos{0.0f};
    f32 baseTrunkRadius = 0.25f;
    f32 canopyRadius = 3.2f;
    glm::vec3 barkColor{0.40f, 0.28f, 0.18f};
};

struct ColumnGroundPropResult {
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
    std::vector<GroundPropData> props;
};

/// Deterministically generates loose Cobblestones (terrain/rocky/coastal/meadow) and
/// fallen Sticks (scattered underneath tree canopies + forest floors) for one 16x16 SurfaceColumn.
/// Pure CPU (zero OpenGL / SDL headers).
[[nodiscard]] ColumnGroundPropResult generateColumnGroundProps(
    u32 worldSeed,
    const SurfaceColumn& column,
    const std::vector<TreeStickAnchor>& trees,
    i32 seaLevelY);

} // namespace voxel
