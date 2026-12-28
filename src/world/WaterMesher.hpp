#pragma once

#include "core/Types.hpp"
#include "world/SurfaceColumn.hpp"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <vector>

namespace voxel {

struct WaterVertex {
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 flowVel{0.0f}; // World XZ current velocity (m/s)
    f32 depth = 1.0f;
    f32 foam = 0.0f;         // [0..1] whitewater foam on rapids & waterfalls
};

struct WaterMeshData {
    std::vector<WaterVertex> vertices;
    std::vector<u32> indices;
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};

    [[nodiscard]] bool empty() const noexcept { return indices.empty(); }
};

/// Builds a smooth sloped flowing river + waterfall curtain + ocean mesh for one 16x16 SurfaceColumn (pure CPU).
[[nodiscard]] WaterMeshData buildColumnWaterMesh(const SurfaceColumn& column);

} // namespace voxel
