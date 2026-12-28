#include "gfx/TextureLoader.hpp"

#include <SDL3/SDL_pixels.h>

#include <stdexcept>
#include <string>

namespace voxel {

RgbaImage loadRgbaImage(const std::filesystem::path& imagePath) {
    const std::string pathStr = imagePath.string();
    UniqueSdlSurface loaded{SDL_LoadPNG(pathStr.c_str())};
    if (!loaded) {
        throw std::runtime_error(
            std::string("SDL_LoadPNG failed for ") + pathStr + ": " + SDL_GetError());
    }

    UniqueSdlSurface rgba;
    if (loaded->format == SDL_PIXELFORMAT_RGBA32) {
        rgba = std::move(loaded);
    } else {
        rgba.reset(SDL_ConvertSurface(loaded.get(), SDL_PIXELFORMAT_RGBA32));
        if (!rgba) {
            throw std::runtime_error(
                std::string("SDL_ConvertSurface failed for ") + pathStr + ": " + SDL_GetError());
        }
    }

    if (rgba->w <= 0 || rgba->h <= 0) {
        throw std::runtime_error("Loaded image has invalid dimensions: " + pathStr);
    }

    const SDL_PixelFormatDetails* format = SDL_GetPixelFormatDetails(rgba->format);
    const SDL_Palette* palette = SDL_GetSurfacePalette(rgba.get());
    const i32 width = rgba->w;
    const i32 height = rgba->h;

    RgbaImage image{};
    image.width = width;
    image.height = height;
    image.pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4U);

    const auto* row = static_cast<const u8*>(rgba->pixels);
    for (i32 y = 0; y < height; ++y) {
        const u8* pixels = row + static_cast<std::size_t>(y) * static_cast<std::size_t>(rgba->pitch);
        for (i32 x = 0; x < width; ++x) {
            u8 r = 0;
            u8 g = 0;
            u8 b = 0;
            u8 a = 0;
            const u32 packed = *reinterpret_cast<const u32*>(
                pixels + static_cast<std::size_t>(x) * sizeof(u32));
            SDL_GetRGBA(packed, format, palette, &r, &g, &b, &a);
            const std::size_t dst =
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                 static_cast<std::size_t>(x)) * 4U;
            image.pixels[dst + 0U] = r;
            image.pixels[dst + 1U] = g;
            image.pixels[dst + 2U] = b;
            image.pixels[dst + 3U] = a;
        }
    }

    return image;
}

gl::Texture loadRgbaTexture2D(
    const std::filesystem::path& imagePath,
    bool pixelArtFilter) {
    const RgbaImage image = loadRgbaImage(imagePath);
    gl::Texture texture = gl::createTexture(GL_TEXTURE_2D);

    // Single mip level for crisp PS1 pixel-art atlas without tile-edge bleeding
    glTextureStorage2D(
        texture.id(), 1, GL_RGBA8,
        static_cast<GLsizei>(image.width),
        static_cast<GLsizei>(image.height));
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTextureSubImage2D(
        texture.id(),
        0, 0, 0,
        static_cast<GLsizei>(image.width),
        static_cast<GLsizei>(image.height),
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        image.pixels.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

    const GLenum filter = pixelArtFilter ? GL_NEAREST : GL_LINEAR;
    glTextureParameteri(texture.id(), GL_TEXTURE_MIN_FILTER, static_cast<GLint>(filter));
    glTextureParameteri(texture.id(), GL_TEXTURE_MAG_FILTER, static_cast<GLint>(filter));
    glTextureParameteri(texture.id(), GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(texture.id(), GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return texture;
}

gl::Texture loadRgbaTexture2DArray(
    const std::vector<std::filesystem::path>& imagePaths,
    bool pixelArtFilter) {
    if (imagePaths.empty()) {
        throw std::runtime_error("loadRgbaTexture2DArray called with empty path list");
    }
    std::vector<RgbaImage> images;
    images.reserve(imagePaths.size());
    for (const auto& p : imagePaths) {
        images.push_back(loadRgbaImage(p));
    }
    const i32 w = images.front().width;
    const i32 h = images.front().height;
    const i32 layers = static_cast<i32>(images.size());

    gl::Texture texture = gl::createTexture(GL_TEXTURE_2D_ARRAY);
    glTextureStorage3D(
        texture.id(), 1, GL_RGBA8,
        static_cast<GLsizei>(w),
        static_cast<GLsizei>(h),
        static_cast<GLsizei>(layers));

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (i32 layer = 0; layer < layers; ++layer) {
        const RgbaImage& img = images[static_cast<std::size_t>(layer)];
        if (img.width != w || img.height != h) {
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            throw std::runtime_error("Mismatched texture array layer dimensions");
        }
        glTextureSubImage3D(
            texture.id(),
            0, 0, 0, layer,
            static_cast<GLsizei>(w),
            static_cast<GLsizei>(h),
            1,
            GL_RGBA,
            GL_UNSIGNED_BYTE,
            img.pixels.data());
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

    const GLenum filter = pixelArtFilter ? GL_NEAREST : GL_LINEAR;
    glTextureParameteri(texture.id(), GL_TEXTURE_MIN_FILTER, static_cast<GLint>(filter));
    glTextureParameteri(texture.id(), GL_TEXTURE_MAG_FILTER, static_cast<GLint>(filter));
    glTextureParameteri(texture.id(), GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(texture.id(), GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return texture;
}

} // namespace voxel
