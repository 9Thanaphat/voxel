#include "gfx/vk/VkRenderer.hpp"

#include "gfx/UiComposer.hpp"

namespace voxel::vk {

void VkRenderer::buildMenuUi(int fbW, int fbH, const MenuUiState& menu) {
    UiBackendBadgeInfo badge{};
    badge.backendName = ctx_.backendDisplayName();
    badge.deviceName = ctx_.deviceName();
    badge.gpuTimeMs = swapchain_.lastGpuFrameMs();
    badge.hasScaffoldModel = (scaffoldIconModel_.handleMesh.indexCount > 0U);
    UiComposer::composeMenu(uiFont_, fbW, fbH, menu, badge, uiFrame_);
}

void VkRenderer::buildHudUi(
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
    std::span<const FloatingCombatTextRender> floatingCombatTexts) {
    UiBackendBadgeInfo badge{};
    badge.backendName = ctx_.backendDisplayName();
    badge.deviceName = ctx_.deviceName();
    badge.gpuTimeMs = swapchain_.lastGpuFrameMs();
    badge.hasScaffoldModel = (scaffoldIconModel_.handleMesh.indexCount > 0U);
    UiComposer::composeHud(
        uiFont_,
        fbW,
        fbH,
        cameraWorldPos,
        cameraForward,
        viewProj,
        perfStats,
        sky,
        hudWaterSample,
        hudWind,
        hudThermo,
        hotbar,
        hudBiome,
        targetedBlock,
        targetedSoil,
        playerState,
        pauseOverlay,
        skeletons,
        floatingCombatTexts,
        badge,
        uiFrame_);
}

} // namespace voxel::vk
