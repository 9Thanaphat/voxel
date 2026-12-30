#include "core/PerfMonitor.hpp"

#include <algorithm>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi1_4.h>
#include <psapi.h>
#endif

namespace voxel {

struct PerfMonitor::VramSampler {
#ifdef _WIN32
    struct ComRelease {
        void operator()(IUnknown* p) const noexcept {
            if (p != nullptr) {
                p->Release();
            }
        }
    };
    std::unique_ptr<IDXGIAdapter3, ComRelease> adapter;

    VramSampler() noexcept {
        IDXGIFactory4* rawFactory = nullptr;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&rawFactory))) || rawFactory == nullptr) {
            return;
        }
        std::unique_ptr<IDXGIFactory4, ComRelease> factory(rawFactory);

        // Pick primary non-software hardware adapter (highest dedicated VRAM)
        SIZE_T bestDedicated = 0U;
        for (UINT idx = 0U;; ++idx) {
            IDXGIAdapter1* rawA1 = nullptr;
            if (factory->EnumAdapters1(idx, &rawA1) == DXGI_ERROR_NOT_FOUND) {
                break;
            }
            if (rawA1 == nullptr) {
                continue;
            }
            std::unique_ptr<IDXGIAdapter1, ComRelease> a1(rawA1);
            DXGI_ADAPTER_DESC1 desc{};
            if (FAILED(a1->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0U) {
                continue;
            }
            IDXGIAdapter3* rawA3 = nullptr;
            if (SUCCEEDED(a1->QueryInterface(IID_PPV_ARGS(&rawA3))) && rawA3 != nullptr) {
                if (!adapter || desc.DedicatedVideoMemory > bestDedicated) {
                    bestDedicated = desc.DedicatedVideoMemory;
                    adapter.reset(rawA3);
                } else {
                    rawA3->Release();
                }
            }
        }
    }

    void sample(f32& outUsedMb, f32& outBudgetMb) const noexcept {
        if (!adapter) {
            return;
        }
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        if (SUCCEEDED(adapter->QueryVideoMemoryInfo(0U, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
            outUsedMb = static_cast<f32>(info.CurrentUsage) / (1024.0f * 1024.0f);
            outBudgetMb = static_cast<f32>(info.Budget) / (1024.0f * 1024.0f);
        }
    }
#else
    void sample(f32&, f32&) const noexcept {}
#endif
};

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

PerfMonitor::PerfMonitor()
    : vramSampler_(std::make_unique<VramSampler>()) {
    logicalCores_ = std::max(1U, std::thread::hardware_concurrency());
#ifdef _WIN32
    sampleWindowsProcessCounters(prevWallTime100Ns_, prevProcTime100Ns_, stats_.memoryMb);
    vramSampler_->sample(stats_.vramUsedMb, stats_.vramBudgetMb);
#endif
}

PerfMonitor::~PerfMonitor() noexcept = default;
PerfMonitor::PerfMonitor(PerfMonitor&&) noexcept = default;
PerfMonitor& PerfMonitor::operator=(PerfMonitor&&) noexcept = default;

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
    if (vramSampler_) {
        vramSampler_->sample(stats_.vramUsedMb, stats_.vramBudgetMb);
    }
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
