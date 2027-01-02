#pragma once

#include "core/Types.hpp"
#include "gfx/vk/VkContext.hpp"
#include "gfx/vk/VkHandle.hpp"

#include <filesystem>
#include <span>
#include <vector>

namespace voxel::vk {

/// Uploads raw bytes into a DEVICE_LOCAL VkBuffer via a one-shot staging transfer.
[[nodiscard]] Buffer uploadDeviceBuffer(
    const VkContext& ctx,
    const void* data,
    VkDeviceSize byteSize,
    VkBufferUsageFlags usage);

/// Creates a 2D RGBA8 texture from raw pixels (optionally generating full mip chain via vkCmdBlitImage).
[[nodiscard]] Image uploadTexture2DRgba(
    const VkContext& ctx,
    std::span<const u8> rgba,
    u32 width,
    u32 height,
    bool generateMips = true);

/// Loads a PNG from disk (via pure-CPU loadRgbaImage) and uploads to a Vulkan 2D texture.
[[nodiscard]] Image uploadTexture2DFromFile(
    const VkContext& ctx,
    const std::filesystem::path& imagePath,
    bool generateMips = true);

/// Loads multiple equal-sized PNGs into a Vulkan 2D array texture (with optional mipmap generation).
[[nodiscard]] Image uploadTexture2DArrayFromFiles(
    const VkContext& ctx,
    const std::vector<std::filesystem::path>& imagePaths,
    bool generateMips = true);

/// Updates an existing RGBA8 2D image in-place (mip 0), transitioning SHADER_READ_ONLY -> TRANSFER_DST -> SHADER_READ_ONLY.
void updateTexture2DRgba(
    const VkContext& ctx,
    const Image& image,
    std::span<const u8> rgba,
    u32 width,
    u32 height);

/// Creates a single-channel R8_UNORM 2D image (e.g. 64x64 u_LoadedColumns mask).
[[nodiscard]] Image uploadTexture2DR8(
    const VkContext& ctx,
    std::span<const u8> data,
    u32 width,
    u32 height);

/// Updates an existing R8_UNORM 2D image in-place.
void updateTexture2DR8(
    const VkContext& ctx,
    const Image& image,
    std::span<const u8> data,
    u32 width,
    u32 height);

/// Creates a single-channel R8_UNORM 3D volume texture (for procedural Sky / Aurora 3D noise).
[[nodiscard]] Image uploadTexture3DR8(
    const VkContext& ctx,
    std::span<const u8> data,
    u32 size);

/// Creates a 1x1 white RGBA8 2D dummy image for unbound descriptor slots.
[[nodiscard]] Image createDummyWhite2D(const VkContext& ctx);

/// Creates a 1x1x1 white RGBA8 2D array dummy image for unbound descriptor slots.
[[nodiscard]] Image createDummyWhite2DArray(const VkContext& ctx);

/// Creates a 1x1x1 R8 dummy 3D image for unbound descriptor slots.
[[nodiscard]] Image createDummy3D(const VkContext& ctx);

/// Creates a configurable RAII VkSampler (nearest/linear, repeat/clamp, anisotropy, or shadow PCF compare).
[[nodiscard]] Sampler createSampler(
    const VkContext& ctx,
    bool nearestFilter,
    bool clampToEdge,
    f32 maxAnisotropy = 1.0f,
    bool shadowCompare = false);

} // namespace voxel::vk
