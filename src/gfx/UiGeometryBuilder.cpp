#include "gfx/UiGeometryBuilder.hpp"

#include "gfx/UiTheme.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace voxel {

namespace {

struct BlockIconTiles {
    i32 topTile = 3;
    i32 sideTile = 3;
    glm::vec3 topTint{1.0f};
    glm::vec3 sideOverlayTint{1.0f};
    bool hasGrassSideOverlay = false;
};

[[nodiscard]] BlockIconTiles iconTilesForBlock(BlockId rawId) noexcept {
    switch (baseBlock(rawId)) {
        case BlockId::Grass:             return {0, 1, {0.48f, 0.74f, 0.30f}, {0.48f, 0.74f, 0.30f}, true};
        case BlockId::Dirt:              return {3, 3, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Subsoil:           return {4, 4, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Gravel:            return {5, 5, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Sand:              return {6, 6, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Stone:             return {7, 7, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::DeepStone:         return {8, 8, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Snow:              return {9, 9, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Clay:              return {10, 10, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Podzol:            return {11, 3, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::ForestLitter:      return {12, 3, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Mud:               return {13, 13, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::DryDirt:           return {14, 14, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::RedSand:           return {15, 15, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Sandstone:         return {16, 16, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::RedSandstone:      return {17, 17, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Terracotta:        return {18, 18, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Limestone:         return {19, 19, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::MossyStone:        return {20, 20, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Ice:               return {21, 21, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::OakLog:            return {22, 22, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::PineLog:           return {23, 23, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::BirchLog:          return {24, 24, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::OakLeaves:         return {25, 25, {0.36f, 0.62f, 0.25f}, {}, false};
        case BlockId::PineLeaves:        return {26, 26, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::AutumnLeaves:      return {27, 27, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Granite:           return {28, 28, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Basalt:            return {29, 29, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::OchreTerracotta:   return {30, 30, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::HeatherGrass:      return {31, 1, {1.0f, 1.0f, 1.0f}, {0.42f, 0.50f, 0.26f}, true};
        case BlockId::StoneBrick:        return {32, 32, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::CrackedStoneBrick: return {33, 33, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Farmland:          return {34, 3, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::OakPlanks:         return {35, 35, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::PinePlanks:        return {36, 36, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::MapleLog:          return {37, 37, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::SakuraLog:         return {38, 38, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::AcaciaLog:         return {39, 39, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::WillowLog:         return {40, 40, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::RedwoodLog:        return {41, 41, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::CypressLog:        return {42, 42, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::DeadwoodLog:       return {43, 43, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Scaffold:          return {35, 22, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::CopperOre:         return {44, 44, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::RiverPebbles:      return {45, 45, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::AlluvialSilt:      return {46, 46, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Slate:             return {47, 47, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Shale:             return {48, 48, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Chalk:             return {49, 49, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Scree:             return {50, 50, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::PackedGlacierIce:  return {51, 51, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::WetMossyCobble:    return {52, 52, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::SulfurCrust:       return {53, 53, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Travertine:        return {54, 54, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::BasaltScoria:      return {55, 55, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::SaltCrust:         return {56, 56, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::VolcanicAsh:       return {57, 57, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::JungleLog:         return {58, 58, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::PalmLog:           return {59, 59, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Air:               break;
    }
    return {3, 3, {1.0f, 1.0f, 1.0f}, {}, false};
}

} // namespace

std::array<u8, 7> glyph5x7(char rawCh) noexcept {
    const char ch = static_cast<char>(std::toupper(static_cast<unsigned char>(rawCh)));
    switch (ch) {
        case '0': return {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E};
        case '1': return {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E};
        case '2': return {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F};
        case '3': return {0x1F, 0x02, 0x04, 0x06, 0x01, 0x11, 0x0E};
        case '4': return {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02};
        case '5': return {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E};
        case '6': return {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E};
        case '7': return {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08};
        case '8': return {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E};
        case '9': return {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C};
        case 'A': return {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
        case 'B': return {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E};
        case 'C': return {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E};
        case 'D': return {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C};
        case 'E': return {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F};
        case 'F': return {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10};
        case 'G': return {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F};
        case 'H': return {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
        case 'I': return {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E};
        case 'J': return {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C};
        case 'K': return {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11};
        case 'L': return {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F};
        case 'M': return {0x11, 0x1B, 0x15, 0x11, 0x11, 0x11, 0x11};
        case 'N': return {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11};
        case 'O': return {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
        case 'P': return {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10};
        case 'Q': return {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D};
        case 'R': return {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11};
        case 'S': return {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E};
        case 'T': return {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04};
        case 'U': return {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
        case 'V': return {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04};
        case 'W': return {0x11, 0x11, 0x11, 0x11, 0x15, 0x1B, 0x11};
        case 'X': return {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11};
        case 'Y': return {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04};
        case 'Z': return {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F};
        case '/': return {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10};
        case '-': return {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00};
        case '.': return {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C};
        case ',': return {0x00, 0x00, 0x00, 0x00, 0x04, 0x04, 0x08};
        case ':': return {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00};
        case '%': return {0x19, 0x1A, 0x04, 0x04, 0x0B, 0x13, 0x00};
        case '(': return {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02};
        case ')': return {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08};
        case '[': return {0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E};
        case ']': return {0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E};
        case '+': return {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00};
        case '|': return {0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04};
        case '!': return {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04};
        case '?': return {0x0E, 0x11, 0x01, 0x06, 0x04, 0x00, 0x04};
        case '&': return {0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D};
        case '_': return {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F};
        default:  return {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    }
}

void pushUiRect(std::vector<UiVertex>& verts, f32 x, f32 y, f32 w, f32 h, const glm::vec4& color) {
    const glm::vec2 p0{x, y};
    const glm::vec2 p1{x + w, y};
    const glm::vec2 p2{x + w, y + h};
    const glm::vec2 p3{x, y + h};
    verts.push_back(UiVertex{p0, color});
    verts.push_back(UiVertex{p2, color});
    verts.push_back(UiVertex{p1, color});
    verts.push_back(UiVertex{p0, color});
    verts.push_back(UiVertex{p3, color});
    verts.push_back(UiVertex{p2, color});
}

void pushUiGradRect(
    std::vector<UiVertex>& verts,
    f32 x,
    f32 y,
    f32 w,
    f32 h,
    const glm::vec4& topColor,
    const glm::vec4& botColor) {
    const glm::vec2 p0{x, y};
    const glm::vec2 p1{x + w, y};
    const glm::vec2 p2{x + w, y + h};
    const glm::vec2 p3{x, y + h};
    verts.push_back(UiVertex{p0, topColor});
    verts.push_back(UiVertex{p2, botColor});
    verts.push_back(UiVertex{p1, topColor});
    verts.push_back(UiVertex{p0, topColor});
    verts.push_back(UiVertex{p3, botColor});
    verts.push_back(UiVertex{p2, botColor});
}

void pushUiBorderRect(std::vector<UiVertex>& verts, f32 x, f32 y, f32 w, f32 h, f32 t, const glm::vec4& color) {
    pushUiRect(verts, x, y, w, t, color);
    pushUiRect(verts, x, y + h - t, w, t, color);
    pushUiRect(verts, x, y + t, t, h - t * 2.0f, color);
    pushUiRect(verts, x + w - t, y + t, t, h - t * 2.0f, color);
}

void pushUiCornerTicks(
    std::vector<UiVertex>& verts,
    f32 x,
    f32 y,
    f32 w,
    f32 h,
    f32 len,
    f32 thick,
    const glm::vec4& color) {
    const f32 cl = std::min({len, w * 0.35f, h * 0.35f});
    if (cl < 1.5f) {
        return;
    }
    // Top-left
    pushUiRect(verts, x, y, cl, thick, color);
    pushUiRect(verts, x, y + thick, thick, cl - thick, color);
    // Top-right
    pushUiRect(verts, x + w - cl, y, cl, thick, color);
    pushUiRect(verts, x + w - thick, y + thick, thick, cl - thick, color);
    // Bottom-left
    pushUiRect(verts, x, y + h - thick, cl, thick, color);
    pushUiRect(verts, x, y + h - cl, thick, cl - thick, color);
    // Bottom-right
    pushUiRect(verts, x + w - cl, y + h - thick, cl, thick, color);
    pushUiRect(verts, x + w - thick, y + h - cl, thick, cl - thick, color);
}

void pushUiGlassPanel(
    std::vector<UiVertex>& verts,
    f32 x,
    f32 y,
    f32 w,
    f32 h,
    bool solid,
    bool cornerTicks,
    const glm::vec4* borderOverride) {
    // 2-step soft outer drop shadow for clear figure-ground separation over bright snow/sky
    pushUiRect(verts, x - 3.0f, y - 1.0f, w + 6.0f, h + 6.0f, ui_theme::kOuterShadowSoft);
    pushUiRect(verts, x - 1.0f, y + 1.0f, w + 2.0f, h + 3.0f, ui_theme::kOuterShadow);

    // Subtle vertical dark glass gradient
    pushUiGradRect(
        verts,
        x,
        y,
        w,
        h,
        solid ? ui_theme::kPanelSolidTop : ui_theme::kPanelTop,
        solid ? ui_theme::kPanelSolidBot : ui_theme::kPanelBot);

    // Crisp 1px inner top specular sheen
    if (w > 4.0f && h > 4.0f) {
        pushUiRect(verts, x + 1.0f, y + 1.0f, w - 2.0f, 1.0f, ui_theme::kTopSheen);
    }

    // Thin subtle white outer border
    const glm::vec4 bdr = (borderOverride != nullptr) ? *borderOverride : ui_theme::kBorder;
    pushUiBorderRect(verts, x, y, w, h, 1.0f, bdr);

    // Optional precision tactical L-corner ticks
    if (cornerTicks && w >= 24.0f && h >= 18.0f) {
        const glm::vec4 tickCol = (borderOverride != nullptr)
            ? glm::vec4{bdr.r, bdr.g, bdr.b, std::min(1.0f, bdr.a + 0.25f)}
            : ui_theme::kCornerTick;
        pushUiCornerTicks(verts, x, y, w, h, 6.0f, 1.25f, tickCol);
    }
}

void pushUiDivider(std::vector<UiVertex>& verts, f32 x, f32 y, f32 w, f32 alpha) {
    if (w <= 2.0f) {
        return;
    }
    const f32 fade = std::min(28.0f, w * 0.20f);
    const glm::vec4 cEdge{1.0f, 1.0f, 1.0f, 0.0f};
    const glm::vec4 cMid{1.0f, 1.0f, 1.0f, alpha};
    auto pushHGrad = [&](f32 x0, f32 x1, const glm::vec4& cL, const glm::vec4& cR) {
        const glm::vec2 p0{x0, y};
        const glm::vec2 p1{x1, y};
        const glm::vec2 p2{x1, y + 1.0f};
        const glm::vec2 p3{x0, y + 1.0f};
        verts.push_back(UiVertex{p0, cL});
        verts.push_back(UiVertex{p2, cR});
        verts.push_back(UiVertex{p1, cR});
        verts.push_back(UiVertex{p0, cL});
        verts.push_back(UiVertex{p3, cL});
        verts.push_back(UiVertex{p2, cR});
    };
    pushHGrad(x, x + fade, cEdge, cMid);
    pushUiRect(verts, x + fade, y, w - fade * 2.0f, 1.0f, cMid);
    pushHGrad(x + w - fade, x + w, cMid, cEdge);
}

void pushUiIconHeart(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, const glm::vec4& color) {
    // Crisp geometric medical/vital heart silhouette (2 top lobes + lower diamond point)
    const glm::vec2 lTop{c.x - r * 0.44f, c.y - r * 0.22f};
    const glm::vec2 rTop{c.x + r * 0.44f, c.y - r * 0.22f};
    pushUiCircle(verts, lTop, r * 0.46f, 10, color, color, 0.0f);
    pushUiCircle(verts, rTop, r * 0.46f, 10, color, color, 0.0f);
    const glm::vec2 pL{c.x - r * 0.86f, c.y - r * 0.08f};
    const glm::vec2 pR{c.x + r * 0.86f, c.y - r * 0.08f};
    const glm::vec2 pB{c.x, c.y + r * 0.92f};
    verts.push_back(UiVertex{pL, color});
    verts.push_back(UiVertex{pB, color});
    verts.push_back(UiVertex{pR, color});
}

void pushUiIconHunger(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, const glm::vec4& color) {
    // Crisp geometric wheat/food emblem (angled teardrop + small stem)
    const glm::vec2 head{c.x - r * 0.14f, c.y - r * 0.14f};
    pushUiCircle(verts, head, r * 0.54f, 10, color, color, 0.0f);
    pushUiThickSegment(verts, c + glm::vec2{r * 0.15f, r * 0.15f}, c + glm::vec2{r * 0.72f, r * 0.72f}, std::max(1.5f, r * 0.30f), color);
    pushUiCircle(verts, c + glm::vec2{r * 0.76f, r * 0.58f}, r * 0.18f, 8, color, color, 0.0f);
    pushUiCircle(verts, c + glm::vec2{r * 0.58f, r * 0.76f}, r * 0.18f, 8, color, color, 0.0f);
}

void pushUiIconOxygen(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, const glm::vec4& color) {
    // Crisp clustered air bubbles icon
    const glm::vec4 hollow{0.0f, 0.0f, 0.0f, 0.0f};
    pushUiCircle(verts, c + glm::vec2{-r * 0.22f, r * 0.12f}, r * 0.50f, 12, hollow, color, 1.35f);
    pushUiCircle(verts, c + glm::vec2{r * 0.44f, -r * 0.36f}, r * 0.30f, 10, hollow, color, 1.20f);
    pushUiCircle(verts, c + glm::vec2{r * 0.48f, r * 0.38f}, r * 0.20f, 8, color, color, 0.0f);
}

void pushUiIconSoundWaves(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, f32 level01, const glm::vec4& color) {
    // Center dot + up to 3 concentric audio emission arcs
    pushUiCircle(verts, c + glm::vec2{-r * 0.42f, 0.0f}, r * 0.22f, 8, color, color, 0.0f);
    const glm::vec4 dimCol{color.r, color.g, color.b, color.a * 0.26f};
    auto drawArc = [&](f32 rad, const glm::vec4& col) {
        constexpr int kSegs = 6;
        constexpr f32 kA0 = -0.85f;
        constexpr f32 kA1 = 0.85f;
        const glm::vec2 org = c + glm::vec2{-r * 0.42f, 0.0f};
        for (int i = 0; i < kSegs; ++i) {
            const f32 a0 = kA0 + (kA1 - kA0) * (static_cast<f32>(i) / static_cast<f32>(kSegs));
            const f32 a1 = kA0 + (kA1 - kA0) * (static_cast<f32>(i + 1) / static_cast<f32>(kSegs));
            pushUiThickSegment(
                verts,
                org + glm::vec2{std::cos(a0), std::sin(a0)} * rad,
                org + glm::vec2{std::cos(a1), std::sin(a1)} * rad,
                1.35f,
                col);
        }
    };
    drawArc(r * 0.56f, level01 > 0.05f ? color : dimCol);
    drawArc(r * 0.92f, level01 > 0.35f ? color : dimCol);
    drawArc(r * 1.28f, level01 > 0.68f ? color : dimCol);
}

void pushUiIconSunMoon(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, bool isNight, const glm::vec4& color) {
    if (!isNight) {
        pushUiCircle(verts, c, r * 0.48f, 12, color, color, 0.0f);
        constexpr f32 kTwoPi = 6.28318530718f;
        for (int i = 0; i < 8; ++i) {
            const f32 a = kTwoPi * static_cast<f32>(i) / 8.0f;
            const glm::vec2 d{std::cos(a), std::sin(a)};
            pushUiThickSegment(verts, c + d * (r * 0.66f), c + d * (r * 0.98f), 1.35f, color);
        }
    } else {
        // Crescent moon arc (bold C-arc)
        constexpr int kSegs = 10;
        constexpr f32 kA0 = 0.65f;
        constexpr f32 kA1 = 5.45f;
        for (int i = 0; i < kSegs; ++i) {
            const f32 a0 = kA0 + (kA1 - kA0) * (static_cast<f32>(i) / static_cast<f32>(kSegs));
            const f32 a1 = kA0 + (kA1 - kA0) * (static_cast<f32>(i + 1) / static_cast<f32>(kSegs));
            pushUiThickSegment(
                verts,
                c + glm::vec2{std::cos(a0), std::sin(a0)} * (r * 0.72f),
                c + glm::vec2{std::cos(a1), std::sin(a1)} * (r * 0.72f),
                2.0f,
                color);
        }
    }
}

void pushUiIconShield(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, const glm::vec4& color) {
    const glm::vec2 tL{c.x - r * 0.72f, c.y - r * 0.78f};
    const glm::vec2 tR{c.x + r * 0.72f, c.y - r * 0.78f};
    const glm::vec2 mL{c.x - r * 0.66f, c.y + r * 0.14f};
    const glm::vec2 mR{c.x + r * 0.66f, c.y + r * 0.14f};
    const glm::vec2 bot{c.x, c.y + r * 0.92f};
    pushUiThickSegment(verts, tL, tR, 1.4f, color);
    pushUiThickSegment(verts, tR, mR, 1.4f, color);
    pushUiThickSegment(verts, mR, bot, 1.4f, color);
    pushUiThickSegment(verts, bot, mL, 1.4f, color);
    pushUiThickSegment(verts, mL, tL, 1.4f, color);
}

void pushUiIconSearch(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, const glm::vec4& color) {
    const glm::vec2 lens = c + glm::vec2{-r * 0.18f, -r * 0.18f};
    pushUiCircle(verts, lens, r * 0.56f, 14, glm::vec4{0.0f}, color, 1.5f);
    pushUiThickSegment(verts, lens + glm::vec2{r * 0.40f, r * 0.40f}, c + glm::vec2{r * 0.85f, r * 0.85f}, 1.8f, color);
}

void pushUiIconCloseX(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, const glm::vec4& color) {
    pushUiThickSegment(verts, c + glm::vec2{-r, -r}, c + glm::vec2{r, r}, 1.6f, color);
    pushUiThickSegment(verts, c + glm::vec2{r, -r}, c + glm::vec2{-r, r}, 1.6f, color);
}

void pushUiIconDiamond(std::vector<UiVertex>& verts, glm::vec2 c, f32 r, const glm::vec4& color) {
    const glm::vec2 pT{c.x, c.y - r};
    const glm::vec2 pR{c.x + r, c.y};
    const glm::vec2 pB{c.x, c.y + r};
    const glm::vec2 pL{c.x - r, c.y};
    verts.push_back(UiVertex{pT, color});
    verts.push_back(UiVertex{pB, color});
    verts.push_back(UiVertex{pR, color});
    verts.push_back(UiVertex{pT, color});
    verts.push_back(UiVertex{pL, color});
    verts.push_back(UiVertex{pB, color});
}

void pushUiText(
    std::vector<UiVertex>& verts,
    f32 x,
    f32 y,
    f32 pixelScale,
    std::string_view text,
    const glm::vec4& color) {
    f32 cursorX = x;
    const f32 advance = 6.0f * pixelScale;
    for (const char ch : text) {
        if (ch != ' ') {
            const auto rows = glyph5x7(ch);
            for (int r = 0; r < 7; ++r) {
                const u8 bits = rows[static_cast<std::size_t>(r)];
                if (bits == 0U) {
                    continue;
                }
                int c = 0;
                while (c < 5) {
                    if ((bits & static_cast<u8>(1U << (4 - c))) == 0U) {
                        ++c;
                        continue;
                    }
                    const int runStart = c;
                    while (c < 5 && (bits & static_cast<u8>(1U << (4 - c))) != 0U) {
                        ++c;
                    }
                    pushUiRect(
                        verts,
                        cursorX + static_cast<f32>(runStart) * pixelScale,
                        y + static_cast<f32>(r) * pixelScale,
                        static_cast<f32>(c - runStart) * pixelScale,
                        pixelScale,
                        color);
                }
            }
        }
        cursorX += advance;
    }
}

f32 measureUiTextWidth(std::string_view text, f32 pixelScale) noexcept {
    if (text.empty()) {
        return 0.0f;
    }
    return static_cast<f32>(text.size()) * 6.0f * pixelScale - pixelScale;
}

void pushUiWindArrow(
    std::vector<UiVertex>& verts,
    const glm::vec2& center,
    f32 radius,
    glm::vec2 dir,
    const glm::vec4& arrowColor,
    const glm::vec4& ringColor) {
    const f32 len = glm::length(dir);
    if (len < 1e-4f) {
        dir = glm::vec2{0.0f, -1.0f};
    } else {
        dir /= len;
    }
    const glm::vec2 perp{-dir.y, dir.x};

    const f32 boxHalf = radius + 2.0f;
    pushUiBorderRect(verts, center.x - boxHalf, center.y - boxHalf, boxHalf * 2.0f, boxHalf * 2.0f, 1.0f, ringColor);

    const glm::vec2 tail = center - dir * (radius * 0.72f);
    const glm::vec2 neck = center + dir * (radius * 0.16f);
    const glm::vec2 halfW = perp * 1.35f;
    const glm::vec2 s0 = tail - halfW;
    const glm::vec2 s1 = tail + halfW;
    const glm::vec2 s2 = neck + halfW;
    const glm::vec2 s3 = neck - halfW;
    verts.push_back(UiVertex{s0, arrowColor});
    verts.push_back(UiVertex{s2, arrowColor});
    verts.push_back(UiVertex{s1, arrowColor});
    verts.push_back(UiVertex{s0, arrowColor});
    verts.push_back(UiVertex{s3, arrowColor});
    verts.push_back(UiVertex{s2, arrowColor});

    const glm::vec2 tip = center + dir * (radius * 0.86f);
    const glm::vec2 headBase = center + dir * (radius * 0.02f);
    const glm::vec2 headL = headBase - perp * (radius * 0.56f);
    const glm::vec2 headR = headBase + perp * (radius * 0.56f);
    verts.push_back(UiVertex{tip, arrowColor});
    verts.push_back(UiVertex{headL, arrowColor});
    verts.push_back(UiVertex{headR, arrowColor});
}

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
    const glm::vec4& color) {
    verts.push_back(UiVertex{p0, color, uv0});
    verts.push_back(UiVertex{p2, color, uv2});
    verts.push_back(UiVertex{p1, color, uv1});
    verts.push_back(UiVertex{p0, color, uv0});
    verts.push_back(UiVertex{p3, color, uv3});
    verts.push_back(UiVertex{p2, color, uv2});
}

void pushUiThickSegment(
    std::vector<UiVertex>& verts,
    const glm::vec2& a,
    const glm::vec2& b,
    f32 thickness,
    const glm::vec4& color) {
    const glm::vec2 diff = b - a;
    const f32 len = std::sqrt(diff.x * diff.x + diff.y * diff.y);
    if (len < 1e-4f) {
        return;
    }
    const glm::vec2 perp{-diff.y / len * (thickness * 0.5f), diff.x / len * (thickness * 0.5f)};
    const glm::vec2 p0 = a - perp;
    const glm::vec2 p1 = a + perp;
    const glm::vec2 p2 = b + perp;
    const glm::vec2 p3 = b - perp;
    verts.push_back(UiVertex{p0, color});
    verts.push_back(UiVertex{p2, color});
    verts.push_back(UiVertex{p1, color});
    verts.push_back(UiVertex{p0, color});
    verts.push_back(UiVertex{p3, color});
    verts.push_back(UiVertex{p2, color});
}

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
    f32 borderThick) {
    const i32 segs = std::max(4, segments);
    for (i32 i = 0; i < segs; ++i) {
        const f32 t0 = static_cast<f32>(i) / static_cast<f32>(segs);
        const f32 t1 = static_cast<f32>(i + 1) / static_cast<f32>(segs);
        const f32 a0 = startAng + (endAng - startAng) * t0;
        const f32 a1 = startAng + (endAng - startAng) * t1;
        const glm::vec2 d0{std::cos(a0), std::sin(a0)};
        const glm::vec2 d1{std::cos(a1), std::sin(a1)};
        const glm::vec2 i0 = center + d0 * rIn;
        const glm::vec2 o0 = center + d0 * rOut;
        const glm::vec2 o1 = center + d1 * rOut;
        const glm::vec2 i1 = center + d1 * rIn;

        verts.push_back(UiVertex{i0, fillColor});
        verts.push_back(UiVertex{o1, fillColor});
        verts.push_back(UiVertex{o0, fillColor});
        verts.push_back(UiVertex{i0, fillColor});
        verts.push_back(UiVertex{i1, fillColor});
        verts.push_back(UiVertex{o1, fillColor});

        pushUiThickSegment(verts, o0, o1, borderThick, borderColor);
        pushUiThickSegment(verts, i0, i1, std::max(1.0f, borderThick * 0.75f), borderColor);
    }
    const glm::vec2 dStart{std::cos(startAng), std::sin(startAng)};
    const glm::vec2 dEnd{std::cos(endAng), std::sin(endAng)};
    pushUiThickSegment(verts, center + dStart * rIn, center + dStart * rOut, borderThick, borderColor);
    pushUiThickSegment(verts, center + dEnd * rIn, center + dEnd * rOut, borderThick, borderColor);
}

void pushUiCircle(
    std::vector<UiVertex>& verts,
    const glm::vec2& center,
    f32 radius,
    i32 segments,
    const glm::vec4& fillColor,
    const glm::vec4& borderColor,
    f32 borderThick) {
    constexpr f32 kTwoPi = 6.28318530718f;
    const i32 segs = std::max(8, segments);
    for (i32 i = 0; i < segs; ++i) {
        const f32 a0 = kTwoPi * static_cast<f32>(i) / static_cast<f32>(segs);
        const f32 a1 = kTwoPi * static_cast<f32>(i + 1) / static_cast<f32>(segs);
        const glm::vec2 p0 = center + glm::vec2{std::cos(a0), std::sin(a0)} * radius;
        const glm::vec2 p1 = center + glm::vec2{std::cos(a1), std::sin(a1)} * radius;
        verts.push_back(UiVertex{center, fillColor});
        verts.push_back(UiVertex{p0, fillColor});
        verts.push_back(UiVertex{p1, fillColor});
        if (borderThick > 0.0f && borderColor.a > 0.0f) {
            pushUiThickSegment(verts, p0, p1, borderThick, borderColor);
        }
    }
}

void pushUiIsometricBlockIcon(
    std::vector<UiVertex>& verts,
    const glm::vec2& center,
    f32 radius,
    BlockId rawId) {
    if (!isSolidBlock(rawId)) {
        return;
    }
    constexpr f32 kAtlasMaterials = 60.0f;
    constexpr f32 kVariantGrid = 3.0f;
    constexpr f32 kTileU = 1.0f / (kAtlasMaterials * kVariantGrid);
    constexpr f32 kTileV = 1.0f / kVariantGrid;

    const BlockIconTiles info = iconTilesForBlock(rawId);
    const f32 dx = radius * 0.866f;
    const f32 dy = radius * 0.46f;
    const f32 h = radius * 0.98f;
    const f32 yBias = isBottomSlab(rawId) ? (radius * 0.16f) : 0.0f;

    auto iso = [&](f32 lx, f32 ly, f32 lz) noexcept -> glm::vec2 {
        const f32 cx0 = lx - 0.5f;
        const f32 cy0 = ly - 0.5f;
        const f32 cz0 = lz - 0.5f;
        return glm::vec2{
            center.x + (cx0 - cz0) * dx,
            center.y + (cx0 + cz0) * dy - cy0 * h + yBias,
        };
    };

    auto tileUvRect = [&](i32 tileIndex, f32 lu0, f32 lu1, f32 lv0, f32 lv1) noexcept -> std::array<glm::vec2, 4> {
        const f32 baseU = static_cast<f32>(tileIndex) * kVariantGrid * kTileU;
        const f32 u0 = baseU + lu0 * kTileU;
        const f32 u1 = baseU + lu1 * kTileU;
        const f32 v0 = lv0 * kTileV;
        const f32 v1 = lv1 * kTileV;
        return {{{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}}};
    };

    const glm::vec3 sideTint = (baseBlock(rawId) == BlockId::OakLeaves) ? info.topTint : glm::vec3{1.0f};

    auto drawIsoBox = [&](const BlockLocalBounds& bx) {
        const glm::vec2 bot  = iso(bx.maxX, bx.minY, bx.maxZ);
        const glm::vec2 botL = iso(bx.minX, bx.minY, bx.maxZ);
        const glm::vec2 botR = iso(bx.maxX, bx.minY, bx.minZ);
        const glm::vec2 mid  = iso(bx.maxX, bx.maxY, bx.maxZ);
        const glm::vec2 topL = iso(bx.minX, bx.maxY, bx.maxZ);
        const glm::vec2 topR = iso(bx.maxX, bx.maxY, bx.minZ);
        const glm::vec2 topB = iso(bx.minX, bx.maxY, bx.minZ);

        const f32 hSpan = std::max(0.1f, bx.maxY - bx.minY);
        const auto uvTop = tileUvRect(info.topTile, bx.minX, bx.maxX, bx.minZ, bx.maxZ);
        const auto uvLeft = tileUvRect(info.sideTile, bx.minX, bx.maxX, 0.0f, hSpan);
        const auto uvRight = tileUvRect(info.sideTile, 1.0f - bx.maxZ, 1.0f - bx.minZ, 0.0f, hSpan);

        pushUiTexturedQuad(verts, mid, topR, topB, topL, uvTop[0], uvTop[1], uvTop[2], uvTop[3], glm::vec4{info.topTint * 1.02f, 1.0f});
        pushUiTexturedQuad(verts, botL, bot, mid, topL, uvLeft[0], uvLeft[1], uvLeft[2], uvLeft[3], glm::vec4{sideTint * 0.80f, 1.0f});
        pushUiTexturedQuad(verts, bot, botR, topR, mid, uvRight[0], uvRight[1], uvRight[2], uvRight[3], glm::vec4{sideTint * 0.64f, 1.0f});

        if (info.hasGrassSideOverlay) {
            const auto uvOverL = tileUvRect(2, bx.minX, bx.maxX, 0.0f, hSpan);
            const auto uvOverR = tileUvRect(2, 1.0f - bx.maxZ, 1.0f - bx.minZ, 0.0f, hSpan);
            pushUiTexturedQuad(verts, botL, bot, mid, topL, uvOverL[0], uvOverL[1], uvOverL[2], uvOverL[3], glm::vec4{info.sideOverlayTint * 0.82f, 1.0f});
            pushUiTexturedQuad(verts, bot, botR, topR, mid, uvOverR[0], uvOverR[1], uvOverR[2], uvOverR[3], glm::vec4{info.sideOverlayTint * 0.66f, 1.0f});
        }
    };

    // 1) 4-Tier Voxel Stepped Roof 3D Isometric Icon (bottom-to-top painter's order!)
    if (isRoof(rawId)) {
        drawIsoBox(BlockLocalBounds{0.0f, 0.00f, 0.00f, 1.0f, 0.25f, 1.00f});
        drawIsoBox(BlockLocalBounds{0.0f, 0.25f, 0.00f, 1.0f, 0.50f, 0.75f});
        drawIsoBox(BlockLocalBounds{0.0f, 0.50f, 0.00f, 1.0f, 0.75f, 0.50f});
        drawIsoBox(BlockLocalBounds{0.0f, 0.75f, 0.00f, 1.0f, 1.00f, 0.25f});
        return;
    }

    // 2) 2-Step Stair 3D Isometric Icon (back tall step + front half step, painter's order!)
    if (isStair(rawId)) {
        drawIsoBox(BlockLocalBounds{0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.5f});
        drawIsoBox(BlockLocalBounds{0.0f, 0.0f, 0.5f, 1.0f, 0.5f, 1.0f});
        return;
    }

    // 2.5) Sculpted 3D Plowed Farmland Icon (recessed earth base + 4 raised furrow ridges, back-to-front!)
    if (isTilledFarmland(rawId)) {
        drawIsoBox(BlockLocalBounds{0.0f, 0.0f, 0.0f, 1.0f, 0.84f, 1.0f});
        for (i32 r = 0; r < 4; ++r) {
            const f32 z0 = static_cast<f32>(r) * 0.25f + 0.075f;
            const f32 z1 = static_cast<f32>(r) * 0.25f + 0.215f;
            drawIsoBox(BlockLocalBounds{0.0f, 0.84f, z0, 1.0f, 0.96f, z1});
        }
        return;
    }

    // 3) Full, Slab, Centered Wall, Pillar, Side-Flush Vertical Slab
    const BlockLocalBounds b = blockLocalBounds(rawId);
    const bool showVoxelFrame = isWall(rawId) || isPillar(rawId) || isVertSlab(rawId);

    if (showVoxelFrame) {
        const glm::vec4 ghostBack{1.0f, 1.0f, 1.0f, 0.18f};
        const glm::vec2 g000 = iso(0.0f, 0.0f, 0.0f);
        const glm::vec2 g100 = iso(1.0f, 0.0f, 0.0f);
        const glm::vec2 g001 = iso(0.0f, 0.0f, 1.0f);
        const glm::vec2 g010 = iso(0.0f, 0.0f, 0.0f);
        const glm::vec2 g110 = iso(1.0f, 1.0f, 0.0f);
        const glm::vec2 g011 = iso(0.0f, 1.0f, 1.0f);
        pushUiThickSegment(verts, g000, g100, 1.0f, ghostBack);
        pushUiThickSegment(verts, g000, g001, 1.0f, ghostBack);
        pushUiThickSegment(verts, g000, g010, 1.0f, ghostBack);
        pushUiThickSegment(verts, g010, g110, 1.0f, ghostBack);
        pushUiThickSegment(verts, g010, g011, 1.0f, ghostBack);
    }

    drawIsoBox(b);

    if (showVoxelFrame) {
        const glm::vec4 ghostFront{1.0f, 1.0f, 1.0f, 0.28f};
        const glm::vec2 g101 = iso(1.0f, 0.0f, 1.0f);
        const glm::vec2 g001 = iso(0.0f, 0.0f, 1.0f);
        const glm::vec2 g100 = iso(1.0f, 0.0f, 0.0f);
        const glm::vec2 g111 = iso(1.0f, 1.0f, 1.0f);
        const glm::vec2 g011 = iso(0.0f, 1.0f, 1.0f);
        const glm::vec2 g110 = iso(1.0f, 1.0f, 0.0f);
        pushUiThickSegment(verts, g101, g001, 1.0f, ghostFront);
        pushUiThickSegment(verts, g101, g100, 1.0f, ghostFront);
        pushUiThickSegment(verts, g101, g111, 1.0f, ghostFront);
        pushUiThickSegment(verts, g111, g011, 1.0f, ghostFront);
        pushUiThickSegment(verts, g111, g110, 1.0f, ghostFront);
        pushUiThickSegment(verts, g001, g011, 1.0f, ghostFront);
        pushUiThickSegment(verts, g100, g110, 1.0f, ghostFront);
    }
}

} // namespace voxel
