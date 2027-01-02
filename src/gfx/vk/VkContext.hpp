#pragma once

#include "core/Types.hpp"
#include "gfx/vk/VkHandle.hpp"

#include <SDL3/SDL_video.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace voxel::vk {

struct VulkanProbeResult {
    bool supported = false;
    std::string deviceName{};
    u32 apiVersion = 0U;
    std::string apiVersionString{};
    bool hasDedicatedTransferQueue = false;
    bool hasValidationLayer = false;
    std::string reason{};
};

/// Safely probes whether the current system + GPU supports our mandatory Vulkan 1.3 feature set
/// BEFORE creating any SDL window. Never throws; returns `supported = false` with a diagnostic
/// reason so the engine can automatically fall back to OpenGL 4.6 DSA.
[[nodiscard]] VulkanProbeResult probeVulkan13Support() noexcept;

/// Formats a packed Vulkan API version (VK_MAKE_API_VERSION) as "major.minor.patch".
[[nodiscard]] std::string formatVkApiVersion(u32 version);

/// Owns the core Vulkan 1.3 instance, debug messenger, surface, physical/logical device,
/// graphics/present/transfer queues, VMA allocator, and one-shot immediate upload context.
/// Non-copyable, non-movable (referenced by VkSwapchain and VkRenderer).
class VkContext {
public:
    VkContext(SDL_Window* window, bool enableValidation);
    ~VkContext() noexcept;

    VkContext(const VkContext&) = delete;
    VkContext& operator=(const VkContext&) = delete;
    VkContext(VkContext&&) = delete;
    VkContext& operator=(VkContext&&) = delete;

    void waitIdle() const noexcept;

    [[nodiscard]] VkInstance instance() const noexcept { return instance_.get(); }
    [[nodiscard]] VkSurfaceKHR surface() const noexcept { return surface_.get(); }
    [[nodiscard]] VkPhysicalDevice physicalDevice() const noexcept { return physicalDevice_; }
    [[nodiscard]] VkDevice device() const noexcept { return device_.get(); }
    [[nodiscard]] VmaAllocator allocator() const noexcept { return allocator_.get(); }

    [[nodiscard]] VkQueue graphicsQueue() const noexcept { return graphicsQueue_; }
    [[nodiscard]] VkQueue presentQueue() const noexcept { return presentQueue_; }
    [[nodiscard]] VkQueue transferQueue() const noexcept { return transferQueue_; }

    [[nodiscard]] u32 graphicsQueueFamily() const noexcept { return graphicsQueueFamily_; }
    [[nodiscard]] u32 presentQueueFamily() const noexcept { return presentQueueFamily_; }
    [[nodiscard]] u32 transferQueueFamily() const noexcept { return transferQueueFamily_; }
    [[nodiscard]] bool hasDedicatedTransferQueue() const noexcept { return hasDedicatedTransferQueue_; }

    [[nodiscard]] const std::string& deviceName() const noexcept { return deviceName_; }
    [[nodiscard]] const std::string& apiVersionString() const noexcept { return apiVersionString_; }
    [[nodiscard]] const std::string& backendDisplayName() const noexcept { return backendDisplayName_; }
    [[nodiscard]] f32 timestampPeriodNs() const noexcept { return timestampPeriodNs_; }
    [[nodiscard]] f32 maxSamplerAnisotropy() const noexcept { return maxSamplerAnisotropy_; }
    [[nodiscard]] bool validationEnabled() const noexcept { return validationEnabled_; }

    /// Allocates a VMA-managed VkBuffer (optionally CONCURRENT across graphics + dedicated transfer queues).
    [[nodiscard]] Buffer createBuffer(
        VkDeviceSize size,
        VkBufferUsageFlags usage,
        VmaAllocationCreateFlags vmaFlags,
        VmaMemoryUsage memUsage = VMA_MEMORY_USAGE_AUTO,
        bool concurrentTransfer = false) const;

    /// Executes a one-shot DMA buffer copy on the dedicated Transfer Queue (if present, else graphics queue).
    void transferSubmit(const std::function<void(VkCommandBuffer)>& recordFn) const;

    /// Allocates a VMA-managed 2D VkImage (or 2D array) and its primary VkImageView.
    [[nodiscard]] Image createImage2D(
        u32 width,
        u32 height,
        VkFormat format,
        VkImageUsageFlags usage,
        VkImageAspectFlags aspectMask,
        u32 mipLevels = 1U,
        u32 arrayLayers = 1U) const;

    /// Executes a one-shot command buffer synchronously on the graphics queue.
    void immediateSubmit(const std::function<void(VkCommandBuffer)>& recordFn) const;

    /// Inserts a Vulkan 1.3 Synchronization2 image layout transition barrier.
    static void transitionImageLayout(
        VkCommandBuffer cmd,
        VkImage image,
        VkImageLayout oldLayout,
        VkImageLayout newLayout,
        VkImageAspectFlags aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        u32 mipLevels = 1U,
        u32 arrayLayers = 1U) noexcept;

    /// Returns true if 0 validation errors were recorded since initialization.
    [[nodiscard]] bool checkValidationErrors(std::string& outError) const;

    /// Internal callback hook invoked by VK_EXT_debug_utils messenger.
    void recordValidationMessage(
        VkDebugUtilsMessageSeverityFlagBitsEXT severity,
        const char* message) noexcept;

private:
    // Strict member declaration order -> reverse destruction order:
    // immediate resources -> allocator -> device -> surface -> debugMessenger -> instance.
    Instance instance_;
    DebugMessenger debugMessenger_;
    Surface surface_;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    Device device_;
    Allocator allocator_;

    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkQueue presentQueue_ = VK_NULL_HANDLE;
    VkQueue transferQueue_ = VK_NULL_HANDLE;
    u32 graphicsQueueFamily_ = UINT32_MAX;
    u32 presentQueueFamily_ = UINT32_MAX;
    u32 transferQueueFamily_ = UINT32_MAX;
    bool hasDedicatedTransferQueue_ = false;

    CommandPool immediateCommandPool_;
    VkCommandBuffer immediateCommandBuffer_ = VK_NULL_HANDLE;
    Fence immediateFence_;

    CommandPool transferCommandPool_;
    VkCommandBuffer transferCommandBuffer_ = VK_NULL_HANDLE;
    Fence transferFence_;

    std::string deviceName_{"Unknown Vulkan GPU"};
    std::string apiVersionString_{"1.3.0"};
    std::string backendDisplayName_{"Vulkan 1.3"};
    f32 timestampPeriodNs_ = 1.0f;
    f32 maxSamplerAnisotropy_ = 1.0f;
    bool validationEnabled_ = false;

    mutable std::mutex validationMutex_;
    std::atomic<u32> validationErrorCount_{0U};
    std::string lastValidationError_{};
};

} // namespace voxel::vk
