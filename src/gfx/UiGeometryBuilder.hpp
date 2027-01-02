#pragma once

#include "core/Types.hpp"
#include "gfx/RendererTypes.hpp"

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <string_view>
#include <vector>

namespace voxel {

/// Compact 5x7 pixel-art bitmap glyph rows (5 bits per row, MSB = left pixel).
[[nodiscard]] std::array<u8, 7> glyph5x7(char rawCh) noexcept;

void pushUiRect(std::vector<UiVertex>& verts, f32 x, f32 y, f32 w, f32 h, const glm::vec4& color);
void pushUiGradRect(
    std::vector<UiVertex>& verts,
    f32 x,
    f32 y,
    f32 w,
    f32 h,
    const glm::vec4& topColor,
    const glm::vec4& botColor);
void pushUiBorderRect(std::vector<UiVertex>& verts, f32 x, f32 y, f32 w, f32 h, f32 t, const glm::vec4& color);

/// Tactical monochrome glass surface: soft 2-layer outer drop shadow + vertical dark glass gradient
/// + crisp 1px border + 1px inner top specular sheen + optional 5px L-corner brackets!
void pushUiGlassPanel(
    std::vector<UiVertex>& verts,
    f32 x,
    f32 y,
    f32 w,
    f32 h,
    bool solid = false,
    bool cornerTicks = true,
    const glm::vec4* borderOverride = nullptr);

/// Crisp 4-corner tactical L-brackets (size px along each edge).
void pushUiCornerTicks(
    std::vector<UiVertex>& verts,
    f32 x,
    f32 y,
    f32 w,
    f32 h,
    f32 len,
    f32 thick,
    const glm::vec4& color);

/// Hairline horizontal divider fading gently at left and right ends.
void pushUiDivider(std::vector<UiVertex>& verts, f32 x, f32 y, f32 w, f32 alpha = 0.16f);

/// Procedural monochrome vector micro-icons (clean 10..16px geometry, zero blur!).
void pushUiIconHeart(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, const glm::vec4& color);
void pushUiIconHunger(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, const glm::vec4& color);
void pushUiIconOxygen(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, const glm::vec4& color);
void pushUiIconSoundWaves(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, f32 level01, const glm::vec4& color);
void pushUiIconSunMoon(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, bool isNight, const glm::vec4& color);
void pushUiIconShield(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, const glm::vec4& color);
void pushUiIconSearch(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, const glm::vec4& color);
void pushUiIconCloseX(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, const glm::vec4& color);
void pushUiIconDiamond(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, const glm::vec4& color);

void pushUiText(
    std::vector<UiVertex>& verts,
    f32 x,
    f32 y,
    f32 pixelScale,
    std::string_view text,
    const glm::vec4& color);

[[nodiscard]] f32 measureUiTextWidth(std::string_view text, f32 pixelScale) noexcept;

/// Draws a crisp 2D monochrome directional arrow centered at `center` pointing in unit screen-space `dir`.
void pushUiWindArrow(
    std::vector<UiVertex>& verts,
    const glm::vec2& center,
    f32 radius,
    glm::vec2 dir,
    const glm::vec4& arrowColor,
    const glm::vec4& ringColor);

void pushUiTexturedQuad(
    std::vector<UiVertex>& verts,
    const glm::vec2& p0,
    const glm::vec2& p1,
    const glm::vec2& p2,
    const glm::vec2& p3,
    const glm::vec2& uv0,
    const glm::vec2& uv1,
    const glm::vec2& uv2,
    const glm::vec2& uv3,
    const glm::vec4& color);

void pushUiThickSegment(
    std::vector<UiVertex>& verts,
    const glm::vec2& a,
    const glm::vec2& b,
    f32 thickness,
    const glm::vec4& color);

void pushUiAnnularWedge(
    std::vector<UiVertex>& verts,
    const glm::vec2& center,
    f32 rIn,
    f32 rOut,
    f32 startAng,
    f32 endAng,
    i32 segments,
    const glm::vec4& fillColor,
    const glm::vec4& borderColor,
    f32 borderThick);

void pushUiCircle(
    std::vector<UiVertex>& verts,
    const glm::vec2& center,
    f32 radius,
    i32 segments,
    const glm::vec4& fillColor,
    const glm::vec4& borderColor,
    f32 borderThick);

/// Draws a crisp 3D Isometric Mini-Block textured directly from block_atlas.png
/// supporting Full Blocks, Slabs, Centered Walls, Pillars, Vert Slabs, Stairs, Farmland, and 4-Tier Voxel Roofs.
void pushUiIsometricBlockIcon(
    std::vector<UiVertex>& verts,
    const glm::vec2& center,
    f32 radius,
    BlockId rawId);

} // namespace voxel
