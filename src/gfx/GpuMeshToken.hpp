#pragma once

#include "core/Types.hpp"

#include <utility>

namespace voxel {

enum class GraphicsBackend : u8 {
    Auto = 0,
    Vulkan = 1,
    OpenGL = 2,
};

[[nodiscard]] constexpr const char* graphicsBackendName(GraphicsBackend backend) noexcept {
    switch (backend) {
        case GraphicsBackend::Auto:   return "AUTO";
        case GraphicsBackend::Vulkan: return "VULKAN 1.3";
        case GraphicsBackend::OpenGL: return "OPENGL 4.6";
    }
    return "UNKNOWN";
}

/// Backend-agnostic pool interface owning GPU vertex/index buffers (OpenGL VAO/VBO/EBO or Vulkan VkBuffer+VmaAllocation).
/// Lifetime invariant: every GpuMeshToken MUST be destroyed before its owning GpuMeshPool (IRenderer).
class GpuMeshPool {
public:
    virtual ~GpuMeshPool() noexcept = default;
    virtual void releaseMesh(u64 meshId) noexcept = 0;
};

/// Move-only RAII token referencing a GPU mesh owned by a GpuMeshPool (zero OpenGL/Vulkan headers!).
class GpuMeshToken {
public:
    GpuMeshToken() noexcept = default;
    GpuMeshToken(GpuMeshPool* pool, u64 id) noexcept : pool_(pool), id_(id) {}

    ~GpuMeshToken() noexcept { reset(); }

    GpuMeshToken(const GpuMeshToken&) = delete;
    GpuMeshToken& operator=(const GpuMeshToken&) = delete;

    GpuMeshToken(GpuMeshToken&& other) noexcept
        : pool_(std::exchange(other.pool_, nullptr)),
          id_(std::exchange(other.id_, 0ULL)) {}

    GpuMeshToken& operator=(GpuMeshToken&& other) noexcept {
        if (this != &other) {
            reset();
            pool_ = std::exchange(other.pool_, nullptr);
            id_ = std::exchange(other.id_, 0ULL);
        }
        return *this;
    }

    void reset() noexcept {
        if (pool_ != nullptr && id_ != 0ULL) {
            pool_->releaseMesh(id_);
        }
        pool_ = nullptr;
        id_ = 0ULL;
    }

    [[nodiscard]] u64 id() const noexcept { return id_; }
    [[nodiscard]] explicit operator bool() const noexcept { return pool_ != nullptr && id_ != 0ULL; }

private:
    GpuMeshPool* pool_ = nullptr;
    u64 id_ = 0ULL;
};

} // namespace voxel
