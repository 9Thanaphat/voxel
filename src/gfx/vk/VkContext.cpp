#include "gfx/vk/VkContext.hpp"

#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>
#include <stdexcept>

namespace voxel::vk {

namespace {

constexpr const char* kValidationLayerName = "VK_LAYER_KHRONOS_validation";

[[nodiscard]] bool hasLayer(const std::vector<VkLayerProperties>& layers, const char* name) noexcept {
    for (const auto& layer : layers) {
        if (std::strcmp(layer.layerName, name) == 0) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool hasExtension(
    const std::vector<VkExtensionProperties>& exts,
    const char* name) noexcept {
    for (const auto& ext : exts) {
        if (std::strcmp(ext.extensionName, name) == 0) {
            return true;
        }
    }
    return false;
}

struct PhysicalDeviceCandidate {
    VkPhysicalDevice device = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties props{};
    u32 graphicsFamily = UINT32_MAX;
    u32 presentFamily = UINT32_MAX;
    u32 transferFamily = UINT32_MAX;
    bool hasDedicatedTransfer = false;
    bool supportsMultiDrawIndirect = false;
    f32 maxAnisotropy = 1.0f;
    i32 score = -1;
};

[[nodiscard]] PhysicalDeviceCandidate evaluatePhysicalDevice(
    VkPhysicalDevice physDev,
    VkSurfaceKHR surfaceOrNull,
    std::string* outRejectReason = nullptr) {
    PhysicalDeviceCandidate cand;
    cand.device = physDev;
    vkGetPhysicalDeviceProperties(physDev, &cand.props);

    if (cand.props.apiVersion < VK_API_VERSION_1_3) {
        if (outRejectReason) {
            *outRejectReason = std::string(cand.props.deviceName) +
                               " supports Vulkan " + formatVkApiVersion(cand.props.apiVersion) +
                               " (< 1.3 required)";
        }
        return cand;
    }

    // Check required device extension: VK_KHR_swapchain.
    u32 extCount = 0U;
    vkEnumerateDeviceExtensionProperties(physDev, nullptr, &extCount, nullptr);
    std::vector<VkExtensionProperties> devExts(extCount);
    if (extCount > 0U) {
        vkEnumerateDeviceExtensionProperties(physDev, nullptr, &extCount, devExts.data());
    }
    if (!hasExtension(devExts, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
        if (outRejectReason) {
            *outRejectReason = std::string(cand.props.deviceName) + " lacks VK_KHR_swapchain";
        }
        return cand;
    }

    // Check mandatory Vulkan 1.3 + 1.2 + 1.1 + 1.0 features.
    auto feat13 = vkStruct<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
    auto feat12 = vkStruct<VkPhysicalDeviceVulkan12Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
    auto feat11 = vkStruct<VkPhysicalDeviceVulkan11Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES);
    feat12.pNext = &feat13;
    feat11.pNext = &feat12;
    auto feat2 = vkStruct<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
    feat2.pNext = &feat11;
    vkGetPhysicalDeviceFeatures2(physDev, &feat2);

    if (!feat13.dynamicRendering || !feat13.synchronization2 || !feat13.shaderDemoteToHelperInvocation) {
        if (outRejectReason) {
            *outRejectReason = std::string(cand.props.deviceName) +
                               " lacks Vulkan 1.3 dynamicRendering / synchronization2 / shaderDemoteToHelperInvocation";
        }
        return cand;
    }
    if (!feat12.descriptorIndexing || !feat12.drawIndirectCount || !feat12.timelineSemaphore || !feat11.shaderDrawParameters) {
        if (outRejectReason) {
            *outRejectReason = std::string(cand.props.deviceName) +
                               " lacks Vulkan 1.1/1.2 shaderDrawParameters / descriptorIndexing / drawIndirectCount / timelineSemaphore";
        }
        return cand;
    }
    if (!feat2.features.samplerAnisotropy || !feat2.features.fillModeNonSolid) {
        if (outRejectReason) {
            *outRejectReason = std::string(cand.props.deviceName) +
                               " lacks samplerAnisotropy or fillModeNonSolid";
        }
        return cand;
    }

    // Queue family discovery.
    u32 qfCount = 0U;
    vkGetPhysicalDeviceQueueFamilyProperties(physDev, &qfCount, nullptr);
    std::vector<VkQueueFamilyProperties> qfProps(qfCount);
    if (qfCount > 0U) {
        vkGetPhysicalDeviceQueueFamilyProperties(physDev, &qfCount, qfProps.data());
    }

    for (u32 i = 0U; i < qfCount; ++i) {
        const auto flags = qfProps[i].queueFlags;
        const bool hasGraphics = (flags & VK_QUEUE_GRAPHICS_BIT) != 0U;
        const bool hasTransfer = (flags & VK_QUEUE_TRANSFER_BIT) != 0U;

        VkBool32 supportsPresent = VK_TRUE;
        if (surfaceOrNull != VK_NULL_HANDLE) {
            vkGetPhysicalDeviceSurfaceSupportKHR(physDev, i, surfaceOrNull, &supportsPresent);
        }

        if (hasGraphics && cand.graphicsFamily == UINT32_MAX) {
            cand.graphicsFamily = i;
        }
        if (supportsPresent == VK_TRUE && cand.presentFamily == UINT32_MAX) {
            cand.presentFamily = i;
        }
        // Prefer a combined graphics+present queue when available.
        if (hasGraphics && supportsPresent == VK_TRUE) {
            cand.graphicsFamily = i;
            cand.presentFamily = i;
        }
        // Dedicated transfer queue (transfer without graphics).
        if (hasTransfer && !hasGraphics && cand.transferFamily == UINT32_MAX) {
            cand.transferFamily = i;
            cand.hasDedicatedTransfer = true;
        }
    }

    if (cand.graphicsFamily == UINT32_MAX || cand.presentFamily == UINT32_MAX) {
        if (outRejectReason) {
            *outRejectReason = std::string(cand.props.deviceName) +
                               " lacks required Graphics/Present queue family";
        }
        return cand;
    }

    if (cand.transferFamily == UINT32_MAX) {
        cand.transferFamily = cand.graphicsFamily;
        cand.hasDedicatedTransfer = false;
    }

    // If we have a real surface, verify it supports at least one format & present mode.
    if (surfaceOrNull != VK_NULL_HANDLE) {
        u32 fmtCount = 0U;
        u32 pmCount = 0U;
        vkGetPhysicalDeviceSurfaceFormatsKHR(physDev, surfaceOrNull, &fmtCount, nullptr);
        vkGetPhysicalDeviceSurfacePresentModesKHR(physDev, surfaceOrNull, &pmCount, nullptr);
        if (fmtCount == 0U || pmCount == 0U) {
            if (outRejectReason) {
                *outRejectReason = std::string(cand.props.deviceName) +
                                   " has no compatible swapchain surface formats or present modes";
            }
            return cand;
        }
    }

    cand.supportsMultiDrawIndirect = feat2.features.multiDrawIndirect == VK_TRUE;
    cand.maxAnisotropy = std::clamp(cand.props.limits.maxSamplerAnisotropy, 1.0f, 16.0f);

    i32 score = 100;
    if (cand.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
        score += 1000;
    } else if (cand.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) {
        score += 500;
    } else if (cand.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU) {
        score += 100;
    }
    if (cand.hasDedicatedTransfer) {
        score += 50;
    }
    cand.score = score;
    return cand;
}

VKAPI_ATTR VkBool32 VKAPI_CALL vkDebugCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
    VkDebugUtilsMessageTypeFlagsEXT /*messageType*/,
    const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
    void* pUserData) {
    if (!pCallbackData || !pCallbackData->pMessage) {
        return VK_FALSE;
    }
    if (auto* ctx = static_cast<VkContext*>(pUserData)) {
        ctx->recordValidationMessage(messageSeverity, pCallbackData->pMessage);
    }
    if (messageSeverity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        const char* prefix =
            (messageSeverity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
                ? "[Vulkan ERROR]"
                : "[Vulkan WARN]";
        std::fprintf(stderr, "%s %s\n", prefix, pCallbackData->pMessage);
    }
    return VK_FALSE;
}

} // namespace

std::string formatVkApiVersion(u32 version) {
    char buf[48];
    std::snprintf(
        buf,
        sizeof(buf),
        "%u.%u.%u",
        VK_API_VERSION_MAJOR(version),
        VK_API_VERSION_MINOR(version),
        VK_API_VERSION_PATCH(version));
    return std::string(buf);
}

VulkanProbeResult probeVulkan13Support() noexcept {
    VulkanProbeResult result;
    try {
        if (volkInitialize() != VK_SUCCESS) {
            result.reason = "Vulkan loader (vulkan-1.dll / libvulkan) not available";
            return result;
        }

        const u32 instanceVersion = volkGetInstanceVersion();
        if (instanceVersion < VK_API_VERSION_1_3) {
            result.reason = "Vulkan instance loader is " + formatVkApiVersion(instanceVersion) +
                            " (< 1.3 required)";
            return result;
        }

        // Check whether validation layers are installed (informational for debug builds).
        u32 layerCount = 0U;
        if (vkEnumerateInstanceLayerProperties(&layerCount, nullptr) == VK_SUCCESS && layerCount > 0U) {
            std::vector<VkLayerProperties> layers(layerCount);
            vkEnumerateInstanceLayerProperties(&layerCount, layers.data());
            result.hasValidationLayer = hasLayer(layers, kValidationLayerName);
        }

        auto appInfo = vkStruct<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
        appInfo.pApplicationName = "Voxel Engine Probe";
        appInfo.applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
        appInfo.pEngineName = "VoxelEngine";
        appInfo.engineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
        appInfo.apiVersion = VK_API_VERSION_1_3;

        auto instInfo = vkStruct<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
        instInfo.pApplicationInfo = &appInfo;

        VkInstance rawInstance = VK_NULL_HANDLE;
        const VkResult instRes = vkCreateInstance(&instInfo, nullptr, &rawInstance);
        if (instRes != VK_SUCCESS) {
            result.reason = std::string("vkCreateInstance probe failed: ") + vkResultToString(instRes);
            return result;
        }
        Instance tempInstance{rawInstance};
        volkLoadInstanceOnly(tempInstance.get());

        u32 devCount = 0U;
        if (vkEnumeratePhysicalDevices(tempInstance.get(), &devCount, nullptr) != VK_SUCCESS ||
            devCount == 0U) {
            result.reason = "No Vulkan physical devices found";
            return result;
        }

        std::vector<VkPhysicalDevice> devices(devCount);
        vkEnumeratePhysicalDevices(tempInstance.get(), &devCount, devices.data());

        PhysicalDeviceCandidate best;
        std::string lastReject = "No GPU met Vulkan 1.3 feature requirements";
        for (VkPhysicalDevice dev : devices) {
            std::string reject;
            const auto cand = evaluatePhysicalDevice(dev, VK_NULL_HANDLE, &reject);
            if (cand.score > best.score) {
                best = cand;
            } else if (!reject.empty()) {
                lastReject = std::move(reject);
            }
        }

        if (best.score < 0) {
            result.reason = std::move(lastReject);
            return result;
        }

        result.supported = true;
        result.deviceName = best.props.deviceName;
        result.apiVersion = best.props.apiVersion;
        result.apiVersionString = formatVkApiVersion(best.props.apiVersion);
        result.hasDedicatedTransferQueue = best.hasDedicatedTransfer;
        return result;
    } catch (const std::exception& e) {
        result.supported = false;
        result.reason = e.what();
        return result;
    } catch (...) {
        result.supported = false;
        result.reason = "Unexpected error during Vulkan 1.3 probe";
        return result;
    }
}

VkContext::VkContext(SDL_Window* window, bool enableValidation) {
    if (!window) {
        throw std::runtime_error("VkContext requires a valid SDL_Window");
    }

    vkCheck(volkInitialize(), "volkInitialize");
    const u32 loaderVersion = volkGetInstanceVersion();
    if (loaderVersion < VK_API_VERSION_1_3) {
        throw std::runtime_error(
            "Vulkan 1.3 loader required, found " + formatVkApiVersion(loaderVersion));
    }

    // Gather SDL required instance extensions.
    Uint32 sdlExtCount = 0U;
    const char* const* sdlExts = SDL_Vulkan_GetInstanceExtensions(&sdlExtCount);
    if (!sdlExts || sdlExtCount == 0U) {
        throw std::runtime_error(
            std::string("SDL_Vulkan_GetInstanceExtensions failed: ") + SDL_GetError());
    }

    u32 availExtCount = 0U;
    vkEnumerateInstanceExtensionProperties(nullptr, &availExtCount, nullptr);
    std::vector<VkExtensionProperties> availExts(availExtCount);
    if (availExtCount > 0U) {
        vkEnumerateInstanceExtensionProperties(nullptr, &availExtCount, availExts.data());
    }

    std::vector<const char*> enabledExtensions(sdlExts, sdlExts + sdlExtCount);
    const bool hasDebugUtils = hasExtension(availExts, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

    std::vector<const char*> enabledLayers;
    if (enableValidation) {
        u32 layerCount = 0U;
        vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
        std::vector<VkLayerProperties> availLayers(layerCount);
        if (layerCount > 0U) {
            vkEnumerateInstanceLayerProperties(&layerCount, availLayers.data());
        }
        if (hasLayer(availLayers, kValidationLayerName)) {
            enabledLayers.push_back(kValidationLayerName);
            validationEnabled_ = true;
            if (hasDebugUtils) {
                enabledExtensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            }
        } else {
            std::fprintf(
                stderr,
                "[Vulkan] Note: VK_LAYER_KHRONOS_validation not installed (install LunarG Vulkan SDK to enable validation layers).\n");
        }
    }

    auto appInfo = vkStruct<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
    appInfo.pApplicationName = "Voxel Engine";
    appInfo.applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    appInfo.pEngineName = "VoxelEngine";
    appInfo.engineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    appInfo.apiVersion = VK_API_VERSION_1_3;

    auto debugInfo = vkStruct<VkDebugUtilsMessengerCreateInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT);
    debugInfo.messageSeverity =
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debugInfo.messageType =
        VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    debugInfo.pfnUserCallback = vkDebugCallback;
    debugInfo.pUserData = this;

    auto instInfo = vkStruct<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
    instInfo.pApplicationInfo = &appInfo;
    instInfo.enabledExtensionCount = static_cast<u32>(enabledExtensions.size());
    instInfo.ppEnabledExtensionNames = enabledExtensions.data();
    instInfo.enabledLayerCount = static_cast<u32>(enabledLayers.size());
    instInfo.ppEnabledLayerNames = enabledLayers.empty() ? nullptr : enabledLayers.data();
    if (validationEnabled_ && hasDebugUtils) {
        instInfo.pNext = &debugInfo;
    }

    VkInstance rawInstance = VK_NULL_HANDLE;
    vkCheck(vkCreateInstance(&instInfo, nullptr, &rawInstance), "vkCreateInstance");
    instance_ = Instance{rawInstance};
    volkLoadInstance(instance_.get());

    if (validationEnabled_ && hasDebugUtils && vkCreateDebugUtilsMessengerEXT != nullptr) {
        VkDebugUtilsMessengerEXT rawMessenger = VK_NULL_HANDLE;
        vkCheck(
            vkCreateDebugUtilsMessengerEXT(instance_.get(), &debugInfo, nullptr, &rawMessenger),
            "vkCreateDebugUtilsMessengerEXT");
        debugMessenger_ = DebugMessenger{instance_.get(), rawMessenger};
    }

    // Create window surface via SDL3.
    VkSurfaceKHR rawSurface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(window, instance_.get(), nullptr, &rawSurface)) {
        throw std::runtime_error(
            std::string("SDL_Vulkan_CreateSurface failed: ") + SDL_GetError());
    }
    surface_ = Surface{instance_.get(), rawSurface};

    // Select best Vulkan 1.3 physical device.
    u32 devCount = 0U;
    vkCheck(vkEnumeratePhysicalDevices(instance_.get(), &devCount, nullptr), "vkEnumeratePhysicalDevices");
    if (devCount == 0U) {
        throw std::runtime_error("No Vulkan physical devices available");
    }
    std::vector<VkPhysicalDevice> devices(devCount);
    vkCheck(
        vkEnumeratePhysicalDevices(instance_.get(), &devCount, devices.data()),
        "vkEnumeratePhysicalDevices(list)");

    PhysicalDeviceCandidate best;
    std::string lastReject = "No physical device supports required Vulkan 1.3 features";
    for (VkPhysicalDevice dev : devices) {
        std::string reject;
        const auto cand = evaluatePhysicalDevice(dev, surface_.get(), &reject);
        if (cand.score > best.score) {
            best = cand;
        } else if (!reject.empty()) {
            lastReject = std::move(reject);
        }
    }
    if (best.score < 0) {
        throw std::runtime_error(lastReject);
    }

    physicalDevice_ = best.device;
    graphicsQueueFamily_ = best.graphicsFamily;
    presentQueueFamily_ = best.presentFamily;
    transferQueueFamily_ = best.transferFamily;
    hasDedicatedTransferQueue_ = best.hasDedicatedTransfer;
    deviceName_ = best.props.deviceName;
    apiVersionString_ = formatVkApiVersion(best.props.apiVersion);
    backendDisplayName_ = "Vulkan " + apiVersionString_;
    timestampPeriodNs_ = best.props.limits.timestampPeriod;
    maxSamplerAnisotropy_ = best.maxAnisotropy;

    // Build unique queue create infos.
    const std::set<u32> uniqueFamilies = {
        graphicsQueueFamily_,
        presentQueueFamily_,
        transferQueueFamily_,
    };
    const f32 queuePriority = 1.0f;
    std::vector<VkDeviceQueueCreateInfo> queueInfos;
    queueInfos.reserve(uniqueFamilies.size());
    for (u32 family : uniqueFamilies) {
        auto qInfo = vkStruct<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
        qInfo.queueFamilyIndex = family;
        qInfo.queueCount = 1U;
        qInfo.pQueuePriorities = &queuePriority;
        queueInfos.push_back(qInfo);
    }

    // Enable Vulkan 1.3 / 1.2 / 1.1 / 1.0 features.
    auto enable13 = vkStruct<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
    enable13.dynamicRendering = VK_TRUE;
    enable13.synchronization2 = VK_TRUE;
    enable13.shaderDemoteToHelperInvocation = VK_TRUE;

    auto enable12 = vkStruct<VkPhysicalDeviceVulkan12Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
    enable12.pNext = &enable13;
    enable12.descriptorIndexing = VK_TRUE;
    enable12.drawIndirectCount = VK_TRUE;
    enable12.timelineSemaphore = VK_TRUE;

    auto enable11 = vkStruct<VkPhysicalDeviceVulkan11Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES);
    enable11.pNext = &enable12;
    enable11.shaderDrawParameters = VK_TRUE;

    auto enable2 = vkStruct<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
    enable2.pNext = &enable11;
    enable2.features.samplerAnisotropy = VK_TRUE;
    enable2.features.fillModeNonSolid = VK_TRUE;
    enable2.features.multiDrawIndirect = best.supportsMultiDrawIndirect ? VK_TRUE : VK_FALSE;

    const char* deviceExtensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};

    auto devInfo = vkStruct<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
    devInfo.pNext = &enable2;
    devInfo.queueCreateInfoCount = static_cast<u32>(queueInfos.size());
    devInfo.pQueueCreateInfos = queueInfos.data();
    devInfo.enabledExtensionCount = 1U;
    devInfo.ppEnabledExtensionNames = deviceExtensions;

    VkDevice rawDevice = VK_NULL_HANDLE;
    vkCheck(vkCreateDevice(physicalDevice_, &devInfo, nullptr, &rawDevice), "vkCreateDevice");
    device_ = Device{rawDevice};
    volkLoadDevice(device_.get());

    vkGetDeviceQueue(device_.get(), graphicsQueueFamily_, 0U, &graphicsQueue_);
    vkGetDeviceQueue(device_.get(), presentQueueFamily_, 0U, &presentQueue_);
    vkGetDeviceQueue(device_.get(), transferQueueFamily_, 0U, &transferQueue_);

    // Create VMA allocator wired directly to volk's loaded function pointers.
    VmaVulkanFunctions vmaFuncs{};
    vmaFuncs.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    vmaFuncs.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    vmaFuncs.vkGetPhysicalDeviceProperties = vkGetPhysicalDeviceProperties;
    vmaFuncs.vkGetPhysicalDeviceMemoryProperties = vkGetPhysicalDeviceMemoryProperties;
    vmaFuncs.vkAllocateMemory = vkAllocateMemory;
    vmaFuncs.vkFreeMemory = vkFreeMemory;
    vmaFuncs.vkMapMemory = vkMapMemory;
    vmaFuncs.vkUnmapMemory = vkUnmapMemory;
    vmaFuncs.vkFlushMappedMemoryRanges = vkFlushMappedMemoryRanges;
    vmaFuncs.vkInvalidateMappedMemoryRanges = vkInvalidateMappedMemoryRanges;
    vmaFuncs.vkBindBufferMemory = vkBindBufferMemory;
    vmaFuncs.vkBindImageMemory = vkBindImageMemory;
    vmaFuncs.vkGetBufferMemoryRequirements = vkGetBufferMemoryRequirements;
    vmaFuncs.vkGetImageMemoryRequirements = vkGetImageMemoryRequirements;
    vmaFuncs.vkCreateBuffer = vkCreateBuffer;
    vmaFuncs.vkDestroyBuffer = vkDestroyBuffer;
    vmaFuncs.vkCreateImage = vkCreateImage;
    vmaFuncs.vkDestroyImage = vkDestroyImage;
    vmaFuncs.vkCmdCopyBuffer = vkCmdCopyBuffer;
    vmaFuncs.vkGetBufferMemoryRequirements2KHR = vkGetBufferMemoryRequirements2;
    vmaFuncs.vkGetImageMemoryRequirements2KHR = vkGetImageMemoryRequirements2;
    vmaFuncs.vkBindBufferMemory2KHR = vkBindBufferMemory2;
    vmaFuncs.vkBindImageMemory2KHR = vkBindImageMemory2;
    vmaFuncs.vkGetPhysicalDeviceMemoryProperties2KHR = vkGetPhysicalDeviceMemoryProperties2;
    vmaFuncs.vkGetDeviceBufferMemoryRequirements = vkGetDeviceBufferMemoryRequirements;
    vmaFuncs.vkGetDeviceImageMemoryRequirements = vkGetDeviceImageMemoryRequirements;

    VmaAllocatorCreateInfo allocInfo{};
    allocInfo.vulkanApiVersion = VK_API_VERSION_1_3;
    allocInfo.physicalDevice = physicalDevice_;
    allocInfo.device = device_.get();
    allocInfo.instance = instance_.get();
    allocInfo.pVulkanFunctions = &vmaFuncs;

    VmaAllocator rawAllocator = VK_NULL_HANDLE;
    vkCheck(vmaCreateAllocator(&allocInfo, &rawAllocator), "vmaCreateAllocator");
    allocator_ = Allocator{rawAllocator};

    // Immediate one-shot submission pool + fence (for staging uploads & screenshot readback).
    auto poolInfo = vkStruct<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT | VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    poolInfo.queueFamilyIndex = graphicsQueueFamily_;
    VkCommandPool rawPool = VK_NULL_HANDLE;
    vkCheck(vkCreateCommandPool(device_.get(), &poolInfo, nullptr, &rawPool), "vkCreateCommandPool(imm)");
    immediateCommandPool_ = CommandPool{device_.get(), rawPool};

    auto cmdAlloc = vkStruct<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    cmdAlloc.commandPool = immediateCommandPool_.get();
    cmdAlloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdAlloc.commandBufferCount = 1U;
    vkCheck(vkAllocateCommandBuffers(device_.get(), &cmdAlloc, &immediateCommandBuffer_), "vkAllocateCommandBuffers(imm)");

    auto fenceInfo = vkStruct<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
    VkFence rawFence = VK_NULL_HANDLE;
    vkCheck(vkCreateFence(device_.get(), &fenceInfo, nullptr, &rawFence), "vkCreateFence(imm)");
    immediateFence_ = Fence{device_.get(), rawFence};

    // Dedicated Transfer Queue command pool + fence (for Chunk Mega-Buffer DMA streaming!)
    auto xferPoolInfo = vkStruct<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    xferPoolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT | VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    xferPoolInfo.queueFamilyIndex = transferQueueFamily_;
    VkCommandPool rawXferPool = VK_NULL_HANDLE;
    vkCheck(vkCreateCommandPool(device_.get(), &xferPoolInfo, nullptr, &rawXferPool), "vkCreateCommandPool(xfer)");
    transferCommandPool_ = CommandPool{device_.get(), rawXferPool};

    auto xferCmdAlloc = vkStruct<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    xferCmdAlloc.commandPool = transferCommandPool_.get();
    xferCmdAlloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    xferCmdAlloc.commandBufferCount = 1U;
    vkCheck(vkAllocateCommandBuffers(device_.get(), &xferCmdAlloc, &transferCommandBuffer_), "vkAllocateCommandBuffers(xfer)");

    VkFence rawXferFence = VK_NULL_HANDLE;
    vkCheck(vkCreateFence(device_.get(), &fenceInfo, nullptr, &rawXferFence), "vkCreateFence(xfer)");
    transferFence_ = Fence{device_.get(), rawXferFence};
}

VkContext::~VkContext() noexcept {
    waitIdle();
}

void VkContext::waitIdle() const noexcept {
    if (device_) {
        vkDeviceWaitIdle(device_.get());
    }
}

Buffer VkContext::createBuffer(
    VkDeviceSize size,
    VkBufferUsageFlags usage,
    VmaAllocationCreateFlags vmaFlags,
    VmaMemoryUsage memUsage,
    bool concurrentTransfer) const {
    auto bufInfo = vkStruct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    bufInfo.size = std::max<VkDeviceSize>(size, 1U);
    bufInfo.usage = usage;
    const u32 sharedFamilies[2] = {graphicsQueueFamily_, transferQueueFamily_};
    if (concurrentTransfer && graphicsQueueFamily_ != transferQueueFamily_) {
        bufInfo.sharingMode = VK_SHARING_MODE_CONCURRENT;
        bufInfo.queueFamilyIndexCount = 2U;
        bufInfo.pQueueFamilyIndices = sharedFamilies;
    } else {
        bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = memUsage;
    allocInfo.flags = vmaFlags;

    VkBuffer rawBuf = VK_NULL_HANDLE;
    VmaAllocation rawAlloc = VK_NULL_HANDLE;
    VmaAllocationInfo outInfo{};
    vkCheck(
        vmaCreateBuffer(allocator_.get(), &bufInfo, &allocInfo, &rawBuf, &rawAlloc, &outInfo),
        "vmaCreateBuffer");

    return Buffer{allocator_.get(), rawBuf, rawAlloc, outInfo, size};
}

void VkContext::transferSubmit(const std::function<void(VkCommandBuffer)>& recordFn) const {
    vkCheck(vkResetCommandBuffer(transferCommandBuffer_, 0U), "vkResetCommandBuffer(xfer)");

    auto beginInfo = vkStruct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkCheck(vkBeginCommandBuffer(transferCommandBuffer_, &beginInfo), "vkBeginCommandBuffer(xfer)");

    recordFn(transferCommandBuffer_);

    vkCheck(vkEndCommandBuffer(transferCommandBuffer_), "vkEndCommandBuffer(xfer)");

    auto cmdSubmit = vkStruct<VkCommandBufferSubmitInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO);
    cmdSubmit.commandBuffer = transferCommandBuffer_;

    auto submitInfo = vkStruct<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
    submitInfo.commandBufferInfoCount = 1U;
    submitInfo.pCommandBufferInfos = &cmdSubmit;

    VkFence rawFence = transferFence_.get();
    vkCheck(vkQueueSubmit2(transferQueue_, 1U, &submitInfo, rawFence), "vkQueueSubmit2(xfer)");
    vkCheck(vkWaitForFences(device_.get(), 1U, &rawFence, VK_TRUE, UINT64_MAX), "vkWaitForFences(xfer)");
    vkCheck(vkResetFences(device_.get(), 1U, &rawFence), "vkResetFences(xfer)");
}

Image VkContext::createImage2D(
    u32 width,
    u32 height,
    VkFormat format,
    VkImageUsageFlags usage,
    VkImageAspectFlags aspectMask,
    u32 mipLevels,
    u32 arrayLayers) const {
    auto imgInfo = vkStruct<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.format = format;
    imgInfo.extent = VkExtent3D{std::max(width, 1U), std::max(height, 1U), 1U};
    imgInfo.mipLevels = std::max(mipLevels, 1U);
    imgInfo.arrayLayers = std::max(arrayLayers, 1U);
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage = usage;
    imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    VkImage rawImg = VK_NULL_HANDLE;
    VmaAllocation rawAlloc = VK_NULL_HANDLE;
    vkCheck(
        vmaCreateImage(allocator_.get(), &imgInfo, &allocInfo, &rawImg, &rawAlloc, nullptr),
        "vmaCreateImage");

    auto viewInfo = vkStruct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
    viewInfo.image = rawImg;
    viewInfo.viewType = (arrayLayers > 1U) ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = aspectMask;
    viewInfo.subresourceRange.baseMipLevel = 0U;
    viewInfo.subresourceRange.levelCount = imgInfo.mipLevels;
    viewInfo.subresourceRange.baseArrayLayer = 0U;
    viewInfo.subresourceRange.layerCount = imgInfo.arrayLayers;

    VkImageView rawView = VK_NULL_HANDLE;
    const VkResult viewRes = vkCreateImageView(device_.get(), &viewInfo, nullptr, &rawView);
    if (viewRes != VK_SUCCESS) {
        vmaDestroyImage(allocator_.get(), rawImg, rawAlloc);
        vkCheck(viewRes, "vkCreateImageView");
    }

    return Image{
        allocator_.get(),
        device_.get(),
        rawImg,
        rawAlloc,
        ImageView{device_.get(), rawView},
        imgInfo.extent,
        format,
        imgInfo.mipLevels,
        imgInfo.arrayLayers,
    };
}

void VkContext::immediateSubmit(const std::function<void(VkCommandBuffer)>& recordFn) const {
    vkCheck(vkResetCommandBuffer(immediateCommandBuffer_, 0U), "vkResetCommandBuffer(imm)");

    auto beginInfo = vkStruct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkCheck(vkBeginCommandBuffer(immediateCommandBuffer_, &beginInfo), "vkBeginCommandBuffer(imm)");

    recordFn(immediateCommandBuffer_);

    vkCheck(vkEndCommandBuffer(immediateCommandBuffer_), "vkEndCommandBuffer(imm)");

    auto cmdSubmit = vkStruct<VkCommandBufferSubmitInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO);
    cmdSubmit.commandBuffer = immediateCommandBuffer_;

    auto submitInfo = vkStruct<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
    submitInfo.commandBufferInfoCount = 1U;
    submitInfo.pCommandBufferInfos = &cmdSubmit;

    VkFence rawFence = immediateFence_.get();
    vkCheck(vkQueueSubmit2(graphicsQueue_, 1U, &submitInfo, rawFence), "vkQueueSubmit2(imm)");
    vkCheck(vkWaitForFences(device_.get(), 1U, &rawFence, VK_TRUE, UINT64_MAX), "vkWaitForFences(imm)");
    vkCheck(vkResetFences(device_.get(), 1U, &rawFence), "vkResetFences(imm)");
}

void VkContext::transitionImageLayout(
    VkCommandBuffer cmd,
    VkImage image,
    VkImageLayout oldLayout,
    VkImageLayout newLayout,
    VkImageAspectFlags aspectMask,
    u32 mipLevels,
    u32 arrayLayers) noexcept {
    auto barrier = vkStruct<VkImageMemoryBarrier2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = aspectMask;
    barrier.subresourceRange.baseMipLevel = 0U;
    barrier.subresourceRange.levelCount = mipLevels;
    barrier.subresourceRange.baseArrayLayer = 0U;
    barrier.subresourceRange.layerCount = arrayLayers;

    // Derive conservative, exact Synchronization2 stage & access masks.
    if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
        barrier.srcAccessMask = 0U;
    } else if (oldLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    } else if (oldLayout == VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL) {
        barrier.srcStageMask =
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    } else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
    } else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    } else if (oldLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT;
        barrier.srcAccessMask = 0U;
    } else {
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    }

    if (newLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        barrier.dstAccessMask =
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    } else if (newLayout == VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL) {
        barrier.dstStageMask =
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        barrier.dstAccessMask =
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    } else if (newLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
    } else if (newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    } else if (newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    } else if (newLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT;
        barrier.dstAccessMask = 0U;
    } else {
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    }

    auto depInfo = vkStruct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
    depInfo.imageMemoryBarrierCount = 1U;
    depInfo.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(cmd, &depInfo);
}

bool VkContext::checkValidationErrors(std::string& outError) const {
    const u32 count = validationErrorCount_.load(std::memory_order_acquire);
    if (count == 0U) {
        outError.clear();
        return true;
    }
    std::scoped_lock lock(validationMutex_);
    outError = "Vulkan validation errors (" + std::to_string(count) + "): " + lastValidationError_;
    return false;
}

void VkContext::recordValidationMessage(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    const char* message) noexcept {
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        validationErrorCount_.fetch_add(1U, std::memory_order_release);
        std::scoped_lock lock(validationMutex_);
        if (message) {
            lastValidationError_ = message;
        }
    }
}

} // namespace voxel::vk
