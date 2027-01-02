#include "gfx/vk/VkRenderer.hpp"

#include "gfx/BbModel.hpp"
#include "gfx/ImageLoader.hpp"
#include "gfx/SkySystem.hpp"
#include "gfx/UiGeometryBuilder.hpp"
#include "gfx/vk/VkPipelineBuilder.hpp"
#include "gfx/vk/VkResourceUpload.hpp"
#include "gfx/vk/VkShaderModule.hpp"

#include <SDL3/SDL_filesystem.h>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace voxel::vk {

namespace {

struct CpuBranchVertex {
    glm::vec3 pos;
    glm::vec3 normal;
};

struct CpuFoliageVertex {
    glm::vec3 pos;
    glm::vec2 uv;
    glm::vec3 normal;
};

struct CpuGrassVertex {
    glm::vec3 pos;
    glm::vec2 uv;
};

/// Gribb-Hartmann frustum planes for Vulkan right-handed [0..1] depth clip space.
struct VkFrustum {
    std::array<glm::vec4, 6> planes{};

    static VkFrustum fromViewProj(const glm::mat4& vp) noexcept {
        VkFrustum f{};
        const glm::vec4 r0{vp[0][0], vp[1][0], vp[2][0], vp[3][0]};
        const glm::vec4 r1{vp[0][1], vp[1][1], vp[2][1], vp[3][1]};
        const glm::vec4 r2{vp[0][2], vp[1][2], vp[2][2], vp[3][2]};
        const glm::vec4 r3{vp[0][3], vp[1][3], vp[2][3], vp[3][3]};

        f.planes[0] = r3 + r0; // Left
        f.planes[1] = r3 - r0; // Right
        f.planes[2] = r3 + r1; // Bottom
        f.planes[3] = r3 - r1; // Top
        f.planes[4] = r2;      // Near (Vulkan z >= 0)
        f.planes[5] = r3 - r2; // Far  (Vulkan z <= w)

        for (auto& p : f.planes) {
            const f32 len = glm::length(glm::vec3{p});
            if (len > 1e-6f) {
                p /= len;
            }
        }
        return f;
    }

    [[nodiscard]] bool intersectsAabb(const glm::vec3& minB, const glm::vec3& maxB) const noexcept {
        for (const auto& p : planes) {
            const glm::vec3 positive{
                p.x >= 0.0f ? maxB.x : minB.x,
                p.y >= 0.0f ? maxB.y : minB.y,
                p.z >= 0.0f ? maxB.z : minB.z,
            };
            if (p.x * positive.x + p.y * positive.y + p.z * positive.z + p.w < 0.0f) {
                return false;
            }
        }
        return true;
    }
};

void buildBranchUnitCpu(std::vector<CpuBranchVertex>& verts, std::vector<u32>& indices) {
    constexpr i32 kSides = 4;
    constexpr f32 kRad = 1.05f;
    constexpr f32 kTwoPi = 6.28318530718f;
    constexpr f32 kAngleOffset = 0.78539816f;
    std::array<glm::vec3, kSides> bot{};
    std::array<glm::vec3, kSides> top{};
    for (i32 i = 0; i < kSides; ++i) {
        const f32 ang = kAngleOffset + (static_cast<f32>(i) / static_cast<f32>(kSides)) * kTwoPi;
        const f32 x = -std::sin(ang) * kRad;
        const f32 z = std::cos(ang) * kRad;
        bot[static_cast<std::size_t>(i)] = glm::vec3{x, 0.0f, z};
        top[static_cast<std::size_t>(i)] = glm::vec3{x, 1.0f, z};
    }

    for (i32 i = 0; i < kSides; ++i) {
        const std::size_t i0 = static_cast<std::size_t>(i);
        const std::size_t i1 = static_cast<std::size_t>((i + 1) % kSides);
        const glm::vec3 p0 = bot[i0];
        const glm::vec3 p1 = bot[i1];
        const glm::vec3 p2 = top[i1];
        const glm::vec3 p3 = top[i0];
        const glm::vec3 n = glm::normalize(glm::cross(p3 - p0, p1 - p0));
        const u32 base = static_cast<u32>(verts.size());
        verts.push_back(CpuBranchVertex{p0, n});
        verts.push_back(CpuBranchVertex{p3, n});
        verts.push_back(CpuBranchVertex{p2, n});
        verts.push_back(CpuBranchVertex{p1, n});
        indices.insert(indices.end(), {base, base + 1U, base + 2U, base, base + 2U, base + 3U});
    }

    const u32 topCenter = static_cast<u32>(verts.size());
    verts.push_back(CpuBranchVertex{{0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}});
    for (i32 i = 0; i < kSides; ++i) {
        verts.push_back(CpuBranchVertex{top[static_cast<std::size_t>(i)], {0.0f, 1.0f, 0.0f}});
    }
    for (i32 i = 0; i < kSides; ++i) {
        const u32 a = topCenter + 1U + static_cast<u32>(i);
        const u32 b = topCenter + 1U + static_cast<u32>((i + 1) % kSides);
        indices.insert(indices.end(), {topCenter, b, a});
    }

    const u32 botCenter = static_cast<u32>(verts.size());
    verts.push_back(CpuBranchVertex{{0.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f}});
    for (i32 i = 0; i < kSides; ++i) {
        verts.push_back(CpuBranchVertex{bot[static_cast<std::size_t>(i)], {0.0f, -1.0f, 0.0f}});
    }
    for (i32 i = 0; i < kSides; ++i) {
        const u32 a = botCenter + 1U + static_cast<u32>(i);
        const u32 b = botCenter + 1U + static_cast<u32>((i + 1) % kSides);
        indices.insert(indices.end(), {botCenter, a, b});
    }
}

void buildFoliageUnitCpu(std::vector<CpuFoliageVertex>& verts, std::vector<u32>& indices) {
    auto appendQuad = [&](const glm::vec3& bl, const glm::vec3& br, const glm::vec3& tr, const glm::vec3& tl) {
        const glm::vec3 normal = glm::normalize(glm::cross(br - bl, tl - bl));
        const u32 base = static_cast<u32>(verts.size());
        verts.push_back(CpuFoliageVertex{bl, {0.0f, 1.0f}, normal});
        verts.push_back(CpuFoliageVertex{br, {1.0f, 1.0f}, normal});
        verts.push_back(CpuFoliageVertex{tr, {1.0f, 0.0f}, normal});
        verts.push_back(CpuFoliageVertex{tl, {0.0f, 0.0f}, normal});
        indices.insert(indices.end(), {base, base + 1U, base + 2U, base, base + 2U, base + 3U});
    };
    constexpr f32 kHalfW = 0.82f;
    constexpr f32 kHalfH = 0.76f;
    constexpr std::array<f32, 3> kYaws = {0.0f, 1.04719755f, 2.09439510f};
    constexpr std::array<f32, 3> kTilts = {0.28f, -0.30f, 0.26f};
    for (std::size_t p = 0U; p < 3U; ++p) {
        const f32 cy = std::cos(kYaws[p]);
        const f32 sy = std::sin(kYaws[p]);
        const f32 ct = std::cos(kTilts[p]);
        const f32 st = std::sin(kTilts[p]);
        const glm::vec3 rightAxis{cy * kHalfW, 0.0f, sy * kHalfW};
        const glm::vec3 upAxis{-sy * st * kHalfH, ct * kHalfH, cy * st * kHalfH};
        appendQuad(-rightAxis - upAxis, rightAxis - upAxis, rightAxis + upAxis, -rightAxis + upAxis);
    }
}

void buildGrassUnitCpu(std::vector<CpuGrassVertex>& verts, std::vector<u32>& indices) {
    constexpr f32 kHalf = 0.42f;
    auto pushCard = [&](f32 angleRad) {
        const f32 c = std::cos(angleRad) * kHalf;
        const f32 s = std::sin(angleRad) * kHalf;
        const u32 base = static_cast<u32>(verts.size());
        verts.push_back(CpuGrassVertex{{-c, 0.0f, -s}, {0.0f, 0.0f}});
        verts.push_back(CpuGrassVertex{{ c, 0.0f,  s}, {1.0f, 0.0f}});
        verts.push_back(CpuGrassVertex{{ c, 1.0f,  s}, {1.0f, 1.0f}});
        verts.push_back(CpuGrassVertex{{-c, 1.0f, -s}, {0.0f, 1.0f}});
        indices.insert(indices.end(), {base, base + 1U, base + 2U, base, base + 2U, base + 3U});
    };
    pushCard(0.78539816f);
    pushCard(2.35619449f);
}

void buildLilyUnitCpu(std::vector<CpuGrassVertex>& verts, std::vector<u32>& indices) {
    constexpr f32 h = 0.50f;
    verts.push_back(CpuGrassVertex{{-h, 0.0f, -h}, {0.0f, 0.0f}});
    verts.push_back(CpuGrassVertex{{ h, 0.0f, -h}, {1.0f, 0.0f}});
    verts.push_back(CpuGrassVertex{{ h, 0.0f,  h}, {1.0f, 1.0f}});
    verts.push_back(CpuGrassVertex{{-h, 0.0f,  h}, {0.0f, 1.0f}});
    indices = {0U, 2U, 1U, 0U, 3U, 2U};
}

void buildUnitCubeCpu(std::vector<CpuBranchVertex>& verts, std::vector<u32>& indices) {
    auto pushFace = [&](const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, const glm::vec3& n) {
        const u32 base = static_cast<u32>(verts.size());
        verts.push_back(CpuBranchVertex{p0, n});
        verts.push_back(CpuBranchVertex{p1, n});
        verts.push_back(CpuBranchVertex{p2, n});
        verts.push_back(CpuBranchVertex{p3, n});
        indices.insert(indices.end(), {base, base + 1U, base + 2U, base, base + 2U, base + 3U});
    };
    constexpr f32 h = 0.5f;
    pushFace({ h, -h,  h}, { h, -h, -h}, { h,  h, -h}, { h,  h,  h}, { 1,  0,  0});
    pushFace({-h, -h, -h}, {-h, -h,  h}, {-h,  h,  h}, {-h,  h, -h}, {-1,  0,  0});
    pushFace({-h,  h,  h}, { h,  h,  h}, { h,  h, -h}, {-h,  h, -h}, { 0,  1,  0});
    pushFace({-h, -h, -h}, { h, -h, -h}, { h, -h,  h}, {-h, -h,  h}, { 0, -1,  0});
    pushFace({-h, -h,  h}, { h, -h,  h}, { h,  h,  h}, {-h,  h,  h}, { 0,  0,  1});
    pushFace({ h, -h, -h}, {-h, -h, -h}, {-h,  h, -h}, { h,  h, -h}, { 0,  0, -1});
}

void buildOutlineCubeCpu(std::vector<glm::vec3>& verts, std::vector<u32>& indices) {
    verts = {
        {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f},
        {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 1.0f},
    };
    indices = {
        0, 1, 1, 2, 2, 3, 3, 0,
        4, 5, 5, 6, 6, 7, 7, 4,
        0, 4, 1, 5, 2, 6, 3, 7,
    };
}

[[nodiscard]] std::filesystem::path resolveSpirvDirectory(const std::filesystem::path& assetsDir) {
    if (const char* basePath = SDL_GetBasePath()) {
        const std::filesystem::path exeSpv = std::filesystem::path(basePath) / "assets" / "shaders_spv";
        if (std::filesystem::exists(exeSpv)) {
            return exeSpv;
        }
    }
    const std::filesystem::path sibling = assetsDir / "shaders_spv";
    if (std::filesystem::exists(sibling)) {
        return sibling;
    }
    const std::filesystem::path cwdSpv = std::filesystem::current_path() / "assets" / "shaders_spv";
    if (std::filesystem::exists(cwdSpv)) {
        return cwdSpv;
    }
    const std::filesystem::path dbgSpv = std::filesystem::current_path() / "build" / "debug" / "assets" / "shaders_spv";
    if (std::filesystem::exists(dbgSpv)) {
        return dbgSpv;
    }
    throw std::runtime_error("Compiled Vulkan SPIR-V directory (assets/shaders_spv) not found");
}

void transitionDepthAttachment(
    VkCommandBuffer cmd,
    VkImage image,
    VkImageLayout oldLayout,
    VkImageLayout newLayout) noexcept {
    auto barrier = vkStruct<VkImageMemoryBarrier2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    barrier.subresourceRange.levelCount = 1U;
    barrier.subresourceRange.layerCount = 1U;

    if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
        barrier.srcAccessMask = 0U;
    } else if (oldLayout == VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL) {
        barrier.srcStageMask =
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    } else {
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    }

    if (newLayout == VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL) {
        barrier.dstStageMask =
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        barrier.dstAccessMask =
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    } else {
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    }

    auto dep = vkStruct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
    dep.imageMemoryBarrierCount = 1U;
    dep.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(cmd, &dep);
}

} // namespace

VkRenderer::VkRenderer(SDL_Window* window, const std::filesystem::path& assetsDir)
    : window_(window),
#ifndef NDEBUG
      ctx_(window, /*enableValidation=*/true),
#else
      ctx_(window, /*enableValidation=*/false),
#endif
      swapchain_(ctx_, 1280U, 720U, 0) {
    int fbW = 1280;
    int fbH = 720;
    SDL_GetWindowSizeInPixels(window_, &fbW, &fbH);
    if (fbW > 0 && fbH > 0) {
        swapchain_.recreate(static_cast<u32>(fbW), static_cast<u32>(fbH), 0);
    }

    std::printf(
        "Vulkan 1.3 initialized: %s | API %s | transferQ=%s | validation=%s\n",
        ctx_.deviceName().c_str(),
        ctx_.apiVersionString().c_str(),
        ctx_.hasDedicatedTransferQueue() ? "dedicated" : "shared",
        ctx_.validationEnabled() ? "ON" : "OFF");

    initDescriptorLayoutsAndPool();
    initTexturesAndSamplers(assetsDir);
    initStaticMeshes(assetsDir);
    const std::filesystem::path spvDir = resolveSpirvDirectory(assetsDir);
    initPipelineCache();
    initPipelines(spvDir);
    initEntityAndPropPipelines(spvDir);
    savePipelineCache();
    initEntityAndPropAssets(assetsDir);
    recreateShadowMap(shadowResolution_);
    recreateAuroraTarget(auroraWidth_, auroraHeight_);
    writeAllMaterialDescriptorSets();

    // Pre-allocate Chunk Mega-Buffer (DEVICE_LOCAL, concurrent across Graphics + Dedicated Transfer queues)
    chunkMegaVbo_ = ctx_.createBuffer(
        kMegaChunkMaxVerts * sizeof(ChunkVertex),
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        0U,
        VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
        /*concurrentTransfer=*/true);
    chunkMegaIbo_ = ctx_.createBuffer(
        kMegaChunkMaxIndices * sizeof(u32),
        VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        0U,
        VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
        /*concurrentTransfer=*/true);
    chunkTransferStaging_ = ctx_.createBuffer(
        kTransferStagingBytes,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);

    // Allocate persistent host-mapped FrameGlobalUBO, Character Preview UBO, Chunk Origins SSBO & Indirect Command Buffers
    for (u32 i = 0U; i < VkSwapchain::kFramesInFlight; ++i) {
        frameBufs_[i].ubo = ctx_.createBuffer(
            sizeof(FrameGlobalUBO),
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
        frameBufs_[i].previewUbo = ctx_.createBuffer(
            sizeof(FrameGlobalUBO),
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
        frameBufs_[i].iconUbo = ctx_.createBuffer(
            sizeof(FrameGlobalUBO),
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
        frameBufs_[i].chunkOriginsSsbo = ctx_.createBuffer(
            static_cast<VkDeviceSize>(kMaxIndirectChunks) * sizeof(glm::vec4),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
        frameBufs_[i].indirectOpaqueCmds = ctx_.createBuffer(
            static_cast<VkDeviceSize>(kMaxIndirectChunks) * sizeof(VkDrawIndexedIndirectCommand),
            VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
        frameBufs_[i].indirectLeafCmds = ctx_.createBuffer(
            static_cast<VkDeviceSize>(kMaxIndirectChunks) * sizeof(VkDrawIndexedIndirectCommand),
            VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
        frameBufs_[i].indirectShadowCmds = ctx_.createBuffer(
            static_cast<VkDeviceSize>(kMaxIndirectChunks) * sizeof(VkDrawIndexedIndirectCommand),
            VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
        frameBufs_[i].indirectCounts = ctx_.createBuffer(
            4U * sizeof(u32),
            VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);

        VkDescriptorBufferInfo bufInfo{frameBufs_[i].ubo.get(), 0U, sizeof(FrameGlobalUBO)};
        VkDescriptorBufferInfo prevInfo{frameBufs_[i].previewUbo.get(), 0U, sizeof(FrameGlobalUBO)};
        VkDescriptorBufferInfo iconInfo{frameBufs_[i].iconUbo.get(), 0U, sizeof(FrameGlobalUBO)};
        VkDescriptorBufferInfo ssboInfo{
            frameBufs_[i].chunkOriginsSsbo.get(),
            0U,
            static_cast<VkDeviceSize>(kMaxIndirectChunks) * sizeof(glm::vec4),
        };

        std::array<VkWriteDescriptorSet, 6> writes{};
        writes[0] = vkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        writes[0].dstSet = frameSets_[i];
        writes[0].dstBinding = 0U;
        writes[0].descriptorCount = 1U;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[0].pBufferInfo = &bufInfo;

        writes[1] = vkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        writes[1].dstSet = frameSets_[i];
        writes[1].dstBinding = 1U;
        writes[1].descriptorCount = 1U;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[1].pBufferInfo = &ssboInfo;

        writes[2] = vkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        writes[2].dstSet = previewFrameSets_[i];
        writes[2].dstBinding = 0U;
        writes[2].descriptorCount = 1U;
        writes[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[2].pBufferInfo = &prevInfo;

        writes[3] = vkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        writes[3].dstSet = previewFrameSets_[i];
        writes[3].dstBinding = 1U;
        writes[3].descriptorCount = 1U;
        writes[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[3].pBufferInfo = &ssboInfo;

        writes[4] = vkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        writes[4].dstSet = iconFrameSets_[i];
        writes[4].dstBinding = 0U;
        writes[4].descriptorCount = 1U;
        writes[4].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[4].pBufferInfo = &iconInfo;

        writes[5] = vkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        writes[5].dstSet = iconFrameSets_[i];
        writes[5].dstBinding = 1U;
        writes[5].descriptorCount = 1U;
        writes[5].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[5].pBufferInfo = &ssboInfo;

        vkUpdateDescriptorSets(ctx_.device(), static_cast<u32>(writes.size()), writes.data(), 0U, nullptr);
    }
}

VkRenderer::~VkRenderer() noexcept {
    shuttingDown_ = true;
    ctx_.waitIdle();
    retiredBuffers_.clear();
    pooledMeshes_.clear();
}

void VkRenderer::initDescriptorLayoutsAndPool() {
    VkDevice dev = ctx_.device();

    // Set 0: Binding 0 = FrameGlobalUBO, Binding 1 = ChunkOriginSSBO (for Indirect Multi-Draw)
    {
        std::array<VkDescriptorSetLayoutBinding, 2> set0Bindings{};
        set0Bindings[0].binding = 0U;
        set0Bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        set0Bindings[0].descriptorCount = 1U;
        set0Bindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

        set0Bindings[1].binding = 1U;
        set0Bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        set0Bindings[1].descriptorCount = 1U;
        set0Bindings[1].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

        auto ci = vkStruct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
        ci.bindingCount = static_cast<u32>(set0Bindings.size());
        ci.pBindings = set0Bindings.data();
        VkDescriptorSetLayout raw = VK_NULL_HANDLE;
        vkCheck(vkCreateDescriptorSetLayout(dev, &ci, nullptr, &raw), "vkCreateDescriptorSetLayout(set0)");
        frameSetLayout_ = DescriptorSetLayout{dev, raw};
    }

    // Set 1: Combined Image Samplers at bindings 0..7 (shared across ALL 40 shaders!)
    {
        std::array<VkDescriptorSetLayoutBinding, 8> bindings{};
        for (u32 i = 0U; i < 8U; ++i) {
            bindings[i].binding = i;
            bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            bindings[i].descriptorCount = 1U;
            bindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        }
        auto ci = vkStruct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
        ci.bindingCount = static_cast<u32>(bindings.size());
        ci.pBindings = bindings.data();
        VkDescriptorSetLayout raw = VK_NULL_HANDLE;
        vkCheck(vkCreateDescriptorSetLayout(dev, &ci, nullptr, &raw), "vkCreateDescriptorSetLayout(set1)");
        materialSetLayout_ = DescriptorSetLayout{dev, raw};
    }

    // Single unified PipelineLayout for all pipelines: [Set 0, Set 1] + 112B DrawPushConstants
    {
        const VkDescriptorSetLayout setLayouts[2] = {frameSetLayout_.get(), materialSetLayout_.get()};
        VkPushConstantRange pcRange{};
        pcRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        pcRange.offset = 0U;
        pcRange.size = static_cast<u32>(sizeof(DrawPushConstants));

        auto ci = vkStruct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
        ci.setLayoutCount = 2U;
        ci.pSetLayouts = setLayouts;
        ci.pushConstantRangeCount = 1U;
        ci.pPushConstantRanges = &pcRange;
        VkPipelineLayout raw = VK_NULL_HANDLE;
        vkCheck(vkCreatePipelineLayout(dev, &ci, nullptr, &raw), "vkCreatePipelineLayout");
        pipelineLayout_ = PipelineLayout{dev, raw};
    }

    // Descriptor Pool (room for per-frame UBOs/SSBOs + core sets + all entity/prop/tool/reef material sets)
    {
        const VkDescriptorPoolSize poolSizes[3] = {
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 16U},
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16U},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1024U},
        };
        auto ci = vkStruct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
        ci.maxSets = 128U;
        ci.poolSizeCount = 3U;
        ci.pPoolSizes = poolSizes;
        VkDescriptorPool raw = VK_NULL_HANDLE;
        vkCheck(vkCreateDescriptorPool(dev, &ci, nullptr, &raw), "vkCreateDescriptorPool");
        descriptorPool_ = DescriptorPool{dev, raw};
    }

    // Allocate Set 0 (per frame-in-flight: main + 3D studio preview)
    {
        std::array<VkDescriptorSetLayout, VkSwapchain::kFramesInFlight> layouts{};
        layouts.fill(frameSetLayout_.get());
        auto ai = vkStruct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        ai.descriptorPool = descriptorPool_.get();
        ai.descriptorSetCount = VkSwapchain::kFramesInFlight;
        ai.pSetLayouts = layouts.data();
        vkCheck(vkAllocateDescriptorSets(dev, &ai, frameSets_.data()), "vkAllocateDescriptorSets(frame)");
        vkCheck(vkAllocateDescriptorSets(dev, &ai, previewFrameSets_.data()), "vkAllocateDescriptorSets(previewFrame)");
        vkCheck(vkAllocateDescriptorSets(dev, &ai, iconFrameSets_.data()), "vkAllocateDescriptorSets(iconFrame)");
    }

    // Allocate core Set 1 material sets
    {
        std::array<VkDescriptorSetLayout, 8> layouts{};
        layouts.fill(materialSetLayout_.get());
        std::array<VkDescriptorSet, 8> sets{};
        auto ai = vkStruct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        ai.descriptorPool = descriptorPool_.get();
        ai.descriptorSetCount = static_cast<u32>(layouts.size());
        ai.pSetLayouts = layouts.data();
        vkCheck(vkAllocateDescriptorSets(dev, &ai, sets.data()), "vkAllocateDescriptorSets(material)");
        matWorldSet_ = sets[0];
        matLilySet_ = sets[1];
        matFishSet_ = sets[2];
        matBirdSet_ = sets[3];
        matPlayerSet_ = sets[4];
        matUiSet_ = sets[5];
        matWhiteSet_ = sets[6];
        matFontSet_ = sets[7];
    }
}

void VkRenderer::initTexturesAndSamplers(const std::filesystem::path& assetsDir) {
    sampPixelRepeat_ = createSampler(ctx_, true, false, 1.0f, false);
    sampPixelClamp_ = createSampler(ctx_, true, true, 1.0f, false);
    sampLinearRepeat_ = createSampler(ctx_, false, false, 8.0f, false);
    sampLinearClamp_ = createSampler(ctx_, false, true, 1.0f, false);
    sampShadowPcf_ = createSampler(ctx_, false, true, 1.0f, true);

    dummyWhite2D_ = createDummyWhite2D(ctx_);
    dummyWhite2DArray_ = createDummyWhite2DArray(ctx_);
    dummy3D_ = createDummy3D(ctx_);

    blockAtlas_ = uploadTexture2DFromFile(ctx_, assetsDir / "textures" / "block_atlas.png", true);

    const std::array<u8, 64U * 64U> zeroMask{};
    loadedColumnMask_ = uploadTexture2DR8(ctx_, zeroMask, 64U, 64U);

    foliageArray_ = uploadTexture2DArrayFromFiles(
        ctx_,
        {assetsDir / "textures" / "foliage_oak.png", assetsDir / "textures" / "foliage_pine.png"},
        true);

    {
        std::vector<std::filesystem::path> grassPaths;
        grassPaths.reserve(PlantLayer::kCount);
        for (std::size_t i = 0U; i < PlantLayer::kCount; ++i) {
            grassPaths.push_back(assetsDir / "textures" / ("grass_" + std::to_string(i) + ".png"));
        }
        grassArray_ = uploadTexture2DArrayFromFiles(ctx_, grassPaths, true);
    }

    {
        std::vector<std::filesystem::path> lilyPaths;
        lilyPaths.reserve(LilyLayer::kCount);
        for (std::size_t i = 0U; i < LilyLayer::kCount; ++i) {
            lilyPaths.push_back(assetsDir / "textures" / ("lily_" + std::to_string(i) + ".png"));
        }
        lilyArray_ = uploadTexture2DArrayFromFiles(ctx_, lilyPaths, true);
    }

    {
        std::vector<std::filesystem::path> fishPaths;
        fishPaths.reserve(kFishSpeciesCount);
        for (std::size_t i = 0U; i < kFishSpeciesCount; ++i) {
            fishPaths.push_back(assetsDir / "models" / "fish" / fishSpeciesDef(static_cast<FishSpecies>(i)).textureFile);
        }
        fishArray_ = uploadTexture2DArrayFromFiles(ctx_, fishPaths, true);
    }

    {
        std::vector<std::filesystem::path> birdPaths;
        birdPaths.reserve(kBirdSpeciesCount);
        for (std::size_t i = 0U; i < kBirdSpeciesCount; ++i) {
            birdPaths.push_back(assetsDir / "models" / "birds" / birdSpeciesDef(static_cast<BirdSpecies>(i)).textureFile);
        }
        birdArray_ = uploadTexture2DArrayFromFiles(ctx_, birdPaths, true);
    }

    {
        std::vector<u8> initSkin(64U * 64U * 4U, 255U);
        playerSkinTex_ = uploadTexture2DRgba(ctx_, initSkin, 64U, 64U, false);
    }

    skyNoise3D_ = uploadTexture3DR8(ctx_, generateSkyNoise3D(64), 64U);
    skyVoronoi3D_ = uploadTexture3DR8(ctx_, generateSkyVoronoi3D(64), 64U);

    // Bake crisp anti-aliased TrueType UI Font Atlas (512x512 RGBA8, linear filtering)
    uiFont_.init(assetsDir);
    uiFontTex_ = uploadTexture2DRgba(ctx_, uiFont_.rgbaPixels(), uiFont_.width(), uiFont_.height(), false);
}

void VkRenderer::initStaticMeshes(const std::filesystem::path& assetsDir) {
    auto uploadStatic = [&](const void* vData, VkDeviceSize vBytes, const std::vector<u32>& idx) {
        StaticMesh m{};
        m.vbo = uploadDeviceBuffer(ctx_, vData, vBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        m.ibo = uploadDeviceBuffer(ctx_, idx.data(), idx.size() * sizeof(u32), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        m.indexCount = static_cast<u32>(idx.size());
        return m;
    };

    {
        std::vector<CpuBranchVertex> v;
        std::vector<u32> i;
        buildBranchUnitCpu(v, i);
        branchUnitMesh_ = uploadStatic(v.data(), v.size() * sizeof(CpuBranchVertex), i);
    }
    {
        std::vector<CpuFoliageVertex> v;
        std::vector<u32> i;
        buildFoliageUnitCpu(v, i);
        foliageUnitMesh_ = uploadStatic(v.data(), v.size() * sizeof(CpuFoliageVertex), i);
    }
    {
        std::vector<CpuGrassVertex> v;
        std::vector<u32> i;
        buildGrassUnitCpu(v, i);
        grassUnitMesh_ = uploadStatic(v.data(), v.size() * sizeof(CpuGrassVertex), i);
    }
    {
        std::vector<CpuGrassVertex> v;
        std::vector<u32> i;
        buildLilyUnitCpu(v, i);
        lilyUnitMesh_ = uploadStatic(v.data(), v.size() * sizeof(CpuGrassVertex), i);
    }
    {
        std::vector<CpuBranchVertex> v;
        std::vector<u32> i;
        buildUnitCubeCpu(v, i);
        unitCubeMesh_ = uploadStatic(v.data(), v.size() * sizeof(CpuBranchVertex), i);
    }
    {
        std::vector<glm::vec3> v;
        std::vector<u32> i;
        buildOutlineCubeCpu(v, i);
        outlineCubeMesh_ = uploadStatic(v.data(), v.size() * sizeof(glm::vec3), i);
    }

    // Load 24-species Fish archetypes (9 Blockbench models)
    for (std::size_t ai = 0U; ai < kFishArchetypeCount; ++ai) {
        const BbModelData bb = loadBbModel(
            assetsDir / "models" / "fish" / fishArchetypeModelFile(static_cast<FishArchetype>(ai)));
        std::vector<BbVertex> verts;
        std::vector<u32> idx;
        for (const BbBone& bone : bb.bones) {
            const u32 base = static_cast<u32>(verts.size());
            verts.insert(verts.end(), bone.vertices.begin(), bone.vertices.end());
            for (const u32 k : bone.indices) idx.push_back(base + k);
        }
        if (!verts.empty() && !idx.empty()) {
            fishArchetypeMeshes_[ai] = uploadStatic(verts.data(), verts.size() * sizeof(BbVertex), idx);
        }
    }

    // Load 12-species Bird archetypes (6 Blockbench models)
    for (std::size_t ai = 0U; ai < kBirdArchetypeCount; ++ai) {
        const BbModelData bb = loadBbModel(
            assetsDir / "models" / "birds" / birdArchetypeModelFile(static_cast<BirdArchetype>(ai)));
        std::vector<BbVertex> verts;
        std::vector<u32> idx;
        for (const BbBone& bone : bb.bones) {
            const u32 base = static_cast<u32>(verts.size());
            verts.insert(verts.end(), bone.vertices.begin(), bone.vertices.end());
            for (const u32 k : bone.indices) idx.push_back(base + k);
        }
        if (!verts.empty() && !idx.empty()) {
            birdArchetypeMeshes_[ai] = uploadStatic(verts.data(), verts.size() * sizeof(BbVertex), idx);
        }
    }
}

void VkRenderer::initPipelineCache() {
    std::vector<u8> cacheBytes;
    {
        const std::filesystem::path cachePath("cache/vk_pipeline_cache.bin");
        std::error_code ec;
        if (std::filesystem::exists(cachePath, ec)) {
            std::ifstream ifs(cachePath, std::ios::binary | std::ios::ate);
            if (ifs) {
                const std::streamsize sz = ifs.tellg();
                if (sz > 0 && sz <= 64 * 1024 * 1024) {
                    cacheBytes.resize(static_cast<std::size_t>(sz));
                    ifs.seekg(0, std::ios::beg);
                    if (!ifs.read(reinterpret_cast<char*>(cacheBytes.data()), sz)) {
                        cacheBytes.clear();
                    }
                }
            }
        }
    }

    auto ci = vkStruct<VkPipelineCacheCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO);
    ci.initialDataSize = cacheBytes.size();
    ci.pInitialData = cacheBytes.empty() ? nullptr : cacheBytes.data();

    VkPipelineCache raw = VK_NULL_HANDLE;
    if (vkCreatePipelineCache(ctx_.device(), &ci, nullptr, &raw) == VK_SUCCESS) {
        pipelineCache_ = PipelineCache{ctx_.device(), raw};
    }
}

void VkRenderer::savePipelineCache() const {
    if (!pipelineCache_) {
        return;
    }
    std::size_t dataSize = 0U;
    if (vkGetPipelineCacheData(ctx_.device(), pipelineCache_.get(), &dataSize, nullptr) != VK_SUCCESS || dataSize == 0U) {
        return;
    }
    std::vector<u8> data(dataSize);
    if (vkGetPipelineCacheData(ctx_.device(), pipelineCache_.get(), &dataSize, data.data()) != VK_SUCCESS) {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories("cache", ec);
    std::ofstream ofs("cache/vk_pipeline_cache.bin", std::ios::binary | std::ios::trunc);
    if (ofs) {
        ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(dataSize));
    }
}

void VkRenderer::warmupShadersAndCaches() {
    // Ensure all async transfer-queue texture & chunk uploads are fully resident on GPU before gameplay starts
    ctx_.waitIdle();
    savePipelineCache();
}

void VkRenderer::initPipelines(const std::filesystem::path& spvDir) {
    VkDevice dev = ctx_.device();
    VkPipelineLayout layout = pipelineLayout_.get();
    const VkFormat colorFmt = swapchain_.colorFormat();
    const VkFormat depthFmt = swapchain_.depthFormat();

    auto load = [&](const char* name) {
        return loadSpirvShaderModule(dev, spvDir / name);
    };

    // --- Shadow Pass Pipelines (Depth-Only) ---
    {
        auto vs = load("shadow_block.vert.spv");
        auto fs = load("shadow.frag.spv");
        pipeShadowBlock_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(ChunkVertex)))
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(ChunkVertex, pos)))
            .addVertexAttribute(2U, 0U, VK_FORMAT_R32G32_SFLOAT, static_cast<u32>(offsetof(ChunkVertex, uv)))
            .addVertexAttribute(4U, 0U, VK_FORMAT_R32_SFLOAT, static_cast<u32>(offsetof(ChunkVertex, tintMode)))
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(true, true, VK_COMPARE_OP_LESS)
            .setDepthBias(true)
            .setNoColorAttachment()
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }
    {
        auto vs = load("shadow_tree.vert.spv");
        auto fs = load("shadow.frag.spv");
        pipeShadowTree_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(CpuFoliageVertex)), VK_VERTEX_INPUT_RATE_VERTEX)
            .addVertexBinding(1U, static_cast<u32>(sizeof(FoliageInstanceData)), VK_VERTEX_INPUT_RATE_INSTANCE)
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(CpuFoliageVertex, pos)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32_SFLOAT, static_cast<u32>(offsetof(CpuFoliageVertex, uv)))
            .addVertexAttribute(3U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, 0U)
            .addVertexAttribute(4U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, 16U)
            .addVertexAttribute(5U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, 32U)
            .addVertexAttribute(6U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, 48U)
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(true, true, VK_COMPARE_OP_LESS)
            .setDepthBias(true)
            .setNoColorAttachment()
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }
    {
        auto vs = load("shadow_grass.vert.spv");
        auto fs = load("shadow_grass.frag.spv");
        pipeShadowGrass_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(CpuGrassVertex)), VK_VERTEX_INPUT_RATE_VERTEX)
            .addVertexBinding(1U, static_cast<u32>(sizeof(GrassInstanceData)), VK_VERTEX_INPUT_RATE_INSTANCE)
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(CpuGrassVertex, pos)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32_SFLOAT, static_cast<u32>(offsetof(CpuGrassVertex, uv)))
            .addVertexAttribute(2U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(GrassInstanceData, posAndScale)))
            .addVertexAttribute(3U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(GrassInstanceData, heightYawVar)))
            .addVertexAttribute(5U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(GrassInstanceData, waterFlow)))
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(true, true, VK_COMPARE_OP_LESS)
            .setDepthBias(true)
            .setNoColorAttachment()
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }

    // --- Aurora Offscreen Pipeline (25% res RGBA8, no depth) ---
    {
        auto vs = load("sky.vert.spv");
        auto fs = load("aurora.frag.spv");
        pipeAurora_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(false, false, VK_COMPARE_OP_ALWAYS)
            .setColorFormat(VK_FORMAT_R8G8B8A8_UNORM)
            .setDepthFormat(VK_FORMAT_UNDEFINED)
            .build(dev, layout, pipelineCache_.get());
    }

    // --- World Terrain: Opaque Chunks & Cutout Leaves ---
    {
        auto vs = load("block.vert.spv");
        auto fsOpaque = load("block.frag.spv");
        auto fsLeaf = load("leaf.frag.spv");

        auto makeChunkBuilder = [&](VkShaderModule fs, VkCullModeFlags cull) {
            return VkPipelineBuilder()
                .setShaders(vs.get(), fs)
                .addVertexBinding(0U, static_cast<u32>(sizeof(ChunkVertex)))
                .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(ChunkVertex, pos)))
                .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(ChunkVertex, normal)))
                .addVertexAttribute(2U, 0U, VK_FORMAT_R32G32_SFLOAT, static_cast<u32>(offsetof(ChunkVertex, uv)))
                .addVertexAttribute(3U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(ChunkVertex, biomeColor)))
                .addVertexAttribute(4U, 0U, VK_FORMAT_R32_SFLOAT, static_cast<u32>(offsetof(ChunkVertex, tintMode)))
                .addVertexAttribute(5U, 0U, VK_FORMAT_R32_SFLOAT, static_cast<u32>(offsetof(ChunkVertex, ao)))
                .setCullMode(cull)
                .setDepthState(true, true, VK_COMPARE_OP_LESS)
                .setColorFormat(colorFmt)
                .setDepthFormat(depthFmt)
                .build(dev, layout, pipelineCache_.get());
        };
        pipeBlockOpaque_ = makeChunkBuilder(fsOpaque.get(), VK_CULL_MODE_BACK_BIT);
        pipeBlockLeaf_ = makeChunkBuilder(fsLeaf.get(), VK_CULL_MODE_NONE);
    }

    // --- Distant LOD Terrain ---
    {
        auto vs = load("lod.vert.spv");
        auto fs = load("lod.frag.spv");
        pipeLod_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(LodVertex)))
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(LodVertex, pos)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(LodVertex, normal)))
            .addVertexAttribute(2U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(LodVertex, color)))
            .addVertexAttribute(3U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(LodVertex, waterMeta)))
            .addVertexAttribute(4U, 0U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(LodVertex, detailMeta)))
            .setCullMode(VK_CULL_MODE_BACK_BIT)
            .setDepthState(true, true, VK_COMPARE_OP_LESS)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }

    // --- 16x16 Paint Overlay ---
    {
        auto vs = load("paint_overlay.vert.spv");
        auto fs = load("paint_overlay.frag.spv");
        pipePaintOverlay_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(PaintOverlayVertex)))
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(PaintOverlayVertex, position)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(PaintOverlayVertex, normal)))
            .addVertexAttribute(2U, 0U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(PaintOverlayVertex, color)))
            .setCullMode(VK_CULL_MODE_BACK_BIT)
            .setDepthState(true, false, VK_COMPARE_OP_LESS_OR_EQUAL)
            .setDepthBias(true)
            .setBlendMode(BlendMode::AlphaBlend)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }

    // --- Procedural Trees: Branches & Foliage ---
    {
        auto vs = load("tree.vert.spv");
        auto fs = load("tree.frag.spv");
        pipeTreeBranch_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(CpuBranchVertex)), VK_VERTEX_INPUT_RATE_VERTEX)
            .addVertexBinding(1U, static_cast<u32>(sizeof(BranchInstanceData)), VK_VERTEX_INPUT_RATE_INSTANCE)
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(CpuBranchVertex, pos)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(CpuBranchVertex, normal)))
            .addVertexAttribute(3U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(BranchInstanceData, startAndR0)))
            .addVertexAttribute(4U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(BranchInstanceData, endAndR1)))
            .addVertexAttribute(5U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(BranchInstanceData, barkColorAndPhase)))
            .addVertexAttribute(6U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(BranchInstanceData, barkColorAndPhase)))
            .setCullMode(VK_CULL_MODE_BACK_BIT)
            .setDepthState(true, true, VK_COMPARE_OP_LESS)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());

        pipeTreeFoliage_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(CpuFoliageVertex)), VK_VERTEX_INPUT_RATE_VERTEX)
            .addVertexBinding(1U, static_cast<u32>(sizeof(FoliageInstanceData)), VK_VERTEX_INPUT_RATE_INSTANCE)
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(CpuFoliageVertex, pos)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32_SFLOAT, static_cast<u32>(offsetof(CpuFoliageVertex, uv)))
            .addVertexAttribute(3U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(FoliageInstanceData, centerAndRadius)))
            .addVertexAttribute(4U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(FoliageInstanceData, crownAndRot)))
            .addVertexAttribute(5U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(FoliageInstanceData, tintAndShade)))
            .addVertexAttribute(6U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(FoliageInstanceData, phaseLayerVar)))
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(true, true, VK_COMPARE_OP_LESS)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }

    // --- Grass / Aquatic Corals & Lily Pads ---
    {
        auto vs = load("grass.vert.spv");
        auto fs = load("grass.frag.spv");
        pipeGrass_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(CpuGrassVertex)), VK_VERTEX_INPUT_RATE_VERTEX)
            .addVertexBinding(1U, static_cast<u32>(sizeof(GrassInstanceData)), VK_VERTEX_INPUT_RATE_INSTANCE)
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(CpuGrassVertex, pos)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32_SFLOAT, static_cast<u32>(offsetof(CpuGrassVertex, uv)))
            .addVertexAttribute(2U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(GrassInstanceData, posAndScale)))
            .addVertexAttribute(3U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(GrassInstanceData, heightYawVar)))
            .addVertexAttribute(4U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(GrassInstanceData, tintAndShade)))
            .addVertexAttribute(5U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(GrassInstanceData, waterFlow)))
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(true, true, VK_COMPARE_OP_LESS)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }
    {
        auto vs = load("lily.vert.spv");
        auto fs = load("lily.frag.spv");
        pipeLily_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(CpuGrassVertex)), VK_VERTEX_INPUT_RATE_VERTEX)
            .addVertexBinding(1U, static_cast<u32>(sizeof(GrassInstanceData)), VK_VERTEX_INPUT_RATE_INSTANCE)
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(CpuGrassVertex, pos)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32_SFLOAT, static_cast<u32>(offsetof(CpuGrassVertex, uv)))
            .addVertexAttribute(2U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(GrassInstanceData, posAndScale)))
            .addVertexAttribute(3U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(GrassInstanceData, heightYawVar)))
            .addVertexAttribute(4U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(GrassInstanceData, tintAndShade)))
            .addVertexAttribute(5U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(GrassInstanceData, waterFlow)))
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(true, true, VK_COMPARE_OP_LESS)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }

    // --- Procedural Skybox ---
    {
        auto vs = load("sky.vert.spv");
        auto fs = load("sky.frag.spv");
        pipeSky_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(true, false, VK_COMPARE_OP_LESS_OR_EQUAL)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }

    // --- Flowing Rivers, Waterfalls & Ocean Swash ---
    {
        auto vs = load("water.vert.spv");
        auto fs = load("water.frag.spv");
        pipeWater_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(WaterVertex)))
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(WaterVertex, pos)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(WaterVertex, normal)))
            .addVertexAttribute(2U, 0U, VK_FORMAT_R32G32_SFLOAT, static_cast<u32>(offsetof(WaterVertex, flowVel)))
            .addVertexAttribute(3U, 0U, VK_FORMAT_R32_SFLOAT, static_cast<u32>(offsetof(WaterVertex, depth)))
            .addVertexAttribute(4U, 0U, VK_FORMAT_R32_SFLOAT, static_cast<u32>(offsetof(WaterVertex, foam)))
            .addVertexAttribute(5U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(WaterVertex, waterTint)))
            .addVertexAttribute(6U, 0U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(WaterVertex, oceanWaveMeta)))
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(true, false, VK_COMPARE_OP_LESS_OR_EQUAL)
            .setBlendMode(BlendMode::AlphaBlend)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }

    // --- Targeted Block Outline, Debug Lines & Thermal/Wind Cubes ---
    {
        auto vs = load("outline.vert.spv");
        auto fs = load("outline.frag.spv");
        pipeOutline_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(glm::vec3)))
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, 0U)
            .setTopology(VK_PRIMITIVE_TOPOLOGY_LINE_LIST)
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(true, false, VK_COMPARE_OP_LESS_OR_EQUAL)
            .setBlendMode(BlendMode::AlphaBlend)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }
    {
        auto vs = load("debug_line.vert.spv");
        auto fs = load("debug_line.frag.spv");
        pipeDebugLine_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(DebugLineVertex)))
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(DebugLineVertex, pos)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(DebugLineVertex, color)))
            .setTopology(VK_PRIMITIVE_TOPOLOGY_LINE_LIST)
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(true, false, VK_COMPARE_OP_LESS_OR_EQUAL)
            .setBlendMode(BlendMode::AlphaBlend)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }
    {
        auto vs = load("thermal_cube.vert.spv");
        auto fs = load("thermal_cube.frag.spv");
        pipeThermalCube_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(CpuBranchVertex)), VK_VERTEX_INPUT_RATE_VERTEX)
            .addVertexBinding(1U, static_cast<u32>(sizeof(ThermalCubeInstance)), VK_VERTEX_INPUT_RATE_INSTANCE)
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(CpuBranchVertex, pos)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(CpuBranchVertex, normal)))
            .addVertexAttribute(2U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(ThermalCubeInstance, posAndScale)))
            .addVertexAttribute(3U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(ThermalCubeInstance, colorAndAlpha)))
            .setCullMode(VK_CULL_MODE_BACK_BIT)
            .setDepthState(true, false, VK_COMPARE_OP_LESS_OR_EQUAL)
            .setBlendMode(BlendMode::AlphaBlend)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }

    // --- 24 Fish Species & 12 Bird Species ---
    {
        auto vs = load("fish.vert.spv");
        auto fs = load("fish.frag.spv");
        pipeFish_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(BbVertex)), VK_VERTEX_INPUT_RATE_VERTEX)
            .addVertexBinding(1U, static_cast<u32>(sizeof(FishRenderInstance)), VK_VERTEX_INPUT_RATE_INSTANCE)
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(BbVertex, pos)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(BbVertex, normal)))
            .addVertexAttribute(2U, 0U, VK_FORMAT_R32G32_SFLOAT, static_cast<u32>(offsetof(BbVertex, uv)))
            .addVertexAttribute(3U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(FishRenderInstance, worldPosScale)))
            .addVertexAttribute(4U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(FishRenderInstance, yawPitchPhaseSpeed)))
            .addVertexAttribute(5U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(FishRenderInstance, speciesWagFlags)))
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(true, true, VK_COMPARE_OP_LESS)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }
    {
        auto vs = load("bird.vert.spv");
        auto fs = load("bird.frag.spv");
        pipeBird_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(BbVertex)), VK_VERTEX_INPUT_RATE_VERTEX)
            .addVertexBinding(1U, static_cast<u32>(sizeof(BirdRenderInstance)), VK_VERTEX_INPUT_RATE_INSTANCE)
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(BbVertex, pos)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(BbVertex, normal)))
            .addVertexAttribute(2U, 0U, VK_FORMAT_R32G32_SFLOAT, static_cast<u32>(offsetof(BbVertex, uv)))
            .addVertexAttribute(3U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(BirdRenderInstance, worldPosScale)))
            .addVertexAttribute(4U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(BirdRenderInstance, yawPitchRollPhase)))
            .addVertexAttribute(5U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(BirdRenderInstance, speciesPostureFlags)))
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(true, true, VK_COMPARE_OP_LESS)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }

    // --- 2D UI & Monochrome HUD ---
    {
        auto vs = load("ui.vert.spv");
        auto fs = load("ui.frag.spv");
        pipeUi_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(UiVertex)))
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32_SFLOAT, static_cast<u32>(offsetof(UiVertex, pos)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(UiVertex, color)))
            .addVertexAttribute(2U, 0U, VK_FORMAT_R32G32_SFLOAT, static_cast<u32>(offsetof(UiVertex, uv)))
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(false, false, VK_COMPARE_OP_ALWAYS)
            .setBlendMode(BlendMode::AlphaBlend)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }
}

void VkRenderer::recreateShadowMap(u32 resolution) {
    ctx_.waitIdle();
    shadowResolution_ = std::max(resolution, 256U);
    shadowImage_ = ctx_.createImage2D(
        shadowResolution_,
        shadowResolution_,
        VK_FORMAT_D32_SFLOAT,
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        VK_IMAGE_ASPECT_DEPTH_BIT);

    // Initialize depth layout to DEPTH_STENCIL_READ_ONLY_OPTIMAL with cleared 1.0 depth
    // so sampling u_ShadowMap is valid even on frames with shadows disabled!
    ctx_.immediateSubmit([&](VkCommandBuffer cmd) {
        transitionDepthAttachment(cmd, shadowImage_.get(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
        auto depthAtt = vkStruct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
        depthAtt.imageView = shadowImage_.view();
        depthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depthAtt.clearValue.depthStencil.depth = 1.0f;

        auto ri = vkStruct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
        ri.renderArea = VkRect2D{{0, 0}, {shadowResolution_, shadowResolution_}};
        ri.layerCount = 1U;
        ri.pDepthAttachment = &depthAtt;
        vkCmdBeginRendering(cmd, &ri);
        vkCmdEndRendering(cmd);

        transitionDepthAttachment(cmd, shadowImage_.get(), VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    });
}

void VkRenderer::recreateAuroraTarget(u32 width, u32 height) {
    ctx_.waitIdle();
    auroraWidth_ = std::max(width, 64U);
    auroraHeight_ = std::max(height, 36U);
    auroraImage_ = ctx_.createImage2D(
        auroraWidth_,
        auroraHeight_,
        VK_FORMAT_R8G8B8A8_UNORM,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        VK_IMAGE_ASPECT_COLOR_BIT);

    ctx_.immediateSubmit([&](VkCommandBuffer cmd) {
        VkContext::transitionImageLayout(cmd, auroraImage_.get(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        auto colAtt = vkStruct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
        colAtt.imageView = auroraImage_.view();
        colAtt.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        auto ri = vkStruct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
        ri.renderArea = VkRect2D{{0, 0}, {auroraWidth_, auroraHeight_}};
        ri.layerCount = 1U;
        ri.colorAttachmentCount = 1U;
        ri.pColorAttachments = &colAtt;
        vkCmdBeginRendering(cmd, &ri);
        vkCmdEndRendering(cmd);
        VkContext::transitionImageLayout(cmd, auroraImage_.get(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    });
    auroraInitialized_ = true;
}

void VkRenderer::writeMaterialSet(
    VkDescriptorSet dstSet,
    VkImageView tex2D0, VkSampler samp0,
    VkImageView tex2D1, VkSampler samp1,
    VkImageView texArr2, VkSampler samp2,
    VkImageView texArr3, VkSampler samp3,
    VkImageView shadowView, VkSampler shadowSamp,
    VkImageView noise3DView, VkSampler noise3DSamp,
    VkImageView voronoi3DView, VkSampler voronoi3DSamp,
    VkImageView auroraView, VkSampler auroraSamp) {
    const std::array<VkDescriptorImageInfo, 8> infos = {{
        {samp0, tex2D0, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {samp1, tex2D1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {samp2, texArr2, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {samp3, texArr3, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {shadowSamp, shadowView, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},
        {noise3DSamp, noise3DView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {voronoi3DSamp, voronoi3DView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {auroraSamp, auroraView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    }};
    std::array<VkWriteDescriptorSet, 8> writes{};
    for (u32 i = 0U; i < 8U; ++i) {
        writes[i] = vkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        writes[i].dstSet = dstSet;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1U;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pImageInfo = &infos[i];
    }
    vkUpdateDescriptorSets(ctx_.device(), static_cast<u32>(writes.size()), writes.data(), 0U, nullptr);
}

void VkRenderer::writeAllMaterialDescriptorSets() {
    auto writeOne = [&](VkDescriptorSet dst, VkImageView bind0, VkImageView bind3) {
        writeMaterialSet(
            dst,
            bind0, sampPixelRepeat_.get(),
            loadedColumnMask_.view(), sampPixelClamp_.get(),
            foliageArray_.view(), sampPixelClamp_.get(),
            bind3, sampPixelClamp_.get(),
            shadowImage_.view(), sampShadowPcf_.get(),
            skyNoise3D_.view(), sampLinearRepeat_.get(),
            skyVoronoi3D_.view(), sampLinearRepeat_.get(),
            auroraImage_.view(), sampLinearClamp_.get());
    };
    writeOne(matWorldSet_, blockAtlas_.view(), grassArray_.view());
    writeOne(matLilySet_, blockAtlas_.view(), lilyArray_.view());
    writeOne(matFishSet_, blockAtlas_.view(), fishArray_.view());
    writeOne(matBirdSet_, blockAtlas_.view(), birdArray_.view());
    writeOne(matPlayerSet_, playerSkinTex_.view(), grassArray_.view());
    writeOne(matUiSet_, blockAtlas_.view(), grassArray_.view());
    writeOne(matWhiteSet_, dummyWhite2D_.view(), grassArray_.view());
    // Smooth anti-aliased font atlas MUST use linear clamp sampling (never nearest-pixel!)
    writeMaterialSet(
        matFontSet_,
        uiFontTex_.view(), sampLinearClamp_.get(),
        loadedColumnMask_.view(), sampPixelClamp_.get(),
        foliageArray_.view(), sampPixelClamp_.get(),
        grassArray_.view(), sampPixelClamp_.get(),
        shadowImage_.view(), sampShadowPcf_.get(),
        skyNoise3D_.view(), sampLinearRepeat_.get(),
        skyVoronoi3D_.view(), sampLinearRepeat_.get(),
        auroraImage_.view(), sampLinearClamp_.get());
    for (const auto& entry : propMaterialSets_) {
        writeOne(entry.set, entry.texView, grassArray_.view());
    }
}

void VkRenderer::retireBuffer(Buffer&& buf) noexcept {
    if (!buf) {
        return;
    }
    if (shuttingDown_) {
        buf.reset();
        return;
    }
    retiredBuffers_.emplace_back(
        swapchain_.currentFrameNumber() + static_cast<u64>(VkSwapchain::kFramesInFlight),
        std::move(buf));
}

void VkRenderer::flushRetiredBuffers(u64 completedFrame) noexcept {
    std::size_t writeIdx = 0U;
    for (std::size_t i = 0U; i < retiredBuffers_.size(); ++i) {
        if (retiredBuffers_[i].first <= completedFrame) {
            retiredBuffers_[i].second.reset();
        } else {
            if (writeIdx != i) {
                retiredBuffers_[writeIdx] = std::move(retiredBuffers_[i]);
            }
            ++writeIdx;
        }
    }
    retiredBuffers_.resize(writeIdx);

    // Coalesce retired Mega-Buffer chunk sub-allocations once GPU frames referencing them finish!
    std::size_t chunkWrite = 0U;
    for (std::size_t i = 0U; i < retiredChunkAllocs_.size(); ++i) {
        if (retiredChunkAllocs_[i].retireFrame <= completedFrame) {
            chunkVertAlloc_.free(retiredChunkAllocs_[i].verts);
            chunkIdxAlloc_.free(retiredChunkAllocs_[i].indices);
        } else {
            if (chunkWrite != i) {
                retiredChunkAllocs_[chunkWrite] = retiredChunkAllocs_[i];
            }
            ++chunkWrite;
        }
    }
    retiredChunkAllocs_.resize(chunkWrite);
}

void VkRenderer::ensureDynamicBuffer(
    DynamicBuffer& db,
    VkDeviceSize requiredBytes,
    VkBufferUsageFlags usage) {
    if (requiredBytes == 0U) {
        return;
    }
    if (db.buf && db.capacity >= requiredBytes) {
        return;
    }
    const VkDeviceSize newCap = std::max<VkDeviceSize>(requiredBytes, std::max<VkDeviceSize>(db.capacity * 2U, 4096U));
    retireBuffer(std::move(db.buf));
    db.buf = ctx_.createBuffer(
        newCap,
        usage,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    db.capacity = newCap;
}

void VkRenderer::uploadDynamicData(
    DynamicBuffer& db,
    const void* data,
    VkDeviceSize byteSize,
    VkBufferUsageFlags usage) {
    if (!data || byteSize == 0U) {
        return;
    }
    ensureDynamicBuffer(db, byteSize, usage);
    std::memcpy(db.buf.mappedData(), data, static_cast<std::size_t>(byteSize));
    vmaFlushAllocation(ctx_.allocator(), db.buf.allocation(), 0U, byteSize);
}

void VkRenderer::setFlippedViewport(VkCommandBuffer cmd, u32 width, u32 height) noexcept {
    setFlippedViewportRect(cmd, 0.0f, 0.0f, static_cast<f32>(width), static_cast<f32>(height));
}

void VkRenderer::setFlippedViewportRect(VkCommandBuffer cmd, f32 x, f32 y, f32 w, f32 h) noexcept {
    VkViewport vp{};
    vp.x = x;
    vp.y = y + h;
    vp.width = w;
    vp.height = -h; // Negative viewport height preserves OpenGL CCW winding!
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    vkCmdSetViewport(cmd, 0U, 1U, &vp);

    VkRect2D scissor{};
    scissor.offset = VkOffset2D{static_cast<i32>(std::max(0.0f, std::floor(x))), static_cast<i32>(std::max(0.0f, std::floor(y)))};
    scissor.extent = VkExtent2D{static_cast<u32>(std::max(1.0f, std::ceil(w))), static_cast<u32>(std::max(1.0f, std::ceil(h)))};
    vkCmdSetScissor(cmd, 0U, 1U, &scissor);
}

void VkRenderer::pushConstants(VkCommandBuffer cmd, const DrawPushConstants& pc) noexcept {
    vkCmdPushConstants(
        cmd,
        pipelineLayout_.get(),
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        0U,
        static_cast<u32>(sizeof(DrawPushConstants)),
        &pc);
}

i32 VkRenderer::setVsyncMode(i32 mode) noexcept {
    try {
        return swapchain_.setVsyncMode(mode);
    } catch (...) {
        return swapchain_.appliedVsyncMode();
    }
}

void VkRenderer::presentFrame() noexcept {
    if (hasActiveFrame_) {
        try {
            swapchain_.endFrameAndPresent(activeFrame_, /*captureReadback=*/false);
        } catch (...) {
        }
        hasActiveFrame_ = false;
    }
}

bool VkRenderer::captureFramebufferRgb(int width, int height, std::vector<u8>& outTopDownRgb) const {
    (void)width;
    (void)height;
    if (hasActiveFrame_) {
        try {
            // Submit & copy the currently recorded swapchain image BEFORE presenting it!
            const_cast<VkSwapchain&>(swapchain_).endFrameAndPresent(activeFrame_, /*captureReadback=*/true);
            hasActiveFrame_ = false;
        } catch (...) {
            hasActiveFrame_ = false;
            return false;
        }
    }
    int w = 0;
    int h = 0;
    return swapchain_.readCapturedRgb(w, h, outTopDownRgb);
}

bool VkRenderer::checkGpuErrors(std::string& outError) const {
    return ctx_.checkValidationErrors(outError);
}

void VkRenderer::releaseMesh(u64 meshId) noexcept {
    auto it = pooledMeshes_.find(meshId);
    if (it != pooledMeshes_.end()) {
        if (it->second.inChunkMegaBuffer) {
            if (shuttingDown_) {
                chunkVertAlloc_.free(it->second.megaVerts);
                chunkIdxAlloc_.free(it->second.megaIndices);
            } else {
                retiredChunkAllocs_.push_back(RetiredChunkAlloc{
                    swapchain_.currentFrameNumber() + static_cast<u64>(VkSwapchain::kFramesInFlight),
                    it->second.megaVerts,
                    it->second.megaIndices,
                });
            }
        } else {
            retireBuffer(std::move(it->second.vbo));
            retireBuffer(std::move(it->second.ibo));
        }
        pooledMeshes_.erase(it);
    }
}

const VkRenderer::PooledMesh* VkRenderer::lookupMesh(u64 meshId) const noexcept {
    auto it = pooledMeshes_.find(meshId);
    return (it != pooledMeshes_.end()) ? &it->second : nullptr;
}

ChunkGpuMesh VkRenderer::uploadChunkMesh(const ChunkMeshData& meshData) {
    ChunkGpuMesh gpu{};
    if (meshData.empty()) {
        return gpu;
    }

    PooledMesh pm{};
    pm.indexCount = static_cast<u32>(meshData.indices.size());

    const VkDeviceSize vBytes = meshData.vertices.size() * sizeof(ChunkVertex);
    const VkDeviceSize iBytes = meshData.indices.size() * sizeof(u32);
    const VkDeviceSize iStagingOff = (vBytes + 15U) & ~VkDeviceSize{15U};
    const VkDeviceSize totalStaging = iStagingOff + iBytes;

    // Primary Phase 5 Path: Sub-allocate into Chunk Mega-Buffer & stream over Dedicated Hardware Transfer Queue!
    if (totalStaging <= kTransferStagingBytes && chunkMegaVbo_ && chunkMegaIbo_ && chunkTransferStaging_.mappedData()) {
        const auto vAlloc = chunkVertAlloc_.allocate(meshData.vertices.size());
        const auto iAlloc = chunkIdxAlloc_.allocate(meshData.indices.size());
        if (vAlloc.has_value() && iAlloc.has_value()) {
            auto* dst = static_cast<u8*>(chunkTransferStaging_.mappedData());
            std::memcpy(dst, meshData.vertices.data(), static_cast<std::size_t>(vBytes));
            std::memcpy(dst + iStagingOff, meshData.indices.data(), static_cast<std::size_t>(iBytes));
            vmaFlushAllocation(ctx_.allocator(), chunkTransferStaging_.allocation(), 0U, totalStaging);

            const VkDeviceSize vDstOff = vAlloc->offset * sizeof(ChunkVertex);
            const VkDeviceSize iDstOff = iAlloc->offset * sizeof(u32);
            ctx_.transferSubmit([&](VkCommandBuffer cmd) {
                VkBufferCopy vCopy{0U, vDstOff, vBytes};
                vkCmdCopyBuffer(cmd, chunkTransferStaging_.get(), chunkMegaVbo_.get(), 1U, &vCopy);
                VkBufferCopy iCopy{iStagingOff, iDstOff, iBytes};
                vkCmdCopyBuffer(cmd, chunkTransferStaging_.get(), chunkMegaIbo_.get(), 1U, &iCopy);
            });

            pm.inChunkMegaBuffer = true;
            pm.megaVerts = *vAlloc;
            pm.megaIndices = *iAlloc;
        } else {
            if (vAlloc.has_value()) chunkVertAlloc_.free(*vAlloc);
            if (iAlloc.has_value()) chunkIdxAlloc_.free(*iAlloc);
        }
    }

    // Overflow Fallback: standalone VMA buffers if Mega-Buffer is ever saturated
    if (!pm.inChunkMegaBuffer) {
        pm.vbo = uploadDeviceBuffer(ctx_, meshData.vertices.data(), vBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        pm.ibo = uploadDeviceBuffer(ctx_, meshData.indices.data(), iBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    }

    const u64 id = nextMeshId_++;
    pooledMeshes_.emplace(id, std::move(pm));
    gpu.mesh = GpuMeshToken{this, id};
    gpu.opaqueIndexCount = meshData.opaqueIndexCount;
    gpu.indexCount = static_cast<u32>(meshData.indices.size());
    return gpu;
}

LodGpuMesh VkRenderer::uploadLodMesh(const LodMeshData& meshData) {
    LodGpuMesh gpu{};
    if (meshData.empty()) {
        return gpu;
    }
    PooledMesh pm{};
    pm.vbo = uploadDeviceBuffer(
        ctx_,
        meshData.vertices.data(),
        meshData.vertices.size() * sizeof(LodVertex),
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    pm.ibo = uploadDeviceBuffer(
        ctx_,
        meshData.indices.data(),
        meshData.indices.size() * sizeof(u32),
        VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    pm.indexCount = static_cast<u32>(meshData.indices.size());

    const u64 id = nextMeshId_++;
    pooledMeshes_.emplace(id, std::move(pm));
    gpu.mesh = GpuMeshToken{this, id};
    gpu.indexCount = static_cast<u32>(meshData.indices.size());
    return gpu;
}

WaterGpuMesh VkRenderer::uploadWaterMesh(const WaterMeshData& meshData) {
    WaterGpuMesh gpu{};
    if (meshData.empty()) {
        return gpu;
    }
    PooledMesh pm{};
    pm.vbo = uploadDeviceBuffer(
        ctx_,
        meshData.vertices.data(),
        meshData.vertices.size() * sizeof(WaterVertex),
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    pm.ibo = uploadDeviceBuffer(
        ctx_,
        meshData.indices.data(),
        meshData.indices.size() * sizeof(u32),
        VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    pm.indexCount = static_cast<u32>(meshData.indices.size());

    const u64 id = nextMeshId_++;
    pooledMeshes_.emplace(id, std::move(pm));
    gpu.mesh = GpuMeshToken{this, id};
    gpu.indexCount = static_cast<u32>(meshData.indices.size());
    return gpu;
}

void VkRenderer::updateDynamicWaterMesh(const WaterMeshData& meshData) {
    retireBuffer(std::move(dynamicWaterMesh_.vbo));
    retireBuffer(std::move(dynamicWaterMesh_.ibo));
    dynamicWaterMesh_.indexCount = 0U;
    if (meshData.empty()) {
        return;
    }
    dynamicWaterMesh_.vbo = uploadDeviceBuffer(
        ctx_,
        meshData.vertices.data(),
        meshData.vertices.size() * sizeof(WaterVertex),
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    dynamicWaterMesh_.ibo = uploadDeviceBuffer(
        ctx_,
        meshData.indices.data(),
        meshData.indices.size() * sizeof(u32),
        VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    dynamicWaterMesh_.indexCount = static_cast<u32>(meshData.indices.size());
}

void VkRenderer::updatePaintOverlayMesh(const PaintOverlayMeshData& meshData) {
    retireBuffer(std::move(paintOverlayMesh_.vbo));
    retireBuffer(std::move(paintOverlayMesh_.ibo));
    paintOverlayMesh_.indexCount = 0U;
    if (meshData.indices.empty() || meshData.vertices.empty()) {
        return;
    }
    paintOverlayMesh_.vbo = uploadDeviceBuffer(
        ctx_,
        meshData.vertices.data(),
        meshData.vertices.size() * sizeof(PaintOverlayVertex),
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    paintOverlayMesh_.ibo = uploadDeviceBuffer(
        ctx_,
        meshData.indices.data(),
        meshData.indices.size() * sizeof(u32),
        VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    paintOverlayMesh_.indexCount = static_cast<u32>(meshData.indices.size());
}

void VkRenderer::updatePlayerSkinTexture(std::span<const u8> rgba64x64) noexcept {
    if (rgba64x64.size() < 64U * 64U * 4U) {
        return;
    }
    try {
        updateTexture2DRgba(ctx_, playerSkinTex_, rgba64x64, 64U, 64U);
    } catch (...) {
    }
}

void VkRenderer::updateLoadedColumnMask(
    const std::array<u8, 64U * 64U>& mask,
    ColumnCoord /*origin*/) const noexcept {
    try {
        updateTexture2DR8(ctx_, loadedColumnMask_, mask, 64U, 64U);
    } catch (...) {
    }
}

void VkRenderer::applyGraphicsSettings(const GraphicsSettings& settings) {
    graphicsSettings_ = settings;
    const i32 targetRes = settings.shadowMapResolution();
    shadowEnabled_ = targetRes > 0;
    if (shadowEnabled_ && static_cast<u32>(targetRes) != shadowResolution_) {
        recreateShadowMap(static_cast<u32>(targetRes));
        writeAllMaterialDescriptorSets();
    }
}

void VkRenderer::recordUiFrame(
    VkCommandBuffer cmd,
    u32 slot,
    u32 fbW,
    u32 fbH,
    const UiFrameData& frame) {
    // Pack all 4 UI vertex slices into ONE contiguous host-mapped upload (zero buffer aliasing!)
    const u32 offBaseGeom = 0U;
    const u32 cntBaseGeom = static_cast<u32>(frame.baseGeom.size());
    const u32 offBaseText = offBaseGeom + cntBaseGeom;
    const u32 cntBaseText = static_cast<u32>(frame.baseText.size());
    const u32 offOverGeom = offBaseText + cntBaseText;
    const u32 cntOverGeom = static_cast<u32>(frame.overlayGeom.size());
    const u32 offOverText = offOverGeom + cntOverGeom;
    const u32 cntOverText = static_cast<u32>(frame.overlayText.size());
    const u32 totalVerts = offOverText + cntOverText;

    auto& fb = frameBufs_[slot];
    if (totalVerts > 0U) {
        uiBatchScratch_.clear();
        uiBatchScratch_.reserve(totalVerts);
        uiBatchScratch_.insert(uiBatchScratch_.end(), frame.baseGeom.begin(), frame.baseGeom.end());
        uiBatchScratch_.insert(uiBatchScratch_.end(), frame.baseText.begin(), frame.baseText.end());
        uiBatchScratch_.insert(uiBatchScratch_.end(), frame.overlayGeom.begin(), frame.overlayGeom.end());
        uiBatchScratch_.insert(uiBatchScratch_.end(), frame.overlayText.begin(), frame.overlayText.end());
        uploadDynamicData(fb.uiVerts, uiBatchScratch_.data(), uiBatchScratch_.size() * sizeof(UiVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    }

    auto bindUiState = [&]() {
        setFlippedViewport(cmd, fbW, fbH);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeUi_.get());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 0U, 1U, &frameSets_[slot], 0U, nullptr);
        const VkBuffer vbuf = fb.uiVerts.buf.get();
        const VkDeviceSize offset = 0U;
        vkCmdBindVertexBuffers(cmd, 0U, 1U, &vbuf, &offset);
    };

    // Layer 0: base panels/icons + anti-aliased text
    if (cntBaseGeom > 0U || cntBaseText > 0U) {
        bindUiState();
        if (cntBaseGeom > 0U) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matUiSet_, 0U, nullptr);
            vkCmdDraw(cmd, cntBaseGeom, 1U, offBaseGeom, 0U);
        }
        if (cntBaseText > 0U) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matFontSet_, 0U, nullptr);
            vkCmdDraw(cmd, cntBaseText, 1U, offBaseText, 0U);
        }
    }

    // 3D Slot Tool Icons + Live 3D Character Portrait (drawn cleanly inside Layer 0 slots!)
    if (!frame.baseToolIcons.empty()) {
        renderUiToolIcons(cmd, slot, fbW, fbH, frame.baseToolIcons);
    }
    if (frame.charPreview.has_value()) {
        const UiCharacterPreviewReq& cp = *frame.charPreview;
        renderCharacterPreview3D(
            cmd,
            slot,
            fbW,
            fbH,
            cp.box,
            cp.bodyType,
            cp.hairStyleIdx,
            cp.hairColor,
            cp.mouseX,
            cp.mouseY,
            cp.timeSec,
            cp.heldItem,
            cp.backHolster,
            cp.paintTipColor,
            cp.overrideYawDeg);
    }

    // Layer 1: tooltips, dragged cursor blocks, modal dialogs & maps (on TOP of 3D icons!)
    if (cntOverGeom > 0U || cntOverText > 0U) {
        bindUiState();
        if (cntOverGeom > 0U) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matUiSet_, 0U, nullptr);
            vkCmdDraw(cmd, cntOverGeom, 1U, offOverGeom, 0U);
        }
        if (cntOverText > 0U) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matFontSet_, 0U, nullptr);
            vkCmdDraw(cmd, cntOverText, 1U, offOverText, 0U);
        }
    }

    // Dragged 3D tool icon on cursor (very top!)
    if (!frame.overlayToolIcons.empty()) {
        renderUiToolIcons(cmd, slot, fbW, fbH, frame.overlayToolIcons);
    }
}

void VkRenderer::renderMenuScreen(int framebufferWidth, int framebufferHeight, const MenuUiState& menu) {
    if (hasActiveFrame_) {
        presentFrame();
    }
    if (framebufferWidth <= 0 || framebufferHeight <= 0) {
        return;
    }

    const u32 fbW = static_cast<u32>(framebufferWidth);
    const u32 fbH = static_cast<u32>(framebufferHeight);
    activeFrame_ = swapchain_.beginFrame(fbW, fbH);
    if (!activeFrame_.valid) {
        return;
    }
    hasActiveFrame_ = true;
    flushRetiredBuffers(activeFrame_.frameNumber);

    FrameGlobalUBO ubo{};
    ubo.viewportLilyFade = glm::vec4{static_cast<f32>(fbW), static_cast<f32>(fbH), 48.0f, 96.0f};
    std::memcpy(frameBufs_[activeFrame_.frameSlot].ubo.mappedData(), &ubo, sizeof(ubo));
    vmaFlushAllocation(ctx_.allocator(), frameBufs_[activeFrame_.frameSlot].ubo.allocation(), 0U, sizeof(ubo));

    auto colAtt = vkStruct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    colAtt.imageView = activeFrame_.colorView;
    colAtt.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    colAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colAtt.clearValue.color.float32[0] = 0.03f;
    colAtt.clearValue.color.float32[1] = 0.04f;
    colAtt.clearValue.color.float32[2] = 0.06f;
    colAtt.clearValue.color.float32[3] = 1.0f;

    auto depthAtt = vkStruct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    depthAtt.imageView = activeFrame_.depthView;
    depthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAtt.clearValue.depthStencil.depth = 1.0f;

    auto ri = vkStruct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
    ri.renderArea = VkRect2D{{0, 0}, activeFrame_.extent};
    ri.layerCount = 1U;
    ri.colorAttachmentCount = 1U;
    ri.pColorAttachments = &colAtt;
    ri.pDepthAttachment = &depthAtt;

    vkCmdBeginRendering(activeFrame_.cmd, &ri);
    const int eW = static_cast<int>(activeFrame_.extent.width);
    const int eH = static_cast<int>(activeFrame_.extent.height);
    buildMenuUi(eW, eH, menu);
    recordUiFrame(activeFrame_.cmd, activeFrame_.frameSlot, activeFrame_.extent.width, activeFrame_.extent.height, uiFrame_);
    vkCmdEndRendering(activeFrame_.cmd);
}

RenderStats VkRenderer::renderFrame(
    const entt::registry& registry,
    entt::entity cameraEntity,
    int framebufferWidth,
    int framebufferHeight,
    ColumnCoord loadedMaskOrigin,
    f32 fogEnd,
    f32 timeSec,
    const SkyFrameState& sky,
    const PerfStats& perfStats,
    const WaterForceSample& hudWaterSample,
    const WindSample& hudWind,
    const ThermoSample& hudThermo,
    const HotbarState& hotbar,
    BiomeId hudBiome,
    const std::optional<BlockHit>& targetedBlock,
    const std::optional<SoilData>& targetedSoil,
    const std::vector<DebugLineVertex>& debugLines,
    const std::vector<ThermalCubeInstance>& thermalCubes,
    const std::vector<CampfireRenderInstance>& campfires,
    const std::vector<LogRenderInstance>& logProps,
    const PlayerRenderState& playerState,
    const std::vector<ShardVertex>& fractureShards,
    const std::vector<GhostBlueprintRenderInstance>& ghostBlueprints,
    const MenuUiState& pauseOverlay,
    const std::vector<ShardVertex>& crackOverlayVerts,
    std::span<const SkeletonRenderInstance> skeletons,
    std::span<const SkeletonBoneDebrisRenderInstance> skeletonDebris,
    std::span<const FloatingCombatTextRender> floatingCombatTexts,
    std::span<const PlacedTorchRenderInstance> placedTorches,
    const std::array<std::vector<FishRenderInstance>, kFishArchetypeCount>* fishBuckets,
    const std::array<std::vector<BirdRenderInstance>, kBirdArchetypeCount>* birdBuckets,
    std::span<const GroundPlacedItemRenderInstance> placedGroundItems) {
    RenderStats stats{};
    if (hasActiveFrame_) {
        presentFrame();
    }
    if (framebufferWidth <= 0 || framebufferHeight <= 0 || !registry.valid(cameraEntity)) {
        return stats;
    }

    const u32 reqW = static_cast<u32>(framebufferWidth);
    const u32 reqH = static_cast<u32>(framebufferHeight);
    activeFrame_ = swapchain_.beginFrame(reqW, reqH);
    if (!activeFrame_.valid) {
        return stats;
    }
    hasActiveFrame_ = true;
    flushRetiredBuffers(activeFrame_.frameNumber);

    const u32 fbW = activeFrame_.extent.width;
    const u32 fbH = activeFrame_.extent.height;
    const u32 slot = activeFrame_.frameSlot;
    VkCommandBuffer cmd = activeFrame_.cmd;
    auto& fb = frameBufs_[slot];

    // 1. Camera & Sun Shadow Matrices (Vulkan [0..1] depth!)
    const auto& camTransform = registry.get<Transform>(cameraEntity);
    const auto& cam = registry.get<Camera>(cameraEntity);
    const f32 aspect = static_cast<f32>(fbW) / static_cast<f32>(std::max(fbH, 1U));
    const glm::mat4 view = cam.viewMatrix(camTransform);
    const glm::mat4 proj = perspectiveVk(glm::radians(cam.fovDeg), aspect, cam.nearPlane, cam.farPlane);
    const glm::mat4 viewProj = proj * view;
    // Exact analytic sky ray-basis matrix (zero glm::inverse / near-far float32 cancellation -> rock-solid sky!)
    const glm::mat3 invRotView = glm::transpose(glm::mat3(view));
    const f32 tanHalfY = std::tan(glm::radians(cam.fovDeg) * 0.5f);
    const f32 tanHalfX = tanHalfY * aspect;
    glm::mat4 invRotViewProj{0.0f};
    invRotViewProj[0] = glm::vec4(invRotView[0] * tanHalfX, 0.0f);
    invRotViewProj[1] = glm::vec4(invRotView[1] * tanHalfY, 0.0f);
    invRotViewProj[2] = glm::vec4(-invRotView[2],           0.0f);
    invRotViewProj[3] = glm::vec4(0.0f, 0.0f, 0.0f,         1.0f);
    const VkFrustum frustum = VkFrustum::fromViewProj(viewProj);

    const glm::vec3 sunDir = glm::normalize(sky.sunDir);
    const glm::vec3 shadowLightDir = (sunDir.y > 0.06f) ? sunDir : glm::normalize(glm::vec3{sunDir.x, 0.25f, sunDir.z});
    constexpr f32 kShadowHalf = 92.0f;
    const glm::vec3 shadowUp = (std::abs(shadowLightDir.y) > 0.98f) ? glm::vec3{0.0f, 0.0f, 1.0f} : glm::vec3{0.0f, 1.0f, 0.0f};
    const glm::mat4 rawLightView = glm::lookAt(camTransform.position + shadowLightDir * 150.0f, camTransform.position, shadowUp);
    const f32 worldUnitsPerTexel = (kShadowHalf * 2.0f) / static_cast<f32>(std::max(shadowResolution_, 1U));
    glm::vec4 originLS = rawLightView * glm::vec4{0.0f, 0.0f, 0.0f, 1.0f};
    originLS.x = std::floor(originLS.x / worldUnitsPerTexel) * worldUnitsPerTexel;
    originLS.y = std::floor(originLS.y / worldUnitsPerTexel) * worldUnitsPerTexel;
    const glm::vec3 snappedCenter = camTransform.position;
    const glm::mat4 lightView = glm::lookAt(snappedCenter + shadowLightDir * 150.0f, snappedCenter, shadowUp);
    const glm::mat4 lightProj = orthoVk(-kShadowHalf, kShadowHalf, -kShadowHalf, kShadowHalf, 1.0f, 340.0f);
    const glm::mat4 lightViewProj = lightProj * lightView;

    // 2. Pack FrameGlobalUBO ONCE for the entire frame!
    FrameGlobalUBO ubo{};
    ubo.viewProj = viewProj;
    ubo.lightViewProj = lightViewProj;
    ubo.invRotViewProj = invRotViewProj;
    ubo.cameraPosTime = glm::vec4{camTransform.position, timeSec};
    ubo.sunDirNightVis = glm::vec4{sky.sunDir, sky.nightVisibility};
    const f32 fogStart = std::max(48.0f, fogEnd * 0.42f);
    ubo.sunColorFogStart = glm::vec4{sky.directLightColor, fogStart};
    ubo.ambientGroundFogEnd = glm::vec4{sky.ambientGround, fogEnd};
    const f32 grassEnd = std::clamp(graphicsSettings_.grassDistanceM, 60.0f, 440.0f);
    ubo.ambientSkyGrassStart = glm::vec4{sky.ambientSky, grassEnd * 0.65f};
    ubo.sunDiskColorStrength = glm::vec4{sky.sunDiskColor, sky.sunDiskStrength};
    ubo.skyExtra = glm::vec4{sky.sunDiskSharpness, grassEnd, sky.cloudDriftXZ.x, sky.cloudDriftXZ.y};
    ubo.viewportLilyFade = glm::vec4{static_cast<f32>(fbW), static_cast<f32>(fbH), 64.0f, 130.0f};
    for (int i = 0; i < 4; ++i) {
        ubo.skyStops[i] = glm::vec4{sky.colorStops[static_cast<std::size_t>(i)], 1.0f};
    }
    ubo.skyStopPos = sky.stopPositions;
    ubo.valleyFogParams = sky.valleyFogParams;
    ubo.underwaterParams = sky.underwaterParams;
    // Use smooth C-infinity global regional wind speed for world vegetation/water (never discrete player-local voxel shelter jumps!)
    ubo.windDirSpeed = glm::vec4{hudWind.globalFlowDirXZ.x, hudWind.globalFlowDirXZ.y, hudWind.globalSpeedMs, 0.0f};
    ubo.playerBendPos = glm::vec4{playerState.worldPos + glm::vec3{0.0f, 0.85f, 0.0f}, 1.05f};
    ubo.seasonParams = sky.season.shaderParams();
    ubo.seasonWeights = sky.season.shaderWeights();
    ubo.playerWaterRing = playerState.waterPlayerRing;
    ubo.weatherParams = sky.weatherParams;
    const u32 rippleCount = std::min<u32>(playerState.waterRippleCount, 12U);
    for (u32 ri = 0U; ri < rippleCount; ++ri) {
        ubo.waterRipples[ri] = playerState.waterRipples[ri];
    }

    // Pack up to 8 dynamic point lights (Priority 1: held lit torch & fire-action embers;
    // Priority 2: nearest lit campfires & placed torches; Priority 3: combat flashes)
    i32 plCount = 0;
    const glm::vec3 camFwd = camTransform.forward();
    if (playerState.visible && playerState.heldItem.isTool() && playerState.heldItem.tool == ToolKind::TorchLit) {
        const f32 flicker =
            0.91f +
            0.05f * std::sin(timeSec * 9.7f) +
            0.04f * std::cos(timeSec * 17.3f);
        const glm::vec3 rawRight = glm::cross(camFwd, glm::vec3{0.0f, 1.0f, 0.0f});
        const glm::vec3 rightVec = (glm::dot(rawRight, rawRight) > 1e-5f) ? glm::normalize(rawRight) : glm::vec3{1.0f, 0.0f, 0.0f};
        const glm::vec3 torchPos = playerState.hideHead
            ? (camTransform.position + camFwd * 0.55f + rightVec * 0.28f - glm::vec3{0.0f, 0.06f, 0.0f})
            : (playerState.worldPos + glm::vec3{0.0f, 1.48f, 0.0f} + camFwd * 0.42f + rightVec * 0.30f);
        ubo.pointLightPosRadius[plCount] = glm::vec4{torchPos, 18.5f * (0.96f + 0.04f * flicker)};
        ubo.pointLightColor[plCount] = glm::vec4{glm::vec3{5.40f, 2.65f, 0.96f} * flicker, 1.0f};
        ++plCount;
    }
    if (playerState.fireAction != FireActionKind::None &&
        playerState.fireActionProgress01 > 0.32f &&
        plCount < 8) {
        const f32 glow = std::clamp((playerState.fireActionProgress01 - 0.32f) / 0.68f, 0.0f, 1.0f);
        const f32 sparkFlick = 0.78f + 0.22f * std::sin(timeSec * 36.0f);
        const glm::vec3 emberRgb = (playerState.fireAction == FireActionKind::FlintStrike)
            ? glm::vec3{3.6f, 2.5f, 0.95f}
            : glm::vec3{2.6f, 0.95f, 0.28f};
        ubo.pointLightPosRadius[plCount] = glm::vec4{playerState.fireActionWorldPos + glm::vec3{0.0f, 0.22f, 0.0f}, 4.5f + 4.5f * glow};
        ubo.pointLightColor[plCount] = glm::vec4{emberRgb * (glow * sparkFlick), 1.0f};
        ++plCount;
    }
    if ((!campfires.empty() || !placedTorches.empty()) && plCount < 8) {
        struct LitCandidate {
            bool isTorch = false;
            std::size_t idx = 0U;
            f32 distSq = 0.0f;
        };
        std::vector<LitCandidate> litCands;
        litCands.reserve(campfires.size() + placedTorches.size());
        for (std::size_t i = 0U; i < campfires.size(); ++i) {
            if (!campfires[i].lit) continue;
            const glm::vec3 d = campfires[i].worldPos - camTransform.position;
            const f32 distSq = glm::dot(d, d);
            if (distSq <= 160.0f * 160.0f) {
                litCands.push_back(LitCandidate{false, i, distSq});
            }
        }
        for (std::size_t i = 0U; i < placedTorches.size(); ++i) {
            if (!placedTorches[i].lit) continue;
            const glm::vec3 d = placedTorches[i].worldPos - camTransform.position;
            const f32 distSq = glm::dot(d, d);
            if (distSq <= 120.0f * 120.0f) {
                litCands.push_back(LitCandidate{true, i, distSq});
            }
        }
        const std::size_t availSlots = static_cast<std::size_t>(std::max(0, 8 - plCount));
        if (litCands.size() > availSlots) {
            std::partial_sort(
                litCands.begin(),
                litCands.begin() + static_cast<std::ptrdiff_t>(availSlots),
                litCands.end(),
                [](const LitCandidate& a, const LitCandidate& b) noexcept {
                    return a.distSq < b.distSq;
                });
            litCands.resize(availSlots);
        }
        for (const LitCandidate& cand : litCands) {
            if (plCount >= 8) break;
            if (!cand.isTorch) {
                const CampfireRenderInstance& cf = campfires[cand.idx];
                const f32 phase = cf.worldPos.x * 1.73f + cf.worldPos.z * 2.41f;
                const f32 flicker =
                    0.88f +
                    0.07f * std::sin(timeSec * 8.3f + phase) +
                    0.04f * std::sin(timeSec * 15.7f + phase * 1.7f) +
                    0.03f * std::cos(timeSec * 23.1f + phase * 0.6f);
                const f32 stageBoost = (cf.burnStage == 0U) ? 1.0f : 0.78f;
                const glm::vec3 lightPos = cf.worldPos + glm::vec3{
                    0.025f * std::sin(timeSec * 11.2f + phase),
                    0.62f + 0.03f * std::sin(timeSec * 14.5f + phase),
                    0.025f * std::cos(timeSec * 9.8f + phase),
                };
                ubo.pointLightPosRadius[plCount] = glm::vec4{lightPos, 19.5f * (0.95f + 0.05f * flicker)};
                ubo.pointLightColor[plCount] = glm::vec4{glm::vec3{4.60f, 2.10f, 0.72f} * (flicker * stageBoost), 1.0f};
                ++plCount;
            } else {
                const PlacedTorchRenderInstance& pt = placedTorches[cand.idx];
                const f32 phase = pt.worldPos.x * 2.17f + pt.worldPos.z * 1.91f + pt.worldPos.y * 0.73f;
                const f32 flicker =
                    0.90f +
                    0.06f * std::sin(timeSec * 10.4f + phase) +
                    0.04f * std::cos(timeSec * 19.2f + phase * 1.4f);
                const glm::vec3 tipOffset = (pt.attachNormal.y > 0)
                    ? glm::vec3{0.0f, 0.68f, 0.0f}
                    : glm::vec3{
                          static_cast<f32>(pt.attachNormal.x) * 0.24f,
                          0.50f,
                          static_cast<f32>(pt.attachNormal.z) * 0.24f,
                      };
                ubo.pointLightPosRadius[plCount] = glm::vec4{pt.worldPos + tipOffset, 17.5f * (0.96f + 0.04f * flicker)};
                ubo.pointLightColor[plCount] = glm::vec4{glm::vec3{5.10f, 2.48f, 0.88f} * flicker, 1.0f};
                ++plCount;
            }
        }
    }
    for (const SkeletonRenderInstance& sk : skeletons) {
        if (sk.telegraphIntensity01 <= 0.05f || plCount >= 8) continue;
        const f32 tI = sk.telegraphIntensity01;
        const glm::vec3 glintCol = sk.telegraphIsHeavy
            ? (glm::vec3{4.20f, 0.85f, 0.30f} * tI)
            : (glm::vec3{3.90f, 3.30f, 1.25f} * tI);
        ubo.pointLightPosRadius[plCount] = glm::vec4{sk.worldPos + glm::vec3{0.0f, 1.65f, 0.0f}, 5.5f + 2.5f * tI};
        ubo.pointLightColor[plCount] = glm::vec4{glintCol, 1.0f};
        ++plCount;
    }
    if (playerState.combatFeedbackFlash > 0.08f && plCount < 8) {
        ubo.pointLightPosRadius[plCount] = glm::vec4{camTransform.position + camFwd * 1.15f, 6.5f};
        ubo.pointLightColor[plCount] = glm::vec4{playerState.combatFeedbackColor * (3.6f * playerState.combatFeedbackFlash), 1.0f};
        ++plCount;
    }
    ubo.intParams = glm::ivec4{loadedMaskOrigin.x, loadedMaskOrigin.z, plCount, static_cast<i32>(rippleCount)};

    std::memcpy(fb.ubo.mappedData(), &ubo, sizeof(ubo));
    vmaFlushAllocation(ctx_.allocator(), fb.ubo.allocation(), 0U, sizeof(ubo));

    // 3. Gather Visible Chunks (building Indirect Multi-Draw commands for Mega-Buffer + fallback list)
    struct VisibleChunk {
        const PooledMesh* mesh;
        u32 opaqueCount;
        u32 totalCount;
        glm::vec3 worldOrigin;
    };
    std::vector<VisibleChunk> overflowChunks;
    auto* originOut = static_cast<glm::vec4*>(fb.chunkOriginsSsbo.mappedData());
    auto* opaqueCmds = static_cast<VkDrawIndexedIndirectCommand*>(fb.indirectOpaqueCmds.mappedData());
    auto* leafCmds = static_cast<VkDrawIndexedIndirectCommand*>(fb.indirectLeafCmds.mappedData());
    auto* shadowCmds = static_cast<VkDrawIndexedIndirectCommand*>(fb.indirectShadowCmds.mappedData());
    u32 indirectOpaqueCount = 0U;
    u32 indirectLeafCount = 0U;
    u32 indirectShadowCount = 0U;
    u32 originSlot = 0U;
    u32 megaOpaqueTris = 0U;
    u32 megaLeafTris = 0U;
    {
        const f32 shadowRadSq = (kShadowHalf + 24.0f) * (kShadowHalf + 24.0f);
        auto viewChunks = registry.view<ChunkTag, ChunkGpuMesh>();
        for (const auto entity : viewChunks) {
            const auto& tag = viewChunks.get<ChunkTag>(entity);
            const auto& gpu = viewChunks.get<ChunkGpuMesh>(entity);
            if (gpu.empty()) continue;
            const glm::vec3 minB{
                static_cast<f32>(tag.coord.x * kChunkSize),
                static_cast<f32>(tag.coord.y * kChunkSize),
                static_cast<f32>(tag.coord.z * kChunkSize),
            };
            const glm::vec3 maxB = minB + glm::vec3{
                static_cast<f32>(kChunkSize),
                static_cast<f32>(kChunkSize) + 1.05f,
                static_cast<f32>(kChunkSize),
            };
            if (!frustum.intersectsAabb(minB, maxB)) {
                ++stats.chunksCulled;
                continue;
            }
            const PooledMesh* pm = lookupMesh(gpu.mesh.id());
            if (!pm) continue;

            if (pm->inChunkMegaBuffer && originSlot < kMaxIndirectChunks) {
                const u32 mySlot = originSlot++;
                originOut[mySlot] = glm::vec4{minB, 0.0f};
                const i32 vOff = static_cast<i32>(pm->megaVerts.offset);
                const u32 iOff = static_cast<u32>(pm->megaIndices.offset);

                if (gpu.opaqueIndexCount > 0U) {
                    opaqueCmds[indirectOpaqueCount++] = VkDrawIndexedIndirectCommand{
                        gpu.opaqueIndexCount, 1U, iOff, vOff, mySlot,
                    };
                    ++stats.chunksDrawn;
                    megaOpaqueTris += gpu.opaqueIndexCount / 3U;
                }
                if (gpu.indexCount > gpu.opaqueIndexCount) {
                    const u32 leafIdxCount = gpu.indexCount - gpu.opaqueIndexCount;
                    leafCmds[indirectLeafCount++] = VkDrawIndexedIndirectCommand{
                        leafIdxCount, 1U, iOff + gpu.opaqueIndexCount, vOff, mySlot,
                    };
                    megaLeafTris += leafIdxCount / 3U;
                }
                const glm::vec3 d = minB - camTransform.position;
                if ((d.x * d.x + d.z * d.z) <= shadowRadSq) {
                    shadowCmds[indirectShadowCount++] = VkDrawIndexedIndirectCommand{
                        gpu.indexCount, 1U, iOff, vOff, mySlot,
                    };
                }
            } else {
                overflowChunks.push_back(VisibleChunk{pm, gpu.opaqueIndexCount, gpu.indexCount, minB});
            }
        }
    }

    auto* countsOut = static_cast<u32*>(fb.indirectCounts.mappedData());
    countsOut[0] = indirectOpaqueCount;
    countsOut[1] = indirectLeafCount;
    countsOut[2] = indirectShadowCount;
    countsOut[3] = 0U;
    if (originSlot > 0U) {
        vmaFlushAllocation(ctx_.allocator(), fb.chunkOriginsSsbo.allocation(), 0U, static_cast<VkDeviceSize>(originSlot) * sizeof(glm::vec4));
    }
    if (indirectOpaqueCount > 0U) {
        vmaFlushAllocation(ctx_.allocator(), fb.indirectOpaqueCmds.allocation(), 0U, static_cast<VkDeviceSize>(indirectOpaqueCount) * sizeof(VkDrawIndexedIndirectCommand));
    }
    if (indirectLeafCount > 0U) {
        vmaFlushAllocation(ctx_.allocator(), fb.indirectLeafCmds.allocation(), 0U, static_cast<VkDeviceSize>(indirectLeafCount) * sizeof(VkDrawIndexedIndirectCommand));
    }
    if (indirectShadowCount > 0U) {
        vmaFlushAllocation(ctx_.allocator(), fb.indirectShadowCmds.allocation(), 0U, static_cast<VkDeviceSize>(indirectShadowCount) * sizeof(VkDrawIndexedIndirectCommand));
    }
    vmaFlushAllocation(ctx_.allocator(), fb.indirectCounts.allocation(), 0U, 4U * sizeof(u32));

    branchStaging_.clear();
    shadowBranchStaging_.clear();
    foliageStaging_.clear();
    {
        auto viewTrees = registry.view<TreeEntity>();
        for (const auto entity : viewTrees) {
            const auto& tree = viewTrees.get<TreeEntity>(entity);
            if (!frustum.intersectsAabb(tree.boundsMin, tree.boundsMax)) continue;
            ++stats.treesDrawn;
            branchStaging_.insert(branchStaging_.end(), tree.branches.begin(), tree.branches.end());
            shadowBranchStaging_.insert(shadowBranchStaging_.end(), tree.shadowBranches.begin(), tree.shadowBranches.end());
            foliageStaging_.insert(foliageStaging_.end(), tree.foliage.begin(), tree.foliage.end());
        }

        // Distant LOD Tree Impostors (seamless forest skyline out to horizon!)
        if (graphicsSettings_.lodEnabled && graphicsSettings_.lodTreeQuality != LodTreeQuality::Off) {
            const f32 nearCut = static_cast<f32>(graphicsSettings_.renderDistanceChunks) * static_cast<f32>(kChunkSize) * 0.85f;
            const f32 maxLodTreeDist = std::min(graphicsSettings_.lodDistanceKm * 1000.0f, 3400.0f);
            const f32 maxLodTreeDistSq = maxLodTreeDist * maxLodTreeDist;
            auto viewLodTrees = registry.view<LodTileTag>();
            for (const auto entity : viewLodTrees) {
                const auto& ltag = viewLodTrees.get<LodTileTag>(entity);
                if (ltag.trees.empty() || !frustum.intersectsAabb(ltag.boundsMin, ltag.boundsMax)) continue;
                for (const LodTreeImpostor& imp : ltag.trees) {
                    const glm::vec3 d = imp.basePos - camTransform.position;
                    const f32 dSq = glm::dot(d, d);
                    if (dSq > maxLodTreeDistSq || (d.x * d.x + d.z * d.z) < nearCut * nearCut) continue;
                    const f32 trunkRad = std::max(0.24f, imp.crownRadius * 0.14f);
                    const glm::vec3 trunkTop = imp.basePos + glm::vec3{0.0f, imp.height * 0.62f, 0.0f};
                    branchStaging_.push_back(BranchInstanceData{
                        glm::vec4{imp.basePos, trunkRad},
                        glm::vec4{trunkTop, trunkRad * 0.45f},
                        glm::vec4{0.31f, 0.23f, 0.16f, 0.0f},
                    });
                    const glm::vec3 crownCenter = imp.basePos + glm::vec3{0.0f, imp.height * 0.72f, 0.0f};
                    const f32 speciesId = static_cast<f32>(static_cast<u8>(imp.species));
                    foliageStaging_.push_back(FoliageInstanceData{
                        glm::vec4{crownCenter, imp.crownRadius * 1.15f},
                        glm::vec4{crownCenter, imp.yawRad},
                        glm::vec4{imp.foliageColor, 0.96f},
                        glm::vec4{0.0f, imp.foliageLayer, 0.0f, speciesId},
                    });
                    ++stats.treesDrawn;
                }
            }
        }
    }

    grassStaging_.clear();
    lilyStaging_.clear();
    {
        const f32 grassDistSq = grassEnd * grassEnd;
        auto viewGrass = registry.view<ColumnGrassData>();
        for (const auto entity : viewGrass) {
            const auto& g = viewGrass.get<ColumnGrassData>(entity);
            const glm::vec3 center = (g.boundsMin + g.boundsMax) * 0.5f;
            const glm::vec3 d = center - camTransform.position;
            if ((d.x * d.x + d.z * d.z) > grassDistSq) continue;
            if (!frustum.intersectsAabb(g.boundsMin, g.boundsMax)) continue;
            grassStaging_.insert(grassStaging_.end(), g.instances.begin(), g.instances.end());
            lilyStaging_.insert(lilyStaging_.end(), g.lilyPads.begin(), g.lilyPads.end());
        }
    }

    // Upload per-frame instanced staging buffers
    if (!branchStaging_.empty()) {
        uploadDynamicData(fb.branchInst, branchStaging_.data(), branchStaging_.size() * sizeof(BranchInstanceData), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    }
    if (!foliageStaging_.empty()) {
        uploadDynamicData(fb.foliageInst, foliageStaging_.data(), foliageStaging_.size() * sizeof(FoliageInstanceData), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    }
    if (!grassStaging_.empty()) {
        uploadDynamicData(fb.grassInst, grassStaging_.data(), grassStaging_.size() * sizeof(GrassInstanceData), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    }
    if (!lilyStaging_.empty()) {
        uploadDynamicData(fb.lilyInst, lilyStaging_.data(), lilyStaging_.size() * sizeof(GrassInstanceData), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    }

    // -------------------------------------------------------------------------
    // PASS 0: Sun Shadow Map Pass (Depth-Only Dynamic Rendering)
    // -------------------------------------------------------------------------
    if (shadowEnabled_) {
        transitionDepthAttachment(
            cmd,
            shadowImage_.get(),
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);

        auto depthAtt = vkStruct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
        depthAtt.imageView = shadowImage_.view();
        depthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depthAtt.clearValue.depthStencil.depth = 1.0f;

        auto shadowRi = vkStruct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
        shadowRi.renderArea = VkRect2D{{0, 0}, {shadowResolution_, shadowResolution_}};
        shadowRi.layerCount = 1U;
        shadowRi.pDepthAttachment = &depthAtt;

        vkCmdBeginRendering(cmd, &shadowRi);
        setFlippedViewport(cmd, shadowResolution_, shadowResolution_);
        vkCmdSetDepthBias(cmd, 2.0f, 0.0f, 4.0f);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 0U, 1U, &frameSets_[slot], 0U, nullptr);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matWorldSet_, 0U, nullptr);

        // Chunks -> shadow map (1 single vkCmdDrawIndexedIndirectCount call for the entire Mega-Buffer!)
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeShadowBlock_.get());
        if (indirectShadowCount > 0U) {
            DrawPushConstants pc{};
            pc.param0 = glm::vec4{1.0f, 0.0f, 0.0f, 1.0f}; // w=1 -> indirect Mega-Buffer SSBO origin
            pushConstants(cmd, pc);
            const VkBuffer megaVb = chunkMegaVbo_.get();
            const VkDeviceSize off = 0U;
            vkCmdBindVertexBuffers(cmd, 0U, 1U, &megaVb, &off);
            vkCmdBindIndexBuffer(cmd, chunkMegaIbo_.get(), 0U, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexedIndirectCount(
                cmd,
                fb.indirectShadowCmds.get(),
                0U,
                fb.indirectCounts.get(),
                2U * sizeof(u32),
                indirectShadowCount,
                sizeof(VkDrawIndexedIndirectCommand));
        }
        for (const auto& vc : overflowChunks) {
            const glm::vec3 d = vc.worldOrigin - camTransform.position;
            if ((d.x * d.x + d.z * d.z) > (kShadowHalf + 24.0f) * (kShadowHalf + 24.0f)) continue;
            DrawPushConstants pc{};
            pc.model = glm::translate(glm::mat4{1.0f}, vc.worldOrigin);
            pc.param0 = glm::vec4{1.0f, 0.0f, 0.0f, 0.0f};
            pushConstants(cmd, pc);
            const VkBuffer vbuf = vc.mesh->vbo.get();
            const VkDeviceSize off = 0U;
            vkCmdBindVertexBuffers(cmd, 0U, 1U, &vbuf, &off);
            vkCmdBindIndexBuffer(cmd, vc.mesh->ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, vc.totalCount, 1U, 0U, 0, 0U);
        }

        // Tree foliage -> shadow map
        if (!foliageStaging_.empty()) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeShadowTree_.get());
            DrawPushConstants pc{};
            pc.param0 = glm::vec4{1.0f, 0.0f, 0.0f, 0.0f}; // u_IsFoliage = 1
            pushConstants(cmd, pc);
            const VkBuffer bufs[2] = {foliageUnitMesh_.vbo.get(), fb.foliageInst.buf.get()};
            const VkDeviceSize offs[2] = {0U, 0U};
            vkCmdBindVertexBuffers(cmd, 0U, 2U, bufs, offs);
            vkCmdBindIndexBuffer(cmd, foliageUnitMesh_.ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, foliageUnitMesh_.indexCount, static_cast<u32>(foliageStaging_.size()), 0U, 0, 0U);
        }

        // Grass -> shadow map
        if (!grassStaging_.empty()) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeShadowGrass_.get());
            const VkBuffer bufs[2] = {grassUnitMesh_.vbo.get(), fb.grassInst.buf.get()};
            const VkDeviceSize offs[2] = {0U, 0U};
            vkCmdBindVertexBuffers(cmd, 0U, 2U, bufs, offs);
            vkCmdBindIndexBuffer(cmd, grassUnitMesh_.ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, grassUnitMesh_.indexCount, static_cast<u32>(grassStaging_.size()), 0U, 0, 0U);
        }

        vkCmdEndRendering(cmd);

        transitionDepthAttachment(
            cmd,
            shadowImage_.get(),
            VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    }

    // -------------------------------------------------------------------------
    // PASS 0.5: Offscreen 25%-Resolution Night Aurora Pass (disabled for now)
    // -------------------------------------------------------------------------
    constexpr bool kEnableAuroraPass = false;
    if (kEnableAuroraPass && sky.nightVisibility > 0.01f && auroraInitialized_) {
        VkContext::transitionImageLayout(
            cmd,
            auroraImage_.get(),
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

        auto colAtt = vkStruct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
        colAtt.imageView = auroraImage_.view();
        colAtt.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

        auto auroraRi = vkStruct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
        auroraRi.renderArea = VkRect2D{{0, 0}, {auroraWidth_, auroraHeight_}};
        auroraRi.layerCount = 1U;
        auroraRi.colorAttachmentCount = 1U;
        auroraRi.pColorAttachments = &colAtt;

        vkCmdBeginRendering(cmd, &auroraRi);
        setFlippedViewport(cmd, auroraWidth_, auroraHeight_);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeAurora_.get());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 0U, 1U, &frameSets_[slot], 0U, nullptr);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matWorldSet_, 0U, nullptr);
        vkCmdDraw(cmd, 3U, 1U, 0U, 0U);
        vkCmdEndRendering(cmd);

        VkContext::transitionImageLayout(
            cmd,
            auroraImage_.get(),
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }

    // -------------------------------------------------------------------------
    // MAIN WORLD + ATMOSPHERE + WATER + UI RENDER PASS (Dynamic Rendering)
    // -------------------------------------------------------------------------
    auto colorAtt = vkStruct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    colorAtt.imageView = activeFrame_.colorView;
    colorAtt.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    colorAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAtt.clearValue.color.float32[0] = sky.colorStops[1].r;
    colorAtt.clearValue.color.float32[1] = sky.colorStops[1].g;
    colorAtt.clearValue.color.float32[2] = sky.colorStops[1].b;
    colorAtt.clearValue.color.float32[3] = 1.0f;

    auto depthAtt = vkStruct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    depthAtt.imageView = activeFrame_.depthView;
    depthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depthAtt.clearValue.depthStencil.depth = 1.0f;

    auto mainRi = vkStruct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
    mainRi.renderArea = VkRect2D{{0, 0}, activeFrame_.extent};
    mainRi.layerCount = 1U;
    mainRi.colorAttachmentCount = 1U;
    mainRi.pColorAttachments = &colorAtt;
    mainRi.pDepthAttachment = &depthAtt;

    vkCmdBeginRendering(cmd, &mainRi);
    setFlippedViewport(cmd, fbW, fbH);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 0U, 1U, &frameSets_[slot], 0U, nullptr);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matWorldSet_, 0U, nullptr);

    // --- Pass 1A: Opaque Voxel Chunks (Early-Z, 1 single vkCmdDrawIndexedIndirectCount!) ---
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeBlockOpaque_.get());
    if (indirectOpaqueCount > 0U) {
        DrawPushConstants pc{};
        pc.param0 = glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}; // w=1 -> indirect Mega-Buffer SSBO origin
        pushConstants(cmd, pc);
        const VkBuffer megaVb = chunkMegaVbo_.get();
        const VkDeviceSize off = 0U;
        vkCmdBindVertexBuffers(cmd, 0U, 1U, &megaVb, &off);
        vkCmdBindIndexBuffer(cmd, chunkMegaIbo_.get(), 0U, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexedIndirectCount(
            cmd,
            fb.indirectOpaqueCmds.get(),
            0U,
            fb.indirectCounts.get(),
            0U,
            indirectOpaqueCount,
            sizeof(VkDrawIndexedIndirectCommand));
        stats.trianglesDrawn += megaOpaqueTris;
    }
    for (const auto& vc : overflowChunks) {
        if (vc.opaqueCount == 0U) continue;
        DrawPushConstants pc{};
        pc.model = glm::translate(glm::mat4{1.0f}, vc.worldOrigin);
        pushConstants(cmd, pc);
        const VkBuffer vbuf = vc.mesh->vbo.get();
        const VkDeviceSize off = 0U;
        vkCmdBindVertexBuffers(cmd, 0U, 1U, &vbuf, &off);
        vkCmdBindIndexBuffer(cmd, vc.mesh->ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, vc.opaqueCount, 1U, 0U, 0, 0U);
        ++stats.chunksDrawn;
        stats.trianglesDrawn += vc.opaqueCount / 3U;
    }

    // --- Pass 1B: Cutout Block Leaves (1 single vkCmdDrawIndexedIndirectCount!) ---
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeBlockLeaf_.get());
    if (indirectLeafCount > 0U) {
        DrawPushConstants pc{};
        pc.param0 = glm::vec4{0.0f, 0.0f, 0.0f, 1.0f};
        pushConstants(cmd, pc);
        const VkBuffer megaVb = chunkMegaVbo_.get();
        const VkDeviceSize off = 0U;
        vkCmdBindVertexBuffers(cmd, 0U, 1U, &megaVb, &off);
        vkCmdBindIndexBuffer(cmd, chunkMegaIbo_.get(), 0U, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexedIndirectCount(
            cmd,
            fb.indirectLeafCmds.get(),
            0U,
            fb.indirectCounts.get(),
            1U * sizeof(u32),
            indirectLeafCount,
            sizeof(VkDrawIndexedIndirectCommand));
        stats.trianglesDrawn += megaLeafTris;
    }
    for (const auto& vc : overflowChunks) {
        if (vc.totalCount <= vc.opaqueCount) continue;
        const u32 leafIndices = vc.totalCount - vc.opaqueCount;
        DrawPushConstants pc{};
        pc.model = glm::translate(glm::mat4{1.0f}, vc.worldOrigin);
        pushConstants(cmd, pc);
        const VkBuffer vbuf = vc.mesh->vbo.get();
        const VkDeviceSize off = 0U;
        vkCmdBindVertexBuffers(cmd, 0U, 1U, &vbuf, &off);
        vkCmdBindIndexBuffer(cmd, vc.mesh->ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, leafIndices, 1U, vc.opaqueCount, 0, 0U);
        stats.trianglesDrawn += leafIndices / 3U;
    }

    // --- Pass 1.5: 16x16 Paintbrush Pixel Overlays ---
    if (paintOverlayMesh_.indexCount > 0U && paintOverlayMesh_.vbo && paintOverlayMesh_.ibo) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipePaintOverlay_.get());
        vkCmdSetDepthBias(cmd, -2.5f, 0.0f, -6.0f);
        const VkBuffer vbuf = paintOverlayMesh_.vbo.get();
        const VkDeviceSize off = 0U;
        vkCmdBindVertexBuffers(cmd, 0U, 1U, &vbuf, &off);
        vkCmdBindIndexBuffer(cmd, paintOverlayMesh_.ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, paintOverlayMesh_.indexCount, 1U, 0U, 0, 0U);
        stats.trianglesDrawn += paintOverlayMesh_.indexCount / 3U;
    }

    // --- Pass 2: Distant LOD Terrain Tiles ---
    {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLod_.get());
        auto viewLod = registry.view<LodTileTag, LodGpuMesh>();
        for (const auto entity : viewLod) {
            const auto& tag = viewLod.get<LodTileTag>(entity);
            const auto& gpu = viewLod.get<LodGpuMesh>(entity);
            if (gpu.empty()) continue;
            if (!frustum.intersectsAabb(tag.boundsMin, tag.boundsMax)) continue;
            if (const PooledMesh* pm = lookupMesh(gpu.mesh.id())) {
                const VkBuffer vbuf = pm->vbo.get();
                const VkDeviceSize off = 0U;
                vkCmdBindVertexBuffers(cmd, 0U, 1U, &vbuf, &off);
                vkCmdBindIndexBuffer(cmd, pm->ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
                vkCmdDrawIndexed(cmd, gpu.indexCount, 1U, 0U, 0, 0U);
                ++stats.lodTilesDrawn;
                stats.trianglesDrawn += gpu.indexCount / 3U;
            }
        }
    }

    // --- Pass 3: Instanced Procedural 3D Trees (Branches + Foliage) ---
    if (!branchStaging_.empty()) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeTreeBranch_.get());
        DrawPushConstants pc{};
        pc.param0 = glm::vec4{0.0f, 0.0f, 0.0f, 0.0f}; // u_IsFoliage = 0
        pushConstants(cmd, pc);
        const VkBuffer bufs[2] = {branchUnitMesh_.vbo.get(), fb.branchInst.buf.get()};
        const VkDeviceSize offs[2] = {0U, 0U};
        vkCmdBindVertexBuffers(cmd, 0U, 2U, bufs, offs);
        vkCmdBindIndexBuffer(cmd, branchUnitMesh_.ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, branchUnitMesh_.indexCount, static_cast<u32>(branchStaging_.size()), 0U, 0, 0U);
        stats.trianglesDrawn += (branchUnitMesh_.indexCount / 3U) * static_cast<u32>(branchStaging_.size());
    }
    if (!foliageStaging_.empty()) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeTreeFoliage_.get());
        DrawPushConstants pc{};
        pc.param0 = glm::vec4{1.0f, 0.0f, 0.0f, 0.0f}; // u_IsFoliage = 1
        pushConstants(cmd, pc);
        const VkBuffer bufs[2] = {foliageUnitMesh_.vbo.get(), fb.foliageInst.buf.get()};
        const VkDeviceSize offs[2] = {0U, 0U};
        vkCmdBindVertexBuffers(cmd, 0U, 2U, bufs, offs);
        vkCmdBindIndexBuffer(cmd, foliageUnitMesh_.ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, foliageUnitMesh_.indexCount, static_cast<u32>(foliageStaging_.size()), 0U, 0, 0U);
        stats.trianglesDrawn += (foliageUnitMesh_.indexCount / 3U) * static_cast<u32>(foliageStaging_.size());
    }

    // --- Pass 3.5: Instanced Grass / Corals / Aquatic Plants & Lily Pads ---
    if (!grassStaging_.empty()) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeGrass_.get());
        const VkBuffer bufs[2] = {grassUnitMesh_.vbo.get(), fb.grassInst.buf.get()};
        const VkDeviceSize offs[2] = {0U, 0U};
        vkCmdBindVertexBuffers(cmd, 0U, 2U, bufs, offs);
        vkCmdBindIndexBuffer(cmd, grassUnitMesh_.ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, grassUnitMesh_.indexCount, static_cast<u32>(grassStaging_.size()), 0U, 0, 0U);
        stats.trianglesDrawn += (grassUnitMesh_.indexCount / 3U) * static_cast<u32>(grassStaging_.size());
    }
    if (!lilyStaging_.empty()) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLily_.get());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matLilySet_, 0U, nullptr);
        const VkBuffer bufs[2] = {lilyUnitMesh_.vbo.get(), fb.lilyInst.buf.get()};
        const VkDeviceSize offs[2] = {0U, 0U};
        vkCmdBindVertexBuffers(cmd, 0U, 2U, bufs, offs);
        vkCmdBindIndexBuffer(cmd, lilyUnitMesh_.ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, lilyUnitMesh_.indexCount, static_cast<u32>(lilyStaging_.size()), 0U, 0, 0U);
        stats.trianglesDrawn += (lilyUnitMesh_.indexCount / 3U) * static_cast<u32>(lilyStaging_.size());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matWorldSet_, 0U, nullptr);
    }

    // --- Pass 3.7: Instanced 24-Species Fish & 12-Species Birds ---
    if (fishBuckets) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeFish_.get());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matFishSet_, 0U, nullptr);
        for (std::size_t ai = 0U; ai < kFishArchetypeCount; ++ai) {
            const auto& bucket = (*fishBuckets)[ai];
            const auto& mesh = fishArchetypeMeshes_[ai];
            if (bucket.empty() || mesh.indexCount == 0U) continue;
            uploadDynamicData(fb.fishInst[ai], bucket.data(), bucket.size() * sizeof(FishRenderInstance), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
            const VkBuffer bufs[2] = {mesh.vbo.get(), fb.fishInst[ai].buf.get()};
            const VkDeviceSize offs[2] = {0U, 0U};
            vkCmdBindVertexBuffers(cmd, 0U, 2U, bufs, offs);
            vkCmdBindIndexBuffer(cmd, mesh.ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, mesh.indexCount, static_cast<u32>(bucket.size()), 0U, 0, 0U);
            stats.trianglesDrawn += (mesh.indexCount / 3U) * static_cast<u32>(bucket.size());
        }
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matWorldSet_, 0U, nullptr);
    }
    if (birdBuckets) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeBird_.get());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matBirdSet_, 0U, nullptr);
        for (std::size_t ai = 0U; ai < kBirdArchetypeCount; ++ai) {
            const auto& bucket = (*birdBuckets)[ai];
            const auto& mesh = birdArchetypeMeshes_[ai];
            if (bucket.empty() || mesh.indexCount == 0U) continue;
            uploadDynamicData(fb.birdInst[ai], bucket.data(), bucket.size() * sizeof(BirdRenderInstance), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
            const VkBuffer bufs[2] = {mesh.vbo.get(), fb.birdInst[ai].buf.get()};
            const VkDeviceSize offs[2] = {0U, 0U};
            vkCmdBindVertexBuffers(cmd, 0U, 2U, bufs, offs);
            vkCmdBindIndexBuffer(cmd, mesh.ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, mesh.indexCount, static_cast<u32>(bucket.size()), 0U, 0, 0U);
            stats.trianglesDrawn += (mesh.indexCount / 3U) * static_cast<u32>(bucket.size());
        }
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matWorldSet_, 0U, nullptr);
    }

    // --- Pass 3.8: Instanced Ground Props, 3D Reef Corals & Articulated Entities/Player/Tools/Skeletons ---
    renderGroundAndReefProps(cmd, slot, registry, camTransform.position, viewProj, stats);
    renderEntitiesAndProps(
        cmd,
        slot,
        timeSec,
        camTransform.position,
        campfires,
        logProps,
        playerState,
        fractureShards,
        ghostBlueprints,
        crackOverlayVerts,
        skeletons,
        skeletonDebris,
        placedTorches,
        placedGroundItems,
        stats);

    // --- Pass 4: Procedural Skybox (Depth LEQUAL at z = 1.0) ---
    {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeSky_.get());
        vkCmdDraw(cmd, 3U, 1U, 0U, 0U);
    }

    // --- Pass 5: Flowing Rivers, Waterfalls & Ocean Waves (AlphaBlend, Depth ReadOnly) ---
    {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeWater_.get());
        auto viewWater = registry.view<WaterColumnTag, WaterGpuMesh>();
        for (const auto entity : viewWater) {
            const auto& tag = viewWater.get<WaterColumnTag>(entity);
            const auto& gpu = viewWater.get<WaterGpuMesh>(entity);
            if (gpu.empty()) continue;
            if (!frustum.intersectsAabb(tag.boundsMin, tag.boundsMax)) continue;
            if (const PooledMesh* pm = lookupMesh(gpu.mesh.id())) {
                const VkBuffer vbuf = pm->vbo.get();
                const VkDeviceSize off = 0U;
                vkCmdBindVertexBuffers(cmd, 0U, 1U, &vbuf, &off);
                vkCmdBindIndexBuffer(cmd, pm->ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
                vkCmdDrawIndexed(cmd, gpu.indexCount, 1U, 0U, 0, 0U);
                stats.trianglesDrawn += gpu.indexCount / 3U;
            }
        }
        if (dynamicWaterMesh_.indexCount > 0U && dynamicWaterMesh_.vbo && dynamicWaterMesh_.ibo) {
            const VkBuffer vbuf = dynamicWaterMesh_.vbo.get();
            const VkDeviceSize off = 0U;
            vkCmdBindVertexBuffers(cmd, 0U, 1U, &vbuf, &off);
            vkCmdBindIndexBuffer(cmd, dynamicWaterMesh_.ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, dynamicWaterMesh_.indexCount, 1U, 0U, 0, 0U);
            stats.trianglesDrawn += dynamicWaterMesh_.indexCount / 3U;
        }
    }

    // --- Pass 6: Targeted Block Outline, Thermal/Leaf Particles & Debug Lines ---
    if (targetedBlock.has_value()) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeOutline_.get());
        DrawPushConstants pc{};
        const glm::vec3 bMin = glm::vec3{targetedBlock->blockPos} - glm::vec3{0.004f};
        const glm::vec3 bMax = glm::vec3{targetedBlock->blockPos} + glm::vec3{1.004f};
        pc.param0 = glm::vec4{bMin, 0.0f};
        pc.param1 = glm::vec4{bMax, 0.0f};
        pc.param2 = glm::vec4{1.0f, 1.0f, 1.0f, 0.85f};
        pushConstants(cmd, pc);
        const VkBuffer vbuf = outlineCubeMesh_.vbo.get();
        const VkDeviceSize off = 0U;
        vkCmdBindVertexBuffers(cmd, 0U, 1U, &vbuf, &off);
        vkCmdBindIndexBuffer(cmd, outlineCubeMesh_.ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, outlineCubeMesh_.indexCount, 1U, 0U, 0, 0U);
    }

    if (!thermalCubes.empty()) {
        uploadDynamicData(fb.thermalInst, thermalCubes.data(), thermalCubes.size() * sizeof(ThermalCubeInstance), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeThermalCube_.get());
        const VkBuffer bufs[2] = {unitCubeMesh_.vbo.get(), fb.thermalInst.buf.get()};
        const VkDeviceSize offs[2] = {0U, 0U};
        vkCmdBindVertexBuffers(cmd, 0U, 2U, bufs, offs);
        vkCmdBindIndexBuffer(cmd, unitCubeMesh_.ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, unitCubeMesh_.indexCount, static_cast<u32>(thermalCubes.size()), 0U, 0, 0U);
    }

    if (!debugLines.empty()) {
        uploadDynamicData(fb.debugLineVerts, debugLines.data(), debugLines.size() * sizeof(DebugLineVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeDebugLine_.get());
        const VkBuffer vbuf = fb.debugLineVerts.buf.get();
        const VkDeviceSize off = 0U;
        vkCmdBindVertexBuffers(cmd, 0U, 1U, &vbuf, &off);
        vkCmdDraw(cmd, static_cast<u32>(debugLines.size()), 1U, 0U, 0U);
    }

    // --- Pass 7: Unified 2-Layer Monochrome Glass HUD, Menus, Crisp TTF Text & 3D Tool Icons ---
    buildHudUi(
        static_cast<int>(fbW),
        static_cast<int>(fbH),
        camTransform.position,
        camFwd,
        viewProj,
        perfStats,
        sky,
        hudWaterSample,
        hudWind,
        hudThermo,
        hotbar,
        hudBiome,
        targetedBlock,
        targetedSoil,
        playerState,
        pauseOverlay,
        skeletons,
        floatingCombatTexts);
    recordUiFrame(cmd, slot, fbW, fbH, uiFrame_);

    vkCmdEndRendering(cmd);

    stats.gpuTimeMs = swapchain_.lastGpuFrameMs();
    return stats;
}

} // namespace voxel::vk
