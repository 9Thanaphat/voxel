#pragma once

#include "core/Types.hpp"
#include "gfx/vk/DeferredDeletionQueue.hpp"
#include "gfx/vk/VkContext.hpp"
#include "gfx/vk/VkHandle.hpp"

#include <array>
#include <vector>

namespace voxel::vk {

/// Active frame context returned by VkSwapchain::beginFrame().
struct AcquiredFrame {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkImage colorImage = VK_NULL_HANDLE;
    VkImageView colorView = VK_NULL_HANDLE;
    VkImage depthImage = VK_NULL_HANDLE;
    VkImageView depthView = VK_NULL_HANDLE;
    VkExtent2D extent{};
    u32 swapchainImageIndex = 0U;
    u32 frameSlot = 0U;
    u64 frameNumber = 0U;
    bool valid = false;
};

/// Owns the Vulkan 1.3 swapchain, D32 depth buffer, double-buffered frame synchronization,
/// GPU timestamp queries (for HUD GPU ms), staging readback, and DeferredDeletionQueue.
class VkSwapchain {
public:
    static constexpr u32 kFramesInFlight = 2U;

    VkSwapchain(VkContext& ctx, u32 width, u32 height, i32 vsyncMode = 1);
    ~VkSwapchain() noexcept;

    VkSwapchain(const VkSwapchain&) = delete;
    VkSwapchain& operator=(const VkSwapchain&) = delete;
    VkSwapchain(VkSwapchain&&) = delete;
    VkSwapchain& operator=(VkSwapchain&&) = delete;

    /// Recreates swapchain + depth buffer for a new window extent or present mode.
    void recreate(u32 width, u32 height, i32 vsyncMode);

    /// Updates VSync mode (0 = Off/Immediate, -1 = Adaptive/Mailbox, 1 = On/FIFO).
    /// Returns the actual applied mode.
    [[nodiscard]] i32 setVsyncMode(i32 mode);

    /// Waits for the next frame slot, flushes retired resources, acquires a swapchain image,
    /// begins the command buffer, writes start GPU timestamp, and transitions color+depth attachments.
    [[nodiscard]] AcquiredFrame beginFrame(u32 desiredWidth, u32 desiredHeight);

    /// Transitions swapchain image to PRESENT_SRC_KHR (optionally copying to the staging readback
    /// buffer BEFORE presentation while the swapchain image is still owned by the app), writes end
    /// GPU timestamp, submits via Synchronization2 vkQueueSubmit2, and presents the swapchain image.
    void endFrameAndPresent(const AcquiredFrame& frame, bool captureReadback = false);

    /// Reads back the RGB24 pixels captured during the last `endFrameAndPresent(..., true)` call.
    [[nodiscard]] bool readCapturedRgb(int& outWidth, int& outHeight, std::vector<u8>& outTopDownRgb) const;

    [[nodiscard]] VkFormat colorFormat() const noexcept { return colorFormat_; }
    [[nodiscard]] VkFormat depthFormat() const noexcept { return depthFormat_; }
    [[nodiscard]] VkExtent2D extent() const noexcept { return extent_; }
    [[nodiscard]] i32 appliedVsyncMode() const noexcept { return appliedVsyncMode_; }
    [[nodiscard]] f32 lastGpuFrameMs() const noexcept { return lastGpuFrameMs_; }
    [[nodiscard]] u64 currentFrameNumber() const noexcept { return frameCounter_; }
    [[nodiscard]] DeferredDeletionQueue& deletionQueue() noexcept { return deletionQueue_; }

private:
    struct FrameSync {
        CommandPool commandPool;
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
        Semaphore imageAvailable;
        Fence inFlight;
        QueryPool timestampPool;
        bool hasTimestamps = false;
    };

    void createSwapchainResources(u32 width, u32 height, i32 vsyncMode);
    void createFrameSyncResources();

    VkContext& ctx_;
    Swapchain swapchain_;
    VkFormat colorFormat_ = VK_FORMAT_B8G8R8A8_UNORM;
    VkFormat depthFormat_ = VK_FORMAT_D32_SFLOAT;
    VkExtent2D extent_{};
    i32 requestedVsyncMode_ = 1;
    i32 appliedVsyncMode_ = 1;

    std::vector<VkImage> swapchainImages_;
    std::vector<ImageView> swapchainViews_;
    std::vector<Semaphore> renderFinishedSemaphores_;
    Image depthImage_;
    Buffer readbackBuffer_;
    VkExtent2D readbackExtent_{};
    bool readbackReady_ = false;

    std::array<FrameSync, kFramesInFlight> frames_{};
    DeferredDeletionQueue deletionQueue_{kFramesInFlight};

    u64 frameCounter_ = 0U;
    u32 lastPresentedImageIndex_ = UINT32_MAX;
    f32 lastGpuFrameMs_ = 0.0f;
};

/// Phase 1 live hardware verification: runs real Vulkan 1.3 Dynamic Rendering + Synchronization2
/// clear frames on `window`, checks GPU timestamp queries, staging RGB pixel readback, swapchain
/// resize, VSync switch, DeferredDeletionQueue retirement, and 0 validation errors.
[[nodiscard]] bool runVulkan13SelfTest(SDL_Window* window, std::string& outSummary);

} // namespace voxel::vk
