#pragma once

#include "gfx/GpuMeshToken.hpp"
#include "gfx/RendererTypes.hpp"

#include <SDL3/SDL_video.h>

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace voxel {

struct GraphicsBootstrap {
    GraphicsBackend requestedBackend = GraphicsBackend::Auto;
    GraphicsBackend resolvedBackend = GraphicsBackend::OpenGL;
    SDL_WindowFlags windowFlags = 0U;
    std::string fallbackNotice{};
};

/// Resolves the active graphics backend (Auto -> Vulkan 1.3 if available & implemented, else OpenGL 4.6 fallback),
/// configures any pre-window SDL attributes (such as OpenGL 4.6 Core attributes), and returns SDL window creation flags.
[[nodiscard]] GraphicsBootstrap prepareGraphicsBackend(GraphicsBackend requested);

/// Backend-agnostic renderer interface implemented by OpenGL 4.6 DSA (GlRenderer/Renderer) and Vulkan 1.3 (VkRenderer).
/// Inherits GpuMeshPool so backend-agnostic GpuMeshToken components release GPU buffers safely on destruction.
class IRenderer : public GpuMeshPool {
public:
    ~IRenderer() noexcept override = default;

    [[nodiscard]] virtual GraphicsBackend backend() const noexcept = 0;
    [[nodiscard]] virtual const char* backendDisplayName() const noexcept = 0;
    [[nodiscard]] virtual const char* gpuDeviceName() const noexcept = 0;

    /// Sets live swap interval (0 = Off/Uncapped, -1 = Adaptive, 1 = On). Returns the actual applied mode.
    [[nodiscard]] virtual i32 setVsyncMode(i32 mode) noexcept = 0;

    /// Presents the rendered frame to the window swapchain / backbuffer.
    virtual void presentFrame() noexcept = 0;

    /// Reads back the current framebuffer as tightly packed top-down RGB24 bytes (for automated screenshot captures).
    [[nodiscard]] virtual bool captureFramebufferRgb(int width, int height, std::vector<u8>& outTopDownRgb) const = 0;

    /// Checks whether any backend/validation error occurred; returns true when clean (GL_NO_ERROR / 0 Vk validation errors).
    [[nodiscard]] virtual bool checkGpuErrors(std::string& outError) const = 0;

    [[nodiscard]] virtual ChunkGpuMesh uploadChunkMesh(const ChunkMeshData& meshData) = 0;
    [[nodiscard]] virtual LodGpuMesh uploadLodMesh(const LodMeshData& meshData) = 0;
    [[nodiscard]] virtual WaterGpuMesh uploadWaterMesh(const WaterMeshData& meshData) = 0;
    virtual void updateDynamicWaterMesh(const WaterMeshData& meshData) = 0;
    virtual void updatePaintOverlayMesh(const PaintOverlayMeshData& meshData) = 0;

    virtual void updatePlayerSkinTexture(std::span<const u8> rgba64x64) noexcept = 0;
    virtual void updateLoadedColumnMask(const std::array<u8, 64U * 64U>& mask, ColumnCoord origin) const noexcept = 0;
    virtual void applyGraphicsSettings(const GraphicsSettings& settings) = 0;
    /// Pre-warms shader programs, pipeline caches, and GPU texture residency during the Loading Screen
    /// so entering gameplay has zero first-draw shader compilation or texture-paging hitching.
    virtual void warmupShadersAndCaches() = 0;

    virtual void renderMenuScreen(int framebufferWidth, int framebufferHeight, const MenuUiState& menu) = 0;

    [[nodiscard]] virtual std::vector<SkeletonBoneSpawnTransform>
    captureSkeletonDeathPieces(const SkeletonRenderInstance& sk) const = 0;

    [[nodiscard]] virtual RenderStats renderFrame(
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
        const PlayerRenderState& playerState = {},
        const std::vector<ShardVertex>& fractureShards = {},
        const std::vector<GhostBlueprintRenderInstance>& ghostBlueprints = {},
        const MenuUiState& pauseOverlay = {},
        const std::vector<ShardVertex>& crackOverlayVerts = {},
        std::span<const SkeletonRenderInstance> skeletons = {},
        std::span<const SkeletonBoneDebrisRenderInstance> skeletonDebris = {},
        std::span<const FloatingCombatTextRender> floatingCombatTexts = {},
        std::span<const PlacedTorchRenderInstance> placedTorches = {},
        const std::array<std::vector<FishRenderInstance>, kFishArchetypeCount>* fishBuckets = nullptr,
        const std::array<std::vector<BirdRenderInstance>, kBirdArchetypeCount>* birdBuckets = nullptr,
        std::span<const GroundPlacedItemRenderInstance> placedGroundItems = {}) = 0;

    [[nodiscard]] virtual glm::vec3 lastRodTipWorldPos() const noexcept = 0;
    [[nodiscard]] virtual bool hasLastRodTipWorldPos() const noexcept = 0;
};

/// Creates the resolved backend renderer (OpenGL 4.6 DSA or Vulkan 1.3) attached to `window`.
[[nodiscard]] std::unique_ptr<IRenderer> createRenderer(
    GraphicsBackend resolvedBackend,
    SDL_Window* window,
    const std::filesystem::path& assetsDir);

} // namespace voxel
