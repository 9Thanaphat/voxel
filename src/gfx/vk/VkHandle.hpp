#pragma once

#include "core/Types.hpp"

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #ifndef VK_USE_PLATFORM_WIN32_KHR
        #define VK_USE_PLATFORM_WIN32_KHR
    #endif
#endif

#ifndef VK_NO_PROTOTYPES
    #define VK_NO_PROTOTYPES
#endif
#include <volk.h>
#include <vk_mem_alloc.h>

#include <stdexcept>
#include <string>
#include <utility>

namespace voxel::vk {

[[nodiscard]] inline const char* vkResultToString(VkResult result) noexcept {
    switch (result) {
        case VK_SUCCESS: return "VK_SUCCESS";
        case VK_NOT_READY: return "VK_NOT_READY";
        case VK_TIMEOUT: return "VK_TIMEOUT";
        case VK_EVENT_SET: return "VK_EVENT_SET";
        case VK_EVENT_RESET: return "VK_EVENT_RESET";
        case VK_INCOMPLETE: return "VK_INCOMPLETE";
        case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
        case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
        case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
        case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
        case VK_ERROR_MEMORY_MAP_FAILED: return "VK_ERROR_MEMORY_MAP_FAILED";
        case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
        case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
        case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
        case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
        case VK_ERROR_TOO_MANY_OBJECTS: return "VK_ERROR_TOO_MANY_OBJECTS";
        case VK_ERROR_FORMAT_NOT_SUPPORTED: return "VK_ERROR_FORMAT_NOT_SUPPORTED";
        case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
        case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
        case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
        default: return "VK_ERROR_UNKNOWN";
    }
}

inline void vkCheck(VkResult result, const char* context) {
    if (result != VK_SUCCESS) {
        throw std::runtime_error(
            std::string("Vulkan error in ") + context + ": " + vkResultToString(result));
    }
}

/// Zero-initializes any Vulkan C struct and sets `sType` without triggering
/// `-Wmissing-field-initializers` under `-Wextra`.
template <typename T>
[[nodiscard]] constexpr T vkStruct(VkStructureType sType) noexcept {
    T s{};
    s.sType = sType;
    return s;
}

/// Move-only RAII wrapper for top-level Vulkan handles (VkInstance, VkDevice, VmaAllocator).
template <typename HandleT, typename DestroyFn>
class UniqueTopHandle {
public:
    UniqueTopHandle() noexcept = default;
    explicit UniqueTopHandle(HandleT handle) noexcept : handle_(handle) {}

    ~UniqueTopHandle() noexcept { reset(); }

    UniqueTopHandle(const UniqueTopHandle&) = delete;
    UniqueTopHandle& operator=(const UniqueTopHandle&) = delete;

    UniqueTopHandle(UniqueTopHandle&& other) noexcept
        : handle_(std::exchange(other.handle_, VK_NULL_HANDLE)) {}

    UniqueTopHandle& operator=(UniqueTopHandle&& other) noexcept {
        if (this != &other) {
            reset();
            handle_ = std::exchange(other.handle_, VK_NULL_HANDLE);
        }
        return *this;
    }

    void reset(HandleT newHandle = VK_NULL_HANDLE) noexcept {
        if (handle_ != VK_NULL_HANDLE) {
            DestroyFn{}(handle_);
        }
        handle_ = newHandle;
    }

    [[nodiscard]] HandleT get() const noexcept { return handle_; }
    [[nodiscard]] explicit operator bool() const noexcept { return handle_ != VK_NULL_HANDLE; }

private:
    HandleT handle_ = VK_NULL_HANDLE;
};

/// Move-only RAII wrapper for Vulkan handles owned by a parent handle (VkInstance or VkDevice).
template <typename ParentT, typename HandleT, typename DestroyFn>
class UniqueChildHandle {
public:
    UniqueChildHandle() noexcept = default;
    UniqueChildHandle(ParentT parent, HandleT handle) noexcept
        : parent_(parent), handle_(handle) {}

    ~UniqueChildHandle() noexcept { reset(); }

    UniqueChildHandle(const UniqueChildHandle&) = delete;
    UniqueChildHandle& operator=(const UniqueChildHandle&) = delete;

    UniqueChildHandle(UniqueChildHandle&& other) noexcept
        : parent_(std::exchange(other.parent_, VK_NULL_HANDLE)),
          handle_(std::exchange(other.handle_, VK_NULL_HANDLE)) {}

    UniqueChildHandle& operator=(UniqueChildHandle&& other) noexcept {
        if (this != &other) {
            reset();
            parent_ = std::exchange(other.parent_, VK_NULL_HANDLE);
            handle_ = std::exchange(other.handle_, VK_NULL_HANDLE);
        }
        return *this;
    }

    void reset() noexcept {
        if (handle_ != VK_NULL_HANDLE && parent_ != VK_NULL_HANDLE) {
            DestroyFn{}(parent_, handle_);
        }
        parent_ = VK_NULL_HANDLE;
        handle_ = VK_NULL_HANDLE;
    }

    [[nodiscard]] HandleT get() const noexcept { return handle_; }
    [[nodiscard]] ParentT parent() const noexcept { return parent_; }
    [[nodiscard]] explicit operator bool() const noexcept { return handle_ != VK_NULL_HANDLE; }

private:
    ParentT parent_ = VK_NULL_HANDLE;
    HandleT handle_ = VK_NULL_HANDLE;
};

struct InstanceDeleter {
    void operator()(VkInstance inst) const noexcept { vkDestroyInstance(inst, nullptr); }
};
struct DeviceDeleter {
    void operator()(VkDevice dev) const noexcept { vkDestroyDevice(dev, nullptr); }
};
struct AllocatorDeleter {
    void operator()(VmaAllocator alloc) const noexcept { vmaDestroyAllocator(alloc); }
};

struct DebugMessengerDeleter {
    void operator()(VkInstance inst, VkDebugUtilsMessengerEXT messenger) const noexcept {
        if (vkDestroyDebugUtilsMessengerEXT != nullptr) {
            vkDestroyDebugUtilsMessengerEXT(inst, messenger, nullptr);
        }
    }
};
struct SurfaceDeleter {
    void operator()(VkInstance inst, VkSurfaceKHR surface) const noexcept {
        vkDestroySurfaceKHR(inst, surface, nullptr);
    }
};
struct SwapchainDeleter {
    void operator()(VkDevice dev, VkSwapchainKHR swapchain) const noexcept {
        vkDestroySwapchainKHR(dev, swapchain, nullptr);
    }
};
struct ImageViewDeleter {
    void operator()(VkDevice dev, VkImageView view) const noexcept {
        vkDestroyImageView(dev, view, nullptr);
    }
};
struct SamplerDeleter {
    void operator()(VkDevice dev, VkSampler sampler) const noexcept {
        vkDestroySampler(dev, sampler, nullptr);
    }
};
struct ShaderModuleDeleter {
    void operator()(VkDevice dev, VkShaderModule mod) const noexcept {
        vkDestroyShaderModule(dev, mod, nullptr);
    }
};
struct PipelineLayoutDeleter {
    void operator()(VkDevice dev, VkPipelineLayout layout) const noexcept {
        vkDestroyPipelineLayout(dev, layout, nullptr);
    }
};
struct PipelineDeleter {
    void operator()(VkDevice dev, VkPipeline pipeline) const noexcept {
        vkDestroyPipeline(dev, pipeline, nullptr);
    }
};
struct PipelineCacheDeleter {
    void operator()(VkDevice dev, VkPipelineCache cache) const noexcept {
        vkDestroyPipelineCache(dev, cache, nullptr);
    }
};
struct DescriptorSetLayoutDeleter {
    void operator()(VkDevice dev, VkDescriptorSetLayout layout) const noexcept {
        vkDestroyDescriptorSetLayout(dev, layout, nullptr);
    }
};
struct DescriptorPoolDeleter {
    void operator()(VkDevice dev, VkDescriptorPool pool) const noexcept {
        vkDestroyDescriptorPool(dev, pool, nullptr);
    }
};
struct CommandPoolDeleter {
    void operator()(VkDevice dev, VkCommandPool pool) const noexcept {
        vkDestroyCommandPool(dev, pool, nullptr);
    }
};
struct FenceDeleter {
    void operator()(VkDevice dev, VkFence fence) const noexcept {
        vkDestroyFence(dev, fence, nullptr);
    }
};
struct SemaphoreDeleter {
    void operator()(VkDevice dev, VkSemaphore sem) const noexcept {
        vkDestroySemaphore(dev, sem, nullptr);
    }
};
struct QueryPoolDeleter {
    void operator()(VkDevice dev, VkQueryPool pool) const noexcept {
        vkDestroyQueryPool(dev, pool, nullptr);
    }
};

using Instance = UniqueTopHandle<VkInstance, InstanceDeleter>;
using Device = UniqueTopHandle<VkDevice, DeviceDeleter>;
using Allocator = UniqueTopHandle<VmaAllocator, AllocatorDeleter>;

using DebugMessenger = UniqueChildHandle<VkInstance, VkDebugUtilsMessengerEXT, DebugMessengerDeleter>;
using Surface = UniqueChildHandle<VkInstance, VkSurfaceKHR, SurfaceDeleter>;
using Swapchain = UniqueChildHandle<VkDevice, VkSwapchainKHR, SwapchainDeleter>;
using ImageView = UniqueChildHandle<VkDevice, VkImageView, ImageViewDeleter>;
using Sampler = UniqueChildHandle<VkDevice, VkSampler, SamplerDeleter>;
using ShaderModule = UniqueChildHandle<VkDevice, VkShaderModule, ShaderModuleDeleter>;
using PipelineLayout = UniqueChildHandle<VkDevice, VkPipelineLayout, PipelineLayoutDeleter>;
using Pipeline = UniqueChildHandle<VkDevice, VkPipeline, PipelineDeleter>;
using PipelineCache = UniqueChildHandle<VkDevice, VkPipelineCache, PipelineCacheDeleter>;
using DescriptorSetLayout = UniqueChildHandle<VkDevice, VkDescriptorSetLayout, DescriptorSetLayoutDeleter>;
using DescriptorPool = UniqueChildHandle<VkDevice, VkDescriptorPool, DescriptorPoolDeleter>;
using CommandPool = UniqueChildHandle<VkDevice, VkCommandPool, CommandPoolDeleter>;
using Fence = UniqueChildHandle<VkDevice, VkFence, FenceDeleter>;
using Semaphore = UniqueChildHandle<VkDevice, VkSemaphore, SemaphoreDeleter>;
using QueryPool = UniqueChildHandle<VkDevice, VkQueryPool, QueryPoolDeleter>;

/// Move-only RAII owner for a VMA-allocated VkBuffer.
class Buffer {
public:
    Buffer() noexcept = default;
    Buffer(
        VmaAllocator allocator,
        VkBuffer buffer,
        VmaAllocation allocation,
        const VmaAllocationInfo& info,
        VkDeviceSize size) noexcept
        : allocator_(allocator),
          buffer_(buffer),
          allocation_(allocation),
          info_(info),
          size_(size) {}

    ~Buffer() noexcept { reset(); }

    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    Buffer(Buffer&& other) noexcept
        : allocator_(std::exchange(other.allocator_, VK_NULL_HANDLE)),
          buffer_(std::exchange(other.buffer_, VK_NULL_HANDLE)),
          allocation_(std::exchange(other.allocation_, VK_NULL_HANDLE)),
          info_(std::exchange(other.info_, VmaAllocationInfo{})),
          size_(std::exchange(other.size_, 0U)) {}

    Buffer& operator=(Buffer&& other) noexcept {
        if (this != &other) {
            reset();
            allocator_ = std::exchange(other.allocator_, VK_NULL_HANDLE);
            buffer_ = std::exchange(other.buffer_, VK_NULL_HANDLE);
            allocation_ = std::exchange(other.allocation_, VK_NULL_HANDLE);
            info_ = std::exchange(other.info_, VmaAllocationInfo{});
            size_ = std::exchange(other.size_, 0U);
        }
        return *this;
    }

    void reset() noexcept {
        if (buffer_ != VK_NULL_HANDLE && allocator_ != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, buffer_, allocation_);
        }
        allocator_ = VK_NULL_HANDLE;
        buffer_ = VK_NULL_HANDLE;
        allocation_ = VK_NULL_HANDLE;
        info_ = {};
        size_ = 0U;
    }

    [[nodiscard]] VkBuffer get() const noexcept { return buffer_; }
    [[nodiscard]] VmaAllocation allocation() const noexcept { return allocation_; }
    [[nodiscard]] void* mappedData() const noexcept { return info_.pMappedData; }
    [[nodiscard]] VkDeviceSize size() const noexcept { return size_; }
    [[nodiscard]] explicit operator bool() const noexcept { return buffer_ != VK_NULL_HANDLE; }

private:
    VmaAllocator allocator_ = VK_NULL_HANDLE;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VmaAllocation allocation_ = VK_NULL_HANDLE;
    VmaAllocationInfo info_{};
    VkDeviceSize size_ = 0U;
};

/// Move-only RAII owner for a VMA-allocated VkImage and optional primary VkImageView.
class Image {
public:
    Image() noexcept = default;
    Image(
        VmaAllocator allocator,
        VkDevice device,
        VkImage image,
        VmaAllocation allocation,
        ImageView view,
        VkExtent3D extent,
        VkFormat format,
        u32 mipLevels = 1U,
        u32 arrayLayers = 1U) noexcept
        : allocator_(allocator),
          device_(device),
          image_(image),
          allocation_(allocation),
          view_(std::move(view)),
          extent_(extent),
          format_(format),
          mipLevels_(mipLevels),
          arrayLayers_(arrayLayers) {}

    ~Image() noexcept { reset(); }

    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;

    Image(Image&& other) noexcept
        : allocator_(std::exchange(other.allocator_, VK_NULL_HANDLE)),
          device_(std::exchange(other.device_, VK_NULL_HANDLE)),
          image_(std::exchange(other.image_, VK_NULL_HANDLE)),
          allocation_(std::exchange(other.allocation_, VK_NULL_HANDLE)),
          view_(std::move(other.view_)),
          extent_(std::exchange(other.extent_, VkExtent3D{})),
          format_(std::exchange(other.format_, VK_FORMAT_UNDEFINED)),
          mipLevels_(std::exchange(other.mipLevels_, 0U)),
          arrayLayers_(std::exchange(other.arrayLayers_, 0U)) {}

    Image& operator=(Image&& other) noexcept {
        if (this != &other) {
            reset();
            allocator_ = std::exchange(other.allocator_, VK_NULL_HANDLE);
            device_ = std::exchange(other.device_, VK_NULL_HANDLE);
            image_ = std::exchange(other.image_, VK_NULL_HANDLE);
            allocation_ = std::exchange(other.allocation_, VK_NULL_HANDLE);
            view_ = std::move(other.view_);
            extent_ = std::exchange(other.extent_, VkExtent3D{});
            format_ = std::exchange(other.format_, VK_FORMAT_UNDEFINED);
            mipLevels_ = std::exchange(other.mipLevels_, 0U);
            arrayLayers_ = std::exchange(other.arrayLayers_, 0U);
        }
        return *this;
    }

    void reset() noexcept {
        // Destroy image view BEFORE underlying VkImage.
        view_.reset();
        if (image_ != VK_NULL_HANDLE && allocator_ != VK_NULL_HANDLE) {
            vmaDestroyImage(allocator_, image_, allocation_);
        }
        allocator_ = VK_NULL_HANDLE;
        device_ = VK_NULL_HANDLE;
        image_ = VK_NULL_HANDLE;
        allocation_ = VK_NULL_HANDLE;
        extent_ = {};
        format_ = VK_FORMAT_UNDEFINED;
        mipLevels_ = 0U;
        arrayLayers_ = 0U;
    }

    [[nodiscard]] VkImage get() const noexcept { return image_; }
    [[nodiscard]] VkImageView view() const noexcept { return view_.get(); }
    [[nodiscard]] VmaAllocation allocation() const noexcept { return allocation_; }
    [[nodiscard]] VkExtent3D extent() const noexcept { return extent_; }
    [[nodiscard]] VkFormat format() const noexcept { return format_; }
    [[nodiscard]] u32 mipLevels() const noexcept { return mipLevels_; }
    [[nodiscard]] u32 arrayLayers() const noexcept { return arrayLayers_; }
    [[nodiscard]] explicit operator bool() const noexcept { return image_ != VK_NULL_HANDLE; }

private:
    VmaAllocator allocator_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkImage image_ = VK_NULL_HANDLE;
    VmaAllocation allocation_ = VK_NULL_HANDLE;
    ImageView view_;
    VkExtent3D extent_{};
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    u32 mipLevels_ = 0U;
    u32 arrayLayers_ = 0U;
};

} // namespace voxel::vk
