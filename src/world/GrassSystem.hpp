#pragma once

#include "core/Types.hpp"
#include "world/SurfaceColumn.hpp"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <vector>

namespace voxel {

/// GPU-ready per-tuft instanced data for 1-block short grass & 2-block tall grass/ferns.
/// Pure CPU struct — uploaded directly to an OpenGL instance VBO on the main thread.
struct GrassInstanceData {
    glm::vec4 posAndScale{0.0f};  // xyz = world base position, w = horizontal width scale
    glm::vec4 heightYawVar{0.0f}; // x = height (m), y = yawRad, z = texLayer (0..7), w = windPhase [0..1]
    glm::vec4 tintAndShade{0.0f}; // rgb = naturalistic biome/meadow tint, a = ambient shade [0.65..1.1]
    glm::vec4 waterFlow{0.0f};    // xy = local river current (m/s), z = water sway weight (0=air, 0.45=emergent, 1=submerged/lily), w = water depth (m)
};

struct ColumnGrassResult {
    std::vector<GrassInstanceData> instances; // Land grass, ferns, emergent cattails/reeds, submerged seagrass
    std::vector<GrassInstanceData> lilyPads;  // Floating lily pads & lotus blossoms on calm water
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
};

/// Generates deterministic 1-block short grass/ferns and 2-block tall wild grass
/// for a single 16x16 SurfaceColumn. Strictly pure CPU (zero GL/SDL headers).
/// Places grass ONLY on dry grass blocks (never underwater, on beaches, cliffs, or snow)
/// and grounds each tuft cleanly on both full blocks and 0.5m half-slabs.
[[nodiscard]] ColumnGrassResult generateColumnGrass(
    i32 worldSeed,
    const SurfaceColumn& column,
    i32 seaLevelY);

} // namespace voxel
