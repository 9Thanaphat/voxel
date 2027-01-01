#pragma once

#include "core/Types.hpp"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cstddef>
#include <functional>
#include <unordered_map>
#include <vector>

namespace voxel {

enum class PaintBrushMode : u8 {
    Px1 = 0,
    Px2 = 1,
    Px4 = 2,
    Face = 3,
    Block = 4,
};

inline constexpr i32 kPaintBrushModeCount = 5;

[[nodiscard]] constexpr const char* paintBrushModeName(PaintBrushMode m) noexcept {
    switch (m) {
        case PaintBrushMode::Px1:   return "1 PX";
        case PaintBrushMode::Px2:   return "2 PX";
        case PaintBrushMode::Px4:   return "4 PX";
        case PaintBrushMode::Face:  return "FACE";
        case PaintBrushMode::Block: return "BLOCK";
    }
    return "1 PX";
}

struct PaintSwatch {
    const char* name = "CLEAR";
    u8 r = 0U;
    u8 g = 0U;
    u8 b = 0U;
    u8 a = 0U; // 0 = Transparent Eraser, 255 = Solid Paint

    [[nodiscard]] constexpr u32 packRgba() const noexcept {
        return static_cast<u32>(r) |
               (static_cast<u32>(g) << 8U) |
               (static_cast<u32>(b) << 16U) |
               (static_cast<u32>(a) << 24U);
    }

    [[nodiscard]] constexpr u32 packRgbaWithOpacity(f32 opacity01) const noexcept {
        if (a == 0U) {
            return 0U; // Transparent Eraser always erases cleanly!
        }
        const f32 cl = (opacity01 < 0.05f) ? 0.05f : ((opacity01 > 1.0f) ? 1.0f : opacity01);
        const u32 alphaU = static_cast<u32>(cl * 255.0f + 0.5f);
        const u32 safeA = (alphaU < 12U) ? 12U : ((alphaU > 255U) ? 255U : alphaU);
        return static_cast<u32>(r) |
               (static_cast<u32>(g) << 8U) |
               (static_cast<u32>(b) << 16U) |
               (safeA << 24U);
    }

    [[nodiscard]] constexpr bool isEraser() const noexcept { return a == 0U; }

    [[nodiscard]] constexpr glm::vec4 toVec4() const noexcept {
        return glm::vec4{
            static_cast<f32>(r) / 255.0f,
            static_cast<f32>(g) / 255.0f,
            static_cast<f32>(b) / 255.0f,
            static_cast<f32>(a) / 255.0f,
        };
    }
};

inline constexpr std::size_t kPaintPaletteCols = 8U;
inline constexpr std::size_t kPaintPaletteRows = 4U;
inline constexpr std::size_t kPaintPaletteCount = kPaintPaletteCols * kPaintPaletteRows;

/// Curated 32-swatch pixel-art palette: Index 0 is Transparent Eraser (CLEAR), 1..31 are crisp pigments.
inline constexpr std::array<PaintSwatch, kPaintPaletteCount> kPaintPalette{{
    // Row 0: Eraser + Neutrals
    {"CLEAR (ERASE)",  0,   0,   0,   0},
    {"SNOW WHITE",   245, 245, 248, 255},
    {"WARM IVORY",   234, 224, 202, 255},
    {"SILVER",       186, 190, 198, 255},
    {"STONE GRAY",   132, 136, 144, 255},
    {"SLATE",         82,  88,  98, 255},
    {"CHARCOAL",      46,  48,  54, 255},
    {"INK BLACK",     20,  20,  24, 255},

    // Row 1: Warm Reds, Oranges & Yellows
    {"CRIMSON",      196,  38,  48, 255},
    {"SCARLET",      232,  68,  56, 255},
    {"CORAL",        238, 122, 102, 255},
    {"TERRACOTTA",   188,  96,  66, 255},
    {"ORANGE",       236, 136,  42, 255},
    {"AMBER GOLD",   234, 184,  52, 255},
    {"SUN YELLOW",   246, 224,  78, 255},
    {"PALE CREAM",   244, 238, 162, 255},

    // Row 2: Greens, Teals & Blues
    {"LIME",         146, 208,  68, 255},
    {"LEAF GREEN",    78, 166,  72, 255},
    {"PINE GREEN",    42, 110,  64, 255},
    {"JADE TEAL",     44, 148, 136, 255},
    {"TURQUOISE",     68, 200, 204, 255},
    {"SKY BLUE",      88, 168, 236, 255},
    {"COBALT",        48, 104, 206, 255},
    {"DEEP NAVY",     30,  52, 118, 255},

    // Row 3: Purples, Pinks & Earths
    {"INDIGO",        76,  60, 166, 255},
    {"ROYAL PURPLE", 136,  74, 188, 255},
    {"LAVENDER",     186, 146, 226, 255},
    {"SAKURA PINK",  242, 162, 194, 255},
    {"MAGENTA",      206,  64, 146, 255},
    {"OCHRE",        184, 138,  72, 255},
    {"CEDAR WOOD",   134,  84,  48, 255},
    {"DARK WALNUT",   78,  48,  30, 255},
}};

inline constexpr i32 kPaintFaceRes = 16;

struct PaintFaceKey {
    i32 x = 0;
    i32 y = 0;
    i32 z = 0;
    u8 faceDir = 0U; // 0:+Y, 1:-Y, 2:+Z, 3:-Z, 4:+X, 5:-X

    [[nodiscard]] constexpr bool operator==(const PaintFaceKey&) const noexcept = default;
};

struct PaintFaceKeyHash {
    [[nodiscard]] std::size_t operator()(const PaintFaceKey& k) const noexcept {
        u64 h = static_cast<u64>(static_cast<u32>(k.x)) * 73856093ULL;
        h ^= static_cast<u64>(static_cast<u32>(k.y)) * 19349663ULL;
        h ^= static_cast<u64>(static_cast<u32>(k.z)) * 83492791ULL;
        h ^= static_cast<u64>(k.faceDir) * 2654435761ULL;
        h ^= (h >> 33U);
        h *= 0xFF51AFD7ED558CCDULL;
        h ^= (h >> 33U);
        return static_cast<std::size_t>(h);
    }
};

struct PaintFaceCanvas {
    std::array<u32, static_cast<std::size_t>(kPaintFaceRes * kPaintFaceRes)> rgba{};
    u16 opaqueCount = 0U;
};

struct SavedPaintFace {
    i32 x = 0;
    i32 y = 0;
    i32 z = 0;
    u8 faceDir = 0U;
    std::array<u32, static_cast<std::size_t>(kPaintFaceRes * kPaintFaceRes)> rgba{};
};

struct PaintOverlayVertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec4 color{1.0f};
};

struct PaintOverlayMeshData {
    std::vector<PaintOverlayVertex> vertices;
    std::vector<u32> indices;
};

struct PaintPixelRect {
    i32 x0 = 0;
    i32 y0 = 0;
    i32 x1 = 1;
    i32 y1 = 1;
};

/// Maps a cardinal block face normal (0..5: +Y,-Y,+Z,-Z,+X,-X); returns 255 if invalid.
[[nodiscard]] constexpr u8 faceDirFromNormal(const glm::ivec3& n) noexcept {
    if (n.y > 0) return 0U;
    if (n.y < 0) return 1U;
    if (n.z > 0) return 2U;
    if (n.z < 0) return 3U;
    if (n.x > 0) return 4U;
    if (n.x < 0) return 5U;
    return 255U;
}

[[nodiscard]] constexpr glm::ivec3 normalFromFaceDir(u8 faceDir) noexcept {
    switch (faceDir) {
        case 0U: return { 0,  1,  0};
        case 1U: return { 0, -1,  0};
        case 2U: return { 0,  0,  1};
        case 3U: return { 0,  0, -1};
        case 4U: return { 1,  0,  0};
        case 5U: return {-1,  0,  0};
        default: return { 0,  1,  0};
    }
}

/// Evaluates world-local point on a block face for normalized (u, v) in [0..1] offset outward by `eps`.
[[nodiscard]] glm::vec3 paintFaceLocalPos(
    const BlockLocalBounds& b,
    u8 faceDir,
    f32 u,
    f32 v,
    f32 eps = 0.0038f) noexcept;

/// Converts a block-local raycast hit point into exact (px, py) pixel coords in [0..15] on `faceDir`.
void hitPointToPaintPixel(
    const glm::vec3& localHitPos,
    const BlockLocalBounds& b,
    u8 faceDir,
    i32& outPx,
    i32& outPy) noexcept;

/// Computes the exact pixel rectangle [x0..x1) x [y0..y1) stamped by `mode` around (px, py).
[[nodiscard]] PaintPixelRect computeBrushPixelRect(PaintBrushMode mode, i32 px, i32 py) noexcept;

/// Pure-CPU manager for per-block-face 16x16 RGBA pixel paint overlays + greedy quad meshing.
class PaintOverlaySystem {
public:
    void clear() noexcept;

    /// Paints or erases (`rgba == 0` erases) pixels using the selected brush mode. Returns true if any pixel changed.
    bool applyBrush(
        const glm::ivec3& blockPos,
        u8 faceDir,
        i32 px,
        i32 py,
        PaintBrushMode mode,
        u32 rgba);

    /// Removes all painted overlays attached to `blockPos` (e.g., when the block is broken).
    bool clearBlock(const glm::ivec3& blockPos);

    /// Samples the painted RGBA color at `(blockPos, faceDir, px, py)` (0 if unpainted/transparent).
    [[nodiscard]] u32 samplePixel(const glm::ivec3& blockPos, u8 faceDir, i32 px, i32 py) const noexcept;

    /// Finds the closest matching palette swatch index for a packed RGBA value (0 for transparent).
    [[nodiscard]] static i32 nearestPaletteIndex(u32 rgba) noexcept;

    /// Builds a single greedy-merged quad mesh for all painted block faces (zero triangles for transparent pixels!).
    [[nodiscard]] PaintOverlayMeshData buildMesh(
        const std::function<BlockId(i32, i32, i32)>& getBlock) const;

    [[nodiscard]] std::vector<SavedPaintFace> exportSavedFaces() const;
    void importSavedFaces(const std::vector<SavedPaintFace>& faces);

    [[nodiscard]] std::size_t paintedFaceCount() const noexcept { return faces_.size(); }
    [[nodiscard]] u64 version() const noexcept { return version_; }

private:
    bool paintFaceRect(const glm::ivec3& blockPos, u8 faceDir, const PaintPixelRect& rect, u32 rgba);

    std::unordered_map<PaintFaceKey, PaintFaceCanvas, PaintFaceKeyHash> faces_;
    u64 version_ = 1ULL;
};

} // namespace voxel
