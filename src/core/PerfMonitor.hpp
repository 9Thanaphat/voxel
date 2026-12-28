#pragma once

#include "core/Types.hpp"

namespace voxel {

struct PerfStats {
    f32 fps = 0.0f;
    f32 frameMs = 0.0f;
    f32 cpuUsagePercent = 0.0f;
    f32 gpuUsagePercent = 0.0f;
    f32 gpuTimeMs = 0.0f;
    f32 memoryMb = 0.0f;
};

/// Lightweight process CPU & RAM monitor (sampled every 0.5s with zero per-frame OS overhead).
class PerfMonitor {
public:
    PerfMonitor();

    void update(f32 dtSec, f32 gpuTimeMs) noexcept;
    [[nodiscard]] const PerfStats& stats() const noexcept { return stats_; }

private:
    PerfStats stats_{};
    f32 sampleAccumSec_ = 0.0f;
    u32 frameAccumCount_ = 0U;
    f32 gpuMsAccum_ = 0.0f;
    u64 prevWallTime100Ns_ = 0ULL;
    u64 prevProcTime100Ns_ = 0ULL;
    u32 logicalCores_ = 1U;
};

} // namespace voxel
