#include "gfx/UiComposer.hpp"

#include "gfx/UiGeometryBuilder.hpp"
#include "gfx/UiTheme.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>

namespace voxel {

namespace {

using namespace ui_theme;

struct LayerTarget {
    std::vector<UiVertex>& geom;
    std::vector<UiVertex>& text;
    std::vector<UiToolIconDraw>& icons;
    const UiFontAtlas& font;
    bool hasScaffoldModel = true;

    void textAt(f32 x, f32 y, f32 px, std::string_view str, const glm::vec4& col, bool shadow = true) {
        font.pushText(text, geom, x, y, px, str, col, shadow);
    }

    void textCentered(f32 cx, f32 y, f32 px, std::string_view str, const glm::vec4& col, bool shadow = true) {
        const f32 w = font.measureWidth(str, px);
        textAt(cx - w * 0.5f, y, px, str, col, shadow);
    }

    void textRight(f32 rightX, f32 y, f32 px, std::string_view str, const glm::vec4& col, bool shadow = true) {
        const f32 w = font.measureWidth(str, px);
        textAt(rightX - w, y, px, str, col, shadow);
    }

    void button(
        const UiRect& r,
        std::string_view label,
        f32 mx,
        f32 my,
        bool active = false,
        bool enabled = true,
        f32 fontPx = 15.0f,
        bool closeIcon = false) {
        const bool hov = enabled && r.contains(mx, my);
        if (!enabled) {
            pushUiRect(geom, r.x, r.y, r.w, r.h, kBtnDisabled);
        } else if (active) {
            pushUiGradRect(geom, r.x, r.y, r.w, r.h, kBtnActiveTop, kBtnActiveBot);
        } else if (hov) {
            pushUiGradRect(geom, r.x, r.y, r.w, r.h, kBtnHoverTop, kBtnHoverBot);
        } else {
            pushUiGradRect(geom, r.x, r.y, r.w, r.h, kBtnDefaultTop, kBtnDefaultBot);
        }

        // Crisp 1px top highlight inside interactive buttons
        if (enabled && r.w > 4.0f && r.h > 4.0f) {
            pushUiRect(geom, r.x + 1.0f, r.y + 1.0f, r.w - 2.0f, 1.0f, glm::vec4{1.0f, 1.0f, 1.0f, active ? 0.24f : (hov ? 0.18f : 0.08f)});
        }

        const glm::vec4 bdr = !enabled ? kBorderSubtle : (active ? kBorderActive : (hov ? kBorderHover : kBorder));
        pushUiBorderRect(geom, r.x, r.y, r.w, r.h, active ? 1.5f : 1.0f, bdr);

        // Tactical 2.5px left accent bar on hover / active wide buttons
        if (enabled && (active || hov) && r.w >= 48.0f && !closeIcon) {
            pushUiRect(geom, r.x + 1.0f, r.y + 3.0f, 2.5f, std::max(2.0f, r.h - 6.0f), active ? kTextPrimary : glm::vec4{1.0f, 1.0f, 1.0f, 0.72f});
        }

        if (closeIcon) {
            pushUiIconCloseX(geom, glm::vec2{r.x + r.w * 0.5f, r.y + r.h * 0.5f}, std::min(r.w, r.h) * 0.24f, enabled ? kTextPrimary : kTextMuted);
            return;
        }

        const f32 th = font.measureHeight(fontPx);
        textCentered(
            r.x + r.w * 0.5f,
            r.y + (r.h - th) * 0.5f,
            fontPx,
            label,
            enabled ? (active || hov ? kTextPrimary : glm::vec4{0.94f, 0.94f, 0.96f, 0.94f}) : kTextMuted);
    }

    void slider(
        const UiRect& track,
        std::string_view label,
        std::string_view valueStr,
        f32 norm01,
        bool enabled = true) {
        const f32 t = std::clamp(norm01, 0.0f, 1.0f);
        const f32 labelY = track.y - 16.0f;
        textAt(track.x, labelY, 12.5f, label, enabled ? kTextSecondary : kTextMuted);
        textRight(track.x + track.w, labelY, 12.5f, valueStr, enabled ? kTextPrimary : kTextMuted);

        const f32 barH = 6.0f;
        const f32 barY = track.y + (track.h - barH) * 0.5f;
        pushUiRect(geom, track.x, barY, track.w, barH, kTrackBg);
        if (t > 0.002f) {
            pushUiGradRect(
                geom,
                track.x + 1.0f,
                barY + 1.0f,
                std::max(0.0f, (track.w - 2.0f) * t),
                barH - 2.0f,
                enabled ? kTextPrimary : kTextMuted,
                enabled ? glm::vec4{0.76f, 0.76f, 0.80f, 0.88f} : kTextMuted);
        }
        pushUiBorderRect(geom, track.x, barY, track.w, barH, 1.0f, enabled ? kBorder : kBorderSubtle);

        constexpr f32 kThumbW = 8.0f;
        constexpr f32 kThumbH = 16.0f;
        const f32 thumbX = track.x + t * (track.w - kThumbW);
        const f32 thumbY = track.y + (track.h - kThumbH) * 0.5f;
        pushUiRect(geom, thumbX - 1.0f, thumbY + 1.0f, kThumbW + 2.0f, kThumbH + 1.0f, kOuterShadow);
        pushUiRect(geom, thumbX, thumbY, kThumbW, kThumbH, enabled ? kTextPrimary : kTextMuted);
        pushUiBorderRect(geom, thumbX, thumbY, kThumbW, kThumbH, 1.0f, glm::vec4{0.04f, 0.04f, 0.06f, 0.92f});
    }

    void slotIcon(const UiRect& sr, const HotbarItem& item, const glm::vec3& paintTipColor, bool showCount = true) {
        if (item.isEmpty()) {
            return;
        }
        if (item.isBlock() && item.block != BlockId::Air) {
            if (isScaffold(item.block) && hasScaffoldModel) {
                icons.push_back(UiToolIconDraw{
                    glm::vec2{sr.x + sr.w * 0.5f, sr.y + sr.h * 0.52f},
                    sr.w * 0.34f,
                    ToolKind::None,
                    MetalType::Flint,
                    paintTipColor,
                    true,
                });
            } else {
                pushUiIsometricBlockIcon(geom, glm::vec2{sr.x + sr.w * 0.5f, sr.y + sr.h * 0.52f}, sr.w * 0.33f, item.block);
            }
        } else if (item.tool != ToolKind::None) {
            icons.push_back(UiToolIconDraw{
                glm::vec2{sr.x + sr.w * 0.52f, sr.y + sr.h * 0.52f},
                sr.w * (item.isResource() ? 0.33f : 0.37f),
                item.tool,
                item.metal,
                paintTipColor,
                false,
            });
        }
        if (showCount && (item.isBlock() || item.isResource()) && item.count > 1U) {
            char cBuf[16]{};
            std::snprintf(cBuf, sizeof(cBuf), "%u", static_cast<unsigned>(item.count));
            textRight(sr.x + sr.w - 4.0f, sr.y + sr.h - 14.0f, 12.5f, cBuf, kTextPrimary, true);
        }
    }

    void tooltip(f32 mx, f32 my, f32 wf, std::string_view label) {
        if (label.empty() || mx < 0.0f) {
            return;
        }
        const f32 px = 13.5f;
        const f32 tw = font.measureWidth(label, px) + 20.0f;
        const f32 th = 26.0f;
        const f32 tx = std::clamp(mx + 14.0f, 8.0f, std::max(8.0f, wf - tw - 8.0f));
        const f32 ty = std::max(8.0f, my - th - 6.0f);
        pushUiGlassPanel(geom, tx, ty, tw, th, true, false);
        textAt(tx + 10.0f, ty + (th - font.measureHeight(px)) * 0.5f, px, label, kTextPrimary);
    }

    void checkerSwatch(f32 sx, f32 sy, f32 sw, f32 sh) {
        constexpr glm::vec4 kChkA{0.82f, 0.82f, 0.86f, 0.95f};
        constexpr glm::vec4 kChkB{0.34f, 0.34f, 0.38f, 0.95f};
        constexpr i32 kCols = 4;
        constexpr i32 kRows = 3;
        const f32 cw = sw / static_cast<f32>(kCols);
        const f32 ch = sh / static_cast<f32>(kRows);
        for (i32 r = 0; r < kRows; ++r) {
            for (i32 c = 0; c < kCols; ++c) {
                pushUiRect(
                    geom,
                    sx + static_cast<f32>(c) * cw,
                    sy + static_cast<f32>(r) * ch,
                    cw + 0.5f,
                    ch + 0.5f,
                    ((r + c) % 2 == 0) ? kChkA : kChkB);
            }
        }
        pushUiThickSegment(
            geom,
            glm::vec2{sx + 3.0f, sy + sh - 3.0f},
            glm::vec2{sx + sw - 3.0f, sy + 3.0f},
            1.8f,
            kAccentDanger);
    }
};

void composeOptionsPanel(
    LayerTarget& dst,
    int fbW,
    int fbH,
    const MenuUiState& menu,
    const UiBackendBadgeInfo& badge,
    bool dimBackdrop) {
    const f32 wf = static_cast<f32>(fbW);
    const f32 hf = static_cast<f32>(fbH);
    const f32 mx = menu.mouseX;
    const f32 my = menu.mouseY;

    if (dimBackdrop) {
        pushUiRect(dst.geom, 0.0f, 0.0f, wf, hf, kBackdropDim);
    } else {
        pushUiGradRect(dst.geom, 0.0f, 0.0f, wf, hf, kMenuWallTop, kMenuWallBot);
    }

    const OptionsMenuLayout L = computeOptionsMenuLayout(fbW, fbH);
    const GraphicsSettings& gs = menu.graphicsSettings;
    const UiRect& p = L.panel;
    pushUiGlassPanel(dst.geom, p.x, p.y, p.w, p.h, true, true);

    dst.textAt(p.x + 24.0f, p.y + 18.0f, 22.0f, "OPTIONS", kTextPrimary);
    if (!badge.backendName.empty()) {
        const std::string bk = badge.backendName + (badge.deviceName.empty() ? "" : ("  |  " + badge.deviceName));
        dst.textRight(p.x + p.w - 24.0f, p.y + 24.0f, 12.5f, bk, kTextSecondary);
    }
    pushUiDivider(dst.geom, p.x + 24.0f, p.y + 48.0f, p.w - 48.0f, 0.16f);

    dst.button(L.graphicsTab, "GRAPHICS", mx, my, true, true, 13.5f);
    dst.button(L.controlsTab, "CONTROLS", mx, my, false, false, 13.5f);
    dst.button(L.audioTab, "AUDIO", mx, my, false, false, 13.5f);
    // Crisp active underline on Graphics tab
    pushUiRect(dst.geom, L.graphicsTab.x + 1.0f, L.graphicsTab.y + L.graphicsTab.h - 2.0f, L.graphicsTab.w - 2.0f, 2.0f, kTextPrimary);

    dst.textAt(p.x + 24.0f, L.presetBtns[0].y + 8.0f, 13.5f, "QUALITY PRESET", kTextSecondary);
    const std::array<const char*, 4> pLabels{"LOW", "MEDIUM", "HIGH", "ULTRA"};
    for (std::size_t i = 0U; i < 4U; ++i) {
        dst.button(L.presetBtns[i], pLabels[i], mx, my, static_cast<std::size_t>(gs.preset) == i, true, 13.5f);
    }
    pushUiDivider(dst.geom, p.x + 24.0f, L.presetBtns[0].y + 44.0f, p.w - 48.0f, 0.12f);

    // Subtle vertical divider separating the two option columns
    pushUiRect(
        dst.geom,
        p.x + p.w * 0.5f,
        L.presetBtns[0].y + 52.0f,
        1.0f,
        (L.resetBtn.y - 20.0f) - (L.presetBtns[0].y + 52.0f),
        glm::vec4{1.0f, 1.0f, 1.0f, 0.10f});

    char valBuf[48]{};
    std::snprintf(valBuf, sizeof(valBuf), "%d CHUNKS (%d M)", gs.renderDistanceChunks, gs.renderDistanceChunks * kChunkSize);
    dst.slider(L.renderDistTrack, "RENDER DISTANCE", valBuf, static_cast<f32>(gs.renderDistanceChunks - 8) / 16.0f);

    dst.textAt(L.lodToggleBtn.x, L.lodToggleBtn.y - 16.0f, 12.5f, "DISTANT LOD SYSTEM", kTextSecondary);
    dst.button(L.lodToggleBtn, gs.lodEnabled ? "ENABLED" : "DISABLED", mx, my, gs.lodEnabled, true, 13.5f);

    std::snprintf(valBuf, sizeof(valBuf), "%.1f KM", static_cast<double>(gs.lodDistanceKm));
    dst.slider(L.lodHorizonTrack, "LOD HORIZON DISTANCE", valBuf, (gs.lodDistanceKm - 1.5f) / 8.5f, gs.lodEnabled);

    dst.textAt(L.lodStyleBtn.x, L.lodStyleBtn.y - 16.0f, 12.5f, "LOD TERRAIN STYLE", gs.lodEnabled ? kTextSecondary : kTextMuted);
    dst.button(L.lodStyleBtn, lodStyleLabel(gs.lodStyle), mx, my, false, gs.lodEnabled, 13.5f);

    dst.textAt(L.lodTreesBtn.x, L.lodTreesBtn.y - 16.0f, 12.5f, "DISTANT LOD TREES", gs.lodEnabled ? kTextSecondary : kTextMuted);
    dst.button(L.lodTreesBtn, lodTreeQualityLabel(gs.lodTreeQuality), mx, my, false, gs.lodEnabled, 13.5f);

    dst.textAt(L.shadowQualityBtn.x, L.shadowQualityBtn.y - 16.0f, 12.5f, "SUN SHADOW QUALITY", kTextSecondary);
    dst.button(L.shadowQualityBtn, shadowQualityLabel(gs.shadowQuality), mx, my, false, true, 13.5f);

    std::snprintf(valBuf, sizeof(valBuf), "%.0f M", static_cast<double>(gs.grassDistanceM));
    dst.slider(L.grassDistTrack, "GRASS & FLORA DISTANCE", valBuf, (gs.grassDistanceM - 80.0f) / 360.0f);

    std::snprintf(valBuf, sizeof(valBuf), "%.0f DEG", static_cast<double>(gs.fovDeg));
    dst.slider(L.fovTrack, "FIELD OF VIEW (FOV)", valBuf, (gs.fovDeg - 55.0f) / 50.0f);

    dst.textAt(L.fogDensityBtn.x, L.fogDensityBtn.y - 16.0f, 12.5f, "ATMOSPHERIC FOG & MIST", kTextSecondary);
    dst.button(L.fogDensityBtn, fogDensityLabel(gs.fogDensity), mx, my, false, true, 13.5f);

    dst.textAt(L.vsyncBtn.x, L.vsyncBtn.y - 16.0f, 12.5f, "VSYNC", kTextSecondary);
    dst.button(L.vsyncBtn, vsyncModeLabel(gs.vsync), mx, my, false, true, 13.5f);

    dst.textAt(L.displayModeBtn.x, L.displayModeBtn.y - 16.0f, 12.5f, "DISPLAY MODE", kTextSecondary);
    dst.button(L.displayModeBtn, displayModeLabel(gs.displayMode), mx, my, false, true, 13.5f);

    pushUiDivider(dst.geom, p.x + 24.0f, L.resetBtn.y - 12.0f, p.w - 48.0f, 0.16f);
    dst.button(L.resetBtn, "RESET DEFAULTS", mx, my, false, true, 14.0f);
    dst.textCentered(p.x + p.w * 0.5f, L.resetBtn.y + 13.0f, 12.0f, "CHANGES APPLY LIVE & SAVE TO SETTINGS.JSON", kTextMuted);
    dst.button(L.backBtn, "BACK", mx, my, false, true, 15.0f);
}

void formatTimeOfDay(f32 timeOfDay01, char* outBuf, std::size_t bufSize, const char*& outPeriod, bool& outIsNight) noexcept {
    // 0.00 = 06:00 sunrise, 0.25 = 12:00 noon, 0.50 = 18:00 sunset, 0.75 = 00:00 midnight
    f32 hours = std::fmod(timeOfDay01 * 24.0f + 6.0f, 24.0f);
    if (hours < 0.0f) hours += 24.0f;
    const int hh = static_cast<int>(std::floor(hours)) % 24;
    const int mm = static_cast<int>(std::floor((hours - std::floor(hours)) * 60.0f)) % 60;
    std::snprintf(outBuf, bufSize, "%02d:%02d", hh, mm);
    if (hh >= 5 && hh < 8) {
        outPeriod = "DAWN";
        outIsNight = false;
    } else if (hh >= 8 && hh < 17) {
        outPeriod = "DAY";
        outIsNight = false;
    } else if (hh >= 17 && hh < 20) {
        outPeriod = "DUSK";
        outIsNight = false;
    } else {
        outPeriod = "NIGHT";
        outIsNight = true;
    }
}

} // namespace

void UiComposer::composeMenu(
    const UiFontAtlas& font,
    int fbW,
    int fbH,
    const MenuUiState& menu,
    const UiBackendBadgeInfo& badge,
    UiFrameData& out) {
    out.clear();
    if (fbW <= 0 || fbH <= 0) {
        return;
    }

    LayerTarget base{out.baseGeom, out.baseText, out.baseToolIcons, font, badge.hasScaffoldModel};
    const f32 wf = static_cast<f32>(fbW);
    const f32 hf = static_cast<f32>(fbH);
    const f32 mx = menu.mouseX;
    const f32 my = menu.mouseY;

    if (menu.mode == MenuScreenMode::MainMenu) {
        pushUiGradRect(base.geom, 0.0f, 0.0f, wf, hf, kMenuWallTop, kMenuWallBot);
        // Subtle editorial vignette frame
        pushUiBorderRect(base.geom, 14.0f, 14.0f, wf - 28.0f, hf - 28.0f, 1.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.06f});

        const MainMenuLayout L = computeMainMenuLayout(fbW, fbH);
        const UiRect& p = L.panel;
        pushUiGlassPanel(base.geom, p.x, p.y, p.w, p.h, false, true);

        base.textCentered(p.x + p.w * 0.5f, p.y + 24.0f, 30.0f, "VOXEL ENGINE", kTextPrimary);
        const std::string sub = menu.activeCharacterLabel.empty()
            ? std::string("PROCEDURAL VOXEL SURVIVAL WORLD")
            : ("CHARACTER  |  " + menu.activeCharacterLabel);
        base.textCentered(p.x + p.w * 0.5f, p.y + 62.0f, 13.0f, sub, kTextSecondary);
        pushUiDivider(base.geom, p.x + 28.0f, p.y + 84.0f, p.w - 56.0f, 0.18f);

        base.button(L.singlePlayerBtn, "SINGLE PLAYER", mx, my, false, true, 16.0f);
        base.button(L.charactersBtn, "CHARACTERS", mx, my, false, true, 15.5f);
        base.button(L.multiPlayerBtn, "MULTIPLAYER", mx, my, false, true, 15.5f);
        base.button(L.schematicBtn, "SCHEMATICS", mx, my, false, true, 15.5f);
        base.button(L.optionsBtn, "OPTIONS", mx, my, false, true, 15.5f);
        base.button(L.exitBtn, "EXIT", mx, my, false, true, 15.5f);

        // Subtle hardware & backend footer pill bottom-right
        if (!badge.backendName.empty()) {
            const std::string foot = badge.backendName + (badge.deviceName.empty() ? "" : ("  |  " + badge.deviceName));
            const f32 fw = font.measureWidth(foot, 12.0f) + 20.0f;
            pushUiGlassPanel(base.geom, wf - fw - 22.0f, hf - 42.0f, fw, 24.0f, false, false);
            base.textAt(wf - fw - 12.0f, hf - 35.0f, 12.0f, foot, kTextSecondary);
        }
        return;
    }

    if (menu.mode == MenuScreenMode::LoadingWorld) {
        pushUiGradRect(base.geom, 0.0f, 0.0f, wf, hf, kMenuWallTop, kMenuWallBot);
        constexpr f32 kPw = 540.0f;
        constexpr f32 kPh = 166.0f;
        const f32 px = (wf - kPw) * 0.5f;
        const f32 py = (hf - kPh) * 0.5f;
        pushUiGlassPanel(base.geom, px, py, kPw, kPh, true, true);

        const f32 prog = std::clamp(menu.loadingProgress, 0.0f, 1.0f);
        char pctBuf[16]{};
        std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(std::lround(prog * 100.0f)));
        base.textAt(px + 24.0f, py + 22.0f, 22.0f, menu.loadingTitle, kTextPrimary);
        base.textRight(px + kPw - 24.0f, py + 24.0f, 20.0f, pctBuf, kTextPrimary);
        pushUiDivider(base.geom, px + 24.0f, py + 52.0f, kPw - 48.0f, 0.14f);

        base.textAt(px + 24.0f, py + 64.0f, 14.0f, menu.loadingStage, kTextSecondary);

        const f32 bw = kPw - 48.0f;
        const f32 by = py + 94.0f;
        pushUiRect(base.geom, px + 24.0f, by, bw, 14.0f, kTrackBg);
        const f32 fillW = (bw - 4.0f) * prog;
        if (fillW > 1.0f) {
            pushUiGradRect(base.geom, px + 26.0f, by + 2.0f, fillW, 10.0f, kTextPrimary, glm::vec4{0.78f, 0.78f, 0.82f, 0.90f});
            pushUiRect(base.geom, px + 26.0f + fillW - 2.0f, by + 1.0f, 2.0f, 12.0f, glm::vec4{1.0f, 1.0f, 1.0f, 1.0f});
        }
        pushUiBorderRect(base.geom, px + 24.0f, by, bw, 14.0f, 1.0f, kBorder);

        if (!menu.loadingDetail.empty()) {
            base.textAt(px + 24.0f, py + 122.0f, 12.5f, menu.loadingDetail, kTextMuted);
        }
        if (menu.loadedChunks > 0U || menu.loadedTrees > 0U) {
            char statBuf[128]{};
            std::snprintf(
                statBuf,
                sizeof(statBuf),
                "CHUNKS %u/%u   |   WATER %u   |   TREES %u",
                menu.loadedChunks,
                std::max(1U, menu.targetChunks),
                menu.loadedWaterColumns,
                menu.loadedTrees);
            base.textAt(px + 24.0f, py + 140.0f, 11.5f, statBuf, kTextMuted);
        }
        return;
    }

    if (menu.mode == MenuScreenMode::Options) {
        composeOptionsPanel(base, fbW, fbH, menu, badge, false);
        return;
    }

    if (menu.mode == MenuScreenMode::SinglePlayerWorlds) {
        pushUiGradRect(base.geom, 0.0f, 0.0f, wf, hf, kMenuWallTop, kMenuWallBot);
        const SinglePlayerLayout L = computeSinglePlayerLayout(fbW, fbH);
        const UiRect& p = L.panel;
        pushUiGlassPanel(base.geom, p.x, p.y, p.w, p.h, false, true);

        const std::string charLbl = menu.activeCharacterLabel.empty()
            ? std::string("CHARACTER")
            : ("SKIN: " + menu.activeCharacterLabel);
        base.button(L.changeCharBtn, charLbl, mx, my, false, true, 12.5f);
        base.textCentered(p.x + p.w * 0.5f + 42.0f, p.y + 20.0f, 22.0f, "SINGLE PLAYER", kTextPrimary);

        char cntBuf[48]{};
        std::snprintf(cntBuf, sizeof(cntBuf), "%zu WORLD%s", menu.worldList.size(), menu.worldList.size() == 1U ? "" : "S");
        base.textRight(p.x + p.w - 22.0f, p.y + 26.0f, 12.5f, cntBuf, kTextMuted);
        pushUiDivider(base.geom, p.x + 22.0f, p.y + 56.0f, p.w - 44.0f, 0.16f);

        if (menu.worldList.empty()) {
            const UiRect emptyBox{p.x + 22.0f, p.y + 68.0f, p.w - 44.0f, 300.0f};
            pushUiRect(base.geom, emptyBox.x, emptyBox.y, emptyBox.w, emptyBox.h, kSlotEmpty);
            pushUiBorderRect(base.geom, emptyBox.x, emptyBox.y, emptyBox.w, emptyBox.h, 1.0f, kBorderSubtle);
            base.textCentered(emptyBox.x + emptyBox.w * 0.5f, emptyBox.y + 118.0f, 18.0f, "NO SAVED WORLDS YET", kTextPrimary);
            base.textCentered(emptyBox.x + emptyBox.w * 0.5f, emptyBox.y + 148.0f, 13.5f, "CLICK CREATE NEW WORLD BELOW TO BEGIN", kTextSecondary);
        } else {
            const std::size_t startIdx = static_cast<std::size_t>(std::max(menu.worldListScroll, 0));
            for (std::size_t i = 0U; i < SinglePlayerLayout::kMaxVisible; ++i) {
                const UiRect& r = L.rows[i];
                const std::size_t wi = startIdx + i;
                if (wi >= menu.worldList.size()) {
                    pushUiRect(base.geom, r.x, r.y, r.w, r.h, kSlotEmpty);
                    pushUiBorderRect(base.geom, r.x, r.y, r.w, r.h, 1.0f, kBorderSubtle);
                    continue;
                }
                const auto& w = menu.worldList[wi];
                const bool sel = (static_cast<i32>(wi) == menu.selectedWorldIndex);
                const bool hov = r.contains(mx, my);
                pushUiGradRect(
                    base.geom,
                    r.x,
                    r.y,
                    r.w,
                    r.h,
                    sel ? kBtnActiveTop : (hov ? kBtnHoverTop : kBtnDefaultTop),
                    sel ? kBtnActiveBot : (hov ? kBtnHoverBot : kBtnDefaultBot));
                pushUiBorderRect(base.geom, r.x, r.y, r.w, r.h, sel ? 1.5f : 1.0f, sel ? kBorderActive : (hov ? kBorderHover : kBorder));
                if (sel || hov) {
                    pushUiRect(base.geom, r.x + 1.0f, r.y + 3.0f, 3.0f, r.h - 6.0f, sel ? kTextPrimary : glm::vec4{1.0f, 1.0f, 1.0f, 0.58f});
                }
                base.textAt(r.x + 14.0f, r.y + 9.0f, 16.0f, w.name, kTextPrimary);
                base.textAt(r.x + 14.0f, r.y + 31.0f, 12.5f, w.subtitle, kTextSecondary);
            }
        }

        base.button(L.playBtn, "PLAY SELECTED", mx, my, false, menu.selectedWorldIndex >= 0, 15.0f);
        base.button(L.createBtn, "CREATE NEW WORLD", mx, my, false, true, 15.0f);
        base.button(L.deleteBtn, menu.confirmDeleteWorld ? "CONFIRM DELETE" : "DELETE WORLD", mx, my, menu.confirmDeleteWorld, menu.selectedWorldIndex >= 0, 14.0f);
        base.button(L.backBtn, "BACK", mx, my, false, true, 14.5f);
        return;
    }

    if (menu.mode == MenuScreenMode::CreateWorld) {
        pushUiGradRect(base.geom, 0.0f, 0.0f, wf, hf, kMenuWallTop, kMenuWallBot);
        const CreateWorldLayout L = computeCreateWorldLayout(fbW, fbH);
        const UiRect& p = L.panel;
        pushUiGlassPanel(base.geom, p.x, p.y, p.w, p.h, false, true);

        base.textAt(p.x + 24.0f, p.y + 20.0f, 22.0f, "CREATE NEW WORLD", kTextPrimary);
        pushUiDivider(base.geom, p.x + 24.0f, p.y + 50.0f, p.w - 48.0f, 0.16f);

        const bool blink = (std::fmod(menu.timeSec, 1.0f) < 0.55f);
        base.textAt(L.nameBox.x, L.nameBox.y - 17.0f, 12.5f, "WORLD NAME", kTextSecondary);
        std::string nameLbl = menu.createWorldName.empty() ? "NEW WORLD" : std::string(menu.createWorldName);
        if (menu.createWorldFocusedField == 0 && blink) nameLbl += "_";
        base.button(L.nameBox, nameLbl, mx, my, menu.createWorldFocusedField == 0, true, 15.0f);

        base.button(L.survivalBtn, "SURVIVAL", mx, my, menu.createWorldMode == GameMode::Survival, true, 14.5f);
        base.button(L.creativeBtn, "CREATIVE", mx, my, menu.createWorldMode == GameMode::Creative, true, 14.5f);
        base.button(L.normalTypeBtn, "CONTINENT", mx, my, !menu.createWorldFlat, true, 14.5f);
        base.button(L.flatTypeBtn, "FLAT WORLD", mx, my, menu.createWorldFlat, true, 14.5f);

        base.textAt(L.seedBox.x, L.seedBox.y - 17.0f, 12.5f, "SEED (OPTIONAL)", kTextSecondary);
        std::string seedLbl = menu.createWorldSeed.empty() ? "RANDOM" : std::string(menu.createWorldSeed);
        if (menu.createWorldFocusedField == 1 && blink) seedLbl += "_";
        base.button(L.seedBox, seedLbl, mx, my, menu.createWorldFocusedField == 1, true, 14.5f);

        base.button(L.createBtn, "CREATE & PLAY", mx, my, false, true, 15.5f);
        base.button(L.cancelBtn, "CANCEL", mx, my, false, true, 15.0f);
        return;
    }

    if (menu.mode == MenuScreenMode::CharacterSelect) {
        pushUiGradRect(base.geom, 0.0f, 0.0f, wf, hf, kMenuWallTop, kMenuWallBot);
        const CharacterSelectLayout L = computeCharacterSelectLayout(fbW, fbH);
        const UiRect& p = L.panel;
        pushUiGlassPanel(base.geom, p.x, p.y, p.w, p.h, false, true);

        base.textAt(p.x + 22.0f, p.y + 18.0f, 22.0f, "SELECT CHARACTER", kTextPrimary);
        pushUiDivider(base.geom, p.x + 22.0f, p.y + 48.0f, p.w - 44.0f, 0.16f);

        // Framed 3D character preview stage with subtle studio pedestal floor
        pushUiGradRect(base.geom, L.previewBox.x, L.previewBox.y, L.previewBox.w, L.previewBox.h, glm::vec4{0.045f, 0.052f, 0.070f, 0.92f}, glm::vec4{0.018f, 0.020f, 0.028f, 0.96f});
        pushUiBorderRect(base.geom, L.previewBox.x, L.previewBox.y, L.previewBox.w, L.previewBox.h, 1.0f, kBorder);
        pushUiCornerTicks(base.geom, L.previewBox.x, L.previewBox.y, L.previewBox.w, L.previewBox.h, 8.0f, 1.25f, kCornerTick);

        base.button(L.rotateLeftBtn, "< ROTATE", mx, my, false, true, 13.0f);
        base.button(L.rotateRightBtn, "ROTATE >", mx, my, false, true, 13.0f);

        for (std::size_t i = 0U; i < CharacterSelectLayout::kMaxVisible; ++i) {
            const UiRect& r = L.rows[i];
            const std::size_t ci = static_cast<std::size_t>(std::max(menu.characterListScroll, 0)) + i;
            if (ci >= menu.characterList.size()) {
                pushUiRect(base.geom, r.x, r.y, r.w, r.h, kSlotEmpty);
                pushUiBorderRect(base.geom, r.x, r.y, r.w, r.h, 1.0f, kBorderSubtle);
                continue;
            }
            const auto& ch = menu.characterList[ci];
            const bool sel = (static_cast<i32>(ci) == menu.selectedCharacterIndex);
            const bool hov = r.contains(mx, my);
            pushUiGradRect(
                base.geom,
                r.x,
                r.y,
                r.w,
                r.h,
                sel ? kBtnActiveTop : (hov ? kBtnHoverTop : kBtnDefaultTop),
                sel ? kBtnActiveBot : (hov ? kBtnHoverBot : kBtnDefaultBot));
            pushUiBorderRect(base.geom, r.x, r.y, r.w, r.h, sel ? 1.5f : 1.0f, sel ? kBorderActive : (hov ? kBorderHover : kBorder));
            if (sel || hov) {
                pushUiRect(base.geom, r.x + 1.0f, r.y + 3.0f, 3.0f, r.h - 6.0f, sel ? kTextPrimary : glm::vec4{1.0f, 1.0f, 1.0f, 0.58f});
            }
            base.textAt(r.x + 14.0f, r.y + 10.0f, 16.0f, ch.name, kTextPrimary);
            char subBuf[64]{};
            std::snprintf(subBuf, sizeof(subBuf), "%s  |  %s", ch.bodyType == BodyType::Female ? "FEMALE" : "MALE", hairStyleName(ch.hairStyleIdx));
            base.textAt(r.x + 14.0f, r.y + 32.0f, 12.0f, subBuf, kTextSecondary);
        }

        base.button(L.continueBtn, menu.characterSelectForPlay ? "CONTINUE TO WORLDS" : "DONE", mx, my, false, !menu.characterList.empty(), 14.5f);
        base.button(L.createBtn, "NEW CHARACTER", mx, my, false, true, 14.0f);
        base.button(L.editBtn, "EDIT", mx, my, false, !menu.characterList.empty(), 14.0f);
        base.button(L.deleteBtn, menu.confirmDeleteCharacter ? "CONFIRM" : "DELETE", mx, my, menu.confirmDeleteCharacter, menu.characterList.size() > 1U, 14.0f);
        base.button(L.backBtn, "BACK", mx, my, false, true, 14.0f);

        if (menu.selectedCharacterIndex >= 0 &&
            static_cast<std::size_t>(menu.selectedCharacterIndex) < menu.characterList.size()) {
            const CharacterProfile& cp = menu.characterList[static_cast<std::size_t>(menu.selectedCharacterIndex)];
            out.charPreview = UiCharacterPreviewReq{
                L.previewBox,
                cp.bodyType,
                cp.hairStyleIdx,
                hairColorRgb(cp.hairColorIdx),
                mx,
                my,
                menu.timeSec,
                HotbarItem{},
                {},
                glm::vec3{1.0f},
                menu.previewYawDeg,
            };
        }
        return;
    }

    if (menu.mode == MenuScreenMode::CharacterCreator) {
        pushUiGradRect(base.geom, 0.0f, 0.0f, wf, hf, kMenuWallTop, kMenuWallBot);
        const CharacterCreatorLayout L = computeCharacterCreatorLayout(fbW, fbH);
        const auto& ch = menu.editingCharacter;
        const UiRect& p = L.panel;
        pushUiGlassPanel(base.geom, p.x, p.y, p.w, p.h, false, true);

        base.textAt(p.x + 20.0f, p.y + 16.0f, 22.0f, "CHARACTER CREATOR", kTextPrimary);
        pushUiDivider(base.geom, p.x + 20.0f, p.y + 46.0f, p.w - 40.0f, 0.16f);

        pushUiGradRect(base.geom, L.previewBox.x, L.previewBox.y, L.previewBox.w, L.previewBox.h, glm::vec4{0.045f, 0.052f, 0.070f, 0.92f}, glm::vec4{0.018f, 0.020f, 0.028f, 0.96f});
        pushUiBorderRect(base.geom, L.previewBox.x, L.previewBox.y, L.previewBox.w, L.previewBox.h, 1.0f, kBorder);
        pushUiCornerTicks(base.geom, L.previewBox.x, L.previewBox.y, L.previewBox.w, L.previewBox.h, 8.0f, 1.25f, kCornerTick);

        base.button(L.rotateLeftBtn, "<", mx, my, false, true, 14.5f);
        base.button(L.rotateRightBtn, ">", mx, my, false, true, 14.5f);

        const bool blink = (std::fmod(menu.timeSec, 1.0f) < 0.55f);
        std::string cName = ch.name.empty() ? "SURVIVOR" : ch.name;
        if (menu.creatorNameFocused && blink) cName += "_";
        base.button(L.nameBox, cName, mx, my, menu.creatorNameFocused, true, 14.5f);
        base.button(L.maleBtn, "MALE", mx, my, ch.bodyType == BodyType::Male, true, 14.0f);
        base.button(L.femaleBtn, "FEMALE", mx, my, ch.bodyType == BodyType::Female, true, 14.0f);
        base.button(L.randomizeBtn, "RANDOMIZE", mx, my, false, true, 14.0f);

        auto drawSwatchRow = [&](const auto& rects, auto colorFn, u8 selected) {
            for (std::size_t i = 0U; i < rects.size(); ++i) {
                const UiRect& r = rects[i];
                const glm::vec3 col = colorFn(static_cast<u8>(i));
                const bool sel = (i == selected);
                const bool hov = r.contains(mx, my);
                pushUiRect(base.geom, r.x, r.y, r.w, r.h, glm::vec4{col, 1.0f});
                if (sel) {
                    pushUiBorderRect(base.geom, r.x - 1.0f, r.y - 1.0f, r.w + 2.0f, r.h + 2.0f, 2.0f, kTextPrimary);
                    pushUiBorderRect(base.geom, r.x + 1.0f, r.y + 1.0f, r.w - 2.0f, r.h - 2.0f, 1.0f, glm::vec4{0.0f, 0.0f, 0.0f, 0.80f});
                } else {
                    pushUiBorderRect(base.geom, r.x, r.y, r.w, r.h, 1.0f, hov ? kBorderHover : kBorder);
                }
            }
        };

        base.textAt(L.skinSwatches[0].x, L.skinSwatches[0].y - 16.0f, 12.0f, "SKIN TONE", kTextSecondary);
        drawSwatchRow(L.skinSwatches, skinToneColor, ch.skinToneIdx);

        auto drawStyleRow = [&](const UiRect& prevB, const UiRect& nextB, std::string_view title, std::string_view val) {
            base.textAt(prevB.x, prevB.y - 16.0f, 12.0f, title, kTextSecondary);
            base.button(prevB, "<", mx, my, false, true, 14.0f);
            base.button(nextB, ">", mx, my, false, true, 14.0f);
            const f32 midX = prevB.x + prevB.w;
            const f32 midW = nextB.x - midX;
            pushUiRect(base.geom, midX, prevB.y, midW, prevB.h, kTrackBg);
            pushUiBorderRect(base.geom, midX, prevB.y, midW, prevB.h, 1.0f, kBorderSubtle);
            base.textCentered(midX + midW * 0.5f, prevB.y + (prevB.h - font.measureHeight(13.0f)) * 0.5f, 13.0f, val, kTextPrimary);
        };

        drawStyleRow(L.eyePrevBtn, L.eyeNextBtn, "EYES", eyeStyleName(ch.eyeStyleIdx));
        drawSwatchRow(L.eyeSwatches, eyeColorRgb, ch.eyeColorIdx);
        drawStyleRow(L.hairPrevBtn, L.hairNextBtn, "HAIRSTYLE (3D)", hairStyleName(ch.hairStyleIdx));
        drawSwatchRow(L.hairSwatches, hairColorRgb, ch.hairColorIdx);
        drawStyleRow(L.topPrevBtn, L.topNextBtn, "SHIRT / TOP", topStyleName(ch.topStyleIdx));
        drawSwatchRow(L.topSwatches, clothColorRgb, ch.topColorIdx);
        drawStyleRow(L.bottomPrevBtn, L.bottomNextBtn, "PANTS / BOTTOM", bottomStyleName(ch.bottomStyleIdx));
        drawSwatchRow(L.bottomSwatches, clothColorRgb, ch.bottomColorIdx);
        drawStyleRow(L.bootsPrevBtn, L.bootsNextBtn, "BOOTS", bootsStyleName(ch.bootsStyleIdx));
        drawSwatchRow(L.bootsSwatches, clothColorRgb, ch.bootsColorIdx);
        drawStyleRow(L.accPrevBtn, L.accNextBtn, "ACCESSORY", accessoryStyleName(ch.accessoryIdx));

        base.button(L.saveBtn, "SAVE CHARACTER", mx, my, false, true, 15.0f);
        base.button(L.cancelBtn, "CANCEL", mx, my, false, true, 15.0f);

        out.charPreview = UiCharacterPreviewReq{
            L.previewBox,
            ch.bodyType,
            ch.hairStyleIdx,
            hairColorRgb(ch.hairColorIdx),
            mx,
            my,
            menu.timeSec,
            HotbarItem{},
            {},
            glm::vec3{1.0f},
            menu.previewYawDeg,
        };
        return;
    }

    if (menu.mode == MenuScreenMode::MultiPlayer) {
        pushUiGradRect(base.geom, 0.0f, 0.0f, wf, hf, kMenuWallTop, kMenuWallBot);
        const MultiPlayerLayout L = computeMultiPlayerLayout(fbW, fbH);
        const UiRect& p = L.panel;
        pushUiGlassPanel(base.geom, p.x, p.y, p.w, p.h, false, true);
        base.textCentered(p.x + p.w * 0.5f, p.y + 30.0f, 22.0f, "MULTIPLAYER", kTextPrimary);
        pushUiDivider(base.geom, p.x + 28.0f, p.y + 62.0f, p.w - 56.0f, 0.16f);
        base.textCentered(p.x + p.w * 0.5f, p.y + 98.0f, 14.5f, "COMING IN A FUTURE UPDATE", kTextSecondary);
        base.button(L.backBtn, "BACK", mx, my, false, true, 15.0f);
        return;
    }
}

void UiComposer::composeHud(
    const UiFontAtlas& font,
    int fbW,
    int fbH,
    const glm::vec3& cameraWorldPos,
    const glm::vec3& cameraForward,
    const glm::mat4& viewProj,
    const PerfStats& perfStats,
    const SkyFrameState& sky,
    const WaterForceSample& hudWaterSample,
    const WindSample& hudWind,
    const ThermoSample& hudThermo,
    const HotbarState& hotbar,
    BiomeId hudBiome,
    const std::optional<BlockHit>& targetedBlock,
    const std::optional<SoilData>& targetedSoil,
    const PlayerRenderState& playerState,
    const MenuUiState& pauseOverlay,
    std::span<const SkeletonRenderInstance> skeletons,
    std::span<const FloatingCombatTextRender> floatingCombatTexts,
    const UiBackendBadgeInfo& badge,
    UiFrameData& out) {
    out.clear();
    if (fbW <= 0 || fbH <= 0) {
        return;
    }
    if (pauseOverlay.mode == MenuScreenMode::LoadingWorld) {
        composeMenu(font, fbW, fbH, pauseOverlay, badge, out);
        return;
    }

    LayerTarget base{out.baseGeom, out.baseText, out.baseToolIcons, font, badge.hasScaffoldModel};
    LayerTarget over{out.overlayGeom, out.overlayText, out.overlayToolIcons, font, badge.hasScaffoldModel};

    const f32 wf = static_cast<f32>(fbW);
    const f32 hf = static_cast<f32>(fbH);
    const f32 cx = wf * 0.5f;
    const f32 cy = hf * 0.5f;
    const f32 mx = pauseOverlay.mouseX;
    const f32 my = pauseOverlay.mouseY;
    const glm::vec3 paintTip = playerState.paintBrushTipColor;

    // Damage vignette flash
    if (pauseOverlay.damageFlashAlpha > 0.01f) {
        pushUiRect(base.geom, 0.0f, 0.0f, wf, hf, glm::vec4{0.68f, 0.05f, 0.05f, pauseOverlay.damageFlashAlpha * 0.42f});
    }

    // World-projected Skeleton Warrior HP bars + Floating Combat Damage Numbers
    auto projectWorld = [&](const glm::vec3& wp, f32& outX, f32& outY) noexcept -> bool {
        const glm::vec4 clip = viewProj * glm::vec4{wp, 1.0f};
        if (clip.w <= 0.12f) return false;
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        if (ndc.x < -1.15f || ndc.x > 1.15f || ndc.y < -1.15f || ndc.y > 1.15f || ndc.z < -1.0f || ndc.z > 1.0f) return false;
        outX = (ndc.x * 0.5f + 0.5f) * wf;
        outY = (0.5f - ndc.y * 0.5f) * hf;
        return true;
    };
    if (pauseOverlay.mode == MenuScreenMode::None) {
        for (const SkeletonRenderInstance& sk : skeletons) {
            const f32 dist = glm::length(sk.worldPos - cameraWorldPos);
            if (dist > 22.0f) continue;
            f32 sx = 0.0f, sy = 0.0f;
            if (!projectWorld(sk.worldPos + glm::vec3{0.0f, 2.26f, 0.0f}, sx, sy)) continue;
            const f32 dScale = std::clamp(1.12f - (dist - 4.0f) * 0.028f, 0.72f, 1.06f);
            const f32 barW = 90.0f * dScale;
            const f32 barH = 7.0f * dScale;
            const f32 bx = sx - barW * 0.5f;
            const f32 by = sy;
            const f32 hpF = std::clamp(sk.hpFrac, 0.0f, 1.0f);

            char hpLbl[48]{};
            std::snprintf(hpLbl, sizeof(hpLbl), "%.0f / %.0f", static_cast<double>(std::ceil(std::max(0.0f, sk.hp))), static_cast<double>(std::max(1.0f, sk.maxHp)));
            base.textCentered(sx, by - 16.0f * dScale, 12.5f * dScale, hpLbl, kTextPrimary, true);
            pushUiGlassPanel(base.geom, bx - 2.0f, by - 2.0f, barW + 4.0f, barH + 4.0f, true, false);
            const glm::vec4 hpCol = (sk.hitFlash01 > 0.1f)
                ? glm::vec4{1.0f, 0.92f, 0.65f, 0.98f}
                : glm::mix(kAccentDanger, kTextPrimary, hpF);
            if (hpF > 0.001f) {
                pushUiRect(base.geom, bx, by, barW * hpF, barH, hpCol);
            }
        }
    }
    for (const auto& fct : floatingCombatTexts) {
        if (fct.text.empty() || fct.color.a <= 0.01f) continue;
        f32 sx = 0.0f, sy = 0.0f;
        if (!projectWorld(fct.worldPos, sx, sy)) continue;
        const f32 px = std::clamp(fct.scale * 9.5f, 15.0f, 32.0f);
        base.textCentered(sx, sy, px, fct.text, fct.color, true);
    }

    if (!pauseOverlay.hideHud) {
        // =====================================================================
        // 1. Tactical Shadowed Crosshair + Combat Parry Telegraph + Fishing HUD
        // =====================================================================
        if (pauseOverlay.mode == MenuScreenMode::None &&
            !pauseOverlay.paintMenuOpen &&
            !pauseOverlay.worldMapOpen &&
            !pauseOverlay.radialWheelOpen &&
            !pauseOverlay.topDownArchitectActive) {
            constexpr f32 kArm = 7.0f;
            constexpr f32 kGap = 2.0f;
            constexpr f32 kThick = 2.0f;
            // Subtle 1px dark outline makes crosshair razor-clear on bright snow & dark caves alike
            const glm::vec4 outC{0.0f, 0.0f, 0.0f, 0.68f};
            pushUiRect(base.geom, cx - kArm - 1.0f, cy - kThick * 0.5f - 1.0f, (kArm - kGap) + 2.0f, kThick + 2.0f, outC);
            pushUiRect(base.geom, cx + kGap - 1.0f, cy - kThick * 0.5f - 1.0f, (kArm - kGap) + 2.0f, kThick + 2.0f, outC);
            pushUiRect(base.geom, cx - kThick * 0.5f - 1.0f, cy - kArm - 1.0f, kThick + 2.0f, (kArm - kGap) + 2.0f, outC);
            pushUiRect(base.geom, cx - kThick * 0.5f - 1.0f, cy + kGap - 1.0f, kThick + 2.0f, (kArm - kGap) + 2.0f, outC);
            pushUiRect(base.geom, cx - 1.5f, cy - 1.5f, 3.0f, 3.0f, outC);

            pushUiRect(base.geom, cx - kArm, cy - kThick * 0.5f, kArm - kGap, kThick, kTextPrimary);
            pushUiRect(base.geom, cx + kGap, cy - kThick * 0.5f, kArm - kGap, kThick, kTextPrimary);
            pushUiRect(base.geom, cx - kThick * 0.5f, cy - kArm, kThick, kArm - kGap, kTextPrimary);
            pushUiRect(base.geom, cx - kThick * 0.5f, cy + kGap, kThick, kArm - kGap, kTextPrimary);
            pushUiRect(base.geom, cx - 0.8f, cy - 0.8f, 1.6f, 1.6f, kTextPrimary);

            // Combat Parry Telegraph Diamond + Active Parry Window + Expanding Flash Ring
            if (playerState.incomingTelegraph01 > 0.08f) {
                const f32 t = std::clamp(playerState.incomingTelegraph01, 0.0f, 1.0f);
                const bool sweetSpot = (t >= 0.52f);
                const f32 r = 46.0f - 28.0f * t;
                const glm::vec4 col = playerState.incomingIsHeavy
                    ? (sweetSpot ? kAccentDanger : glm::vec4{1.0f, 0.56f, 0.24f, 0.72f})
                    : (sweetSpot ? kAccentWarn : glm::vec4{1.0f, 0.96f, 0.78f, 0.68f});
                const f32 thick = sweetSpot ? 3.0f : 2.0f;
                const glm::vec2 pT{cx, cy - r}, pR{cx + r, cy}, pB{cx, cy + r}, pL{cx - r, cy};
                pushUiThickSegment(base.geom, pT, pR, thick, col);
                pushUiThickSegment(base.geom, pR, pB, thick, col);
                pushUiThickSegment(base.geom, pB, pL, thick, col);
                pushUiThickSegment(base.geom, pL, pT, thick, col);
                if (sweetSpot) {
                    const f32 gl = 12.0f + 16.0f * ((t - 0.52f) / 0.48f);
                    const glm::vec4 starCol{1.0f, 0.98f, 0.86f, 0.96f};
                    pushUiThickSegment(base.geom, {cx - r - gl, cy}, {cx - r + 4.0f, cy}, 2.2f, starCol);
                    pushUiThickSegment(base.geom, {cx + r - 4.0f, cy}, {cx + r + gl, cy}, 2.2f, starCol);
                    pushUiThickSegment(base.geom, {cx, cy - r - gl}, {cx, cy - r + 4.0f}, 2.2f, starCol);
                    pushUiThickSegment(base.geom, {cx, cy + r - 4.0f}, {cx, cy + r + gl}, 2.2f, starCol);

                    const char* cue = playerState.incomingIsHeavy ? "HEAVY! SHIELD / DODGE" : "PARRY! [RMB]";
                    const f32 bw = font.measureWidth(cue, 13.5f) + 20.0f;
                    const f32 bh = 24.0f;
                    pushUiGlassPanel(base.geom, cx - bw * 0.5f, cy - r - bh - 12.0f, bw, bh, true, false, &col);
                    base.textCentered(cx, cy - r - bh - 7.0f, 13.5f, cue, col);
                }
            }
            if (playerState.playerInParryWindow && playerState.playerParryWindowFrac > 0.01f) {
                const f32 br = 19.0f;
                const f32 arm = 8.0f;
                pushUiThickSegment(base.geom, {cx - br, cy - arm}, {cx - br, cy + arm}, 2.6f, kAccentWarn);
                pushUiThickSegment(base.geom, {cx + br, cy - arm}, {cx + br, cy + arm}, 2.6f, kAccentWarn);
                const f32 pw = 52.0f;
                pushUiRect(base.geom, cx - pw * 0.5f, cy + 16.0f, pw, 4.0f, kTrackBg);
                pushUiRect(base.geom, cx - pw * 0.5f, cy + 16.0f, pw * playerState.playerParryWindowFrac, 4.0f, kAccentWarn);
            }
            if (playerState.combatFeedbackFlash > 0.05f) {
                const f32 f = std::clamp(playerState.combatFeedbackFlash, 0.0f, 1.0f);
                const f32 expR = 16.0f + (1.0f - f) * 34.0f;
                const glm::vec4 fCol{playerState.combatFeedbackColor, f * 0.92f};
                pushUiThickSegment(base.geom, {cx, cy - expR}, {cx + expR, cy}, 2.5f, fCol);
                pushUiThickSegment(base.geom, {cx + expR, cy}, {cx, cy + expR}, 2.5f, fCol);
                pushUiThickSegment(base.geom, {cx, cy + expR}, {cx - expR, cy}, 2.5f, fCol);
                pushUiThickSegment(base.geom, {cx - expR, cy}, {cx, cy - expR}, 2.5f, fCol);
            }

            // Fire-Starting / Torch-Dip Hold Bar
            if (playerState.fireAction != FireActionKind::None && playerState.fireActionProgress01 > 0.01f) {
                const f32 p = std::clamp(playerState.fireActionProgress01, 0.0f, 1.0f);
                const char* title = (playerState.fireActionLabel != nullptr) ? playerState.fireActionLabel : "STARTING FIRE";
                char lbl[64]{};
                std::snprintf(lbl, sizeof(lbl), "%s  %d%%", title, static_cast<int>(std::lround(p * 100.0f)));
                const f32 barW = std::max(176.0f, font.measureWidth(lbl, 13.5f) + 26.0f);
                constexpr f32 barH = 32.0f;
                const f32 bx = cx - barW * 0.5f;
                const f32 by = cy + 28.0f;
                pushUiGlassPanel(base.geom, bx, by, barW, barH, false, false);
                base.textCentered(cx, by + 6.0f, 13.5f, lbl, kTextPrimary);
                const glm::vec4 fillCol = glm::mix(kTrackFill, glm::vec4{1.0f, 0.62f, 0.22f, 0.96f}, p);
                pushUiRect(base.geom, bx + 8.0f, by + barH - 8.0f, barW - 16.0f, 4.0f, kTrackBg);
                pushUiRect(base.geom, bx + 8.0f, by + barH - 8.0f, (barW - 16.0f) * p, 4.0f, fillCol);
            }

            // Counter-Direction Fishing Minigame HUD
            if (playerState.heldItem.tool == ToolKind::FishingRod && playerState.fishing.state != FishingState::Idle) {
                const FishingRenderState& fs = playerState.fishing;
                if (fs.state == FishingState::ChargingCast) {
                    const f32 p = std::clamp(fs.castCharge01, 0.0f, 1.0f);
                    char lbl[48]{};
                    std::snprintf(lbl, sizeof(lbl), "CAST POWER  %d%%", static_cast<int>(std::lround(p * 100.0f)));
                    constexpr f32 barW = 200.0f;
                    constexpr f32 barH = 32.0f;
                    const f32 bx = cx - barW * 0.5f;
                    const f32 by = cy + 32.0f;
                    pushUiGlassPanel(base.geom, bx, by, barW, barH, false, false);
                    base.textCentered(cx, by + 6.0f, 13.0f, lbl, kTextPrimary);
                    pushUiRect(base.geom, bx + 8.0f, by + barH - 8.0f, barW - 16.0f, 4.0f, kTrackBg);
                    pushUiRect(base.geom, bx + 8.0f, by + barH - 8.0f, (barW - 16.0f) * p, 4.0f, kTextPrimary);
                } else if (fs.state == FishingState::Biting) {
                    const f32 pulse = 0.72f + 0.28f * std::sin(pauseOverlay.timeSec * 18.0f);
                    const std::string_view biteLbl = "BITE!  PRESS [RMB] TO HOOK!";
                    const f32 bw = font.measureWidth(biteLbl, 15.0f) + 32.0f;
                    constexpr f32 bh = 36.0f;
                    const f32 bx = cx - bw * 0.5f;
                    const f32 by = cy + 32.0f;
                    const glm::vec4 bCol{1.0f, 0.88f, 0.35f, pulse};
                    pushUiGlassPanel(base.geom, bx, by, bw, bh, true, true, &bCol);
                    base.textCentered(cx, by + 8.0f, 15.0f, biteLbl, glm::vec4{1.0f, 0.94f, 0.62f, 0.98f});
                    pushUiRect(base.geom, bx + 8.0f, by + bh - 7.0f, (bw - 16.0f) * std::clamp(fs.biteTimeLeft01, 0.0f, 1.0f), 3.0f, kAccentWarn);
                } else if (fs.state == FishingState::Fighting) {
                    constexpr f32 kPanW = 372.0f;
                    constexpr f32 kPanH = 116.0f;
                    const f32 px = cx - kPanW * 0.5f;
                    const f32 py = cy + 34.0f;
                    const bool critTension = (fs.lineTension01 > 0.78f);
                    const glm::vec4 critBdr{1.0f, 0.34f, 0.30f, 0.75f + 0.25f * std::sin(pauseOverlay.timeSec * 18.0f)};
                    pushUiGlassPanel(base.geom, px, py, kPanW, kPanH, true, true, critTension ? &critBdr : nullptr);

                    char headBuf[96]{};
                    std::snprintf(
                        headBuf,
                        sizeof(headBuf),
                        "[%s] %s  |  %.1f M",
                        fishRarityName(fs.fishRarity),
                        (fs.fishName != nullptr) ? fs.fishName : "FISH",
                        static_cast<double>(fs.fishDistMeters));
                    base.textCentered(cx, py + 8.0f, 13.5f, headBuf, kTextPrimary);

                    const char* dirCue = "HOLD [LMB] TO REEL IN";
                    glm::vec4 cueCol = kTextPrimary;
                    if (fs.pullDir == FishPullDir::Left) {
                        dirCue = (fs.counterQuality01 >= 0.45f)
                            ? "COUNTERING RIGHT  [HOLD LMB]"
                            : (fs.wrongDirection ? "WRONG WAY! TURN RIGHT >>>" : "FISH PULLS LEFT  ->  TURN RIGHT >>>");
                        cueCol = (fs.counterQuality01 >= 0.45f) ? kAccentOk : (fs.wrongDirection ? kAccentDanger : kAccentWarn);
                    } else if (fs.pullDir == FishPullDir::Right) {
                        dirCue = (fs.counterQuality01 >= 0.45f)
                            ? "COUNTERING LEFT  [HOLD LMB]"
                            : (fs.wrongDirection ? "<<< TURN LEFT! WRONG WAY!" : "<<< TURN LEFT  <-  FISH PULLS RIGHT");
                        cueCol = (fs.counterQuality01 >= 0.45f) ? kAccentOk : (fs.wrongDirection ? kAccentDanger : kAccentWarn);
                    } else if (fs.pullDir == FishPullDir::DiveAway) {
                        dirCue = (fs.counterQuality01 >= 0.45f) ? "HOLDING ROD UP  [HOLD LMB]" : "FISH DIVING!  LOOK UP ^^^";
                        cueCol = (fs.counterQuality01 >= 0.45f) ? kAccentOk : kAccentWarn;
                    } else {
                        dirCue = "FISH TIRED!  HOLD [LMB] TO REEL FAST!";
                        cueCol = kAccentOk;
                    }
                    base.textCentered(cx, py + 27.0f, 13.0f, dirCue, cueCol);

                    const f32 trackX = px + 16.0f;
                    const f32 trackY = py + 47.0f;
                    const f32 trackW = kPanW - 32.0f;
                    constexpr f32 trackH = 12.0f;
                    pushUiRect(base.geom, trackX, trackY, trackW, trackH, kTrackBg);
                    pushUiBorderRect(base.geom, trackX, trackY, trackW, trackH, 1.0f, kBorder);

                    auto degToX = [&](f32 deg) noexcept -> f32 {
                        return trackX + std::clamp((deg + 90.0f) / 180.0f, 0.0f, 1.0f) * trackW;
                    };
                    if (fs.pullDir == FishPullDir::Left) {
                        const f32 z0 = degToX(22.0f), z1 = degToX(82.0f);
                        pushUiRect(base.geom, z0, trackY + 1.0f, z1 - z0, trackH - 2.0f, glm::vec4{0.42f, 0.86f, 0.56f, 0.36f});
                    } else if (fs.pullDir == FishPullDir::Right) {
                        const f32 z0 = degToX(-82.0f), z1 = degToX(-22.0f);
                        pushUiRect(base.geom, z0, trackY + 1.0f, z1 - z0, trackH - 2.0f, glm::vec4{0.42f, 0.86f, 0.56f, 0.36f});
                    } else {
                        const f32 z0 = degToX(-35.0f), z1 = degToX(35.0f);
                        pushUiRect(base.geom, z0, trackY + 1.0f, z1 - z0, trackH - 2.0f, glm::vec4{0.42f, 0.86f, 0.56f, 0.26f});
                    }
                    pushUiRect(base.geom, cx - 1.0f, trackY, 2.0f, trackH, glm::vec4{1.0f, 1.0f, 1.0f, 0.32f});
                    const f32 needleX = degToX(fs.aimYawOffsetDeg);
                    pushUiRect(base.geom, needleX - 2.0f, trackY - 2.0f, 4.0f, trackH + 4.0f, cueCol);

                    const f32 dualW = (trackW - 10.0f) * 0.5f;
                    const f32 barY = py + 68.0f;
                    constexpr f32 barH = 17.0f;

                    pushUiRect(base.geom, trackX, barY, dualW, barH, kTrackBg);
                    const glm::vec4 tensCol = (fs.lineTension01 > 0.78f) ? kAccentDanger : ((fs.lineTension01 > 0.50f) ? kAccentWarn : kTrackFill);
                    pushUiRect(base.geom, trackX + 2.0f, barY + 2.0f, (dualW - 4.0f) * std::clamp(fs.lineTension01, 0.0f, 1.0f), barH - 4.0f, tensCol);
                    pushUiBorderRect(base.geom, trackX, barY, dualW, barH, 1.0f, kBorder);
                    char tBuf[32]{};
                    std::snprintf(tBuf, sizeof(tBuf), "TENSION %d%%", static_cast<int>(std::lround(fs.lineTension01 * 100.0f)));
                    base.textAt(trackX + 6.0f, barY + 3.0f, 11.5f, tBuf, kTextPrimary);

                    const f32 stamX = trackX + dualW + 10.0f;
                    pushUiRect(base.geom, stamX, barY, dualW, barH, kTrackBg);
                    pushUiRect(base.geom, stamX + 2.0f, barY + 2.0f, (dualW - 4.0f) * std::clamp(fs.fishStamina01, 0.0f, 1.0f), barH - 4.0f, kAccentOxygen);
                    pushUiBorderRect(base.geom, stamX, barY, dualW, barH, 1.0f, kBorder);
                    char sBuf[32]{};
                    std::snprintf(sBuf, sizeof(sBuf), "STAMINA %d%%", static_cast<int>(std::lround(fs.fishStamina01 * 100.0f)));
                    base.textAt(stamX + 6.0f, barY + 3.0f, 11.5f, sBuf, kTextPrimary);

                    base.textCentered(cx, py + kPanH - 18.0f, 11.0f, "HOLD LMB: REEL  |  TURN OPPOSITE TO TIRE FISH", kTextMuted);
                }
            }
        }

        // =====================================================================
        // 2. Top-Left Sleek Performance Telemetry Card
        // =====================================================================
        {
            constexpr f32 kPx = 14.0f;
            constexpr f32 kPy = 14.0f;
            constexpr f32 kPw = 250.0f;
            constexpr f32 kPh = 82.0f;
            pushUiGlassPanel(base.geom, kPx, kPy, kPw, kPh, false, true);

            char fpsBuf[32]{};
            std::snprintf(fpsBuf, sizeof(fpsBuf), "%.0f FPS", static_cast<double>(perfStats.fps));
            char msBuf[24]{};
            std::snprintf(msBuf, sizeof(msBuf), "%.1f ms", static_cast<double>(perfStats.frameMs));
            base.textAt(kPx + 12.0f, kPy + 9.0f, 17.5f, fpsBuf, kTextPrimary);
            base.textAt(kPx + 88.0f, kPy + 13.0f, 12.0f, msBuf, kTextMuted);
            if (!badge.backendName.empty()) {
                base.textRight(kPx + kPw - 12.0f, kPy + 12.0f, 11.5f, badge.backendName, kTextSecondary);
            }
            pushUiDivider(base.geom, kPx + 12.0f, kPy + 32.0f, kPw - 24.0f, 0.14f);

            char l1[64]{}, l2[64]{};
            std::snprintf(l1, sizeof(l1), "GPU %.2f ms   |   CPU %.1f%%", static_cast<double>(badge.gpuTimeMs), static_cast<double>(perfStats.cpuUsagePercent));
            std::snprintf(l2, sizeof(l2), "RAM %.0f MB   |   VRAM %.0f / %.0f MB", static_cast<double>(perfStats.memoryMb), static_cast<double>(perfStats.vramUsedMb), static_cast<double>(perfStats.vramBudgetMb));
            base.textAt(kPx + 12.0f, kPy + 39.0f, 12.0f, l1, kTextSecondary);
            base.textAt(kPx + 12.0f, kPy + 55.0f, 11.5f, l2, kTextMuted);

            // Subtle VRAM usage micro-bar along bottom edge
            const f32 vramFrac = (perfStats.vramBudgetMb > 1.0f)
                ? std::clamp(perfStats.vramUsedMb / perfStats.vramBudgetMb, 0.0f, 1.0f)
                : 0.0f;
            pushUiRect(base.geom, kPx + 12.0f, kPy + kPh - 9.0f, kPw - 24.0f, 3.0f, kTrackBg);
            pushUiRect(base.geom, kPx + 12.0f, kPy + kPh - 9.0f, (kPw - 24.0f) * vramFrac, 3.0f, glm::vec4{0.82f, 0.82f, 0.86f, 0.72f});
        }

        // =====================================================================
        // 3. Top-Right Environment, Clock, Season & Wind Compass Card
        // =====================================================================
        {
            const bool inWater = (hudWaterSample.depth > 0.05f);
            constexpr f32 kPw = 278.0f;
            const f32 kPh = inWater ? 114.0f : 96.0f;
            const f32 kPx = wf - kPw - 14.0f;
            constexpr f32 kPy = 14.0f;
            pushUiGlassPanel(base.geom, kPx, kPy, kPw, kPh, false, true);

            // Row 1: Sun/Moon icon + Clock (left) | Season + Day (right)
            char clockBuf[16]{};
            const char* period = "DAY";
            bool isNight = false;
            formatTimeOfDay(sky.timeOfDay01, clockBuf, sizeof(clockBuf), period, isNight);
            pushUiIconSunMoon(base.geom, glm::vec2{kPx + 19.0f, kPy + 18.0f}, 6.0f, isNight, kTextPrimary);
            char timeHdr[32]{};
            std::snprintf(timeHdr, sizeof(timeHdr), "%s  %s", clockBuf, period);
            base.textAt(kPx + 31.0f, kPy + 11.0f, 14.0f, timeHdr, kTextPrimary);

            char seasonBuf[32]{};
            std::snprintf(seasonBuf, sizeof(seasonBuf), "%s  D%d/%d", seasonName(sky.season.season), sky.season.dayInSeason, sky.season.daysPerSeason);
            base.textRight(kPx + kPw - 12.0f, kPy + 12.0f, 12.5f, seasonBuf, kTextSecondary);

            pushUiDivider(base.geom, kPx + 12.0f, kPy + 32.0f, kPw - 24.0f, 0.14f);

            // Row 2: Biome name (crisp primary) + Temperature right-aligned
            base.textAt(kPx + 12.0f, kPy + 39.0f, 14.5f, biomeName(hudBiome), kTextPrimary);
            char tempBuf[32]{};
            std::snprintf(tempBuf, sizeof(tempBuf), "%.1f C", static_cast<double>(hudThermo.airTempC));
            base.textRight(kPx + kPw - 12.0f, kPy + 40.0f, 13.5f, tempBuf, kTextPrimary);

            // Row 3: Live Rotating Wind Compass Arrow + Speed/Exposure + Comfort Label
            glm::vec2 fwdXZ{cameraForward.x, cameraForward.z};
            const f32 fwdLen = glm::length(fwdXZ);
            fwdXZ = (fwdLen > 1e-4f) ? (fwdXZ / fwdLen) : glm::vec2{0.0f, -1.0f};
            const glm::vec2 rightXZ{-fwdXZ.y, fwdXZ.x};
            const glm::vec2 wFlow = hudWind.globalFlowDirXZ;
            const glm::vec2 screenArrowDir{glm::dot(wFlow, rightXZ), -glm::dot(wFlow, fwdXZ)};
            pushUiWindArrow(base.geom, glm::vec2{kPx + 20.0f, kPy + 65.0f}, 6.5f, screenArrowDir, kTextPrimary, kBorder);

            char windBuf[48]{};
            std::snprintf(
                windBuf,
                sizeof(windBuf),
                "%s  %.1f m/s (%s)",
                hudWind.compassFrom ? hudWind.compassFrom : "N",
                static_cast<double>(hudWind.localSpeedMs),
                hudWind.exposureLabel ? hudWind.exposureLabel : "OPEN");
            base.textAt(kPx + 34.0f, kPy + 59.0f, 12.0f, windBuf, kTextSecondary);
            if (hudThermo.comfortLabel != nullptr) {
                base.textRight(kPx + kPw - 12.0f, kPy + 59.0f, 11.5f, hudThermo.comfortLabel, kTextMuted);
            }

            // Row 4: Compact World Coordinates Footer (+ live Weather badge & optional Water Depth/Flow)
            const glm::vec3 hudPos = playerState.visible ? playerState.worldPos : cameraWorldPos;
            char coordBuf[64]{};
            std::snprintf(coordBuf, sizeof(coordBuf), "X %.0f   Y %.0f   Z %.0f", static_cast<double>(hudPos.x), static_cast<double>(hudPos.y), static_cast<double>(hudPos.z));
            base.textAt(kPx + 12.0f, kPy + 78.0f, 11.5f, coordBuf, kTextMuted);
            if (pauseOverlay.weatherHudLabel != nullptr && pauseOverlay.weatherHudLabel[0] != '\0') {
                const bool activePrecip = (sky.weatherParams.y >= 0.08f);
                base.textRight(
                    kPx + kPw - 12.0f,
                    kPy + 78.0f,
                    11.5f,
                    pauseOverlay.weatherHudLabel,
                    activePrecip ? kTextPrimary : kTextMuted);
            }
            if (inWater) {
                char waterBuf[48]{};
                std::snprintf(
                    waterBuf,
                    sizeof(waterBuf),
                    "DEPTH %.1f M  |  FLOW %.1f M/S",
                    static_cast<double>(hudWaterSample.depth),
                    static_cast<double>(glm::length(hudWaterSample.flowVelocity)));
                base.textAt(kPx + 12.0f, kPy + 95.0f, 11.5f, waterBuf, kAccentOxygen);
            }
        }

        // =====================================================================
        // 4. Top-Center WAILA-Style Target Block & Soil NPK Inspector Card
        // =====================================================================
        if (targetedBlock.has_value() && pauseOverlay.mode == MenuScreenMode::None) {
            const BlockId hitId = targetedBlock->block;
            char blockTitle[96]{};
            if (targetedBlock->customName != nullptr) {
                std::snprintf(blockTitle, sizeof(blockTitle), "%s", targetedBlock->customName);
            } else if (isTopSlab(hitId)) {
                std::snprintf(blockTitle, sizeof(blockTitle), "%s TOP SLAB", blockName(hitId));
            } else if (isSlab(hitId)) {
                std::snprintf(blockTitle, sizeof(blockTitle), "%s SLAB", blockName(hitId));
            } else if (isWall(hitId)) {
                std::snprintf(blockTitle, sizeof(blockTitle), "%s WALL", blockName(hitId));
            } else if (isPillar(hitId)) {
                std::snprintf(blockTitle, sizeof(blockTitle), "%s PILLAR", blockName(hitId));
            } else if (isVertSlab(hitId)) {
                std::snprintf(blockTitle, sizeof(blockTitle), "%s VERT SLAB", blockName(hitId));
            } else if (isTopStair(hitId)) {
                std::snprintf(blockTitle, sizeof(blockTitle), "%s TOP STAIR", blockName(hitId));
            } else if (isStair(hitId)) {
                std::snprintf(blockTitle, sizeof(blockTitle), "%s STAIR", blockName(hitId));
            } else if (isRoof(hitId)) {
                std::snprintf(blockTitle, sizeof(blockTitle), "%s ROOF", blockName(hitId));
            } else {
                std::snprintf(blockTitle, sizeof(blockTitle), "%s", blockName(hitId));
            }

            char posSub[72]{};
            if (pauseOverlay.targetedSnowPct > 0U) {
                std::snprintf(
                    posSub,
                    sizeof(posSub),
                    "%d, %d, %d   |   SNOW %u%%",
                    targetedBlock->blockPos.x,
                    targetedBlock->blockPos.y,
                    targetedBlock->blockPos.z,
                    static_cast<unsigned>(pauseOverlay.targetedSnowPct));
            } else {
                std::snprintf(posSub, sizeof(posSub), "%d, %d, %d", targetedBlock->blockPos.x, targetedBlock->blockPos.y, targetedBlock->blockPos.z);
            }

            const bool showIcon = isSolidBlock(hitId) && (targetedBlock->customName == nullptr);
            const bool showSoil = targetedSoil.has_value();
            const f32 iconZoneW = showIcon ? 42.0f : 0.0f;
            const f32 titleW = font.measureWidth(blockTitle, 15.5f);
            const f32 posW = font.measureWidth(posSub, 11.5f);
            const f32 textColW = std::max(titleW, posW);
            const f32 minSoilW = showSoil ? 276.0f : 0.0f;
            const f32 bw = std::max({196.0f, iconZoneW + textColW + 28.0f, minSoilW});
            const f32 bh = showSoil ? 80.0f : 52.0f;
            const f32 bx = cx - bw * 0.5f;
            constexpr f32 by = 14.0f;

            pushUiGlassPanel(base.geom, bx, by, bw, bh, false, true);

            if (showIcon) {
                const UiRect iconFrame{bx + 10.0f, by + 9.0f, 34.0f, 34.0f};
                pushUiRect(base.geom, iconFrame.x, iconFrame.y, iconFrame.w, iconFrame.h, kTrackBg);
                pushUiBorderRect(base.geom, iconFrame.x, iconFrame.y, iconFrame.w, iconFrame.h, 1.0f, kBorderSubtle);
                if (isScaffold(hitId) && badge.hasScaffoldModel) {
                    base.icons.push_back(UiToolIconDraw{
                        glm::vec2{iconFrame.x + 17.0f, iconFrame.y + 17.0f},
                        12.5f,
                        ToolKind::None,
                        MetalType::Flint,
                        paintTip,
                        true,
                    });
                } else {
                    pushUiIsometricBlockIcon(base.geom, glm::vec2{iconFrame.x + 17.0f, iconFrame.y + 17.5f}, 12.0f, hitId);
                }
            }

            const f32 tx = bx + 14.0f + iconZoneW;
            base.textAt(tx, by + 11.0f, 15.5f, blockTitle, kTextPrimary);
            base.textAt(tx, by + 31.0f, 11.5f, posSub, kTextMuted);

            if (showSoil) {
                pushUiDivider(base.geom, bx + 10.0f, by + 48.0f, bw - 20.0f, 0.14f);
                const SoilData& sd = *targetedSoil;
                // Normalize robustly whether stored in [0..100] or [0..1]
                const f32 nPct = (sd.nitrogen <= 1.01f && sd.phosphorus <= 1.01f && sd.potassium <= 1.01f) ? (sd.nitrogen * 100.0f) : sd.nitrogen;
                const f32 pPct = (sd.nitrogen <= 1.01f && sd.phosphorus <= 1.01f && sd.potassium <= 1.01f) ? (sd.phosphorus * 100.0f) : sd.phosphorus;
                const f32 kPct = (sd.nitrogen <= 1.01f && sd.phosphorus <= 1.01f && sd.potassium <= 1.01f) ? (sd.potassium * 100.0f) : sd.potassium;
                const f32 mPct = (sd.moisture <= 1.01f) ? (sd.moisture * 100.0f) : sd.moisture;

                // 3 crisp mini NPK bars + pH & Moisture summary
                const f32 npkY = by + 54.0f;
                auto drawMicroStat = [&](f32 sx, f32 sw, const char* key, f32 pct, const glm::vec4& col) {
                    char sb[24]{};
                    std::snprintf(sb, sizeof(sb), "%s %.0f", key, static_cast<double>(pct));
                    base.textAt(sx, npkY, 11.0f, sb, kTextSecondary);
                    pushUiRect(base.geom, sx, npkY + 14.0f, sw, 3.0f, kTrackBg);
                    pushUiRect(base.geom, sx, npkY + 14.0f, sw * std::clamp(pct / 100.0f, 0.0f, 1.0f), 3.0f, col);
                };
                drawMicroStat(bx + 12.0f, 44.0f, "N", nPct, glm::vec4{0.68f, 0.90f, 0.72f, 0.88f});
                drawMicroStat(bx + 64.0f, 44.0f, "P", pPct, glm::vec4{0.92f, 0.84f, 0.58f, 0.88f});
                drawMicroStat(bx + 116.0f, 44.0f, "K", kPct, glm::vec4{0.78f, 0.76f, 0.94f, 0.88f});

                char phMoist[48]{};
                std::snprintf(phMoist, sizeof(phMoist), "pH %.1f  |  %.0f%%", static_cast<double>(sd.ph), static_cast<double>(mPct));
                base.textRight(bx + bw - 12.0f, npkY + 2.0f, 11.5f, phMoist, kTextSecondary);
            }
        }

        // =====================================================================
        // 5. Bottom Hotbar Dock + Survival Vitals + Noise & Combat Wings
        // =====================================================================
        const HotbarLayout hl = computeHotbarLayout(fbW, fbH);
        const bool showHotbar = !pauseOverlay.topDownArchitectActive &&
                                pauseOverlay.mode != MenuScreenMode::SurvivalInventory;
        if (showHotbar) {
            // Outer sleek glass dock frame
            pushUiGlassPanel(base.geom, hl.bar.x - 4.0f, hl.bar.y - 4.0f, hl.bar.w + 8.0f, hl.bar.h + 8.0f, false, true);

            for (std::size_t i = 0U; i < 9U; ++i) {
                const UiRect& sr = hl.slots[i];
                const bool sel = (i == hotbar.selectedSlot);
                const bool hov = (pauseOverlay.mode == MenuScreenMode::CreativeInventory) && sr.contains(mx, my);
                pushUiGradRect(
                    base.geom,
                    sr.x,
                    sr.y,
                    sr.w,
                    sr.h,
                    sel ? kBtnActiveTop : (hov ? kBtnHoverTop : kBtnDefaultTop),
                    sel ? kBtnActiveBot : (hov ? kBtnHoverBot : kBtnDefaultBot));
                pushUiBorderRect(base.geom, sr.x, sr.y, sr.w, sr.h, sel ? 1.5f : 1.0f, sel ? kBorderActive : (hov ? kBorderHover : kBorderSubtle));
                if (sel) {
                    pushUiCornerTicks(base.geom, sr.x, sr.y, sr.w, sr.h, 5.0f, 1.5f, kTextPrimary);
                    // Subtle luminous bottom indicator strip
                    pushUiRect(base.geom, sr.x + 8.0f, sr.y + sr.h - 2.5f, sr.w - 16.0f, 2.5f, kTextPrimary);
                }

                // Slot digit 1..9 top-left
                char dig[2]{static_cast<char>('1' + i), '\0'};
                base.textAt(sr.x + 4.0f, sr.y + 3.0f, 10.5f, dig, sel ? kTextPrimary : kTextMuted);

                // Back-Holster diamond indicator top-right
                const bool isHolsteredSlot =
                    (i == playerState.backHolsterHotbarSlot[0] || i == playerState.backHolsterHotbarSlot[1]);
                if (isHolsteredSlot) {
                    const bool drawn = sel && !playerState.toolHolstered;
                    pushUiIconDiamond(
                        base.geom,
                        glm::vec2{sr.x + sr.w - 7.0f, sr.y + 7.0f},
                        3.0f,
                        drawn ? kTextPrimary : kTextSecondary);
                }

                base.slotIcon(sr, hotbar.slots[i], paintTip, true);
            }

            // Vitals Bars (HP left, HUNGER right, OXYGEN centered above)
            f32 stackTopY = hl.bar.y - 6.0f;
            const bool showSurvivalBars = (pauseOverlay.gameMode == GameMode::Survival &&
                                           pauseOverlay.mode != MenuScreenMode::CreativeInventory);
            if (showSurvivalBars) {
                constexpr f32 kBarH = 20.0f;
                constexpr f32 kBarGap = 10.0f;
                const f32 barW = (hl.bar.w - kBarGap) * 0.5f;
                const f32 barY = stackTopY - kBarH - 4.0f;
                stackTopY = barY;

                auto drawVitalBar = [&](f32 bx, const char* label, f32 val0100, bool isHp, bool warnLow) {
                    const f32 frac = std::clamp(val0100 / 100.0f, 0.0f, 1.0f);
                    const bool blink = warnLow && (std::fmod(pauseOverlay.timeSec * 3.0f, 1.0f) < 0.5f);
                    const glm::vec4 warnBdr = kAccentDanger;
                    pushUiGlassPanel(base.geom, bx, barY, barW, kBarH, false, false, blink ? &warnBdr : nullptr);

                    const glm::vec2 icPos{bx + 12.0f, barY + kBarH * 0.5f};
                    if (isHp) {
                        pushUiIconHeart(base.geom, icPos, 5.2f, blink ? kAccentDanger : kTextPrimary);
                    } else {
                        pushUiIconHunger(base.geom, icPos, 5.2f, blink ? kAccentWarn : kTextPrimary);
                    }

                    const f32 tx0 = bx + 24.0f;
                    const f32 tw0 = barW - 64.0f;
                    pushUiRect(base.geom, tx0, barY + 6.0f, tw0, kBarH - 12.0f, kTrackBg);
                    if (frac > 0.005f) {
                        const glm::vec4 fCol = blink ? kAccentDanger : kTrackFill;
                        pushUiRect(base.geom, tx0 + 1.0f, barY + 7.0f, (tw0 - 2.0f) * frac, kBarH - 14.0f, fCol);
                    }
                    // Subtle quarter-ticks
                    for (int q = 1; q < 4; ++q) {
                        pushUiRect(base.geom, tx0 + tw0 * (0.25f * static_cast<f32>(q)), barY + 6.0f, 1.0f, kBarH - 12.0f, glm::vec4{0.0f, 0.0f, 0.0f, 0.35f});
                    }
                    char vBuf[24]{};
                    std::snprintf(vBuf, sizeof(vBuf), "%s %d", label, static_cast<int>(std::lround(val0100)));
                    base.textRight(bx + barW - 6.0f, barY + 4.0f, 11.0f, vBuf, kTextPrimary);
                };

                drawVitalBar(hl.bar.x, "HP", pauseOverlay.playerHealth, true, pauseOverlay.playerHealth < 26.0f);
                drawVitalBar(hl.bar.x + barW + kBarGap, "FOOD", pauseOverlay.playerHunger, false, pauseOverlay.playerHunger < 20.0f);
            }

            if (pauseOverlay.mode == MenuScreenMode::None && (pauseOverlay.eyesUnderwater || pauseOverlay.playerOxygen < 99.0f)) {
                constexpr f32 kOxyH = 18.0f;
                const f32 oxyW = hl.bar.w * 0.54f;
                const f32 oxyX = cx - oxyW * 0.5f;
                const f32 oxyY = stackTopY - kOxyH - 5.0f;
                stackTopY = oxyY;

                const f32 frac = std::clamp(pauseOverlay.playerOxygen / 100.0f, 0.0f, 1.0f);
                const bool blink = (pauseOverlay.playerOxygen < 25.0f) && (std::fmod(pauseOverlay.timeSec * 4.0f, 1.0f) < 0.5f);
                const glm::vec4 warnBdr = kAccentDanger;
                pushUiGlassPanel(base.geom, oxyX, oxyY, oxyW, kOxyH, false, false, blink ? &warnBdr : nullptr);
                pushUiIconOxygen(base.geom, glm::vec2{oxyX + 12.0f, oxyY + kOxyH * 0.5f}, 5.0f, blink ? kAccentDanger : kAccentOxygen);

                const f32 tx0 = oxyX + 24.0f;
                const f32 tw0 = oxyW - 76.0f;
                pushUiRect(base.geom, tx0, oxyY + 5.0f, tw0, kOxyH - 10.0f, kTrackBg);
                if (frac > 0.005f) {
                    pushUiRect(base.geom, tx0 + 1.0f, oxyY + 6.0f, (tw0 - 2.0f) * frac, kOxyH - 12.0f, blink ? kAccentDanger : kAccentOxygen);
                }
                char oBuf[24]{};
                std::snprintf(oBuf, sizeof(oBuf), "O2 %d%%", static_cast<int>(std::lround(pauseOverlay.playerOxygen)));
                base.textRight(oxyX + oxyW - 6.0f, oxyY + 3.0f, 11.0f, oBuf, kTextPrimary);
            }

            // Active Item Caption Pill (centered cleanly above Vitals) + Non-overlapping Stance Badge (left above Noise)
            if (pauseOverlay.mode == MenuScreenMode::None) {
                const auto& activeItem = hotbar.slots[std::min<std::size_t>(hotbar.selectedSlot, 8U)];
                constexpr f32 kPillH = 22.0f;
                const f32 pillY = stackTopY - kPillH - 6.0f;
                if (!activeItem.isEmpty()) {
                    const std::string itemName = activeItem.displayName();
                    const f32 nw = font.measureWidth(itemName, 13.0f) + 22.0f;
                    pushUiGlassPanel(base.geom, cx - nw * 0.5f, pillY, nw, kPillH, false, false);
                    base.textCentered(cx, pillY + 4.5f, 13.0f, itemName, kTextPrimary);
                }

                // Vintage Story Ground Storage / Wall-Lean live placement hint pill (when holding Shift with a placeable item)
                if (!pauseOverlay.groundPlacementPrompt.empty() && !pauseOverlay.paintMenuOpen &&
                    !pauseOverlay.radialWheelOpen && !pauseOverlay.worldMapOpen) {
                    const f32 pw = font.measureWidth(pauseOverlay.groundPlacementPrompt, 12.0f) + 22.0f;
                    constexpr f32 ph = 22.0f;
                    const bool hasPaintBar = playerState.heldItem.isTool() && playerState.heldItem.tool == ToolKind::Paintbrush;
                    const f32 pyHint = pillY - ph - (hasPaintBar ? 36.0f : 6.0f);
                    pushUiGlassPanel(base.geom, cx - pw * 0.5f, pyHint, pw, ph, false, false);
                    base.textCentered(cx, pyHint + 4.5f, 12.0f, pauseOverlay.groundPlacementPrompt, kTextSecondary);
                }

                // Active Paintbrush compact badge above Item Pill
                if (!pauseOverlay.paintMenuOpen && !pauseOverlay.radialWheelOpen && !pauseOverlay.worldMapOpen &&
                    playerState.heldItem.isTool() && playerState.heldItem.tool == ToolKind::Paintbrush) {
                    const std::size_t colIdx = static_cast<std::size_t>(
                        std::clamp(pauseOverlay.paintColorIndex, 0, static_cast<i32>(kPaintPaletteCount) - 1));
                    const PaintSwatch& sw = kPaintPalette[colIdx];
                    const f32 op = std::clamp(pauseOverlay.paintOpacity, 0.10f, 1.0f);
                    char brushHud[128]{};
                    if (sw.isEraser()) {
                        std::snprintf(brushHud, sizeof(brushHud), "%s  |  SIZE: %s  |  [R] PALETTE", sw.name, paintBrushModeName(pauseOverlay.paintBrushMode));
                    } else {
                        std::snprintf(brushHud, sizeof(brushHud), "%s %d%%  |  SIZE: %s  |  [R] PALETTE", sw.name, static_cast<int>(std::lround(op * 100.0f)), paintBrushModeName(pauseOverlay.paintBrushMode));
                    }
                    constexpr f32 kSwBox = 14.0f;
                    const f32 bw = font.measureWidth(brushHud, 12.5f) + kSwBox + 30.0f;
                    constexpr f32 bh = 24.0f;
                    const f32 bx = cx - bw * 0.5f;
                    const f32 by = pillY - bh - 6.0f;
                    pushUiGlassPanel(base.geom, bx, by, bw, bh, false, false);
                    const f32 sx = bx + 8.0f;
                    const f32 sy = by + (bh - kSwBox) * 0.5f;
                    if (sw.isEraser() || op < 0.99f) {
                        base.checkerSwatch(sx, sy, kSwBox, kSwBox);
                    }
                    if (!sw.isEraser()) {
                        const glm::vec4 c = sw.toVec4();
                        pushUiRect(base.geom, sx, sy, kSwBox, kSwBox, glm::vec4{c.r, c.g, c.b, op});
                    }
                    pushUiBorderRect(base.geom, sx, sy, kSwBox, kSwBox, 1.0f, kBorderHover);
                    base.textAt(sx + kSwBox + 8.0f, by + 5.5f, 12.5f, brushHud, kTextPrimary);
                }

                // Left Wing: Acoustic Stealth Noise Meter (+ Stance Pill neatly stacked ABOVE it -> zero overlap!)
                constexpr f32 kWingW = 162.0f;
                constexpr f32 kNoiseH = 30.0f;
                const f32 nx = hl.bar.x - kWingW - 14.0f;
                const f32 ny = hl.bar.y + hl.bar.h + 4.0f - kNoiseH;
                if (nx > 10.0f) {
                    const f32 nFrac = std::clamp(playerState.noiseLevel01, 0.0f, 1.0f);
                    const bool isLoud = (playerState.noiseRadiusM >= 12.5f);
                    const glm::vec4 loudBdr{1.0f, 1.0f, 1.0f, 0.58f};
                    pushUiGlassPanel(base.geom, nx, ny, kWingW, kNoiseH, false, false, isLoud ? &loudBdr : nullptr);
                    pushUiIconSoundWaves(base.geom, glm::vec2{nx + 13.0f, ny + 10.0f}, 5.2f, nFrac, isLoud ? kTextPrimary : kTextSecondary);

                    char nTxt[32]{};
                    std::snprintf(nTxt, sizeof(nTxt), "%.1f M", static_cast<double>(playerState.noiseRadiusM));
                    base.textAt(nx + 24.0f, ny + 4.0f, 11.0f, nTxt, kTextSecondary);
                    base.textRight(nx + kWingW - 8.0f, ny + 4.0f, 11.0f, playerState.noiseLabel ? playerState.noiseLabel : "SILENT", isLoud ? kTextPrimary : kTextMuted);

                    pushUiRect(base.geom, nx + 8.0f, ny + 20.0f, kWingW - 16.0f, 4.0f, kTrackBg);
                    if (nFrac > 0.01f) {
                        pushUiRect(base.geom, nx + 8.0f, ny + 20.0f, (kWingW - 16.0f) * nFrac, 4.0f, isLoud ? kTextPrimary : kTrackFill);
                    }

                    // Stance Pill directly above Noise Meter (left wing -> NEVER collides with centered item name!)
                    const char* stanceText = nullptr;
                    if (playerState.stance == PlayerStance::Climbing) stanceText = "CLIMBING";
                    else if (playerState.stance == PlayerStance::Diving) stanceText = "DIVING  [SPACE / SHIFT]";
                    else if (playerState.stance == PlayerStance::Swimming) stanceText = "SWIMMING  [SHIFT DIVE]";
                    else if (playerState.stance == PlayerStance::Prone) stanceText = "PRONE  [Z]";
                    else if (playerState.stance == PlayerStance::Crouching) stanceText = "CROUCH  [X]";
                    else if (playerState.stance == PlayerStance::Sneaking) stanceText = "SNEAK  [SHIFT]";
                    else if (playerState.isRunning) stanceText = "SPRINT  [CTRL]";
                    if (stanceText != nullptr) {
                        const f32 sw = std::max(kWingW, font.measureWidth(stanceText, 11.5f) + 18.0f);
                        const f32 sx = hl.bar.x - sw - 14.0f;
                        const f32 sy = ny - 26.0f;
                        if (sx > 6.0f) {
                            pushUiGlassPanel(base.geom, sx, sy, sw, 21.0f, false, false);
                            base.textCentered(sx + sw * 0.5f, sy + 4.5f, 11.5f, stanceText, kTextPrimary);
                        }
                    }
                }

                // Right Wing: Combat Stamina + Shield Durability + Combat State Badge
                if (playerState.combatHudVisible) {
                    const bool hasShield = (playerState.combatShieldName != nullptr && playerState.combatShieldMaxDurability > 0.0f);
                    constexpr f32 kRightW = 162.0f;
                    const f32 rightH = hasShield ? 54.0f : 30.0f;
                    const f32 rx = hl.bar.x + hl.bar.w + 14.0f;
                    const f32 ry = hl.bar.y + hl.bar.h + 4.0f - rightH;
                    if (rx + kRightW < wf - 8.0f) {
                        pushUiGlassPanel(base.geom, rx, ry, kRightW, rightH, false, false);
                        const f32 stFrac = std::clamp(playerState.combatStamina / std::max(1.0f, playerState.combatMaxStamina), 0.0f, 1.0f);
                        char stTxt[32]{};
                        std::snprintf(stTxt, sizeof(stTxt), "STAMINA %d", static_cast<int>(std::lround(playerState.combatStamina)));
                        base.textAt(rx + 8.0f, ry + 4.0f, 11.0f, stTxt, kTextSecondary);
                        pushUiRect(base.geom, rx + 8.0f, ry + 19.0f, kRightW - 16.0f, 4.0f, kTrackBg);
                        pushUiRect(base.geom, rx + 8.0f, ry + 19.0f, (kRightW - 16.0f) * stFrac, 4.0f, kTrackFill);

                        if (hasShield) {
                            pushUiIconShield(base.geom, glm::vec2{rx + 14.0f, ry + 34.0f}, 4.8f, playerState.combatShieldBroken ? kAccentDanger : kTextPrimary);
                            const f32 shFrac = playerState.combatShieldBroken
                                ? 0.0f
                                : std::clamp(playerState.combatShieldDurability / playerState.combatShieldMaxDurability, 0.0f, 1.0f);
                            char shTxt[36]{};
                            if (playerState.combatShieldBroken) {
                                std::snprintf(shTxt, sizeof(shTxt), "SHIELD BROKEN");
                            } else {
                                std::snprintf(shTxt, sizeof(shTxt), "SHIELD %d/%d", static_cast<int>(std::lround(playerState.combatShieldDurability)), static_cast<int>(std::lround(playerState.combatShieldMaxDurability)));
                            }
                            base.textAt(rx + 24.0f, ry + 29.0f, 11.0f, shTxt, playerState.combatShieldBroken ? kAccentDanger : kTextSecondary);
                            pushUiRect(base.geom, rx + 8.0f, ry + 44.0f, kRightW - 16.0f, 4.0f, kTrackBg);
                            pushUiRect(base.geom, rx + 8.0f, ry + 44.0f, (kRightW - 16.0f) * shFrac, 4.0f, kAccentOxygen);
                        }

                        const char* cStateLbl = nullptr;
                        glm::vec4 cBdr = kBorder;
                        glm::vec4 cTxt = kTextPrimary;
                        if (playerState.playerInParryWindow) { cStateLbl = "PARRY WINDOW"; cBdr = kAccentWarn; cTxt = kAccentWarn; }
                        else if (playerState.combatState == CombatState::Block) { cStateLbl = "GUARD  [RMB]"; }
                        else if (playerState.combatState == CombatState::ParrySuccess) { cStateLbl = "PARRY! COUNTER"; cBdr = kAccentWarn; cTxt = kAccentWarn; }
                        else if (playerState.combatState == CombatState::Clank) { cStateLbl = "WALL CLANK!"; cBdr = kAccentWarn; }
                        else if (playerState.combatState == CombatState::Stagger) { cStateLbl = "STAGGERED"; cBdr = kAccentDanger; cTxt = kAccentDanger; }
                        if (cStateLbl != nullptr) {
                            const f32 bw = std::max(kRightW, font.measureWidth(cStateLbl, 11.5f) + 18.0f);
                            pushUiGlassPanel(base.geom, rx, ry - 26.0f, bw, 21.0f, false, false, &cBdr);
                            base.textCentered(rx + bw * 0.5f, ry - 21.5f, 11.5f, cStateLbl, cTxt);
                        }
                    }

                    if (playerState.combatState == CombatState::Windup && playerState.combatChargeRatio > 0.02f) {
                        constexpr f32 gw = 96.0f;
                        constexpr f32 gh = 7.0f;
                        const bool isHeavy = (playerState.combatAttackKind == MeleeAttackKind::HeavyCharged);
                        pushUiRect(base.geom, cx - gw * 0.5f, cy + 20.0f, gw, gh, kTrackBg);
                        pushUiRect(base.geom, cx - gw * 0.5f + 1.0f, cy + 21.0f, (gw - 2.0f) * std::clamp(playerState.combatChargeRatio, 0.0f, 1.0f), gh - 2.0f, isHeavy ? kTextPrimary : kTextSecondary);
                        pushUiBorderRect(base.geom, cx - gw * 0.5f, cy + 20.0f, gw, gh, 1.0f, kBorder);
                    }
                }
            }
        }

        // Schematic Editor Hint & Toast Notification Banner
        if (pauseOverlay.schematicMode) {
            const std::string_view hint = "SCHEMATIC EDITOR  |  [E] BLOCKS  |  [F6] SAVE  |  [F7] LOAD  |  [F8] CLEAR";
            const f32 hw = font.measureWidth(hint, 13.0f) + 26.0f;
            const f32 hy = hf - 108.0f;
            pushUiGlassPanel(base.geom, cx - hw * 0.5f, hy, hw, 26.0f, false, false);
            base.textCentered(cx, hy + 6.0f, 13.0f, hint, kTextPrimary);
        }
        if (!pauseOverlay.toastMessage.empty()) {
            const f32 tw = font.measureWidth(pauseOverlay.toastMessage, 14.0f) + 30.0f;
            const f32 ty = hf - (pauseOverlay.schematicMode ? 142.0f : 112.0f);
            const glm::vec4 tBdr = kBorderHover;
            pushUiGlassPanel(base.geom, cx - tw * 0.5f, ty, tw, 30.0f, true, false, &tBdr);
            base.textCentered(cx, ty + 7.5f, 14.0f, pauseOverlay.toastMessage, kTextPrimary);
        }

        // =====================================================================
        // 6. Command / Chat Console (Bottom-Left)
        // =====================================================================
        if (pauseOverlay.consoleOpen || pauseOverlay.consoleLogVisibleSec > 0.01f) {
            constexpr f32 cw = 540.0f;
            constexpr f32 cpx = 14.0f;
            const f32 baseY = hf - 50.0f;
            f32 stackTopY = baseY;
            if (pauseOverlay.consoleOpen) {
                const glm::vec4 focusBdr = kBorderActive;
                pushUiGlassPanel(over.geom, cpx, baseY, cw, 30.0f, true, false, &focusBdr);
                const bool blink = (std::fmod(pauseOverlay.timeSec, 1.0f) < 0.55f);
                const std::string line = "> " + std::string(pauseOverlay.consoleInput) + (blink ? "_" : "");
                over.textAt(cpx + 10.0f, baseY + 7.5f, 13.5f, line, kTextPrimary);

                if (!pauseOverlay.consoleTabHint.empty()) {
                    constexpr f32 hintH = 24.0f;
                    const f32 hy = baseY - hintH - 4.0f;
                    pushUiGlassPanel(over.geom, cpx, hy, cw, hintH, false, false);
                    over.textAt(cpx + 10.0f, hy + 5.5f, 11.5f, pauseOverlay.consoleTabHint, kTextSecondary);
                    stackTopY = hy;
                }
            }
            const std::size_t maxLines = std::min<std::size_t>(pauseOverlay.consoleLog.size(), 8U);
            if (maxLines > 0U) {
                const f32 logH = static_cast<f32>(maxLines) * 19.0f + 12.0f;
                const f32 ly = stackTopY - logH - 6.0f;
                pushUiGlassPanel(over.geom, cpx, ly, cw, logH, false, false);
                for (std::size_t i = 0U; i < maxLines; ++i) {
                    const std::size_t idx = pauseOverlay.consoleLog.size() - maxLines + i;
                    over.textAt(cpx + 10.0f, ly + 6.0f + static_cast<f32>(i) * 19.0f, 12.5f, pauseOverlay.consoleLog[idx], kTextSecondary);
                }
            }
        }
    }

    // =========================================================================
    // 7. In-Game Overlays (Architect Bar, Radial Wheel, Paint Palette, World Map)
    // =========================================================================
    if (pauseOverlay.mode == MenuScreenMode::None && pauseOverlay.topDownArchitectActive) {
        const ArchitectToolbarLayout tb = computeArchitectToolbarLayout(fbW, fbH);
        pushUiGlassPanel(over.geom, tb.bar.x, tb.bar.y, tb.bar.w, tb.bar.h, true, true);
        over.button(tb.castleBtn,   "1 CASTLE",   mx, my, pauseOverlay.activeArchitectTool == StructureKind::MedievalCastle, true, 13.5f);
        over.button(tb.farmlandBtn, "2 FARMLAND", mx, my, pauseOverlay.activeArchitectTool == StructureKind::Farmland, true, 13.5f);
        over.button(tb.villageBtn,  "3 VILLAGE",  mx, my, pauseOverlay.activeArchitectTool == StructureKind::MedievalVillage, true, 13.5f);
        over.button(tb.rerollBtn,   "REROLL R",   mx, my, false, pauseOverlay.hasSelectedStroke, 13.5f);
        over.button(tb.deleteBtn,   "DEL ZONE",   mx, my, false, pauseOverlay.hasSelectedStroke, 13.5f);
        over.button(tb.undoBtn,     "UNDO",       mx, my, false, pauseOverlay.activeStrokeCount > 0U, 13.5f);
        over.button(tb.redoBtn,     "REDO",       mx, my, false, true, 13.5f);
        over.button(tb.exitBtn,     "EXIT M",     mx, my, false, true, 13.5f);

        const std::string_view guide = "ARCHITECT MODE: LMB MARK NODE / DRAG HANDLE  |  RMB/ENTER BUILD  |  WASD PAN  |  WHEEL ZOOM";
        const f32 gw = font.measureWidth(guide, 12.5f) + 32.0f;
        const f32 gy = hf - 42.0f;
        pushUiGlassPanel(over.geom, cx - gw * 0.5f, gy, gw, 28.0f, false, false);
        over.textCentered(cx, gy + 7.5f, 12.5f, guide, kTextSecondary);
    }

    if (pauseOverlay.mode == MenuScreenMode::None &&
        pauseOverlay.radialWheelOpen &&
        isSolidBlock(pauseOverlay.radialWheelBlock)) {
        constexpr f32 kPi = 3.14159265359f;
        constexpr f32 kStep = (2.0f * kPi) / static_cast<f32>(kPlacementModeCount);
        constexpr f32 kHalfSector = kStep * 0.5f;
        constexpr f32 kGap = 0.028f;
        constexpr f32 kInnerR = 58.0f;
        constexpr f32 kOuterR = 176.0f;

        pushUiRect(over.geom, 0.0f, 0.0f, wf, hf, glm::vec4{0.01f, 0.01f, 0.02f, 0.34f});
        const glm::vec2 wheelCenter{cx, cy};
        const i32 activeMode = blockPlacementModeIndex(pauseOverlay.radialWheelBlock);
        const BlockId baseMat = baseBlock(pauseOverlay.radialWheelBlock);

        struct RadialOption { const char* label; BlockId previewBlock; };
        const std::array<RadialOption, 7> options{{
            {"FULL",      baseMat},
            {"SLAB",      makeSlab(baseMat)},
            {"WALL",      makeWall(baseMat, false)},
            {"PILLAR",    makePillar(baseMat)},
            {"VERT SLAB", makeVertSlab(baseMat, BlockShape::VertSlabNorth)},
            {"STAIR",     makeStair(baseMat, BlockShape::StairNorth)},
            {"ROOF",      makeRoof(baseMat, BlockShape::RoofNorth)},
        }};

        for (i32 i = 0; i < kPlacementModeCount; ++i) {
            const RadialOption& opt = options[static_cast<std::size_t>(i)];
            const f32 centerAng = -kPi * 0.5f + static_cast<f32>(i) * kStep;
            const bool hov = (pauseOverlay.radialWheelHovered == i);
            const bool cur = (activeMode == i);
            const f32 rOut = kOuterR + (hov ? 9.0f : 0.0f);
            const glm::vec4 fill = hov ? kBtnHoverTop : (cur ? glm::vec4{0.11f, 0.11f, 0.14f, 0.90f} : glm::vec4{0.03f, 0.03f, 0.045f, 0.86f});
            const glm::vec4 bdr = hov ? kBorderActive : (cur ? kBorderHover : kBorder);
            pushUiAnnularWedge(over.geom, wheelCenter, kInnerR, rOut, centerAng - kHalfSector + kGap, centerAng + kHalfSector - kGap, 14, fill, bdr, hov ? 2.0f : 1.1f);

            const f32 iconR = (kInnerR + rOut) * 0.52f;
            const glm::vec2 slotPos = wheelCenter + glm::vec2{std::cos(centerAng), std::sin(centerAng)} * iconR;
            pushUiIsometricBlockIcon(over.geom, slotPos + glm::vec2{0.0f, -9.0f}, hov ? 18.0f : 15.5f, opt.previewBlock);
            over.textCentered(slotPos.x, slotPos.y + 14.0f, 12.0f, opt.label, hov ? kTextPrimary : kTextSecondary);
        }

        const i32 shownIdx = (pauseOverlay.radialWheelHovered >= 0 && pauseOverlay.radialWheelHovered < kPlacementModeCount)
            ? pauseOverlay.radialWheelHovered
            : activeMode;
        pushUiCircle(over.geom, wheelCenter, kInnerR - 6.0f, 32, kPanelSolidTop, kBorder, 1.5f);

        const glm::vec2 off = pauseOverlay.radialCursorOffset;
        const f32 offLen = glm::length(off);
        if (offLen > 6.0f) {
            const glm::vec2 tip = wheelCenter + (off / offLen) * std::min(offLen, kInnerR - 12.0f);
            pushUiThickSegment(over.geom, wheelCenter, tip, 2.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.72f});
            pushUiCircle(over.geom, tip, 3.5f, 10, kTextPrimary, kTextPrimary, 0.0f);
        }
        over.textCentered(wheelCenter.x, wheelCenter.y - 6.0f, 13.5f, options[static_cast<std::size_t>(shownIdx)].label, kTextPrimary);

        const std::string_view hint = "MOVE MOUSE TO SELECT SHAPE  |  RELEASE [R] TO APPLY";
        const f32 tw = font.measureWidth(hint, 12.5f) + 28.0f;
        pushUiGlassPanel(over.geom, cx - tw * 0.5f, cy + kOuterR + 24.0f, tw, 26.0f, false, false);
        over.textCentered(cx, cy + kOuterR + 30.5f, 12.5f, hint, kTextSecondary);
    }

    if (pauseOverlay.mode == MenuScreenMode::None && pauseOverlay.paintMenuOpen) {
        pushUiRect(over.geom, 0.0f, 0.0f, wf, hf, glm::vec4{0.01f, 0.01f, 0.02f, 0.42f});
        const PaintMenuLayout PL = computePaintMenuLayout(fbW, fbH);
        pushUiGlassPanel(over.geom, PL.panel.x, PL.panel.y, PL.panel.w, PL.panel.h, true, true);
        over.textAt(PL.panel.x + 18.0f, PL.panel.y + 14.0f, 18.0f, "PAINTBRUSH STUDIO", kTextPrimary);
        over.button(PL.closeBtn, "X", mx, my, false, true, 12.0f, true);
        pushUiDivider(over.geom, PL.panel.x + 18.0f, PL.panel.y + 44.0f, PL.panel.w - 36.0f, 0.14f);

        for (i32 i = 0; i < kPaintBrushModeCount; ++i) {
            const auto m = static_cast<PaintBrushMode>(i);
            over.button(PL.sizeBtns[static_cast<std::size_t>(i)], paintBrushModeName(m), mx, my, pauseOverlay.paintBrushMode == m, true, 12.5f);
        }
        char opBuf[24]{};
        std::snprintf(opBuf, sizeof(opBuf), "%d%%", static_cast<int>(std::round(pauseOverlay.paintOpacity * 100.0f)));
        over.slider(PL.opacityTrack, "OPACITY", opBuf, (pauseOverlay.paintOpacity - 0.10f) / 0.90f);

        std::string hoveredSwatch;
        for (std::size_t i = 0U; i < kPaintPaletteCount; ++i) {
            const UiRect& r = PL.colorSwatches[i];
            const auto& sw = kPaintPalette[i];
            const bool sel = (static_cast<i32>(i) == pauseOverlay.paintColorIndex);
            const bool hov = r.contains(mx, my);
            if (hov) hoveredSwatch = sw.name;
            if (sw.isEraser()) {
                over.checkerSwatch(r.x, r.y, r.w, r.h);
            } else {
                const glm::vec4 c = sw.toVec4();
                pushUiRect(over.geom, r.x, r.y, r.w, r.h, glm::vec4{c.r, c.g, c.b, 1.0f});
            }
            if (sel) {
                pushUiBorderRect(over.geom, r.x - 1.0f, r.y - 1.0f, r.w + 2.0f, r.h + 2.0f, 2.0f, kTextPrimary);
                pushUiBorderRect(over.geom, r.x + 1.0f, r.y + 1.0f, r.w - 2.0f, r.h - 2.0f, 1.0f, glm::vec4{0.0f, 0.0f, 0.0f, 0.80f});
            } else {
                pushUiBorderRect(over.geom, r.x, r.y, r.w, r.h, 1.0f, hov ? kBorderHover : kBorder);
            }
        }
        const std::string& footerSw = hoveredSwatch.empty()
            ? std::string(kPaintPalette[static_cast<std::size_t>(std::clamp(pauseOverlay.paintColorIndex, 0, static_cast<i32>(kPaintPaletteCount) - 1))].name)
            : hoveredSwatch;
        over.textAt(PL.panel.x + 18.0f, PL.panel.y + PL.panel.h - 26.0f, 12.5f, footerSw, kTextSecondary);
        over.textRight(PL.panel.x + PL.panel.w - 18.0f, PL.panel.y + PL.panel.h - 26.0f, 11.5f, "ESC / [R] CLOSE", kTextMuted);
    }

    if (pauseOverlay.mode == MenuScreenMode::None && pauseOverlay.worldMapOpen) {
        pushUiRect(over.geom, 0.0f, 0.0f, wf, hf, kBackdropDim);
        const f32 mapSize = std::floor(std::min(wf, hf) * 0.76f);
        const f32 mx0 = std::floor((wf - mapSize) * 0.5f);
        const f32 my0 = std::floor((hf - mapSize) * 0.5f);
        pushUiGlassPanel(over.geom, mx0 - 16.0f, my0 - 44.0f, mapSize + 32.0f, mapSize + 74.0f, true, true);
        over.textAt(mx0, my0 - 31.0f, 17.5f, pauseOverlay.worldMapBuilding ? "WORLD MAP  (GENERATING...)" : "CONTINENT MAP", kTextPrimary);
        over.textRight(mx0 + mapSize, my0 - 27.0f, 12.0f, "[M] / ESC CLOSE", kTextMuted);

        if (pauseOverlay.worldMapCells > 0 &&
            pauseOverlay.worldMapColors.size() >= static_cast<std::size_t>(pauseOverlay.worldMapCells * pauseOverlay.worldMapCells)) {
            const i32 cells = pauseOverlay.worldMapCells;
            const i32 step = std::max(1, cells / 112);
            const f32 cellPx = mapSize / static_cast<f32>(cells);
            for (i32 cz = 0; cz < cells; cz += step) {
                for (i32 cxI = 0; cxI < cells; cxI += step) {
                    const glm::vec4& col = pauseOverlay.worldMapColors[static_cast<std::size_t>(cz * cells + cxI)];
                    pushUiRect(
                        over.geom,
                        mx0 + static_cast<f32>(cxI) * cellPx,
                        my0 + static_cast<f32>(cz) * cellPx,
                        cellPx * static_cast<f32>(step) + 0.5f,
                        cellPx * static_cast<f32>(step) + 0.5f,
                        col);
                }
            }
            // Subtle 4x4 navigation grid & cardinal markers
            for (i32 g = 1; g < 4; ++g) {
                const f32 f = static_cast<f32>(g) * 0.25f;
                pushUiRect(over.geom, mx0 + mapSize * f, my0, 1.0f, mapSize, glm::vec4{1.0f, 1.0f, 1.0f, 0.10f});
                pushUiRect(over.geom, mx0, my0 + mapSize * f, mapSize, 1.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.10f});
            }
            over.textCentered(mx0 + mapSize * 0.5f, my0 + 6.0f, 13.0f, "N", kTextPrimary);
            over.textCentered(mx0 + mapSize * 0.5f, my0 + mapSize - 19.0f, 13.0f, "S", kTextSecondary);
            over.textAt(mx0 + 8.0f, my0 + mapSize * 0.5f - 6.0f, 13.0f, "W", kTextSecondary);
            over.textRight(mx0 + mapSize - 8.0f, my0 + mapSize * 0.5f - 6.0f, 13.0f, "E", kTextSecondary);

            const f32 span = static_cast<f32>(cells) * pauseOverlay.worldMapBlocksPerCell;
            if (span > 1.0f) {
                const f32 u = (pauseOverlay.worldMapPlayerXZ.x - pauseOverlay.worldMapOriginXZ.x) / span;
                const f32 v = (pauseOverlay.worldMapPlayerXZ.y - pauseOverlay.worldMapOriginXZ.y) / span;
                if (u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f) {
                    const glm::vec2 pDot{mx0 + u * mapSize, my0 + v * mapSize};
                    pushUiCircle(over.geom, pDot, 5.5f, 14, kTextPrimary, glm::vec4{0.0f, 0.0f, 0.0f, 0.90f}, 1.8f);
                }
                char scaleBuf[48]{};
                std::snprintf(scaleBuf, sizeof(scaleBuf), "SPAN: %.1f KM  |  POS: %.0f, %.0f", static_cast<double>(span / 1000.0f), static_cast<double>(pauseOverlay.worldMapPlayerXZ.x), static_cast<double>(pauseOverlay.worldMapPlayerXZ.y));
                over.textAt(mx0, my0 + mapSize + 8.0f, 12.0f, scaleBuf, kTextSecondary);
            }
        }
        pushUiBorderRect(over.geom, mx0, my0, mapSize, mapSize, 1.0f, kBorder);
    }

    // =========================================================================
    // 8. Modal In-Game Screens (Creative, Survival+Crafting, Build, Schematics, Pause, Options, Respawn)
    // =========================================================================
    if (pauseOverlay.mode == MenuScreenMode::CreativeInventory) {
        const CreativeCatalogLayout L = computeCreativeCatalogLayout(fbW, fbH);
        pushUiGlassPanel(base.geom, L.panel.x, L.panel.y, L.panel.w, L.panel.h, true, true);
        base.textAt(L.panel.x + 18.0f, L.panel.y + 14.0f, 18.0f, "CREATIVE CATALOG", kTextPrimary);
        char cntBuf[48]{};
        std::snprintf(
            cntBuf,
            sizeof(cntBuf),
            "%s  |  %zu ITEMS",
            creativeCategoryName(pauseOverlay.catalogCategory),
            pauseOverlay.filteredItems.size());
        base.textRight(L.closeBtn.x - 12.0f, L.panel.y + 17.0f, 12.0f, cntBuf, kTextMuted);
        base.button(L.closeBtn, "X", mx, my, false, true, 12.0f, true);

        // Category Filter Tabs (ALL | TOOLS | BUILDING | STONE | NATURE | ITEMS)
        for (std::size_t ti = 0U; ti < kCreativeCategoryCount; ++ti) {
            const auto catEnum = static_cast<CreativeCategory>(ti);
            const bool active = (pauseOverlay.catalogCategory == catEnum);
            base.button(L.categoryTabs[ti], creativeCategoryName(catEnum), mx, my, active, true, 11.5f, false);
        }

        // Sleek search input bar with magnifying glass icon
        pushUiRect(base.geom, L.searchBox.x, L.searchBox.y, L.searchBox.w, L.searchBox.h, kTrackBg);
        pushUiBorderRect(base.geom, L.searchBox.x, L.searchBox.y, L.searchBox.w, L.searchBox.h, 1.0f, kBorderHover);
        pushUiIconSearch(base.geom, glm::vec2{L.searchBox.x + 15.0f, L.searchBox.y + L.searchBox.h * 0.5f}, 5.5f, kTextSecondary);
        const bool blink = (std::fmod(pauseOverlay.timeSec, 1.0f) < 0.55f);
        if (pauseOverlay.searchQuery.empty()) {
            base.textAt(L.searchBox.x + 28.0f, L.searchBox.y + 8.0f, 13.0f, blink ? "SEARCH ITEMS..._" : "SEARCH ITEMS...", kTextMuted);
        } else {
            const std::string q = std::string(pauseOverlay.searchQuery) + (blink ? "_" : "");
            base.textAt(L.searchBox.x + 28.0f, L.searchBox.y + 8.0f, 13.0f, q, kTextPrimary);
            base.button(L.clearSearchBtn, "X", mx, my, false, true, 10.0f, true);
        }

        const std::size_t startIdx = static_cast<std::size_t>(std::max(pauseOverlay.catalogScrollRow, 0)) *
                                     static_cast<std::size_t>(CreativeCatalogLayout::kCols);
        std::string hoveredTooltip;
        for (i32 row = 0; row < CreativeCatalogLayout::kRows; ++row) {
            for (i32 col = 0; col < CreativeCatalogLayout::kCols; ++col) {
                const UiRect cr = L.cellRect(col, row);
                const std::size_t idx = startIdx + static_cast<std::size_t>(row * CreativeCatalogLayout::kCols + col);
                const bool hov = cr.contains(mx, my);
                pushUiGradRect(base.geom, cr.x, cr.y, cr.w, cr.h, hov ? kBtnHoverTop : kBtnDefaultTop, hov ? kBtnHoverBot : kBtnDefaultBot);
                pushUiBorderRect(base.geom, cr.x, cr.y, cr.w, cr.h, 1.0f, hov ? kBorderHover : kBorderSubtle);
                if (idx < pauseOverlay.filteredItems.size()) {
                    base.slotIcon(cr, pauseOverlay.filteredItems[idx], paintTip, false);
                    if (hov) hoveredTooltip = pauseOverlay.filteredItems[idx].displayName();
                }
            }
        }

        // Minimal monochrome scrollbar indicator when item list overflows 5 rows
        const i32 totalRows = static_cast<i32>(
            (pauseOverlay.filteredItems.size() + static_cast<std::size_t>(CreativeCatalogLayout::kCols) - 1U) /
            static_cast<std::size_t>(CreativeCatalogLayout::kCols));
        if (totalRows > CreativeCatalogLayout::kRows) {
            pushUiRect(base.geom, L.scrollTrack.x, L.scrollTrack.y, L.scrollTrack.w, L.scrollTrack.h, kTrackBg);
            const f32 fracVis = static_cast<f32>(CreativeCatalogLayout::kRows) / static_cast<f32>(totalRows);
            const f32 thumbH = std::max(26.0f, L.scrollTrack.h * fracVis);
            const i32 maxScroll = std::max(1, totalRows - CreativeCatalogLayout::kRows);
            const f32 scrollT = std::clamp(
                static_cast<f32>(std::max(pauseOverlay.catalogScrollRow, 0)) / static_cast<f32>(maxScroll),
                0.0f,
                1.0f);
            const f32 thumbY = L.scrollTrack.y + (L.scrollTrack.h - thumbH) * scrollT;
            pushUiRect(base.geom, L.scrollTrack.x, thumbY, L.scrollTrack.w, thumbH, glm::vec4{1.0f, 1.0f, 1.0f, 0.45f});
        }

        base.textAt(L.panel.x + 18.0f, L.panel.y + L.panel.h - 24.0f, 11.5f, "TABS: CATEGORY  |  SCROLL: BROWSE  |  CLICK: PICK  |  [E] / ESC CLOSE", kTextMuted);
        if (!hoveredTooltip.empty()) {
            over.tooltip(mx, my, wf, hoveredTooltip);
        }
        if (!pauseOverlay.cursorItem.isEmpty() && mx >= 0.0f) {
            const UiRect cr{mx - 24.0f, my - 24.0f, 48.0f, 48.0f};
            over.slotIcon(cr, pauseOverlay.cursorItem, paintTip, false);
        }
        return;
    }

    if (pauseOverlay.mode == MenuScreenMode::SurvivalInventory) {
        pushUiRect(base.geom, 0.0f, 0.0f, wf, hf, glm::vec4{0.01f, 0.01f, 0.018f, 0.44f});
        const SurvivalInventoryLayout sil = computeSurvivalInventoryLayout(fbW, fbH);

        // 1) Left Panel: Character Portrait + 27 Backpack Slots + 9 Integrated Hotbar Slots
        pushUiGlassPanel(base.geom, sil.invPanel.x, sil.invPanel.y, sil.invPanel.w, sil.invPanel.h, true, true);
        base.textAt(sil.invPanel.x + 18.0f, sil.invPanel.y + 14.0f, 18.0f, "INVENTORY", kTextPrimary);
        base.button(sil.closeBtn, "X", mx, my, false, true, 12.0f, true);

        // Framed 3D Character Portrait box
        pushUiGradRect(base.geom, sil.charPreviewBox.x, sil.charPreviewBox.y, sil.charPreviewBox.w, sil.charPreviewBox.h, glm::vec4{0.045f, 0.052f, 0.070f, 0.92f}, glm::vec4{0.018f, 0.020f, 0.028f, 0.96f});
        pushUiBorderRect(base.geom, sil.charPreviewBox.x, sil.charPreviewBox.y, sil.charPreviewBox.w, sil.charPreviewBox.h, 1.0f, kBorder);
        pushUiCornerTicks(base.geom, sil.charPreviewBox.x, sil.charPreviewBox.y, sil.charPreviewBox.w, sil.charPreviewBox.h, 6.0f, 1.25f, kCornerTick);

        out.charPreview = UiCharacterPreviewReq{
            sil.charPreviewBox,
            playerState.bodyType,
            playerState.hairStyleIdx,
            playerState.hairColor,
            mx,
            my,
            pauseOverlay.timeSec,
            playerState.heldItem,
            playerState.backHolster,
            paintTip,
            std::nullopt,
        };

        // Compact Character Stats beside the 3D portrait
        const f32 infoX = sil.charPreviewBox.x + sil.charPreviewBox.w + 16.0f;
        const f32 infoY = sil.charPreviewBox.y + 4.0f;
        const f32 infoW = (sil.invPanel.x + sil.invPanel.w - 18.0f) - infoX;
        if (infoW > 120.0f) {
            base.textAt(infoX, infoY, 15.0f, pauseOverlay.activeCharacterLabel.empty() ? "SURVIVOR" : pauseOverlay.activeCharacterLabel, kTextPrimary);
            pushUiDivider(base.geom, infoX, infoY + 22.0f, infoW, 0.14f);
            char st1[48]{}, st2[48]{}, st3[48]{};
            std::snprintf(st1, sizeof(st1), "HEALTH   %d / 100", static_cast<int>(std::lround(pauseOverlay.playerHealth)));
            std::snprintf(st2, sizeof(st2), "HUNGER   %d / 100", static_cast<int>(std::lround(pauseOverlay.playerHunger)));
            std::snprintf(st3, sizeof(st3), "TEMP     %.1f C (%s)", static_cast<double>(hudThermo.airTempC), hudThermo.comfortLabel ? hudThermo.comfortLabel : "MILD");
            base.textAt(infoX, infoY + 32.0f, 12.5f, st1, kTextSecondary);
            base.textAt(infoX, infoY + 52.0f, 12.5f, st2, kTextSecondary);
            base.textAt(infoX, infoY + 72.0f, 12.5f, st3, kTextSecondary);
            base.textAt(infoX, infoY + 100.0f, 11.5f, "LMB: PICK / PLACE  |  RMB: SPLIT", kTextMuted);
            base.textAt(infoX, infoY + 116.0f, 11.5f, "SHIFT+CLICK: QUICK MOVE", kTextMuted);
        }

        std::string hoveredName;
        auto drawSurvSlot = [&](const UiRect& r, const HotbarItem& item, bool sel, int digit) {
            const bool hov = r.contains(mx, my);
            pushUiGradRect(
                base.geom,
                r.x,
                r.y,
                r.w,
                r.h,
                sel ? kBtnActiveTop : (hov ? kBtnHoverTop : kBtnDefaultTop),
                sel ? kBtnActiveBot : (hov ? kBtnHoverBot : kBtnDefaultBot));
            pushUiBorderRect(base.geom, r.x, r.y, r.w, r.h, sel ? 1.5f : 1.0f, sel ? kBorderActive : (hov ? kBorderHover : kBorderSubtle));
            if (digit >= 1 && digit <= 9) {
                char dBuf[2]{static_cast<char>('0' + digit), '\0'};
                base.textAt(r.x + 4.0f, r.y + 3.0f, 10.5f, dBuf, sel ? kTextPrimary : kTextMuted);
            }
            base.slotIcon(r, item, paintTip, true);
            if (hov && !item.isEmpty()) {
                hoveredName = item.displayName();
            }
        };

        for (i32 row = 0; row < SurvivalInventoryLayout::kBackpackRows; ++row) {
            for (i32 col = 0; col < SurvivalInventoryLayout::kCols; ++col) {
                const std::size_t idx = static_cast<std::size_t>(row * SurvivalInventoryLayout::kCols + col);
                if (idx < pauseOverlay.survivalBackpack.size()) {
                    drawSurvSlot(sil.backpackRect(col, row), pauseOverlay.survivalBackpack[idx], false, 0);
                }
            }
        }
        pushUiDivider(base.geom, sil.gridX, sil.hotbarY - 5.0f, sil.invPanel.w - 36.0f, 0.18f);
        for (i32 col = 0; col < SurvivalInventoryLayout::kCols; ++col) {
            const std::size_t idx = static_cast<std::size_t>(col);
            drawSurvSlot(sil.hotbarRect(col), hotbar.slots[idx], idx == hotbar.selectedSlot, col + 1);
        }
        base.textAt(sil.gridX, sil.invPanel.y + sil.invPanel.h - 22.0f, 12.0f, hoveredName.empty() ? "BACKPACK (27)  +  HOTBAR (9)" : hoveredName, hoveredName.empty() ? kTextMuted : kTextPrimary);

        // 2) Right Panel: Crafting Recipes with Hold-to-Craft Progress Bar!
        pushUiGlassPanel(base.geom, sil.craftPanel.x, sil.craftPanel.y, sil.craftPanel.w, sil.craftPanel.h, true, true);
        base.textAt(sil.craftPanel.x + 18.0f, sil.craftPanel.y + 14.0f, 18.0f, "CRAFTING", kTextPrimary);
        base.button(sil.tabAllBtn, "ALL", mx, my, pauseOverlay.craftCategory == CraftCategory::All, true, 12.5f);
        base.button(sil.tabToolsBtn, "TOOLS", mx, my, pauseOverlay.craftCategory == CraftCategory::Tools, true, 12.5f);
        base.button(sil.tabMatsBtn, "MATS", mx, my, pauseOverlay.craftCategory == CraftCategory::Materials, true, 12.5f);

        std::vector<std::size_t> visibleRecipes;
        visibleRecipes.reserve(kSurvivalRecipes.size());
        for (std::size_t ri = 0U; ri < kSurvivalRecipes.size(); ++ri) {
            if (pauseOverlay.craftCategory == CraftCategory::All ||
                kSurvivalRecipes[ri].category == pauseOverlay.craftCategory) {
                visibleRecipes.push_back(ri);
            }
        }
        const std::size_t scrollStart = static_cast<std::size_t>(std::max(0, pauseOverlay.craftScroll));
        for (std::size_t slot = 0U; slot < SurvivalInventoryLayout::kMaxVisibleRecipes; ++slot) {
            const UiRect& rr = sil.recipeRows[slot];
            const std::size_t listIdx = scrollStart + slot;
            if (listIdx >= visibleRecipes.size()) {
                pushUiRect(base.geom, rr.x, rr.y, rr.w, rr.h, kSlotEmpty);
                pushUiBorderRect(base.geom, rr.x, rr.y, rr.w, rr.h, 1.0f, kBorderSubtle);
                continue;
            }
            const std::size_t rIdx = visibleRecipes[listIdx];
            const CraftRecipe& rec = kSurvivalRecipes[rIdx];
            const bool craftable = canCraftRecipe(hotbar.slots, pauseOverlay.survivalBackpack, rec);
            const bool hov = rr.contains(mx, my);
            const bool holding = (pauseOverlay.craftingRecipeIndex == static_cast<i32>(rIdx) && pauseOverlay.craftingProgress01 > 0.0f);

            if (holding) {
                pushUiGradRect(base.geom, rr.x, rr.y, rr.w, rr.h, kBtnActiveTop, kBtnActiveBot);
                const f32 prog = std::clamp(pauseOverlay.craftingProgress01, 0.0f, 1.0f);
                pushUiRect(base.geom, rr.x + 1.0f, rr.y + 1.0f, (rr.w - 2.0f) * prog, rr.h - 2.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.16f});
                pushUiRect(base.geom, rr.x + 1.0f, rr.y + rr.h - 5.0f, (rr.w - 2.0f) * prog, 4.0f, kTextPrimary);
            } else if (craftable) {
                pushUiGradRect(base.geom, rr.x, rr.y, rr.w, rr.h, hov ? kBtnHoverTop : kBtnDefaultTop, hov ? kBtnHoverBot : kBtnDefaultBot);
            } else {
                pushUiRect(base.geom, rr.x, rr.y, rr.w, rr.h, kBtnDisabled);
            }
            pushUiBorderRect(base.geom, rr.x, rr.y, rr.w, rr.h, holding ? 1.5f : 1.0f, holding ? kBorderActive : (craftable ? (hov ? kBorderHover : kBorder) : kBorderSubtle));

            const UiRect iconBox{rr.x + 8.0f, rr.y + 8.0f, 46.0f, 46.0f};
            pushUiRect(base.geom, iconBox.x, iconBox.y, iconBox.w, iconBox.h, kTrackBg);
            pushUiBorderRect(base.geom, iconBox.x, iconBox.y, iconBox.w, iconBox.h, 1.0f, craftable ? kBorder : kBorderSubtle);
            base.slotIcon(iconBox, rec.output, paintTip, false);

            base.textAt(rr.x + 62.0f, rr.y + 9.0f, 14.0f, rec.name, craftable ? kTextPrimary : kTextMuted);
            char durBuf[24]{};
            if (holding) {
                std::snprintf(durBuf, sizeof(durBuf), "%d%%", static_cast<int>(std::lround(std::clamp(pauseOverlay.craftingProgress01, 0.0f, 1.0f) * 100.0f)));
            } else {
                std::snprintf(durBuf, sizeof(durBuf), "%.1fs", static_cast<double>(rec.craftDurationSec));
            }
            base.textRight(rr.x + rr.w - 10.0f, rr.y + 10.0f, 12.0f, durBuf, holding ? kTextPrimary : kTextMuted);

            std::string ingLine;
            for (u8 ii = 0U; ii < rec.ingredientCount; ++ii) {
                if (ii > 0U) ingLine += "   ";
                const u32 owned = countCraftIngredient(hotbar.slots, pauseOverlay.survivalBackpack, rec.ingredients[ii]);
                char part[48]{};
                std::snprintf(part, sizeof(part), "%s %u/%u", rec.ingredients[ii].label, static_cast<unsigned>(owned), static_cast<unsigned>(rec.ingredients[ii].count));
                ingLine += part;
            }
            base.textAt(rr.x + 62.0f, rr.y + 33.0f, 11.5f, ingLine, craftable ? glm::vec4{0.82f, 0.88f, 0.84f, 0.92f} : glm::vec4{0.62f, 0.56f, 0.56f, 0.82f});
        }
        const char* craftHint = (pauseOverlay.craftingRecipeIndex >= 0 && pauseOverlay.craftingProgress01 > 0.0f)
            ? "CRAFTING... KEEP HOLDING LMB"
            : "HOLD LMB ON RECIPE TO CRAFT";
        base.textAt(sil.craftPanel.x + 18.0f, sil.craftPanel.y + sil.craftPanel.h - 22.0f, 11.5f, craftHint, kTextMuted);

        if (!hoveredName.empty()) {
            over.tooltip(mx, my, wf, hoveredName);
        }
        if (!pauseOverlay.cursorItem.isEmpty() && mx >= 0.0f) {
            const UiRect cr{mx - 24.0f, my - 24.0f, 48.0f, 48.0f};
            over.slotIcon(cr, pauseOverlay.cursorItem, paintTip, true);
        }
        return;
    }

    if (pauseOverlay.mode == MenuScreenMode::BuildMenu) {
        pushUiRect(over.geom, 0.0f, 0.0f, wf, hf, kBackdropDim);
        const BuildMenuLayout bm = computeBuildMenuLayout(fbW, fbH);
        pushUiGlassPanel(over.geom, bm.panel.x, bm.panel.y, bm.panel.w, bm.panel.h, true, true);
        over.textAt(bm.panel.x + 18.0f, bm.panel.y + 14.0f, 18.0f, "BUILD BLUEPRINT", kTextPrimary);
        over.button(bm.closeBtn, "X", mx, my, false, true, 12.0f, true);
        pushUiDivider(over.geom, bm.panel.x + 18.0f, bm.panel.y + 44.0f, bm.panel.w - 36.0f, 0.14f);

        for (std::size_t i = 0U; i < kBlueprints.size(); ++i) {
            const BlueprintDef& def = kBlueprints[i];
            const UiRect& r = bm.items[i];
            const bool hov = r.contains(mx, my);
            pushUiGradRect(over.geom, r.x, r.y, r.w, r.h, hov ? kBtnHoverTop : kBtnDefaultTop, hov ? kBtnHoverBot : kBtnDefaultBot);
            pushUiBorderRect(over.geom, r.x, r.y, r.w, r.h, 1.0f, hov ? kBorderHover : kBorder);
            if (hov) pushUiRect(over.geom, r.x + 1.0f, r.y + 3.0f, 3.0f, r.h - 6.0f, kTextPrimary);
            over.textAt(r.x + 14.0f, r.y + 11.0f, 16.0f, def.name, kTextPrimary);
            over.textAt(r.x + 14.0f, r.y + 34.0f, 12.5f, def.recipeLabel, kTextSecondary);
        }
        over.textAt(bm.panel.x + 18.0f, bm.panel.y + bm.panel.h - 24.0f, 11.5f, "CLICK TO PLACE GHOST  |  RMB WITH MATERIALS TO BUILD", kTextMuted);
        return;
    }

    if (pauseOverlay.mode == MenuScreenMode::SaveSchematic) {
        pushUiRect(over.geom, 0.0f, 0.0f, wf, hf, kBackdropDim);
        const SaveSchematicLayout sl = computeSaveSchematicLayout(fbW, fbH);
        pushUiGlassPanel(over.geom, sl.panel.x, sl.panel.y, sl.panel.w, sl.panel.h, true, true);
        over.textAt(sl.panel.x + 18.0f, sl.panel.y + 14.0f, 18.0f, "SAVE SCHEMATIC", kTextPrimary);
        over.button(sl.closeBtn, "X", mx, my, false, true, 12.0f, true);
        pushUiDivider(over.geom, sl.panel.x + 18.0f, sl.panel.y + 44.0f, sl.panel.w - 36.0f, 0.14f);

        pushUiRect(over.geom, sl.inputBox.x, sl.inputBox.y, sl.inputBox.w, sl.inputBox.h, kTrackBg);
        pushUiBorderRect(over.geom, sl.inputBox.x, sl.inputBox.y, sl.inputBox.w, sl.inputBox.h, 1.0f, kBorderActive);
        const bool blink = (std::fmod(pauseOverlay.timeSec, 1.0f) < 0.55f);
        char nameBuf[96]{};
        if (pauseOverlay.schematicNameInput.empty()) {
            std::snprintf(nameBuf, sizeof(nameBuf), "TYPE NAME (E.G. HOUSE)...%s", blink ? "_" : "");
            over.textAt(sl.inputBox.x + 12.0f, sl.inputBox.y + 11.0f, 13.5f, nameBuf, kTextMuted);
        } else {
            const std::size_t nLen = std::min<std::size_t>(pauseOverlay.schematicNameInput.size(), 40U);
            std::snprintf(nameBuf, sizeof(nameBuf), "%.*s.vschem%s", static_cast<int>(nLen), pauseOverlay.schematicNameInput.data(), blink ? "_" : "");
            over.textAt(sl.inputBox.x + 12.0f, sl.inputBox.y + 11.0f, 13.5f, nameBuf, kTextPrimary);
        }
        over.button(sl.saveBtn, "SAVE", mx, my, false, true, 15.0f);
        over.button(sl.cancelBtn, "CANCEL", mx, my, false, true, 15.0f);
        return;
    }

    if (pauseOverlay.mode == MenuScreenMode::LoadSchematic) {
        pushUiRect(over.geom, 0.0f, 0.0f, wf, hf, kBackdropDim);
        const LoadSchematicLayout ll = computeLoadSchematicLayout(fbW, fbH);
        pushUiGlassPanel(over.geom, ll.panel.x, ll.panel.y, ll.panel.w, ll.panel.h, true, true);
        over.textAt(ll.panel.x + 18.0f, ll.panel.y + 14.0f, 18.0f, "LOAD SCHEMATIC", kTextPrimary);
        over.button(ll.closeBtn, "X", mx, my, false, true, 12.0f, true);
        pushUiDivider(over.geom, ll.panel.x + 18.0f, ll.panel.y + 44.0f, ll.panel.w - 36.0f, 0.14f);

        for (std::size_t i = 0U; i < LoadSchematicLayout::kMaxVisible; ++i) {
            const UiRect& r = ll.rows[i];
            if (i >= pauseOverlay.schematicFiles.size()) {
                pushUiRect(over.geom, r.x, r.y, r.w, r.h, kSlotEmpty);
                pushUiBorderRect(over.geom, r.x, r.y, r.w, r.h, 1.0f, kBorderSubtle);
                continue;
            }
            over.button(r, pauseOverlay.schematicFiles[i], mx, my, false, true, 14.0f);
        }
        over.textAt(ll.panel.x + 18.0f, ll.panel.y + ll.panel.h - 24.0f, 11.5f, "CLICK SCHEMATIC TO LOAD  |  ESC CLOSE", kTextMuted);
        return;
    }

    if (pauseOverlay.mode == MenuScreenMode::Paused) {
        pushUiRect(over.geom, 0.0f, 0.0f, wf, hf, kBackdropDim);
        const PauseMenuLayout L = computePauseMenuLayout(fbW, fbH);
        const UiRect& p = L.panel;
        pushUiGlassPanel(over.geom, p.x, p.y, p.w, p.h, true, true);
        over.textCentered(p.x + p.w * 0.5f, p.y + 24.0f, 24.0f, "PAUSED", kTextPrimary);
        pushUiDivider(over.geom, p.x + 28.0f, p.y + 62.0f, p.w - 56.0f, 0.16f);
        over.button(L.resumeBtn, "RESUME", mx, my, false, true, 15.5f);
        over.button(L.optionsBtn, "OPTIONS", mx, my, false, true, 15.5f);
        over.button(L.mainMenuBtn, "SAVE & MAIN MENU", mx, my, false, true, 15.0f);
        over.button(L.exitBtn, "EXIT", mx, my, false, true, 15.0f);
        return;
    }

    if (pauseOverlay.mode == MenuScreenMode::Options) {
        composeOptionsPanel(over, fbW, fbH, pauseOverlay, badge, true);
        return;
    }

    if (pauseOverlay.mode == MenuScreenMode::DeadRespawn) {
        pushUiRect(over.geom, 0.0f, 0.0f, wf, hf, glm::vec4{0.18f, 0.02f, 0.02f, 0.56f});
        const RespawnOverlayLayout L = computeRespawnOverlayLayout(fbW, fbH);
        const UiRect& p = L.panel;
        const glm::vec4 dBdr{0.94f, 0.30f, 0.26f, 0.65f};
        pushUiGlassPanel(over.geom, p.x, p.y, p.w, p.h, true, true, &dBdr);
        over.textCentered(p.x + p.w * 0.5f, p.y + 30.0f, 24.0f, "YOU DIED", kAccentDanger);
        const std::string_view reason = pauseOverlay.deathReason ? pauseOverlay.deathReason : "SURVIVAL ENDED";
        over.textCentered(p.x + p.w * 0.5f, p.y + 68.0f, 13.5f, reason, kTextSecondary);
        pushUiDivider(over.geom, p.x + 28.0f, p.y + 92.0f, p.w - 56.0f, 0.16f);
        over.button(L.respawnBtn, "RESPAWN", mx, my, false, true, 15.5f);
        over.button(L.mainMenuBtn, "MAIN MENU", mx, my, false, true, 15.0f);
        return;
    }
}

} // namespace voxel
