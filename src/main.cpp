#include "core/App.hpp"

#include <cstdio>
#include <exception>
#include <string_view>

namespace {

void printUsage(const char* program) {
    std::fprintf(stderr, "Usage: %s [--smoke-test] [--capture-wiki-shots <dir>] [--capture-fish-shots <dir>] [--capture-bird-shots <dir>] [--capture-seasons <dir>] [--capture-world-map <dir>] [--help]\n", program);
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        voxel::AppConfig config{};
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg(argv[i]);
            if (arg == "--smoke-test") {
                config.smokeTest = true;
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
