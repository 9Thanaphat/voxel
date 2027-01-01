#pragma once

#include "core/Types.hpp"
#include "world/SurfaceColumn.hpp"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <vector>

namespace voxel {

struct WaterVertex {
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 flowVel{0.0f}; // World XZ current velocity (m/s)
    f32 depth = 1.0f;
    f32 foam = 0.0f;         // [0..1] whitewater foam on rapids & waterfalls
    glm::vec3 waterTint{0.13f, 0.21f, 0.19f};
    // Ocean wave metadata: xy = smooth macro shoreDirXZ (pointing INTO beach), z = oceanExposure [0..1], w = signedMacroDepth (>0 sea, <0 beach)
    glm::vec4 oceanWaveMeta{0.0f, 0.0f, 0.0f, 0.0f};
};

struct WaterMeshData {
    std::vector<WaterVertex> vertices;
    std::vector<u32> indices;
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};

    [[nodiscard]] bool empty() const noexcept { return indices.empty(); }
};

/// Evaluates the exact same 4-octave Gerstner open-ocean wave vertical offset (m) as `water.vert`
/// so CPU underwater camera detection matches rolling wave crests 1:1!
[[nodiscard]] f32 evalOceanWaveHeight(
    const glm::vec2& worldXZ,
    f32 waterDepth,
    f32 oceanExposure,
    f32 timeSec,
    const glm::vec2& windDirXZ,
    f32 windSpeedMs) noexcept;

/// Builds a smooth sloped flowing river + waterfall curtain + ocean wave mesh for one 16x16 SurfaceColumn (pure CPU).
[[nodiscard]] WaterMeshData buildColumnWaterMesh(const SurfaceColumn& column);

} // namespace voxel
