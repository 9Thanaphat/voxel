#pragma once

#include "core/Types.hpp"
#include "world/RiverHydrology.hpp"
#include "world/WaterMesher.hpp"

#include <glm/vec3.hpp>

#include <deque>
#include <functional>
#include <unordered_map>
#include <unordered_set>

namespace voxel {

/// Pure-CPU sparse 3D Dynamic Voxel Water simulator (0 bytes RAM & 0% CPU when idle).
/// Bridges Macro Hydrology (Oceans, Rivers, Lakes) into dug canals, pits & 3D cave waterfalls,
/// and drains cleanly when dammed with solid blocks!
class DynamicWaterSystem {
public:
    using SampleBlockFn = std::function<BlockId(i32, i32, i32)>;
    using SampleMacroWaterFn = std::function<WaterForceSample(f32, f32)>;

    struct DynamicWaterSample {
        bool hasWater = false;
        f32 surfaceY = 0.0f;
        f32 depth = 0.0f;
        u8 level = 0U;
    };

    void clear() noexcept;

    /// Call whenever a solid block is broken at `pos` to wake up adjacent Ocean/River/Lake or dynamic water.
    void onBlockBroken(
        const glm::ivec3& pos,
        const SampleBlockFn& sampleBlock,
        const SampleMacroWaterFn& sampleMacroWater);

    /// Call whenever a solid block is placed at `pos` to remove displaced water and trigger downstream draining.
    void onBlockPlaced(const glm::ivec3& pos);

    /// Advances bounded cellular 3D water flow (8 Hz, max 256 cell updates per tick -> <0.15ms/frame).
    void step(
        f32 dt,
        const SampleBlockFn& sampleBlock,
        const SampleMacroWaterFn& sampleMacroWater,
        i32 seaLevelY = 0);

    /// True if water cells changed since last `buildMesh()` call.
    [[nodiscard]] bool isDirty() const noexcept { return dirty_; }
    void clearDirty() noexcept { dirty_ = false; }

    [[nodiscard]] std::size_t activeCellCount() const noexcept { return cells_.size(); }
    [[nodiscard]] u8 levelAt(const glm::ivec3& pos) const noexcept;

    /// Samples dynamic water at world position `pos` (for 1:1 Underwater Camera Vision in dug canals/pits!).
    [[nodiscard]] DynamicWaterSample sampleWaterAt(const glm::vec3& pos) const noexcept;

    /// Builds a single GPU-ready `WaterMeshData` using the exact same `WaterVertex` format as Macro Water.
    /// When `sampleMacroWater` is supplied, culls interior walls facing Macro Lakes/Rivers/Oceans and
    /// stitches top surface heights flush with the macro water surface!
    [[nodiscard]] WaterMeshData buildMesh(
        const SampleBlockFn& sampleBlock,
        const SampleMacroWaterFn& sampleMacroWater = {}) const;

private:
    struct Ivec3Hash {
        [[nodiscard]] std::size_t operator()(const glm::ivec3& v) const noexcept {
            const u64 h = (static_cast<u64>(static_cast<u32>(v.x)) * 73856093ULL) ^
                          (static_cast<u64>(static_cast<u32>(v.y)) * 19349663ULL) ^
                          (static_cast<u64>(static_cast<u32>(v.z)) * 83492791ULL);
            return static_cast<std::size_t>(h ^ (h >> 33U));
        }
    };

    struct Cell {
        u8 level = 0U;          // 1..8 (8 = full block / falling waterfall / canal head)
        u16 canalDist = 65535U; // Distance in blocks from Macro Water feeder (enables damming & draining!)
        bool falling = false;   // True when plunging through open air (renders waterfall foam!)
        f32 macroSurfY = 0.0f;  // Reference surface Y for seamless height match with Ocean/River/Lake
        WaterPoolType poolType = WaterPoolType::FreshWater;
    };

    void enqueue(const glm::ivec3& pos);
    void enqueueWithNeighbors(const glm::ivec3& pos);

    std::unordered_map<glm::ivec3, Cell, Ivec3Hash> cells_;
    std::deque<glm::ivec3> activeQueue_;
    std::unordered_set<glm::ivec3, Ivec3Hash> queuedSet_;
    f32 tickAccumSec_ = 0.0f;
    bool dirty_ = false;
};

} // namespace voxel
