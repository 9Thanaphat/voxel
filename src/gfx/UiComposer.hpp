#pragma once

#include "core/Types.hpp"
#include "gfx/RendererTypes.hpp"
#include "gfx/UiFontAtlas.hpp"

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace voxel {

struct UiToolIconDraw {
    glm::vec2 center{0.0f};
    f32 radius = 17.5f;
    ToolKind tool = ToolKind::None;
    MetalType metal = MetalType::Flint;
    glm::vec3 paintTipColor{0.77f, 0.15f, 0.19f};
    bool isScaffoldBlock = false;
};

struct UiCharacterPreviewReq {
    UiRect box{};
    BodyType bodyType = BodyType::Male;
    u8 hairStyleIdx = 1U;
    glm::vec3 hairColor{0.32f, 0.21f, 0.14f};
    f32 mouseX = -1.0f;
    f32 mouseY = -1.0f;
    f32 timeSec = 0.0f;
    HotbarItem heldItem{};
    std::array<BackHolsterSlotRender, 2> backHolster{};
    glm::vec3 paintTipColor{0.77f, 0.15f, 0.19f};
    std::optional<f32> overrideYawDeg{};
};

/// Backend-agnostic 2-layer UI draw stream emitted by UiComposer and consumed verbatim
/// by both VkRenderer (Vulkan 1.3) and Renderer (OpenGL 4.6 DSA).
struct UiFrameData {
    // Layer 0: base HUD / menu geometry & text + 3D slot icons + optional 3D player portrait
    std::vector<UiVertex> baseGeom;
    std::vector<UiVertex> baseText;
    std::vector<UiToolIconDraw> baseToolIcons;
    std::optional<UiCharacterPreviewReq> charPreview{};

    // Layer 1: top overlays rendered ABOVE 3D slot icons (tooltips, dragged cursor item, modal menus, map)
    std::vector<UiVertex> overlayGeom;
    std::vector<UiVertex> overlayText;
    std::vector<UiToolIconDraw> overlayToolIcons;

    void clear() noexcept {
        baseGeom.clear();
        baseText.clear();
        baseToolIcons.clear();
        charPreview.reset();
        overlayGeom.clear();
        overlayText.clear();
        overlayToolIcons.clear();
    }
};

struct UiBackendBadgeInfo {
    std::string backendName;
    std::string deviceName;
    f32 gpuTimeMs = 0.0f;
    bool hasScaffoldModel = true;
};

/// Single unified monochrome UI composer shared between Vulkan 1.3 and OpenGL 4.6.
class UiComposer {
public:
    static void composeMenu(
        const UiFontAtlas& font,
        int fbW,
        int fbH,
        const MenuUiState& menu,
        const UiBackendBadgeInfo& badge,
        UiFrameData& out);

    static void composeHud(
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
        UiFrameData& out);
};

} // namespace voxel
