#pragma once

#include "core/Types.hpp"
#include "gfx/RendererTypes.hpp"

#include <glm/vec4.hpp>

#include <array>
#include <filesystem>
#include <string_view>
#include <vector>

namespace voxel {

/// Baked anti-aliased TrueType font atlas (2 native sizes packed into 1 RGBA8 texture).
/// Pure CPU generation (zero OpenGL / Vulkan headers); backends upload `rgbaPixels()` once at startup.
/// Gracefully falls back to the built-in 5x7 bitmap font if no TTF file is found on the host.
class UiFontAtlas {
public:
    static constexpr u32 kAtlasWidth = 1024U;
    static constexpr u32 kAtlasHeight = 1024U;
    static constexpr int kFirstChar = 32;
    static constexpr int kCharCount = 95; // ASCII 32..126

    struct GlyphInfo {
        f32 u0 = 0.0f;
        f32 v0 = 0.0f;
        f32 u1 = 0.0f;
        f32 v1 = 0.0f;
        f32 xOff = 0.0f;
        f32 yOff = 0.0f;
        f32 w = 0.0f;
        f32 h = 0.0f;
        f32 xAdvance = 0.0f;
        bool valid = false;
    };

    struct FontFace {
        f32 bakedPx = 26.0f;
        f32 capHeight = 18.0f;
        f32 ascent = 20.0f;
        f32 descent = -6.0f;
        std::array<GlyphInfo, kCharCount> glyphs{};
    };

    /// Attempts to load a crisp geometric TTF from `assetsDir/fonts/` or Windows system fonts.
    bool init(const std::filesystem::path& assetsDir);

    [[nodiscard]] bool hasTtf() const noexcept { return hasTtf_; }
    [[nodiscard]] u32 width() const noexcept { return kAtlasWidth; }
    [[nodiscard]] u32 height() const noexcept { return kAtlasHeight; }
    [[nodiscard]] const std::vector<u8>& rgbaPixels() const noexcept { return rgbaPixels_; }

    /// Measures exact rendered width (px) at target cap-height / pixel size `fontPx`.
    [[nodiscard]] f32 measureWidth(std::string_view text, f32 fontPx) const noexcept;

    /// Measures exact visual height (px) for vertical centering inside buttons/badges.
    [[nodiscard]] f32 measureHeight(f32 fontPx) const noexcept { return fontPx * 0.72f; }

    /// Emits crisp anti-aliased text quads into `fontVerts` (or falls back to `fallbackVerts` if no TTF).
    /// `y` is the TOP edge of capital letters (same top-left convention as `pushUiText`!).
    void pushText(
        std::vector<UiVertex>& fontVerts,
        std::vector<UiVertex>& fallbackVerts,
        f32 x,
        f32 y,
        f32 fontPx,
        std::string_view text,
        const glm::vec4& color,
        bool withShadow = true) const;

private:
    [[nodiscard]] const FontFace& selectFace(f32 fontPx) const noexcept;

    bool hasTtf_ = false;
    FontFace regularFace_{};
    FontFace displayFace_{};
    std::vector<u8> rgbaPixels_;
};

} // namespace voxel
