#pragma once

#include "core/Types.hpp"
#include "gfx/GlHandle.hpp"

#include <SDL3/SDL_surface.h>

#include <filesystem>
#include <utility>
#include <vector>

namespace voxel {

/// Move-only RAII owner for an SDL_Surface.
class UniqueSdlSurface {
public:
    UniqueSdlSurface() noexcept = default;
    explicit UniqueSdlSurface(SDL_Surface* surface) noexcept : surface_(surface) {}

    ~UniqueSdlSurface() noexcept { reset(); }

    UniqueSdlSurface(const UniqueSdlSurface&) = delete;
    UniqueSdlSurface& operator=(const UniqueSdlSurface&) = delete;

    UniqueSdlSurface(UniqueSdlSurface&& other) noexcept
        : surface_(std::exchange(other.surface_, nullptr)) {}

    UniqueSdlSurface& operator=(UniqueSdlSurface&& other) noexcept {
        if (this != &other) {
            reset();
            surface_ = std::exchange(other.surface_, nullptr);
        }
        return *this;
    }

    void reset(SDL_Surface* surface = nullptr) noexcept {
        if (surface_ != nullptr) {
            SDL_DestroySurface(surface_);
        }
        surface_ = surface;
    }

    [[nodiscard]] SDL_Surface* get() const noexcept { return surface_; }
    [[nodiscard]] SDL_Surface* operator->() const noexcept { return surface_; }
    [[nodiscard]] explicit operator bool() const noexcept { return surface_ != nullptr; }

private:
    SDL_Surface* surface_ = nullptr;
};

struct RgbaImage {
    i32 width = 0;
    i32 height = 0;
    std::vector<u8> pixels; // RGBA8, row-major, top row first.
};

/// Loads a PNG into tightly packed RGBA8 pixels via SDL3.
[[nodiscard]] RgbaImage loadRgbaImage(const std::filesystem::path& imagePath);

/// Uploads a PNG to an OpenGL 4.6 DSA GL_TEXTURE_2D with crisp PS1 nearest filtering.
[[nodiscard]] gl::Texture loadRgbaTexture2D(
    const std::filesystem::path& imagePath,
    bool pixelArtFilter = true);

/// Uploads multiple equal-sized PNGs into a GL_TEXTURE_2D_ARRAY (e.g. Oak + Pine foliage).
[[nodiscard]] gl::Texture loadRgbaTexture2DArray(
    const std::vector<std::filesystem::path>& imagePaths,
    bool pixelArtFilter = true);

} // namespace voxel
