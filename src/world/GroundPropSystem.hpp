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
};

inline constexpr std::size_t kGroundPropVariants = 4U;
inline constexpr std::size_t kReefPropKindCount = 6U;

[[nodiscard]] constexpr bool isReefPropKind(GroundPropKind kind) noexcept {
    return static_cast<u8>(kind) >= static_cast<u8>(GroundPropKind::BrainCoral) &&
           static_cast<u8>(kind) <= static_cast<u8>(GroundPropKind::Starfish);
}

[[nodiscard]] constexpr std::size_t reefPropKindIndex(GroundPropKind kind) noexcept {
    return static_cast<std::size_t>(static_cast<u8>(kind) - static_cast<u8>(GroundPropKind::BrainCoral));
}

[[nodiscard]] constexpr bool isHardReefPropKind(GroundPropKind kind) noexcept {
    return kind == GroundPropKind::BrainCoral ||
           kind == GroundPropKind::TableCoral ||
           kind == GroundPropKind::GiantClam;
}

/// Pure-CPU deterministic surface prop (single loose cobblestone or single fallen tree stick).
struct GroundPropData {
    u64 key = 0ULL;
    glm::vec3 worldPos{0.0f};
    f32 yawRad = 0.0f;
    glm::vec3 scale{1.0f}; // Non-uniform per-instance proportions so every single stone/stick is unique!
    glm::vec3 tint{1.0f};
    GroundPropKind kind = GroundPropKind::Cobblestone;
    u8 variant = 0U; // [0..3] matching Blockbench cobble_0..3 / stick_0..3 groups
};

/// Compact 48-byte GPU instance payload for instanced ground prop rendering.
struct GroundPropGpuInstance {
    glm::vec4 posAndYaw{0.0f};                 // xyz = world pos, w = yawRad
    glm::vec4 scaleAndPad{1.0f, 1.0f, 1.0f, 0.0f}; // xyz = non-uniform scale
    glm::vec4 tintAndPad{1.0f, 1.0f, 1.0f, 1.0f};  // xyz = RGB tint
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
