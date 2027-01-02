#pragma once

#include "gfx/GlHandle.hpp"
#include "gfx/ImageLoader.hpp"

#include <filesystem>
#include <vector>

namespace voxel {

/// Uploads a PNG to an OpenGL 4.6 DSA GL_TEXTURE_2D with crisp PS1 nearest filtering.
[[nodiscard]] gl::Texture loadRgbaTexture2D(
    const std::filesystem::path& imagePath,
    bool pixelArtFilter = true);

/// Uploads multiple equal-sized PNGs into a GL_TEXTURE_2D_ARRAY (e.g. Oak + Pine foliage).
[[nodiscard]] gl::Texture loadRgbaTexture2DArray(
    const std::vector<std::filesystem::path>& imagePaths,
    bool pixelArtFilter = true);

} // namespace voxel
