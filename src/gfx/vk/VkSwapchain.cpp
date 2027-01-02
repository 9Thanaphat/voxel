#include "gfx/vk/VkSwapchain.hpp"
#include "gfx/vk/VkShaderModule.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <stdexcept>

namespace voxel::vk {

namespace {

[[nodiscard]] VkSurfaceFormatKHR chooseSurfaceFormat(
    const std::vector<VkSurfaceFormatKHR>& formats) noexcept {
    // Prefer UNORM swapchain so existing sRGB-authored shaders / gamma curve match OpenGL 1:1.
    for (const auto& fmt : formats) {
        if (fmt.format == VK_FORMAT_B8G8R8A8_UNORM &&
            fmt.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            return fmt;
        }
    }
    for (const auto& fmt : formats) {
        if (fmt.format == VK_FORMAT_R8G8B8A8_UNORM &&
            fmt.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            return fmt;
        }
    }
    return formats.front();
}

[[nodiscard]] VkPresentModeKHR choosePresentMode(
    const std::vector<VkPresentModeKHR>& modes,
    i32 requestedVsync,
    i32& outAppliedVsync) noexcept {
    auto hasMode = [&](VkPresentModeKHR target) {
        return std::find(modes.begin(), modes.end(), target) != modes.end();
    };

    if (requestedVsync == 0) {
        if (hasMode(VK_PRESENT_MODE_IMMEDIATE_KHR)) {
            outAppliedVsync = 0;
            return VK_PRESENT_MODE_IMMEDIATE_KHR;
        }
        if (hasMode(VK_PRESENT_MODE_MAILBOX_KHR)) {
            outAppliedVsync = -1;
            return VK_PRESENT_MODE_MAILBOX_KHR;
        }
    } else if (requestedVsync < 0) {
        if (hasMode(VK_PRESENT_MODE_MAILBOX_KHR)) {
            outAppliedVsync = -1;
            return VK_PRESENT_MODE_MAILBOX_KHR;
        }
        if (hasMode(VK_PRESENT_MODE_FIFO_RELAXED_KHR)) {
            outAppliedVsync = -1;
            return VK_PRESENT_MODE_FIFO_RELAXED_KHR;
        }
    }
    outAppliedVsync = 1;
    return VK_PRESENT_MODE_FIFO_KHR;
}

[[nodiscard]] VkExtent2D chooseExtent(
    const VkSurfaceCapabilitiesKHR& caps,
    u32 desiredWidth,
    u32 desiredHeight) noexcept {
    if (caps.currentExtent.width != UINT32_MAX) {
        return caps.currentExtent;
    }
    VkExtent2D extent{};
    extent.width = std::clamp(desiredWidth, caps.minImageExtent.width, caps.maxImageExtent.width);
    extent.height = std::clamp(desiredHeight, caps.minImageExtent.height, caps.maxImageExtent.height);
    return extent;
}

} // namespace

VkSwapchain::VkSwapchain(VkContext& ctx, u32 width, u32 height, i32 vsyncMode)
    : ctx_(ctx), requestedVsyncMode_(vsyncMode) {
    createFrameSyncResources();
    createSwapchainResources(width, height, vsyncMode);
}

VkSwapchain::~VkSwapchain() noexcept {
    ctx_.waitIdle();
    deletionQueue_.flushAll();
}

void VkSwapchain::createFrameSyncResources() {
    VkDevice dev = ctx_.device();
    for (u32 i = 0U; i < kFramesInFlight; ++i) {
        auto& f = frames_[i];

        auto poolInfo = vkStruct<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = ctx_.graphicsQueueFamily();
        VkCommandPool rawPool = VK_NULL_HANDLE;
        vkCheck(vkCreateCommandPool(dev, &poolInfo, nullptr, &rawPool), "vkCreateCommandPool(frame)");
        f.commandPool = CommandPool{dev, rawPool};

        auto cmdAlloc = vkStruct<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
        cmdAlloc.commandPool = f.commandPool.get();
        cmdAlloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cmdAlloc.commandBufferCount = 1U;
        vkCheck(vkAllocateCommandBuffers(dev, &cmdAlloc, &f.commandBuffer), "vkAllocateCommandBuffers(frame)");

        auto semInfo = vkStruct<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
        VkSemaphore rawSem = VK_NULL_HANDLE;
        vkCheck(vkCreateSemaphore(dev, &semInfo, nullptr, &rawSem), "vkCreateSemaphore(imgAvail)");
        f.imageAvailable = Semaphore{dev, rawSem};

        auto fenceInfo = vkStruct<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VkFence rawFence = VK_NULL_HANDLE;
        vkCheck(vkCreateFence(dev, &fenceInfo, nullptr, &rawFence), "vkCreateFence(inFlight)");
        f.inFlight = Fence{dev, rawFence};

        auto qpInfo = vkStruct<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO);
        qpInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qpInfo.queryCount = 2U;
        VkQueryPool rawQp = VK_NULL_HANDLE;
        vkCheck(vkCreateQueryPool(dev, &qpInfo, nullptr, &rawQp), "vkCreateQueryPool(timestamp)");
        f.timestampPool = QueryPool{dev, rawQp};
        f.hasTimestamps = false;
    }
}

void VkSwapchain::createSwapchainResources(u32 width, u32 height, i32 vsyncMode) {
    VkPhysicalDevice phys = ctx_.physicalDevice();
    VkSurfaceKHR surface = ctx_.surface();
    VkDevice dev = ctx_.device();

    VkSurfaceCapabilitiesKHR caps{};
    vkCheck(
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &caps),
        "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");

    u32 fmtCount = 0U;
    vkCheck(vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &fmtCount, nullptr), "getSurfaceFormats");
    std::vector<VkSurfaceFormatKHR> formats(fmtCount);
    vkCheck(vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &fmtCount, formats.data()), "getSurfaceFormats(list)");

    u32 pmCount = 0U;
    vkCheck(vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &pmCount, nullptr), "getPresentModes");
    std::vector<VkPresentModeKHR> presentModes(pmCount);
    vkCheck(
        vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &pmCount, presentModes.data()),
        "getPresentModes(list)");

    const VkSurfaceFormatKHR surfaceFormat = chooseSurfaceFormat(formats);
    const VkPresentModeKHR presentMode = choosePresentMode(presentModes, vsyncMode, appliedVsyncMode_);
    const VkExtent2D newExtent = chooseExtent(caps, std::max(width, 1U), std::max(height, 1U));

    u32 imageCount = std::max(caps.minImageCount + 1U, 3U);
    if (caps.maxImageCount > 0U && imageCount > caps.maxImageCount) {
        imageCount = caps.maxImageCount;
    }

    VkImageUsageFlags imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if ((caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0U) {
        imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    if ((caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0U) {
        imageUsage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }

    auto scInfo = vkStruct<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
    scInfo.surface = surface;
    scInfo.minImageCount = imageCount;
    scInfo.imageFormat = surfaceFormat.format;
    scInfo.imageColorSpace = surfaceFormat.colorSpace;
    scInfo.imageExtent = newExtent;
    scInfo.imageArrayLayers = 1U;
    scInfo.imageUsage = imageUsage;

    const u32 queueFamilies[2] = {ctx_.graphicsQueueFamily(), ctx_.presentQueueFamily()};
    if (ctx_.graphicsQueueFamily() != ctx_.presentQueueFamily()) {
        scInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        scInfo.queueFamilyIndexCount = 2U;
        scInfo.pQueueFamilyIndices = queueFamilies;
    } else {
        scInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }

    scInfo.preTransform = caps.currentTransform;
    scInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    scInfo.presentMode = presentMode;
    scInfo.clipped = VK_TRUE;
    scInfo.oldSwapchain = swapchain_.get();

    VkSwapchainKHR rawSwapchain = VK_NULL_HANDLE;
    vkCheck(vkCreateSwapchainKHR(dev, &scInfo, nullptr, &rawSwapchain), "vkCreateSwapchainKHR");

    // Clear old image views & swapchain AFTER creating the new one using oldSwapchain handoff.
    swapchainViews_.clear();
    renderFinishedSemaphores_.clear();
    readbackBuffer_.reset();
    readbackReady_ = false;
    swapchain_ = Swapchain{dev, rawSwapchain};

    colorFormat_ = surfaceFormat.format;
    extent_ = newExtent;
    requestedVsyncMode_ = vsyncMode;
    lastPresentedImageIndex_ = UINT32_MAX;

    u32 actualCount = 0U;
    vkCheck(vkGetSwapchainImagesKHR(dev, swapchain_.get(), &actualCount, nullptr), "vkGetSwapchainImagesKHR");
    swapchainImages_.resize(actualCount);
    vkCheck(
        vkGetSwapchainImagesKHR(dev, swapchain_.get(), &actualCount, swapchainImages_.data()),
        "vkGetSwapchainImagesKHR(list)");

    swapchainViews_.reserve(actualCount);
    renderFinishedSemaphores_.reserve(actualCount);
    for (u32 i = 0U; i < actualCount; ++i) {
        auto viewInfo = vkStruct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        viewInfo.image = swapchainImages_[i];
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = colorFormat_;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.baseMipLevel = 0U;
        viewInfo.subresourceRange.levelCount = 1U;
        viewInfo.subresourceRange.baseArrayLayer = 0U;
        viewInfo.subresourceRange.layerCount = 1U;

        VkImageView rawView = VK_NULL_HANDLE;
        vkCheck(vkCreateImageView(dev, &viewInfo, nullptr, &rawView), "vkCreateImageView(swapchain)");
        swapchainViews_.emplace_back(dev, rawView);

        auto semInfo = vkStruct<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
        VkSemaphore rawSem = VK_NULL_HANDLE;
        vkCheck(vkCreateSemaphore(dev, &semInfo, nullptr, &rawSem), "vkCreateSemaphore(renderFinished)");
        renderFinishedSemaphores_.emplace_back(dev, rawSem);
    }

    depthImage_ = ctx_.createImage2D(
        extent_.width,
        extent_.height,
        depthFormat_,
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
        VK_IMAGE_ASPECT_DEPTH_BIT);
}

void VkSwapchain::recreate(u32 width, u32 height, i32 vsyncMode) {
    if (width == 0U || height == 0U) {
        return;
    }
    ctx_.waitIdle();
    deletionQueue_.flushAll();
    createSwapchainResources(width, height, vsyncMode);
}

i32 VkSwapchain::setVsyncMode(i32 mode) {
    if (mode != requestedVsyncMode_) {
        recreate(extent_.width, extent_.height, mode);
    }
    return appliedVsyncMode_;
}

AcquiredFrame VkSwapchain::beginFrame(u32 desiredWidth, u32 desiredHeight) {
    AcquiredFrame out{};
    if (desiredWidth == 0U || desiredHeight == 0U) {
        return out;
    }

    if (desiredWidth != extent_.width || desiredHeight != extent_.height) {
        recreate(desiredWidth, desiredHeight, requestedVsyncMode_);
    }

    const u32 slot = static_cast<u32>(frameCounter_ % static_cast<u64>(kFramesInFlight));
    auto& f = frames_[slot];
    VkDevice dev = ctx_.device();

    VkFence rawFence = f.inFlight.get();
    vkCheck(vkWaitForFences(dev, 1U, &rawFence, VK_TRUE, UINT64_MAX), "vkWaitForFences(beginFrame)");

    // Read completed GPU timestamp from previous execution of this slot.
    if (f.hasTimestamps) {
        u64 timestamps[2] = {0U, 0U};
        const VkResult qRes = vkGetQueryPoolResults(
            dev,
            f.timestampPool.get(),
            0U,
            2U,
            sizeof(timestamps),
            timestamps,
            sizeof(u64),
            VK_QUERY_RESULT_64_BIT);
        if (qRes == VK_SUCCESS && timestamps[1] >= timestamps[0]) {
            const f64 deltaNs =
                static_cast<f64>(timestamps[1] - timestamps[0]) * static_cast<f64>(ctx_.timestampPeriodNs());
            lastGpuFrameMs_ = static_cast<f32>(deltaNs * 1e-6);
        }
        f.hasTimestamps = false;
    }

    // Flush deferred resources retired on or before this frame slot.
    deletionQueue_.flushCompleted(frameCounter_);

    u32 imageIndex = 0U;
    VkResult acqRes = vkAcquireNextImageKHR(
        dev,
        swapchain_.get(),
        UINT64_MAX,
        f.imageAvailable.get(),
        VK_NULL_HANDLE,
        &imageIndex);

    if (acqRes == VK_ERROR_OUT_OF_DATE_KHR) {
        recreate(desiredWidth, desiredHeight, requestedVsyncMode_);
        acqRes = vkAcquireNextImageKHR(
            dev,
            swapchain_.get(),
            UINT64_MAX,
            f.imageAvailable.get(),
            VK_NULL_HANDLE,
            &imageIndex);
    }
    if (acqRes != VK_SUCCESS && acqRes != VK_SUBOPTIMAL_KHR) {
        vkCheck(acqRes, "vkAcquireNextImageKHR");
    }

    vkCheck(vkResetFences(dev, 1U, &rawFence), "vkResetFences(beginFrame)");
    vkCheck(vkResetCommandBuffer(f.commandBuffer, 0U), "vkResetCommandBuffer(beginFrame)");

    auto beginInfo = vkStruct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkCheck(vkBeginCommandBuffer(f.commandBuffer, &beginInfo), "vkBeginCommandBuffer(frame)");

    vkCmdResetQueryPool(f.commandBuffer, f.timestampPool.get(), 0U, 2U);
    vkCmdWriteTimestamp2(
        f.commandBuffer,
        VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
        f.timestampPool.get(),
        0U);

    VkContext::transitionImageLayout(
        f.commandBuffer,
        swapchainImages_[imageIndex],
        VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_IMAGE_ASPECT_COLOR_BIT);

    VkContext::transitionImageLayout(
        f.commandBuffer,
        depthImage_.get(),
        VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
        VK_IMAGE_ASPECT_DEPTH_BIT);

    out.cmd = f.commandBuffer;
    out.colorImage = swapchainImages_[imageIndex];
    out.colorView = swapchainViews_[imageIndex].get();
    out.depthImage = depthImage_.get();
    out.depthView = depthImage_.view();
    out.extent = extent_;
    out.swapchainImageIndex = imageIndex;
    out.frameSlot = slot;
    out.frameNumber = frameCounter_;
    out.valid = true;
    return out;
}

void VkSwapchain::endFrameAndPresent(const AcquiredFrame& frame, bool captureReadback) {
    if (!frame.valid) {
        return;
    }

    auto& f = frames_[frame.frameSlot];

    if (captureReadback && frame.extent.width > 0U && frame.extent.height > 0U) {
        const VkDeviceSize byteSize =
            static_cast<VkDeviceSize>(frame.extent.width) *
            static_cast<VkDeviceSize>(frame.extent.height) * 4U;
        if (!readbackBuffer_ || readbackBuffer_.size() < byteSize) {
            readbackBuffer_ = ctx_.createBuffer(
                byteSize,
                VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
        }

        VkContext::transitionImageLayout(
            frame.cmd,
            frame.colorImage,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT);

        VkBufferImageCopy region{};
        region.bufferOffset = 0U;
        region.bufferRowLength = 0U;
        region.bufferImageHeight = 0U;
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.mipLevel = 0U;
        region.imageSubresource.baseArrayLayer = 0U;
        region.imageSubresource.layerCount = 1U;
        region.imageOffset = VkOffset3D{0, 0, 0};
        region.imageExtent = VkExtent3D{frame.extent.width, frame.extent.height, 1U};

        vkCmdCopyImageToBuffer(
            frame.cmd,
            frame.colorImage,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            readbackBuffer_.get(),
            1U,
            &region);

        VkContext::transitionImageLayout(
            frame.cmd,
            frame.colorImage,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_IMAGE_ASPECT_COLOR_BIT);

        readbackExtent_ = frame.extent;
        readbackReady_ = true;
    } else {
        VkContext::transitionImageLayout(
            frame.cmd,
            frame.colorImage,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_IMAGE_ASPECT_COLOR_BIT);
    }

    vkCmdWriteTimestamp2(
        frame.cmd,
        VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT,
        f.timestampPool.get(),
        1U);
    f.hasTimestamps = true;

    vkCheck(vkEndCommandBuffer(frame.cmd), "vkEndCommandBuffer(frame)");

    auto waitSem = vkStruct<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO);
    waitSem.semaphore = f.imageAvailable.get();
    waitSem.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

    VkSemaphore renderFinished = renderFinishedSemaphores_[frame.swapchainImageIndex].get();
    auto signalSem = vkStruct<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO);
    signalSem.semaphore = renderFinished;
    signalSem.stageMask = VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT;

    auto cmdSubmit = vkStruct<VkCommandBufferSubmitInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO);
    cmdSubmit.commandBuffer = frame.cmd;

    auto submitInfo = vkStruct<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
    submitInfo.waitSemaphoreInfoCount = 1U;
    submitInfo.pWaitSemaphoreInfos = &waitSem;
    submitInfo.commandBufferInfoCount = 1U;
    submitInfo.pCommandBufferInfos = &cmdSubmit;
    submitInfo.signalSemaphoreInfoCount = 1U;
    submitInfo.pSignalSemaphoreInfos = &signalSem;

    vkCheck(vkQueueSubmit2(ctx_.graphicsQueue(), 1U, &submitInfo, f.inFlight.get()), "vkQueueSubmit2(frame)");

    VkSwapchainKHR sc = swapchain_.get();
    u32 imgIdx = frame.swapchainImageIndex;
    auto presentInfo = vkStruct<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
    presentInfo.waitSemaphoreCount = 1U;
    presentInfo.pWaitSemaphores = &renderFinished;
    presentInfo.swapchainCount = 1U;
    presentInfo.pSwapchains = &sc;
    presentInfo.pImageIndices = &imgIdx;

    const VkResult presRes = vkQueuePresentKHR(ctx_.presentQueue(), &presentInfo);
    if (presRes == VK_ERROR_OUT_OF_DATE_KHR || presRes == VK_SUBOPTIMAL_KHR) {
        recreate(extent_.width, extent_.height, requestedVsyncMode_);
    } else if (presRes != VK_SUCCESS) {
        vkCheck(presRes, "vkQueuePresentKHR");
    }

    lastPresentedImageIndex_ = imgIdx;
    ++frameCounter_;
}

bool VkSwapchain::readCapturedRgb(
    int& outWidth,
    int& outHeight,
    std::vector<u8>& outTopDownRgb) const {
    if (!readbackReady_ || !readbackBuffer_ || !readbackBuffer_.mappedData() ||
        readbackExtent_.width == 0U || readbackExtent_.height == 0U) {
        return false;
    }

    ctx_.waitIdle();

    const u32 w = readbackExtent_.width;
    const u32 h = readbackExtent_.height;
    const VkDeviceSize byteSize = static_cast<VkDeviceSize>(w) * static_cast<VkDeviceSize>(h) * 4U;

    vmaInvalidateAllocation(ctx_.allocator(), readbackBuffer_.allocation(), 0U, byteSize);

    const bool isBgra =
        (colorFormat_ == VK_FORMAT_B8G8R8A8_UNORM || colorFormat_ == VK_FORMAT_B8G8R8A8_SRGB);

    const auto* srcBytes = static_cast<const u8*>(readbackBuffer_.mappedData());
    outTopDownRgb.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 3U);
    const std::size_t pixelCount = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    for (std::size_t i = 0U; i < pixelCount; ++i) {
        const u8 c0 = srcBytes[i * 4U + 0U];
        const u8 c1 = srcBytes[i * 4U + 1U];
        const u8 c2 = srcBytes[i * 4U + 2U];
        outTopDownRgb[i * 3U + 0U] = isBgra ? c2 : c0;
        outTopDownRgb[i * 3U + 1U] = c1;
        outTopDownRgb[i * 3U + 2U] = isBgra ? c0 : c2;
    }

    outWidth = static_cast<int>(w);
    outHeight = static_cast<int>(h);
    return true;
}

bool runVulkan13SelfTest(SDL_Window* window, std::string& outSummary) {
    try {
#ifndef NDEBUG
        constexpr bool kEnableValidation = true;
#else
        constexpr bool kEnableValidation = false;
#endif
        VkContext ctx(window, kEnableValidation);

        int fbW = 1280;
        int fbH = 720;
        SDL_GetWindowSizeInPixels(window, &fbW, &fbH);
        VkSwapchain swapchain(ctx, static_cast<u32>(std::max(fbW, 1)), static_cast<u32>(std::max(fbH, 1)), 0);

        // Verify DeferredDeletionQueue retirement across real frames.
        u32 retiredTokens = 0U;
        for (int frameIdx = 0; frameIdx < 4; ++frameIdx) {
            if (frameIdx == 2) {
                // Exercise live VSync toggle & swapchain recreation mid-run.
                (void)swapchain.setVsyncMode(1);
            }

            const AcquiredFrame frame = swapchain.beginFrame(
                static_cast<u32>(std::max(fbW, 1)),
                static_cast<u32>(std::max(fbH, 1)));
            if (!frame.valid) {
                outSummary = "VkSwapchain::beginFrame returned invalid frame";
                return false;
            }

            if (frameIdx == 0) {
                swapchain.deletionQueue().enqueue(frame.frameNumber, [&retiredTokens]() {
                    ++retiredTokens;
                });
            }

            // Record a real Vulkan 1.3 Dynamic Rendering clear pass (sky blue RGBA: 64, 128, 224).
            auto colorAtt = vkStruct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
            colorAtt.imageView = frame.colorView;
            colorAtt.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            colorAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            colorAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            colorAtt.clearValue.color.float32[0] = 64.0f / 255.0f;
            colorAtt.clearValue.color.float32[1] = 128.0f / 255.0f;
            colorAtt.clearValue.color.float32[2] = 224.0f / 255.0f;
            colorAtt.clearValue.color.float32[3] = 1.0f;

            auto depthAtt = vkStruct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
            depthAtt.imageView = frame.depthView;
            depthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
            depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            depthAtt.clearValue.depthStencil.depth = 1.0f;
            depthAtt.clearValue.depthStencil.stencil = 0U;

            auto renderInfo = vkStruct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
            renderInfo.renderArea = VkRect2D{VkOffset2D{0, 0}, frame.extent};
            renderInfo.layerCount = 1U;
            renderInfo.colorAttachmentCount = 1U;
            renderInfo.pColorAttachments = &colorAtt;
            renderInfo.pDepthAttachment = &depthAtt;

            vkCmdBeginRendering(frame.cmd, &renderInfo);
            vkCmdEndRendering(frame.cmd);

            swapchain.endFrameAndPresent(frame, /*captureReadback=*/frameIdx == 3);
        }

        // Verify staging readback pixel values match our Dynamic Rendering clear color.
        int readW = 0;
        int readH = 0;
        std::vector<u8> rgb;
        if (!swapchain.readCapturedRgb(readW, readH, rgb) || rgb.size() < 3U) {
            outSummary = "readCapturedRgb failed";
            return false;
        }
        const std::size_t centerIdx =
            (static_cast<std::size_t>(readH / 2) * static_cast<std::size_t>(readW) +
             static_cast<std::size_t>(readW / 2)) *
            3U;
        const int r = static_cast<int>(rgb[centerIdx + 0U]);
        const int g = static_cast<int>(rgb[centerIdx + 1U]);
        const int b = static_cast<int>(rgb[centerIdx + 2U]);
        const bool colorMatch =
            (std::abs(r - 64) <= 2) && (std::abs(g - 128) <= 2) && (std::abs(b - 224) <= 2);
        if (!colorMatch) {
            char buf[160];
            std::snprintf(
                buf,
                sizeof(buf),
                "Readback pixel mismatch: got RGB(%d,%d,%d), expected ~(64,128,224)",
                r,
                g,
                b);
            outSummary = buf;
            return false;
        }

        if (retiredTokens != 1U) {
            outSummary = "DeferredDeletionQueue failed to retire queued resource during frame loop";
            return false;
        }

        // Verify all compiled Vulkan 1.3 SPIR-V shader modules load cleanly through the driver & validation layer.
        u32 loadedSpvCount = 0U;
        const std::filesystem::path spvDir = std::filesystem::current_path() / "assets" / "shaders_spv";
        std::filesystem::path resolvedSpvDir = spvDir;
        if (!std::filesystem::exists(resolvedSpvDir)) {
            resolvedSpvDir = std::filesystem::path("build") / "debug" / "assets" / "shaders_spv";
        }
        if (std::filesystem::exists(resolvedSpvDir)) {
            for (const auto& entry : std::filesystem::directory_iterator(resolvedSpvDir)) {
                if (entry.is_regular_file() && entry.path().extension() == ".spv") {
                    ShaderModule mod = loadSpirvShaderModule(ctx.device(), entry.path());
                    if (!mod) {
                        outSummary = "Failed to load SPIR-V module: " + entry.path().filename().string();
                        return false;
                    }
                    ++loadedSpvCount;
                }
            }
        }

        std::string valErr;
        if (!ctx.checkValidationErrors(valErr)) {
            outSummary = valErr;
            return false;
        }

        char summaryBuf[360];
        std::snprintf(
            summaryBuf,
            sizeof(summaryBuf),
            "Vulkan 1.3 self-test passed (%s | API %s | %dx%d | transferQ=%s | gpu=%.3fms | readback=RGB(%d,%d,%d) | spv=%u | validation=%s)",
            ctx.deviceName().c_str(),
            ctx.apiVersionString().c_str(),
            readW,
            readH,
            ctx.hasDedicatedTransferQueue() ? "dedicated" : "shared",
            static_cast<double>(swapchain.lastGpuFrameMs()),
            r,
            g,
            b,
            loadedSpvCount,
            ctx.validationEnabled() ? "ON(0 errors)" : "not-installed");
        outSummary = summaryBuf;
        return true;
    } catch (const std::exception& e) {
        outSummary = std::string("Vulkan 1.3 self-test exception: ") + e.what();
        return false;
    }
}

} // namespace voxel::vk
