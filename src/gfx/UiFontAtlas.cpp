#include "gfx/UiFontAtlas.hpp"

#include "gfx/UiGeometryBuilder.hpp"
#include "gfx/UiTheme.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <vector>

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wall"
#pragma clang diagnostic ignored "-Wextra"
#pragma clang diagnostic ignored "-Wpedantic"
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wconversion"
#pragma clang diagnostic ignored "-Wsign-conversion"
#pragma clang diagnostic ignored "-Wunused-function"
#endif

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#if defined(__clang__)
#pragma clang diagnostic pop
#endif

namespace voxel {

namespace {

[[nodiscard]] bool readFileBytes(const std::filesystem::path& p, std::vector<u8>& out) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) {
        return false;
    }
    const std::streamsize sz = ifs.tellg();
    if (sz <= 0 || sz > 32 * 1024 * 1024) {
        return false;
    }
    out.resize(static_cast<std::size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(out.data()), sz));
}

} // namespace

bool UiFontAtlas::init(const std::filesystem::path& assetsDir) {
    hasTtf_ = false;
    rgbaPixels_.assign(static_cast<std::size_t>(kAtlasWidth) * static_cast<std::size_t>(kAtlasHeight) * 4U, 0U);

    // Search order: bundled game font -> crisp geometric industrial sans -> semibold UI sans -> monospace
    const std::array<std::filesystem::path, 8> candidates{{
        assetsDir / "fonts" / "ui_font.ttf",
        assetsDir / "fonts" / "JetBrainsMono-Medium.ttf",
        std::filesystem::path("C:/Windows/Fonts/seguisb.ttf"),
        std::filesystem::path("C:/Windows/Fonts/bahnschrift.ttf"),
        std::filesystem::path("C:/Windows/Fonts/CascadiaMono.ttf"),
        std::filesystem::path("C:/Windows/Fonts/segoeui.ttf"),
        std::filesystem::path("C:/Windows/Fonts/consola.ttf"),
        std::filesystem::path("C:/Windows/Fonts/arial.ttf"),
    }};

    std::vector<u8> alphaAtlas(static_cast<std::size_t>(kAtlasWidth) * static_cast<std::size_t>(kAtlasHeight), 0U);
    bool baked = false;

    for (const auto& path : candidates) {
        std::error_code ec;
        std::vector<u8> ttfBytes;
        if (!std::filesystem::exists(path, ec) || !readFileBytes(path, ttfBytes)) {
            continue;
        }

        stbtt_fontinfo fontInfo{};
        const int offset = stbtt_GetFontOffsetForIndex(ttfBytes.data(), 0);
        if (offset < 0 || !stbtt_InitFont(&fontInfo, ttfBytes.data(), offset)) {
            continue;
        }

        std::fill(alphaAtlas.begin(), alphaAtlas.end(), 0U);
        stbtt_pack_context packCtx{};
        if (!stbtt_PackBegin(&packCtx, alphaAtlas.data(), static_cast<int>(kAtlasWidth), static_cast<int>(kAtlasHeight), 0, 2, nullptr)) {
            continue;
        }

        auto bakeFace = [&](f32 pxSize, FontFace& dst) -> bool {
            dst = FontFace{};
            dst.bakedPx = pxSize;
            const f32 scale = stbtt_ScaleForPixelHeight(&fontInfo, pxSize);
            int asc = 0;
            int desc = 0;
            int lineGap = 0;
            stbtt_GetFontVMetrics(&fontInfo, &asc, &desc, &lineGap);
            dst.ascent = static_cast<f32>(asc) * scale;
            dst.descent = static_cast<f32>(desc) * scale;

            std::array<stbtt_packedchar, kCharCount> packed{};
            stbtt_PackSetOversampling(&packCtx, 2U, 2U);
            if (!stbtt_PackFontRange(&packCtx, ttfBytes.data(), 0, pxSize, kFirstChar, kCharCount, packed.data())) {
                return false;
            }

            const f32 invW = 1.0f / static_cast<f32>(kAtlasWidth);
            const f32 invH = 1.0f / static_cast<f32>(kAtlasHeight);
            for (int i = 0; i < kCharCount; ++i) {
                const stbtt_packedchar& pc = packed[static_cast<std::size_t>(i)];
                GlyphInfo& g = dst.glyphs[static_cast<std::size_t>(i)];
                g.u0 = static_cast<f32>(pc.x0) * invW;
                g.v0 = static_cast<f32>(pc.y0) * invH;
                g.u1 = static_cast<f32>(pc.x1) * invW;
                g.v1 = static_cast<f32>(pc.y1) * invH;
                g.xOff = pc.xoff;
                g.yOff = pc.yoff;
                g.w = pc.xoff2 - pc.xoff;
                g.h = pc.yoff2 - pc.yoff;
                g.xAdvance = pc.xadvance;
                g.valid = true;
            }
            const GlyphInfo& capH = dst.glyphs[static_cast<std::size_t>('H' - kFirstChar)];
            dst.capHeight = (capH.valid && capH.yOff < -1.0f) ? (-capH.yOff) : (pxSize * 0.68f);
            return true;
        };

        const bool okReg = bakeFace(28.0f, regularFace_);
        const bool okDisp = bakeFace(52.0f, displayFace_);
        stbtt_PackEnd(&packCtx);

        if (okReg && okDisp) {
            baked = true;
            break;
        }
    }

    if (!baked) {
        return false;
    }

    // Expand single-channel coverage into RGBA8 (white RGB + alpha coverage) so existing ui.frag works directly!
    for (std::size_t i = 0U; i < alphaAtlas.size(); ++i) {
        const u8 a = alphaAtlas[i];
        // Slight gamma lift keeps thin monochrome strokes crisp and legible over bright/dark scenes
        const f32 af = static_cast<f32>(a) / 255.0f;
        const u8 lifted = static_cast<u8>(std::clamp(std::pow(af, 0.84f) * 255.0f, 0.0f, 255.0f));
        rgbaPixels_[i * 4U + 0U] = 255U;
        rgbaPixels_[i * 4U + 1U] = 255U;
        rgbaPixels_[i * 4U + 2U] = 255U;
        rgbaPixels_[i * 4U + 3U] = lifted;
    }

    hasTtf_ = true;
    return true;
}

const UiFontAtlas::FontFace& UiFontAtlas::selectFace(f32 fontPx) const noexcept {
    return (fontPx >= 24.0f) ? displayFace_ : regularFace_;
}

f32 UiFontAtlas::measureWidth(std::string_view text, f32 fontPx) const noexcept {
    if (text.empty()) {
        return 0.0f;
    }
    if (!hasTtf_) {
        return measureUiTextWidth(text, std::max(1.0f, fontPx / 9.5f));
    }
    const FontFace& face = selectFace(fontPx);
    const f32 sc = (fontPx * 0.72f) / std::max(1.0f, face.capHeight);
    f32 w = 0.0f;
    for (const char rawCh : text) {
        const int code = static_cast<int>(static_cast<unsigned char>(rawCh));
        const int idx = (code >= kFirstChar && code < kFirstChar + kCharCount) ? (code - kFirstChar) : 0;
        w += face.glyphs[static_cast<std::size_t>(idx)].xAdvance * sc;
    }
    return w;
}

void UiFontAtlas::pushText(
    std::vector<UiVertex>& fontVerts,
    std::vector<UiVertex>& fallbackVerts,
    f32 x,
    f32 y,
    f32 fontPx,
    std::string_view text,
    const glm::vec4& color,
    bool withShadow) const {
    if (text.empty()) {
        return;
    }
    if (!hasTtf_) {
        const f32 pxScale = std::max(1.0f, fontPx / 9.5f);
        if (withShadow) {
            const glm::vec4 sh{0.0f, 0.0f, 0.0f, color.a * 0.72f};
            pushUiText(fallbackVerts, std::round(x) + 1.0f, std::round(y) + 1.0f, pxScale, text, sh);
        }
        pushUiText(fallbackVerts, std::round(x), std::round(y), pxScale, text, color);
        return;
    }

    const FontFace& face = selectFace(fontPx);
    const f32 capPx = fontPx * 0.72f;
    const f32 sc = capPx / std::max(1.0f, face.capHeight);
    // Exact cap-height alignment: top of capital 'H' lands precisely at `y`!
    const f32 baselineY = std::round(y + capPx);
    const f32 startX = std::round(x);

    auto emitPass = [&](f32 offX, f32 offY, const glm::vec4& col) {
        f32 penX = startX + offX;
        const f32 penY = baselineY + offY;
        for (const char rawCh : text) {
            const int code = static_cast<int>(static_cast<unsigned char>(rawCh));
            const int idx = (code >= kFirstChar && code < kFirstChar + kCharCount) ? (code - kFirstChar) : 0;
            const GlyphInfo& g = face.glyphs[static_cast<std::size_t>(idx)];
            if (g.valid && g.w > 0.01f && g.h > 0.01f) {
                const f32 gx0 = penX + g.xOff * sc;
                const f32 gy0 = penY + g.yOff * sc;
                const f32 gx1 = gx0 + g.w * sc;
                const f32 gy1 = gy0 + g.h * sc;
                pushUiTexturedQuad(
                    fontVerts,
                    glm::vec2{gx0, gy0},
                    glm::vec2{gx1, gy0},
                    glm::vec2{gx1, gy1},
                    glm::vec2{gx0, gy1},
                    glm::vec2{g.u0, g.v0},
                    glm::vec2{g.u1, g.v0},
                    glm::vec2{g.u1, g.v1},
                    glm::vec2{g.u0, g.v1},
                    col);
            }
            penX += g.xAdvance * sc;
        }
    };

    if (withShadow) {
        const glm::vec4 sh{0.0f, 0.0f, 0.0f, color.a * 0.70f};
        emitPass(1.0f, 1.0f, sh);
    }
    emitPass(0.0f, 0.0f, color);
}

} // namespace voxel
