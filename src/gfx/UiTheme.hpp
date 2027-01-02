#pragma once

#include <glm/vec4.hpp>

namespace voxel::ui_theme {

// Unified Monochrome Glass Theme (strictly aligned with AGENTS.md Section 6)
inline constexpr glm::vec4 kBgBase{0.020f, 0.020f, 0.030f, 0.78f};
inline constexpr glm::vec4 kPanelTop{0.032f, 0.034f, 0.044f, 0.84f};
inline constexpr glm::vec4 kPanelBot{0.014f, 0.014f, 0.020f, 0.78f};
inline constexpr glm::vec4 kPanelSolidTop{0.036f, 0.038f, 0.048f, 0.94f};
inline constexpr glm::vec4 kPanelSolidBot{0.015f, 0.015f, 0.022f, 0.92f};

inline constexpr glm::vec4 kOuterShadow{0.0f, 0.0f, 0.0f, 0.36f};
inline constexpr glm::vec4 kOuterShadowSoft{0.0f, 0.0f, 0.0f, 0.16f};
inline constexpr glm::vec4 kBackdropDim{0.01f, 0.01f, 0.018f, 0.56f};
inline constexpr glm::vec4 kMenuWallTop{0.026f, 0.032f, 0.048f, 1.0f};
inline constexpr glm::vec4 kMenuWallBot{0.010f, 0.012f, 0.018f, 1.0f};

inline constexpr glm::vec4 kBorder{1.0f, 1.0f, 1.0f, 0.24f};
inline constexpr glm::vec4 kBorderSubtle{1.0f, 1.0f, 1.0f, 0.11f};
inline constexpr glm::vec4 kTopSheen{1.0f, 1.0f, 1.0f, 0.15f};
inline constexpr glm::vec4 kBorderHover{1.0f, 1.0f, 1.0f, 0.62f};
inline constexpr glm::vec4 kBorderActive{1.0f, 1.0f, 1.0f, 0.90f};
inline constexpr glm::vec4 kCornerTick{1.0f, 1.0f, 1.0f, 0.60f};

inline constexpr glm::vec4 kBtnDefaultTop{0.105f, 0.105f, 0.128f, 0.82f};
inline constexpr glm::vec4 kBtnDefaultBot{0.075f, 0.075f, 0.094f, 0.80f};
inline constexpr glm::vec4 kBtnHoverTop{0.235f, 0.235f, 0.270f, 0.93f};
inline constexpr glm::vec4 kBtnHoverBot{0.185f, 0.185f, 0.215f, 0.92f};
inline constexpr glm::vec4 kBtnActiveTop{0.290f, 0.290f, 0.335f, 0.96f};
inline constexpr glm::vec4 kBtnActiveBot{0.220f, 0.220f, 0.258f, 0.95f};
inline constexpr glm::vec4 kBtnDisabled{0.048f, 0.048f, 0.060f, 0.54f};

inline constexpr glm::vec4 kSlotEmpty{0.045f, 0.045f, 0.056f, 0.42f};
inline constexpr glm::vec4 kTrackBg{0.055f, 0.055f, 0.070f, 0.88f};
inline constexpr glm::vec4 kTrackFill{0.88f, 0.88f, 0.92f, 0.90f};

inline constexpr glm::vec4 kTextPrimary{1.0f, 1.0f, 1.0f, 0.96f};
inline constexpr glm::vec4 kTextSecondary{0.76f, 0.76f, 0.78f, 0.88f};
inline constexpr glm::vec4 kTextMuted{0.54f, 0.54f, 0.58f, 0.78f};
inline constexpr glm::vec4 kTextShadow{0.0f, 0.0f, 0.0f, 0.74f};

// Subtle semantic highlights (strictly restrained so monochrome tone always dominates)
inline constexpr glm::vec4 kAccentWarn{0.96f, 0.76f, 0.30f, 0.95f};
inline constexpr glm::vec4 kAccentDanger{0.94f, 0.30f, 0.26f, 0.94f};
inline constexpr glm::vec4 kAccentOk{0.62f, 0.92f, 0.70f, 0.95f};
inline constexpr glm::vec4 kAccentOxygen{0.64f, 0.88f, 0.98f, 0.90f};

} // namespace voxel::ui_theme
