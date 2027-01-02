#include "core/App.hpp"
#include "core/SdlContext.hpp"
#if defined(VOXEL_HAS_VULKAN) && VOXEL_HAS_VULKAN
#include "gfx/vk/VkContext.hpp"
#include "gfx/vk/VkSwapchain.hpp"
#endif

#include <cstdio>
#include <exception>
#include <string>
#include <string_view>

namespace {

void printUsage(const char* program) {
    std::fprintf(stderr, "Usage: %s [--smoke-test] [--vk-selftest] [--backend=auto|vulkan|opengl] [--capture-wiki-shots <dir>] [--capture-fish-shots <dir>] [--capture-bird-shots <dir>] [--capture-seasons <dir>] [--capture-world-map <dir>] [--help]\n", program);
}

int runVulkanSelfTestCli() {
#if defined(VOXEL_HAS_VULKAN) && VOXEL_HAS_VULKAN
    const auto probe = voxel::vk::probeVulkan13Support();
    if (!probe.supported) {
        std::fprintf(stderr, "Vulkan 1.3 probe FAILED: %s\n", probe.reason.c_str());
        return 1;
    }
    std::printf(
        "Vulkan 1.3 probe OK: %s | API %s | dedicatedTransfer=%s | validationLayer=%s\n",
        probe.deviceName.c_str(),
        probe.apiVersionString.c_str(),
        probe.hasDedicatedTransferQueue ? "yes" : "no",
        probe.hasValidationLayer ? "installed" : "not-installed");

    voxel::SdlSession sdl(SDL_INIT_VIDEO);
    voxel::UniqueWindow window(
        "Voxel Engine — Vulkan 1.3 Self-Test",
        640,
        360,
        SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);

    std::string summary;
    const bool ok = voxel::vk::runVulkan13SelfTest(window.get(), summary);
    std::printf("%s\n", summary.c_str());
    return ok ? 0 : 1;
#else
    std::fprintf(stderr, "Vulkan backend was disabled at build time (VOXEL_ENABLE_VULKAN=OFF).\n");
    return 1;
#endif
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        voxel::AppConfig config{};
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg(argv[i]);
            if (arg == "--smoke-test") {
                config.smokeTest = true;
            } else if (arg == "--vk-selftest") {
                return runVulkanSelfTestCli();
            } else if (arg == "--backend=auto") {
                config.backend = voxel::GraphicsBackend::Auto;
            } else if (arg == "--backend=vulkan") {
                config.backend = voxel::GraphicsBackend::Vulkan;
            } else if (arg == "--backend=opengl") {
                config.backend = voxel::GraphicsBackend::OpenGL;
            } else if (arg == "--backend" && (i + 1) < argc) {
                const std::string_view val(argv[++i]);
                if (val == "auto") config.backend = voxel::GraphicsBackend::Auto;
                else if (val == "vulkan") config.backend = voxel::GraphicsBackend::Vulkan;
                else if (val == "opengl") config.backend = voxel::GraphicsBackend::OpenGL;
                else {
                    std::fprintf(stderr, "Unknown backend: '%.*s' (expected auto|vulkan|opengl)\n",
                                 static_cast<int>(val.size()), val.data());
                    return 1;
                }
            } else if (arg == "--capture-wiki-shots" && (i + 1) < argc) {
                config.captureWikiDir = argv[++i];
            } else if (arg == "--capture-fish-shots" && (i + 1) < argc) {
                config.captureFishDir = argv[++i];
            } else if (arg == "--capture-bird-shots" && (i + 1) < argc) {
                config.captureBirdDir = argv[++i];
            } else if (arg == "--capture-seasons" && (i + 1) < argc) {
                config.captureSeasonsDir = argv[++i];
            } else if (arg == "--capture-world-map" && (i + 1) < argc) {
                config.captureWorldMapDir = argv[++i];
            } else if (arg == "--help" || arg == "-h") {
                printUsage(argv[0]);
                return 0;
            } else {
                std::fprintf(stderr, "Unknown argument: '%.*s'\n",
                             static_cast<int>(arg.size()), arg.data());
                printUsage(argv[0]);
                return 1;
            }
        }

        voxel::App app(config);
        return app.run();
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "Fatal error: %s\n", ex.what());
        return 1;
    } catch (...) {
        std::fprintf(stderr, "Fatal error: unknown exception\n");
        return 1;
    }
}
