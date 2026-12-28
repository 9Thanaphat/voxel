#pragma once

#include "core/PerfMonitor.hpp"
#include "core/Types.hpp"
#include "ecs/Components.hpp"
#include "gfx/GlHandle.hpp"
#include "gfx/SkySystem.hpp"
#include "world/ChunkMesher.hpp"
#include "world/ChunkWorld.hpp"
#include "world/GrassSystem.hpp"
#include "world/RiverHydrology.hpp"
#include "world/SoilSystem.hpp"
#include "world/ThermoSystem.hpp"
#include "world/WaterMesher.hpp"
#include "world/WindSystem.hpp"

#include <entt/entt.hpp>

#include <array>
#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

namespace voxel {

struct RenderStats {
    u32 chunksDrawn = 0;
    u32 chunksCulled = 0;
    u32 lodTilesDrawn = 0;
    u32 treesDrawn = 0;
    u32 trianglesDrawn = 0;
    f32 gpuTimeMs = 0.0f;
};

struct UiVertex {
    glm::vec2 pos{0.0f};
    glm::vec4 color{1.0f};
    glm::vec2 uv{-1.0f, -1.0f};
};

struct HotbarState {
    std::array<BlockId, 9> slots{{
        BlockId::Air,
        BlockId::Air,
        BlockId::Air,
        BlockId::Air,
        BlockId::Air,
        BlockId::Air,
        BlockId::Air,
        BlockId::Air,
        BlockId::Air,
    }};
    std::size_t selectedSlot = 0U;
};

enum class MenuScreenMode : u8 {
    None = 0,
    MainMenu = 1,
    LoadingWorld = 2,
    Paused = 3,
    CreativeInventory = 4,
};

struct UiRect {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;

    [[nodiscard]] constexpr bool contains(f32 px, f32 py) const noexcept {
        return px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }
};

struct MainMenuLayout {
    UiRect panel{};
    UiRect playBtn{};
    UiRect flatLandBtn{};
    UiRect exitBtn{};
};

struct PauseMenuLayout {
    UiRect panel{};
    UiRect resumeBtn{};
    UiRect mainMenuBtn{};
    UiRect exitBtn{};
};

struct HotbarLayout {
    UiRect bar{};
    std::array<UiRect, 9> slots{};
};

struct CreativeCatalogLayout {
    static constexpr i32 kCols = 6;
    static constexpr i32 kRows = 5;
    UiRect panel{};
    UiRect closeBtn{};
    UiRect searchBox{};
    UiRect clearSearchBtn{};
    f32 gridX = 0.0f;
    f32 gridY = 0.0f;
    f32 cellSize = 54.0f;
    f32 cellGap = 6.0f;

    [[nodiscard]] UiRect cellRect(i32 col, i32 row) const noexcept {
        return UiRect{
            gridX + static_cast<f32>(col) * (cellSize + cellGap),
            gridY + static_cast<f32>(row) * (cellSize + cellGap),
            cellSize,
            cellSize,
        };
    }
};

struct MenuUiState {
    MenuScreenMode mode = MenuScreenMode::None;
    f32 mouseX = -1.0f;
    f32 mouseY = -1.0f;
    f32 loadingProgress = 0.0f; // [0..1]
    const char* loadingStage = "INITIALIZING WORLD...";
    u32 loadedChunks = 0U;
    u32 targetChunks = 64U;
    std::string_view searchQuery{};
    std::vector<BlockId> filteredBlocks{};
    BlockId cursorBlock = BlockId::Air;
    f32 timeSec = 0.0f;
    bool hideHud = false;
};

[[nodiscard]] inline MainMenuLayout computeMainMenuLayout(int fbW, int fbH) noexcept {
    const f32 cx = static_cast<f32>(fbW) * 0.5f;
    const f32 cy = static_cast<f32>(fbH) * 0.5f;
    constexpr f32 kPanelW = 360.0f;
    constexpr f32 kPanelH = 308.0f;
    constexpr f32 kBtnW = 248.0f;
    constexpr f32 kBtnH = 46.0f;
    const f32 px = cx - kPanelW * 0.5f;
    const f32 py = cy - kPanelH * 0.5f;
    const f32 bx = cx - kBtnW * 0.5f;
    return MainMenuLayout{
        UiRect{px, py, kPanelW, kPanelH},
        UiRect{bx, py + 110.0f, kBtnW, kBtnH},
        UiRect{bx, py + 170.0f, kBtnW, kBtnH},
        UiRect{bx, py + 230.0f, kBtnW, kBtnH},
    };
}

[[nodiscard]] inline PauseMenuLayout computePauseMenuLayout(int fbW, int fbH) noexcept {
    const f32 cx = static_cast<f32>(fbW) * 0.5f;
    const f32 cy = static_cast<f32>(fbH) * 0.5f;
    constexpr f32 kPanelW = 360.0f;
    constexpr f32 kPanelH = 296.0f;
    constexpr f32 kBtnW = 248.0f;
    constexpr f32 kBtnH = 44.0f;
    const f32 px = cx - kPanelW * 0.5f;
    const f32 py = cy - kPanelH * 0.5f;
    const f32 bx = cx - kBtnW * 0.5f;
    return PauseMenuLayout{
        UiRect{px, py, kPanelW, kPanelH},
        UiRect{bx, py + 96.0f, kBtnW, kBtnH},
        UiRect{bx, py + 154.0f, kBtnW, kBtnH},
        UiRect{bx, py + 212.0f, kBtnW, kBtnH},
    };
}

[[nodiscard]] inline HotbarLayout computeHotbarLayout(int fbW, int fbH) noexcept {
    const f32 cx = static_cast<f32>(fbW) * 0.5f;
    constexpr f32 kSlotSize = 52.0f;
    constexpr f32 kSlotGap = 4.0f;
    constexpr f32 kBarPad = 6.0f;
    constexpr std::size_t kSlotCount = 9U;
    const f32 innerW = static_cast<f32>(kSlotCount) * kSlotSize + static_cast<f32>(kSlotCount - 1U) * kSlotGap;
    const f32 barW = innerW + kBarPad * 2.0f;
    const f32 barH = kSlotSize + kBarPad * 2.0f;
    const f32 barX = cx - barW * 0.5f;
    const f32 barY = static_cast<f32>(fbH) - barH - 14.0f;
    HotbarLayout out{};
    out.bar = UiRect{barX, barY, barW, barH};
    for (std::size_t i = 0; i < kSlotCount; ++i) {
        out.slots[i] = UiRect{
            barX + kBarPad + static_cast<f32>(i) * (kSlotSize + kSlotGap),
            barY + kBarPad,
            kSlotSize,
            kSlotSize,
        };
    }
    return out;
}

[[nodiscard]] inline CreativeCatalogLayout computeCreativeCatalogLayout(int fbW, int fbH) noexcept {
    CreativeCatalogLayout out{};
    out.cellSize = 54.0f;
    out.cellGap = 6.0f;
    const f32 gridW = static_cast<f32>(CreativeCatalogLayout::kCols) * out.cellSize +
                      static_cast<f32>(CreativeCatalogLayout::kCols - 1) * out.cellGap;
    const f32 gridH = static_cast<f32>(CreativeCatalogLayout::kRows) * out.cellSize +
                      static_cast<f32>(CreativeCatalogLayout::kRows - 1) * out.cellGap;
    constexpr f32 kPad = 18.0f;
    const f32 panelW = gridW + kPad * 2.0f;
    const f32 panelH = 98.0f + gridH + 42.0f;
    const f32 cx = static_cast<f32>(fbW) * 0.5f;
    const HotbarLayout hb = computeHotbarLayout(fbW, fbH);
    const f32 maxCenterY = hb.bar.y - 20.0f - panelH * 0.5f;
    const f32 cy = std::min(static_cast<f32>(fbH) * 0.45f, maxCenterY);
    const f32 px = cx - panelW * 0.5f;
    const f32 py = std::max(14.0f, cy - panelH * 0.5f);

    out.panel = UiRect{px, py, panelW, panelH};
    out.closeBtn = UiRect{px + panelW - 36.0f, py + 12.0f, 24.0f, 24.0f};
    out.searchBox = UiRect{px + kPad, py + 48.0f, gridW, 32.0f};
    out.clearSearchBtn = UiRect{px + kPad + gridW - 28.0f, py + 52.0f, 24.0f, 24.0f};
    out.gridX = px + kPad;
    out.gridY = py + 92.0f;
    return out;
}

struct DebugLineVertex {
    glm::vec3 pos{0.0f};
    glm::vec4 color{1.0f};
};

struct ThermalCubeInstance {
    glm::vec4 posAndScale{0.0f, 0.0f, 0.0f, 1.0f};
    glm::vec4 colorAndAlpha{1.0f, 0.5f, 0.2f, 0.35f};
};

struct CampfireRenderInstance {
    glm::vec3 worldPos{0.0f};
    f32 yawRad = 0.0f;
    bool lit = false;
    u8 burnStage = 0U;      // 0 = full logs, 1 = low logs, 2 = empty ash/charcoal
    f32 charAmount = 0.0f;  // [0..1] progressive blackening of firewood logs
};

struct LogRenderInstance {
    glm::vec3 worldPos{0.0f};
    f32 yawRad = 0.0f;
    u8 species = 0U; // 0 = Oak, 1 = Pine, 2 = Birch
};

struct PropGpuMesh {
    gl::VertexArray vao;
    gl::Buffer vbo;
    gl::Buffer ebo;
    u32 indexCount = 0U;
};

struct InstancedTreeMesh {
    gl::VertexArray vao;
    gl::Buffer vbo;
    gl::Buffer ebo;
    gl::Buffer instanceVbo;
    u32 indexCount = 0;
    std::size_t instanceCapacity = 0;
};

struct SkyUniformLocs {
    GLint skyStops = -1;
    GLint skyStopPos = -1;
    GLint sunColor = -1;
    GLint ambientGround = -1;
    GLint ambientSky = -1;
    GLint valleyFogParams = -1;
};

/// OpenGL 4.6 DSA renderer with 3D Frustum Culling for Pure 3D Cubic Chunks.
/// Must live strictly on the main OpenGL thread and be destroyed before UniqueGlContext.
class Renderer {
public:
    explicit Renderer(const std::filesystem::path& assetsDir);
    ~Renderer() noexcept = default;

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    Renderer(Renderer&&) noexcept = default;
    Renderer& operator=(Renderer&&) noexcept = default;

    [[nodiscard]] ChunkGpuMesh uploadChunkMesh(const ChunkMeshData& meshData) const;
    [[nodiscard]] LodGpuMesh uploadLodMesh(const LodMeshData& meshData) const;
    [[nodiscard]] WaterGpuMesh uploadWaterMesh(const WaterMeshData& meshData) const;

    /// Uploads a 64x64 R8 mask of which (cx, cz) near chunk columns are currently loaded on GPU.
    void updateLoadedColumnMask(const std::array<u8, 64U * 64U>& mask, ColumnCoord origin) const noexcept;

    /// Renders standalone dark-monochrome Main Menu or World Loading Screen (zero world chunks required).
    void renderMenuScreen(int framebufferWidth, int framebufferHeight, const MenuUiState& menu);

    [[nodiscard]] RenderStats renderFrame(
        const entt::registry& registry,
        entt::entity cameraEntity,
        int framebufferWidth,
        int framebufferHeight,
        ColumnCoord loadedMaskOrigin,
        f32 fogEnd,
        f32 timeSec,
        const SkyFrameState& sky,
        const PerfStats& perfStats,
        const WaterForceSample& hudWaterSample,
        const WindSample& hudWind,
        const ThermoSample& hudThermo,
        const HotbarState& hotbar,
        BiomeId hudBiome,
        const std::optional<BlockHit>& targetedBlock,
        const std::optional<SoilData>& targetedSoil = std::nullopt,
        const std::vector<DebugLineVertex>& debugLines = {},
        const std::vector<ThermalCubeInstance>& thermalCubes = {},
        const std::vector<CampfireRenderInstance>& campfires = {},
        const std::vector<LogRenderInstance>& logProps = {},
        const MenuUiState& pauseOverlay = {});

private:
    void flushUiVerts(int framebufferWidth, int framebufferHeight);
    void ensureAuroraFbo(int framebufferWidth, int framebufferHeight);
    void renderHud(
        const glm::vec3& cameraPos,
        const glm::vec3& cameraFwd,
        const SkyFrameState& sky,
        const PerfStats& perfStats,
        const WaterForceSample& hudWaterSample,
        const WindSample& hudWind,
        const ThermoSample& hudThermo,
        const HotbarState& hotbar,
        BiomeId hudBiome,
        const std::optional<BlockHit>& targetedBlock,
        const std::optional<SoilData>& targetedSoil,
        const MenuUiState& pauseOverlay,
        int framebufferWidth,
        int framebufferHeight);

    // Non-stalling 3-frame ring buffer of OpenGL 4.6 GL_TIME_ELAPSED GPU timer queries
    std::array<gl::Query, 3> gpuTimerQueries_{};
    std::array<bool, 3> gpuTimerIssued_{};
    std::size_t gpuTimerWriteIdx_ = 0U;
    f32 lastGpuTimeMs_ = 0.0f;

    // Procedural Sky (4-stop gradient + sun + 3D-Voronoi twinkling stars + 25% res Aurora FBO)
    gl::Program skyProgram_;
    gl::Program auroraProgram_;
    gl::VertexArray skyVao_;
    gl::Texture skyNoise3DTex_;
    gl::Texture skyVoronoi3DTex_;
    gl::Framebuffer auroraFbo_;
    gl::Texture auroraColorTex_;
    int auroraWidth_ = 0;
    int auroraHeight_ = 0;

    GLint locAuroraInvVp_ = -1;
    GLint locAuroraTimeSec_ = -1;

    GLint locSkyInvVp_ = -1;
    GLint locSkyStops_ = -1;
    GLint locSkyStopPos_ = -1;
    GLint locSkySunDir_ = -1;
    GLint locSkySunDiskColor_ = -1;
    GLint locSkySunColor_ = -1;
    GLint locSkyAmbientSky_ = -1;
    GLint locSkyCameraPos_ = -1;
    GLint locSkySunDiskStrength_ = -1;
    GLint locSkySunDiskSharpness_ = -1;
    GLint locSkyNightVis_ = -1;
    GLint locSkyTimeSec_ = -1;
    GLint locSkyWind_ = -1;

    SkyUniformLocs blockSkyLocs_{};
    SkyUniformLocs leafSkyLocs_{};
    SkyUniformLocs lodSkyLocs_{};
    SkyUniformLocs treeSkyLocs_{};
    SkyUniformLocs grassSkyLocs_{};
    SkyUniformLocs lilySkyLocs_{};
    SkyUniformLocs waterSkyLocs_{};

    gl::Program blockProgram_;
    gl::Program leafProgram_;
    gl::Texture blockAtlas_;
    gl::Program lodProgram_;
    gl::Texture loadedColumnMaskTex_;

    gl::Program treeProgram_;
    gl::Texture foliageArrayTex_;
    InstancedTreeMesh branchMesh_;
    InstancedTreeMesh foliageMesh_;
    std::vector<BranchInstanceData> branchInstances_;
    std::vector<FoliageInstanceData> foliageInstances_;

    gl::Program grassProgram_;
    gl::Texture grassArrayTex_;
    InstancedTreeMesh grassMesh_;
    std::vector<GrassInstanceData> grassInstances_;
    GLint locGrassViewProj_ = -1;
    GLint locGrassLightViewProj_ = -1;
    GLint locGrassTimeSec_ = -1;
    GLint locGrassCameraPos_ = -1;
    GLint locGrassFadeStart_ = -1;
    GLint locGrassFadeEnd_ = -1;
    GLint locGrassSkyColor_ = -1;
    GLint locGrassSunDir_ = -1;
    GLint locGrassFogStart_ = -1;
    GLint locGrassFogEnd_ = -1;
    GLint locGrassWind_ = -1;

    gl::Program lilyProgram_;
    gl::Texture lilyArrayTex_;
    InstancedTreeMesh lilyMesh_;
    std::vector<GrassInstanceData> lilyInstances_;
    GLint locLilyViewProj_ = -1;
    GLint locLilyLightViewProj_ = -1;
    GLint locLilyTimeSec_ = -1;
    GLint locLilyCameraPos_ = -1;
    GLint locLilyFadeStart_ = -1;
    GLint locLilyFadeEnd_ = -1;
    GLint locLilySkyColor_ = -1;
    GLint locLilySunDir_ = -1;
    GLint locLilyFogStart_ = -1;
    GLint locLilyFogEnd_ = -1;

    gl::Program waterProgram_;
    GLint locWaterViewProj_ = -1;
    GLint locWaterLightViewProj_ = -1;
    GLint locWaterTimeSec_ = -1;
    GLint locWaterCameraPos_ = -1;
    GLint locWaterSkyColor_ = -1;
    GLint locWaterSunDir_ = -1;
    GLint locWaterFogStart_ = -1;
    GLint locWaterFogEnd_ = -1;

    // 2048x2048 OpenGL 4.6 DSA Directional Sun Shadow Map
    static constexpr GLsizei kShadowMapSize = 2048;
    gl::Framebuffer shadowFbo_;
    gl::Texture shadowDepthTex_;
    gl::Program shadowBlockProgram_;
    gl::Program shadowTreeProgram_;
    gl::Program shadowGrassProgram_;
    GLint locShadowBlockLightVp_ = -1;
    GLint locShadowBlockModel_ = -1;
    GLint locShadowBlockIsFoliage_ = -1;
    GLint locShadowTreeLightVp_ = -1;
    GLint locShadowTreeTimeSec_ = -1;
    GLint locShadowTreeIsFoliage_ = -1;
    GLint locShadowGrassLightVp_ = -1;
    GLint locShadowGrassTimeSec_ = -1;
    GLint locShadowGrassCameraPos_ = -1;
    GLint locShadowGrassFadeStart_ = -1;
    GLint locShadowGrassFadeEnd_ = -1;

    gl::Program uiProgram_;
    gl::VertexArray uiVao_;
    gl::Buffer uiVbo_;
    std::size_t uiVboCapacity_ = 0;
    std::vector<UiVertex> uiVerts_;

    // 3D shape-aware block selection wireframe box
    gl::Program outlineProgram_;
    gl::VertexArray outlineVao_;
    gl::Buffer outlineVbo_;
    GLint locOutlineViewProj_ = -1;
    GLint locOutlineBoxMin_ = -1;
    GLint locOutlineBoxMax_ = -1;
    GLint locOutlineColor_ = -1;

    // 3D colored debug line renderer (e.g. Wind Vector Field overlay toggled via [V])
    gl::Program debugLineProgram_;
    gl::VertexArray debugLineVao_;
    gl::Buffer debugLineVbo_;
    std::size_t debugLineCapacity_ = 0;
    GLint locDebugLineViewProj_ = -1;

    // 3D volumetric translucent voxel heatmap & fire/smoke particle renderer
    gl::Program thermalCubeProgram_;
    InstancedTreeMesh thermalCubeMesh_;
    GLint locThermalCubeViewProj_ = -1;

    // 3D Blockbench Prop renderer (Campfire 3 burn stages + Firewood Log Piles for Oak/Pine/Birch)
    gl::Program propProgram_;
    std::array<PropGpuMesh, 3> campfireMeshes_{};
    gl::Texture campfireTex_;
    PropGpuMesh firewoodMesh_{};
    std::array<gl::Texture, 3> firewoodTextures_{};
    GLint locPropViewProj_ = -1;
    GLint locPropLightViewProj_ = -1;
    GLint locPropWorldPos_ = -1;
    GLint locPropYawRad_ = -1;
    GLint locPropSunDir_ = -1;
    GLint locPropCameraPos_ = -1;
    GLint locPropFogStart_ = -1;
    GLint locPropFogEnd_ = -1;
    GLint locPropTimeSec_ = -1;
    GLint locPropLit_ = -1;
    GLint locPropCharAmount_ = -1;
    SkyUniformLocs propSkyLocs_{};

    GLint locViewProj_ = -1;
    GLint locLightViewProj_ = -1;
    GLint locModel_ = -1;
    GLint locSunDir_ = -1;
    GLint locCameraPos_ = -1;
    GLint locSkyColor_ = -1;
    GLint locTimeSec_ = -1;
    GLint locFogStart_ = -1;
    GLint locFogEnd_ = -1;

    GLint locLeafViewProj_ = -1;
    GLint locLeafLightViewProj_ = -1;
    GLint locLeafModel_ = -1;
    GLint locLeafSunDir_ = -1;
    GLint locLeafCameraPos_ = -1;
    GLint locLeafSkyColor_ = -1;
    GLint locLeafTimeSec_ = -1;
    GLint locLeafFogStart_ = -1;
    GLint locLeafFogEnd_ = -1;

    GLint locLodViewProj_ = -1;
    GLint locLodLightViewProj_ = -1;
    GLint locLodSunDir_ = -1;
    GLint locLodCameraPos_ = -1;
    GLint locLodSkyColor_ = -1;
    GLint locLodTimeSec_ = -1;
    GLint locLodLoadedOrigin_ = -1;
    GLint locLodFogStart_ = -1;
    GLint locLodFogEnd_ = -1;

    GLint locTreeViewProj_ = -1;
    GLint locTreeLightViewProj_ = -1;
    GLint locTreeTimeSec_ = -1;
    GLint locTreeIsFoliage_ = -1;
    GLint locTreeCameraPos_ = -1;
    GLint locTreeSkyColor_ = -1;
    GLint locTreeSunDir_ = -1;
    GLint locTreeFogStart_ = -1;
    GLint locTreeFogEnd_ = -1;
    GLint locTreeWind_ = -1;

    GLint locUiViewport_ = -1;
};

} // namespace voxel
