#include "world/WaterMesher.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace voxel {

namespace {

void pushWaterQuad(
    WaterMeshData& mesh,
    const WaterVertex& v0,
    const WaterVertex& v1,
    const WaterVertex& v2,
    const WaterVertex& v3) {
    const u32 base = static_cast<u32>(mesh.vertices.size());
    mesh.vertices.push_back(v0);
    mesh.vertices.push_back(v1);
    mesh.vertices.push_back(v2);
    mesh.vertices.push_back(v3);
    mesh.indices.push_back(base + 0U);
    mesh.indices.push_back(base + 1U);
    mesh.indices.push_back(base + 2U);
    mesh.indices.push_back(base + 0U);
    mesh.indices.push_back(base + 2U);
    mesh.indices.push_back(base + 3U);
}

} // namespace

WaterMeshData buildColumnWaterMesh(const SurfaceColumn& column) {
    WaterMeshData mesh{};

    bool anyWater = false;
    for (const u8 w : column.hasWater) {
        if (w != 0U) {
            anyWater = true;
            break;
        }
    }
    if (!anyWater) {
        return mesh;
    }

    mesh.vertices.reserve(512);
    mesh.indices.reserve(768);

    const f32 baseX = static_cast<f32>(column.coord.x * kChunkSize);
    const f32 baseZ = static_cast<f32>(column.coord.z * kChunkSize);

    auto hasW = [&](i32 lx, i32 lz) noexcept -> bool {
        if (lx < -1 || lz < -1 || lx > kChunkSize || lz > kChunkSize) {
            return false;
        }
        return column.paddedHasWater[SurfaceColumn::paddedIndexOf(lx, lz)] != 0U;
    };

    auto waterYAt = [&](i32 lx, i32 lz) noexcept -> f32 {
        return column.paddedWaterY[SurfaceColumn::paddedIndexOf(lx, lz)];
    };

    // Average neighboring water heights at each shared vertex corner across the 1-cell padded border
    // so adjacent 16x16 columns compute identical vertex Y with zero chunk-boundary seams!
    auto cornerHeight = [&](i32 vx, i32 vz, f32 refY) noexcept -> f32 {
        f32 sum = 0.0f;
        i32 cnt = 0;
        for (i32 dz = -1; dz <= 0; ++dz) {
            for (i32 dx = -1; dx <= 0; ++dx) {
                const i32 cx = vx + dx;
                const i32 cz = vz + dz;
                if (!hasW(cx, cz)) {
                    continue;
                }
                const f32 wy = waterYAt(cx, cz);
                if (std::abs(wy - refY) <= 1.25f) {
                    sum += wy;
                    ++cnt;
                }
            }
        }
        return (cnt > 0) ? (sum / static_cast<f32>(cnt)) : refY;
    };

    f32 minY = std::numeric_limits<f32>::max();
    f32 maxY = std::numeric_limits<f32>::lowest();

    for (i32 lz = 0; lz < kChunkSize; ++lz) {
        for (i32 lx = 0; lx < kChunkSize; ++lx) {
            const std::size_t idx = SurfaceColumn::indexOf(lx, lz);
            if (column.hasWater[idx] == 0U) {
                continue;
            }

            const f32 refY = column.waterSurfaceY[idx];
            const f32 depth = column.waterDepth[idx];
            const f32 foam = column.waterFoam[idx];
            const glm::vec2 flow = column.waterFlowXZ[idx];

            const f32 x0 = baseX + static_cast<f32>(lx);
            const f32 z0 = baseZ + static_cast<f32>(lz);
            const f32 x1 = x0 + 1.0f;
            const f32 z1 = z0 + 1.0f;

            const f32 y00 = cornerHeight(lx,     lz,     refY);
            const f32 y10 = cornerHeight(lx + 1, lz,     refY);
            const f32 y11 = cornerHeight(lx + 1, lz + 1, refY);
            const f32 y01 = cornerHeight(lx,     lz + 1, refY);

            minY = std::min({minY, y00, y10, y11, y01});
            maxY = std::max({maxY, y00, y10, y11, y01});

            const glm::vec3 p01{x0, y01, z1};
            const glm::vec3 p11{x1, y11, z1};
            const glm::vec3 p10{x1, y10, z0};
            const glm::vec3 p00{x0, y00, z0};
            const glm::vec3 n = glm::normalize(glm::cross(p11 - p01, p00 - p01));

            pushWaterQuad(
                mesh,
                WaterVertex{p01, n, flow, depth, foam},
                WaterVertex{p11, n, flow, depth, foam},
                WaterVertex{p10, n, flow, depth, foam},
                WaterVertex{p00, n, flow, depth, foam});

            // Waterfall curtain quads wherever an adjacent water cell drops > 0.75m!
            auto tryWaterfall = [&](i32 nx, i32 nz,
                                    const glm::vec3& topA,
                                    const glm::vec3& topB,
                                    const glm::vec3& faceN) {
                if (!hasW(nx, nz)) {
                    return;
                }
                const f32 ny = waterYAt(nx, nz);
                if (refY - ny <= 0.75f) {
                    return;
                }
                const glm::vec3 botA{topA.x, ny, topA.z};
                const glm::vec3 botB{topB.x, ny, topB.z};
                minY = std::min(minY, ny);
                const glm::vec2 fallFlow = (glm::length(flow) > 0.1f) ? (flow * 2.0f) : glm::vec2{0.0f, 6.0f};
                pushWaterQuad(
                    mesh,
                    WaterVertex{botA, faceN, fallFlow, depth, 0.95f},
                    WaterVertex{botB, faceN, fallFlow, depth, 0.95f},
                    WaterVertex{topB, faceN, fallFlow, depth, 0.92f},
                    WaterVertex{topA, faceN, fallFlow, depth, 0.92f});
            };

            tryWaterfall(lx, lz + 1, p01, p11, { 0.0f, 0.0f,  1.0f});
            tryWaterfall(lx, lz - 1, p10, p00, { 0.0f, 0.0f, -1.0f});
            tryWaterfall(lx + 1, lz, p11, p10, { 1.0f, 0.0f,  0.0f});
            tryWaterfall(lx - 1, lz, p00, p01, {-1.0f, 0.0f,  0.0f});
        }
    }

    if (!mesh.empty()) {
        mesh.boundsMin = glm::vec3{baseX, minY - 0.5f, baseZ};
        mesh.boundsMax = glm::vec3{baseX + static_cast<f32>(kChunkSize), maxY + 0.5f, baseZ + static_cast<f32>(kChunkSize)};
    }
    return mesh;
}

} // namespace voxel
