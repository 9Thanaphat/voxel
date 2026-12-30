#pragma once

#include "core/Types.hpp"

#include <memory>

namespace voxel {

struct PerfStats {
    f32 fps = 0.0f;
    f32 frameMs = 0.0f;
    f32 cpuUsagePercent = 0.0f;
    f32 gpuUsagePercent = 0.0f;
    f32 gpuTimeMs = 0.0f;
    f32 memoryMb = 0.0f;
    f32 vramUsedMb = 0.0f;
    f32 vramBudgetMb = 0.0f;
};

/// Lightweight process CPU, RAM & GPU VRAM monitor (sampled every 0.45s with zero per-frame OS overhead).
class PerfMonitor {
public:
    PerfMonitor();
    ~PerfMonitor() noexcept;

    PerfMonitor(const PerfMonitor&) = delete;
    PerfMonitor& operator=(const PerfMonitor&) = delete;
    PerfMonitor(PerfMonitor&&) noexcept;
    PerfMonitor& operator=(PerfMonitor&&) noexcept;

    void update(f32 dtSec, f32 gpuTimeMs) noexcept;
    [[nodiscard]] const PerfStats& stats() const noexcept { return stats_; }

private:
    struct VramSampler;
    std::unique_ptr<VramSampler> vramSampler_;

    PerfStats stats_{};
    f32 sampleAccumSec_ = 0.0f;
    u32 frameAccumCount_ = 0U;
    f32 gpuMsAccum_ = 0.0f;
    u64 prevWallTime100Ns_ = 0ULL;
    u64 prevProcTime100Ns_ = 0ULL;
    u32 logicalCores_ = 1U;
};

} // namespace voxel
