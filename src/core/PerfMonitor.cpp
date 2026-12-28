#include "core/PerfMonitor.hpp"

#include <algorithm>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#endif

namespace voxel {

namespace {

#ifdef _WIN32
[[nodiscard]] inline u64 fileTimeToU64(const FILETIME& ft) noexcept {
    return (static_cast<u64>(ft.dwHighDateTime) << 32U) | static_cast<u64>(ft.dwLowDateTime);
}

void sampleWindowsProcessCounters(u64& outWall100Ns, u64& outProc100Ns, f32& outMemoryMb) noexcept {
    FILETIME nowFt{};
    GetSystemTimeAsFileTime(&nowFt);
    outWall100Ns = fileTimeToU64(nowFt);

    FILETIME createFt{}, exitFt{}, kernelFt{}, userFt{};
    if (GetProcessTimes(GetCurrentProcess(), &createFt, &exitFt, &kernelFt, &userFt)) {
        outProc100Ns = fileTimeToU64(kernelFt) + fileTimeToU64(userFt);
    } else {
        outProc100Ns = 0ULL;
    }

    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        outMemoryMb = static_cast<f32>(pmc.WorkingSetSize) / (1024.0f * 1024.0f);
    }
}
#endif

} // namespace

PerfMonitor::PerfMonitor() {
    logicalCores_ = std::max(1U, std::thread::hardware_concurrency());
#ifdef _WIN32
    sampleWindowsProcessCounters(prevWallTime100Ns_, prevProcTime100Ns_, stats_.memoryMb);
#endif
}

void PerfMonitor::update(f32 dtSec, f32 gpuTimeMs) noexcept {
    if (dtSec <= 0.0f) {
        return;
    }
    sampleAccumSec_ += dtSec;
    ++frameAccumCount_;
    gpuMsAccum_ += std::max(0.0f, gpuTimeMs);

    if (sampleAccumSec_ < 0.45f) {
        return;
    }

    const f32 avgDt = sampleAccumSec_ / static_cast<f32>(std::max(1U, frameAccumCount_));
    stats_.frameMs = avgDt * 1000.0f;
    stats_.fps = (avgDt > 1e-5f) ? (1.0f / avgDt) : 0.0f;

    const f32 avgGpuMs = gpuMsAccum_ / static_cast<f32>(std::max(1U, frameAccumCount_));
    stats_.gpuTimeMs = avgGpuMs;
    stats_.gpuUsagePercent = (stats_.frameMs > 0.05f)
        ? std::clamp((avgGpuMs / stats_.frameMs) * 100.0f, 0.0f, 100.0f)
        : 0.0f;

#ifdef _WIN32
    u64 curWall = 0ULL;
    u64 curProc = 0ULL;
    sampleWindowsProcessCounters(curWall, curProc, stats_.memoryMb);
    if (curWall > prevWallTime100Ns_ && curProc >= prevProcTime100Ns_) {
        const f64 wallDelta = static_cast<f64>(curWall - prevWallTime100Ns_);
        const f64 procDelta = static_cast<f64>(curProc - prevProcTime100Ns_);
        const f64 cpuPct = (procDelta / (wallDelta * static_cast<f64>(logicalCores_))) * 100.0;
        stats_.cpuUsagePercent = static_cast<f32>(std::clamp(cpuPct, 0.0, 100.0));
    }
    prevWallTime100Ns_ = curWall;
    prevProcTime100Ns_ = curProc;
#endif

    sampleAccumSec_ = 0.0f;
    frameAccumCount_ = 0U;
    gpuMsAccum_ = 0.0f;
}

} // namespace voxel
