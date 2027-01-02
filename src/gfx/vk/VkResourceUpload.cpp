#include "gfx/vk/VkResourceUpload.hpp"

#include "gfx/ImageLoader.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace voxel::vk {

namespace {

[[nodiscard]] u32 calcMipLevels(u32 width, u32 height) noexcept {
    const u32 maxDim = std::max(width, height);
    return static_cast<u32>(std::floor(std::log2(static_cast<f64>(std::max(maxDim, 1U))))) + 1U;
}

void transitionSubresource(
    VkCommandBuffer cmd,
    VkImage image,
    VkImageLayout oldLayout,
    VkImageLayout newLayout,
    VkPipelineStageFlags2 srcStage,
    VkAccessFlags2 srcAccess,
    VkPipelineStageFlags2 dstStage,
    VkAccessFlags2 dstAccess,
    u32 baseMip,
    u32 mipCount,
    u32 arrayLayers) noexcept {
    auto barrier = vkStruct<VkImageMemoryBarrier2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
    barrier.srcStageMask = srcStage;
    barrier.srcAccessMask = srcAccess;
    barrier.dstStageMask = dstStage;
    barrier.dstAccessMask = dstAccess;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel = baseMip;
    barrier.subresourceRange.levelCount = mipCount;
    barrier.subresourceRange.baseArrayLayer = 0U;
    barrier.subresourceRange.layerCount = arrayLayers;

    auto dep = vkStruct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
    dep.imageMemoryBarrierCount = 1U;
    dep.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(cmd, &dep);
}

void generateMipmapsCmd(
    VkCommandBuffer cmd,
    VkImage image,
    u32 width,
    u32 height,
    u32 mipLevels,
    u32 arrayLayers) noexcept {
    i32 mipW = static_cast<i32>(width);
    i32 mipH = static_cast<i32>(height);

    for (u32 mip = 1U; mip < mipLevels; ++mip) {
        // Transition previous mip (mip - 1) from TRANSFER_DST -> TRANSFER_SRC
        transitionSubresource(
            cmd,
            image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_READ_BIT,
            mip - 1U,
            1U,
            arrayLayers);

        // Transition target mip from UNDEFINED -> TRANSFER_DST
        transitionSubresource(
            cmd,
            image,
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
            0U,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            mip,
            1U,
            arrayLayers);

        const i32 nextW = std::max(mipW / 2, 1);
        const i32 nextH = std::max(mipH / 2, 1);

        VkImageBlit blit{};
        blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.srcSubresource.mipLevel = mip - 1U;
        blit.srcSubresource.baseArrayLayer = 0U;
        blit.srcSubresource.layerCount = arrayLayers;
        blit.srcOffsets[0] = VkOffset3D{0, 0, 0};
        blit.srcOffsets[1] = VkOffset3D{mipW, mipH, 1};

        blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.dstSubresource.mipLevel = mip;
        blit.dstSubresource.baseArrayLayer = 0U;
        blit.dstSubresource.layerCount = arrayLayers;
        blit.dstOffsets[0] = VkOffset3D{0, 0, 0};
        blit.dstOffsets[1] = VkOffset3D{nextW, nextH, 1};

        vkCmdBlitImage(
            cmd,
            image,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            1U,
            &blit,
            VK_FILTER_LINEAR);

        // Transition finished mip - 1 from TRANSFER_SRC -> SHADER_READ_ONLY
        transitionSubresource(
            cmd,
            image,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_READ_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            mip - 1U,
            1U,
            arrayLayers);

        mipW = nextW;
        mipH = nextH;
    }

    // Transition final mip from TRANSFER_DST -> SHADER_READ_ONLY
    transitionSubresource(
        cmd,
        image,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        mipLevels - 1U,
        1U,
        arrayLayers);
}

} // namespace

Buffer uploadDeviceBuffer(
    const VkContext& ctx,
    const void* data,
    VkDeviceSize byteSize,
    VkBufferUsageFlags usage) {
    if (!data || byteSize == 0U) {
        return {};
    }

    Buffer staging = ctx.createBuffer(
        byteSize,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    std::memcpy(staging.mappedData(), data, static_cast<std::size_t>(byteSize));
    vmaFlushAllocation(ctx.allocator(), staging.allocation(), 0U, byteSize);

    Buffer deviceBuf = ctx.createBuffer(
        byteSize,
        usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        0U,
        VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE);

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        VkBufferCopy copy{};
        copy.srcOffset = 0U;
        copy.dstOffset = 0U;
        copy.size = byteSize;
        vkCmdCopyBuffer(cmd, staging.get(), deviceBuf.get(), 1U, &copy);
    });

    return deviceBuf;
}

Image uploadTexture2DRgba(
    const VkContext& ctx,
    std::span<const u8> rgba,
    u32 width,
    u32 height,
    bool generateMips) {
    const u32 mips = generateMips ? calcMipLevels(width, height) : 1U;
    VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (mips > 1U) {
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }

    Image img = ctx.createImage2D(
        width,
        height,
        VK_FORMAT_R8G8B8A8_UNORM,
        usage,
        VK_IMAGE_ASPECT_COLOR_BIT,
        mips,
        1U);

    const VkDeviceSize byteSize = static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height) * 4U;
    Buffer staging = ctx.createBuffer(
        byteSize,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    std::memcpy(staging.mappedData(), rgba.data(), static_cast<std::size_t>(std::min<VkDeviceSize>(byteSize, rgba.size())));
    vmaFlushAllocation(ctx.allocator(), staging.allocation(), 0U, byteSize);

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        transitionSubresource(
            cmd,
            img.get(),
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
            0U,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            0U,
            1U,
            1U);

        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.mipLevel = 0U;
        region.imageSubresource.baseArrayLayer = 0U;
        region.imageSubresource.layerCount = 1U;
        region.imageExtent = VkExtent3D{width, height, 1U};
        vkCmdCopyBufferToImage(cmd, staging.get(), img.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1U, &region);

        if (mips > 1U) {
            generateMipmapsCmd(cmd, img.get(), width, height, mips, 1U);
        } else {
            transitionSubresource(
                cmd,
                img.get(),
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                0U,
                1U,
                1U);
        }
    });

    return img;
}

Image uploadTexture2DFromFile(
    const VkContext& ctx,
    const std::filesystem::path& imagePath,
    bool generateMips) {
    const RgbaImage cpu = loadRgbaImage(imagePath);
    return uploadTexture2DRgba(
        ctx,
        cpu.pixels,
        static_cast<u32>(cpu.width),
        static_cast<u32>(cpu.height),
        generateMips);
}

Image uploadTexture2DArrayFromFiles(
    const VkContext& ctx,
    const std::vector<std::filesystem::path>& imagePaths,
    bool generateMips) {
    if (imagePaths.empty()) {
        return createDummyWhite2DArray(ctx);
    }

    std::vector<RgbaImage> layers;
    layers.reserve(imagePaths.size());
    for (const auto& p : imagePaths) {
        layers.push_back(loadRgbaImage(p));
    }

    const u32 width = static_cast<u32>(layers[0].width);
    const u32 height = static_cast<u32>(layers[0].height);
    const u32 layerCount = static_cast<u32>(layers.size());
    const u32 mips = generateMips ? calcMipLevels(width, height) : 1U;

    VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (mips > 1U) {
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }

    Image img = ctx.createImage2D(
        width,
        height,
        VK_FORMAT_R8G8B8A8_UNORM,
        usage,
        VK_IMAGE_ASPECT_COLOR_BIT,
        mips,
        layerCount);

    const VkDeviceSize layerBytes = static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height) * 4U;
    const VkDeviceSize totalBytes = layerBytes * static_cast<VkDeviceSize>(layerCount);
    Buffer staging = ctx.createBuffer(
        totalBytes,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);

    auto* dstPtr = static_cast<u8*>(staging.mappedData());
    for (u32 i = 0U; i < layerCount; ++i) {
        const auto& src = layers[i];
        if (static_cast<u32>(src.width) == width && static_cast<u32>(src.height) == height) {
            std::memcpy(dstPtr + static_cast<std::size_t>(i) * static_cast<std::size_t>(layerBytes),
                        src.pixels.data(),
                        static_cast<std::size_t>(layerBytes));
        } else {
            // Simple nearest resample if a layer has differing dimensions
            u8* layerOut = dstPtr + static_cast<std::size_t>(i) * static_cast<std::size_t>(layerBytes);
            for (u32 y = 0U; y < height; ++y) {
                const u32 sy = (y * static_cast<u32>(src.height)) / height;
                for (u32 x = 0U; x < width; ++x) {
                    const u32 sx = (x * static_cast<u32>(src.width)) / width;
                    const std::size_t srcIdx = (static_cast<std::size_t>(sy) * static_cast<std::size_t>(src.width) + sx) * 4U;
                    const std::size_t dstIdx = (static_cast<std::size_t>(y) * width + x) * 4U;
                    std::memcpy(layerOut + dstIdx, src.pixels.data() + srcIdx, 4U);
                }
            }
        }
    }
    vmaFlushAllocation(ctx.allocator(), staging.allocation(), 0U, totalBytes);

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        transitionSubresource(
            cmd,
            img.get(),
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
            0U,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            0U,
            1U,
            layerCount);

        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.mipLevel = 0U;
        region.imageSubresource.baseArrayLayer = 0U;
        region.imageSubresource.layerCount = layerCount;
        region.imageExtent = VkExtent3D{width, height, 1U};
        vkCmdCopyBufferToImage(cmd, staging.get(), img.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1U, &region);

        if (mips > 1U) {
            generateMipmapsCmd(cmd, img.get(), width, height, mips, layerCount);
        } else {
            transitionSubresource(
                cmd,
                img.get(),
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                0U,
                1U,
                layerCount);
        }
    });

    return img;
}

void updateTexture2DRgba(
    const VkContext& ctx,
    const Image& image,
    std::span<const u8> rgba,
    u32 width,
    u32 height) {
    if (!image || rgba.empty()) {
        return;
    }
    const VkDeviceSize byteSize = static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height) * 4U;
    Buffer staging = ctx.createBuffer(
        byteSize,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    std::memcpy(staging.mappedData(), rgba.data(), static_cast<std::size_t>(std::min<VkDeviceSize>(byteSize, rgba.size())));
    vmaFlushAllocation(ctx.allocator(), staging.allocation(), 0U, byteSize);

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        transitionSubresource(
            cmd,
            image.get(),
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            0U,
            1U,
            1U);

        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.mipLevel = 0U;
        region.imageSubresource.baseArrayLayer = 0U;
        region.imageSubresource.layerCount = 1U;
        region.imageExtent = VkExtent3D{width, height, 1U};
        vkCmdCopyBufferToImage(cmd, staging.get(), image.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1U, &region);

        transitionSubresource(
            cmd,
            image.get(),
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            0U,
            1U,
            1U);
    });
}

Image uploadTexture2DR8(
    const VkContext& ctx,
    std::span<const u8> data,
    u32 width,
    u32 height) {
    Image img = ctx.createImage2D(
        width,
        height,
        VK_FORMAT_R8_UNORM,
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        VK_IMAGE_ASPECT_COLOR_BIT,
        1U,
        1U);

    const VkDeviceSize byteSize = static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height);
    Buffer staging = ctx.createBuffer(
        byteSize,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    if (!data.empty()) {
        std::memcpy(staging.mappedData(), data.data(), static_cast<std::size_t>(std::min<VkDeviceSize>(byteSize, data.size())));
    } else {
        std::memset(staging.mappedData(), 0, static_cast<std::size_t>(byteSize));
    }
    vmaFlushAllocation(ctx.allocator(), staging.allocation(), 0U, byteSize);

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        transitionSubresource(
            cmd,
            img.get(),
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
            0U,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            0U,
            1U,
            1U);

        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.mipLevel = 0U;
        region.imageSubresource.baseArrayLayer = 0U;
        region.imageSubresource.layerCount = 1U;
        region.imageExtent = VkExtent3D{width, height, 1U};
        vkCmdCopyBufferToImage(cmd, staging.get(), img.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1U, &region);

        transitionSubresource(
            cmd,
            img.get(),
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            0U,
            1U,
            1U);
    });

    return img;
}

void updateTexture2DR8(
    const VkContext& ctx,
    const Image& image,
    std::span<const u8> data,
    u32 width,
    u32 height) {
    if (!image || data.empty()) {
        return;
    }
    const VkDeviceSize byteSize = static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height);
    Buffer staging = ctx.createBuffer(
        byteSize,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    std::memcpy(staging.mappedData(), data.data(), static_cast<std::size_t>(std::min<VkDeviceSize>(byteSize, data.size())));
    vmaFlushAllocation(ctx.allocator(), staging.allocation(), 0U, byteSize);

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        transitionSubresource(
            cmd,
            image.get(),
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            0U,
            1U,
            1U);

        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.mipLevel = 0U;
        region.imageSubresource.baseArrayLayer = 0U;
        region.imageSubresource.layerCount = 1U;
        region.imageExtent = VkExtent3D{width, height, 1U};
        vkCmdCopyBufferToImage(cmd, staging.get(), image.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1U, &region);

        transitionSubresource(
            cmd,
            image.get(),
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            0U,
            1U,
            1U);
    });
}

Image uploadTexture3DR8(
    const VkContext& ctx,
    std::span<const u8> data,
    u32 size) {
    auto imgInfo = vkStruct<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    imgInfo.imageType = VK_IMAGE_TYPE_3D;
    imgInfo.format = VK_FORMAT_R8_UNORM;
    imgInfo.extent = VkExtent3D{size, size, size};
    imgInfo.mipLevels = 1U;
    imgInfo.arrayLayers = 1U;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    VkImage rawImg = VK_NULL_HANDLE;
    VmaAllocation rawAlloc = VK_NULL_HANDLE;
    vkCheck(vmaCreateImage(ctx.allocator(), &imgInfo, &allocInfo, &rawImg, &rawAlloc, nullptr), "vmaCreateImage(3D)");

    auto viewInfo = vkStruct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
    viewInfo.image = rawImg;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_3D;
    viewInfo.format = VK_FORMAT_R8_UNORM;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.levelCount = 1U;
    viewInfo.subresourceRange.layerCount = 1U;

    VkImageView rawView = VK_NULL_HANDLE;
    const VkResult vr = vkCreateImageView(ctx.device(), &viewInfo, nullptr, &rawView);
    if (vr != VK_SUCCESS) {
        vmaDestroyImage(ctx.allocator(), rawImg, rawAlloc);
        vkCheck(vr, "vkCreateImageView(3D)");
    }

    Image img{
        ctx.allocator(),
        ctx.device(),
        rawImg,
        rawAlloc,
        ImageView{ctx.device(), rawView},
        imgInfo.extent,
        VK_FORMAT_R8_UNORM,
        1U,
        1U,
    };

    const VkDeviceSize byteSize =
        static_cast<VkDeviceSize>(size) * static_cast<VkDeviceSize>(size) * static_cast<VkDeviceSize>(size);
    Buffer staging = ctx.createBuffer(
        byteSize,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    std::memcpy(staging.mappedData(), data.data(), static_cast<std::size_t>(std::min<VkDeviceSize>(byteSize, data.size())));
    vmaFlushAllocation(ctx.allocator(), staging.allocation(), 0U, byteSize);

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        transitionSubresource(
            cmd,
            img.get(),
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
            0U,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            0U,
            1U,
            1U);

        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.mipLevel = 0U;
        region.imageSubresource.baseArrayLayer = 0U;
        region.imageSubresource.layerCount = 1U;
        region.imageExtent = VkExtent3D{size, size, size};
        vkCmdCopyBufferToImage(cmd, staging.get(), img.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1U, &region);

        transitionSubresource(
            cmd,
            img.get(),
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            0U,
            1U,
            1U);
    });

    return img;
}

Image createDummyWhite2D(const VkContext& ctx) {
    const u8 white[4] = {255U, 255U, 255U, 255U};
    return uploadTexture2DRgba(ctx, white, 1U, 1U, false);
}

Image createDummyWhite2DArray(const VkContext& ctx) {
    Image img = ctx.createImage2D(
        1U,
        1U,
        VK_FORMAT_R8G8B8A8_UNORM,
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        VK_IMAGE_ASPECT_COLOR_BIT,
        1U,
        2U);
    const u8 white[8] = {255U, 255U, 255U, 255U, 255U, 255U, 255U, 255U};
    Buffer staging = ctx.createBuffer(
        8U,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    std::memcpy(staging.mappedData(), white, 8U);
    vmaFlushAllocation(ctx.allocator(), staging.allocation(), 0U, 8U);

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        transitionSubresource(
            cmd, img.get(),
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0U,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            0U, 1U, 2U);

        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.layerCount = 2U;
        region.imageExtent = VkExtent3D{1U, 1U, 1U};
        vkCmdCopyBufferToImage(cmd, staging.get(), img.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1U, &region);

        transitionSubresource(
            cmd, img.get(),
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            0U, 1U, 2U);
    });
    return img;
}

Image createDummy3D(const VkContext& ctx) {
    const u8 v[1] = {128U};
    return uploadTexture3DR8(ctx, v, 1U);
}

Sampler createSampler(
    const VkContext& ctx,
    bool nearestFilter,
    bool clampToEdge,
    f32 maxAnisotropy,
    bool shadowCompare) {
    auto ci = vkStruct<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
    ci.magFilter = nearestFilter ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    ci.minFilter = nearestFilter ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    ci.mipmapMode = nearestFilter ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
    const VkSamplerAddressMode addr =
        clampToEdge ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
    ci.addressModeU = shadowCompare ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER : addr;
    ci.addressModeV = shadowCompare ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER : addr;
    ci.addressModeW = addr;
    ci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    ci.maxLod = VK_LOD_CLAMP_NONE;

    if (maxAnisotropy > 1.0f && !shadowCompare) {
        ci.anisotropyEnable = VK_TRUE;
        ci.maxAnisotropy = std::min(maxAnisotropy, ctx.maxSamplerAnisotropy());
    }
    if (shadowCompare) {
        ci.compareEnable = VK_TRUE;
        ci.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    }

    VkSampler raw = VK_NULL_HANDLE;
    vkCheck(vkCreateSampler(ctx.device(), &ci, nullptr, &raw), "vkCreateSampler");
    return Sampler{ctx.device(), raw};
}

} // namespace voxel::vk
