#pragma once

#include "core/SdlContext.hpp"
#include "gfx/GlHandle.hpp"
#include "gfx/IRenderer.hpp"
#include "gfx/UiComposer.hpp"
#include "gfx/UiFontAtlas.hpp"

#include <unordered_map>

namespace voxel {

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

struct PointLightBatch {
    static constexpr std::size_t kMaxLights = 8U;
    int count = 0;
    std::array<glm::vec4, kMaxLights> posRadius{}; // xyz = world pos, w = radius (m)
    std::array<glm::vec4, kMaxLights> color{};     // rgb = HDR warm light color, w = unused
};

struct SkyUniformLocs {
    GLint skyStops = -1;
    GLint skyStopPos = -1;
    GLint sunColor = -1;
    GLint ambientGround = -1;
    GLint ambientSky = -1;
    GLint valleyFogParams = -1;
    GLint underwaterParams = -1;
    GLint pointLightCount = -1;
    GLint pointLightPosRadius = -1;
    GLint pointLightColor = -1;
    GLint seasonParams = -1;
    GLint seasonWeights = -1;
    GLint weatherParams = -1;
};

/// OpenGL 4.6 DSA renderer with 3D Frustum Culling for Pure 3D Cubic Chunks.
/// Permanent Auto-Fallback backend behind IRenderer. Owns UniqueGlContext as its FIRST GPU member
/// so all OpenGL handles and pooled meshes are destroyed strictly BEFORE the GL context tears down.
class Renderer final : public IRenderer {
public:
    Renderer(SDL_Window* window, const std::filesystem::path& assetsDir);
    ~Renderer() noexcept override = default;

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    Renderer(Renderer&&) = delete;
    Renderer& operator=(Renderer&&) = delete;

    [[nodiscard]] GraphicsBackend backend() const noexcept override { return GraphicsBackend::OpenGL; }
    [[nodiscard]] const char* backendDisplayName() const noexcept override { return "OpenGL 4.6 DSA"; }
    [[nodiscard]] const char* gpuDeviceName() const noexcept override { return gpuDeviceName_.c_str(); }

    [[nodiscard]] i32 setVsyncMode(i32 mode) noexcept override;
    void presentFrame() noexcept override;
    [[nodiscard]] bool captureFramebufferRgb(int width, int height, std::vector<u8>& outTopDownRgb) const override;
    [[nodiscard]] bool checkGpuErrors(std::string& outError) const override;

    void releaseMesh(u64 meshId) noexcept override;

    [[nodiscard]] ChunkGpuMesh uploadChunkMesh(const ChunkMeshData& meshData) override;
    [[nodiscard]] LodGpuMesh uploadLodMesh(const LodMeshData& meshData) override;
    [[nodiscard]] WaterGpuMesh uploadWaterMesh(const WaterMeshData& meshData) override;
    void updateDynamicWaterMesh(const WaterMeshData& meshData) override;
    void updatePaintOverlayMesh(const PaintOverlayMeshData& meshData) override;

    void updatePlayerSkinTexture(std::span<const u8> rgba64x64) noexcept override;
    void updateLoadedColumnMask(const std::array<u8, 64U * 64U>& mask, ColumnCoord origin) const noexcept override;
    void applyGraphicsSettings(const GraphicsSettings& settings) override;
    void warmupShadersAndCaches() override;

    void renderMenuScreen(int framebufferWidth, int framebufferHeight, const MenuUiState& menu) override;

    [[nodiscard]] std::vector<SkeletonBoneSpawnTransform>
    captureSkeletonDeathPieces(const SkeletonRenderInstance& sk) const override;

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
        std::span<const GroundPlacedItemRenderInstance> placedGroundItems = {}) override;

    [[nodiscard]] glm::vec3 lastRodTipWorldPos() const noexcept override { return lastRodTipWorldPos_; }
    [[nodiscard]] bool hasLastRodTipWorldPos() const noexcept override { return hasLastRodTipWorldPos_; }

private:
    struct GlPooledMesh {
        gl::VertexArray vao;
        gl::Buffer vbo;
        gl::Buffer ebo;
    };

    [[nodiscard]] const GlPooledMesh* lookupMesh(u64 meshId) const noexcept;
    void flushUiVerts(int framebufferWidth, int framebufferHeight, GLuint textureId = 0U);
    void renderUiFrame(int framebufferWidth, int framebufferHeight, const UiFrameData& frame);
    void renderUiToolIcons(int framebufferWidth, int framebufferHeight, std::span<const UiToolIconDraw> icons);
    void renderUiPlayerPreview(
        int framebufferWidth,
        int framebufferHeight,
        const UiRect& box,
        f32 mouseX,
        f32 mouseY,
        f32 timeSec,
        const HotbarItem& heldItem,
        const std::array<BackHolsterSlotRender, 2>& backHolster,
        BodyType bodyType = BodyType::Male,
        u8 hairStyleIdx = 1U,
        const glm::vec3& hairColor = glm::vec3{0.32f, 0.21f, 0.14f},
        std::optional<f32> overrideYawDeg = std::nullopt);
    void renderBackHolsteredTools(
        const glm::mat4& torsoMat,
        const std::array<BackHolsterSlotRender, 2>& backHolster,
        u32* outTrianglesDrawn) const;
    void ensureAuroraFbo(int framebufferWidth, int framebufferHeight);
    void renderHud(
        const glm::vec3& cameraPos,
        const glm::vec3& cameraFwd,
        const glm::mat4& viewProj,
        const SkyFrameState& sky,
        const PerfStats& perfStats,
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
        int framebufferWidth,
        int framebufferHeight);

    // STRICT DESTRUCTION ORDER: window_ and glContext_ MUST stay above all gl:: handles & pooledMeshes_!
    SDL_Window* window_ = nullptr;
    UniqueGlContext glContext_;
    std::string gpuDeviceName_{"unknown"};
    std::unordered_map<u64, GlPooledMesh> pooledMeshes_;
    u64 nextMeshId_ = 1ULL;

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
    GLint locSkyCloudDrift_ = -1;
    GLint locSkyUnderwater_ = -1;
    GLint locSkyWeather_ = -1;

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
    InstancedTreeMesh shadowBranchMesh_;
    InstancedTreeMesh shadowFoliageMesh_;
    std::vector<BranchInstanceData> branchInstances_;
    std::vector<FoliageInstanceData> foliageInstances_;
    std::vector<GrassInstanceData> grassFarScratch_;

    // GPU-resident instance VBO cache state (avoids per-frame CPU copies & AMD buffer-sync stalls!)
    glm::vec3 cachedTreeCamPos_{1e9f};
    glm::vec3 cachedTreeCamFwd_{0.0f, 0.0f, -1.0f};
    std::size_t cachedTreeEntityCount_ = 0U;
    u64 cachedTreeVersionSum_ = 0ULL;
    u64 cachedShadowTreeVersionSum_ = 0ULL;
    std::size_t cachedLodTileCount_ = 0U;
    u32 cachedBranchCount_ = 0U;
    u32 cachedFoliageCount_ = 0U;
    u32 cachedTreesDrawn_ = 0U;

    glm::vec3 cachedShadowCamPos_{1e9f};
    glm::vec3 cachedShadowSunDir_{0.0f, 1.0f, 0.0f};
    std::size_t cachedShadowTreeCount_ = 0U;
    u32 cachedShadowBranchCount_ = 0U;
    u32 cachedShadowFoliageCount_ = 0U;

    glm::vec3 cachedGrassCamPos_{1e9f};
    glm::vec3 cachedGrassCamFwd_{0.0f, 0.0f, -1.0f};
    std::size_t cachedGrassTotalCount_ = 0U;
    u32 cachedGrassCount_ = 0U;
    u32 cachedGrassShadowCount_ = 0U;
    u32 cachedLilyCount_ = 0U;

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
    GLint locGrassPlayerBend_ = -1;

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
    WaterGpuMesh dynamicWaterMesh_{};
    gl::Program paintOverlayProgram_;
    PropGpuMesh paintOverlayMesh_{};
    GLint locPaintViewProj_ = -1;
    GLint locPaintLightViewProj_ = -1;
    GLint locPaintSunDir_ = -1;
    GLint locPaintCameraPos_ = -1;
    GLint locPaintTimeSec_ = -1;
    GLint locPaintFogStart_ = -1;
    GLint locPaintFogEnd_ = -1;
    SkyUniformLocs paintOverlaySkyLocs_{};
    glm::vec3 activePaintIconTipColor_{0.77f, 0.15f, 0.19f};
    GLint locWaterViewProj_ = -1;
    GLint locWaterLightViewProj_ = -1;
    GLint locWaterTimeSec_ = -1;
    GLint locWaterCameraPos_ = -1;
    GLint locWaterSkyColor_ = -1;
    GLint locWaterSunDir_ = -1;
    GLint locWaterFogStart_ = -1;
    GLint locWaterFogEnd_ = -1;
    GLint locWaterWind_ = -1;
    GLint locWaterPlayerRing_ = -1;
    GLint locWaterRippleCount_ = -1;
    GLint locWaterRipples_ = -1;

    void recreateShadowMap(GLsizei size);

    // Dynamic OpenGL 4.6 DSA Directional Sun Shadow Map (Off / 1024 / 2048 / 4096)
    GLsizei shadowMapSize_ = 2048;
    bool shadowsEnabled_ = true;
    f32 grassFadeEndM_ = 280.0f;
    f32 fogDensityScale_ = 1.0f;
    f32 nearChunkRadiusM_ = 224.0f;
    LodTreeQuality lodTreeQuality_ = LodTreeQuality::High;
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
    GLint locShadowTreeWind_ = -1;
    GLint locShadowTreeSeasonParams_ = -1;
    GLint locShadowGrassLightVp_ = -1;
    GLint locShadowGrassTimeSec_ = -1;
    GLint locShadowGrassCameraPos_ = -1;
    GLint locShadowGrassFadeStart_ = -1;
    GLint locShadowGrassFadeEnd_ = -1;
    GLint locShadowGrassPlayerBend_ = -1;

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

    // 3D Blockbench Prop renderer (Campfire 3 burn stages + Firewood Log Piles + Articulated Player Rig)
    gl::Program propProgram_;
    std::array<PropGpuMesh, 3> campfireMeshes_{};
    gl::Texture campfireTex_;
    PropGpuMesh firewoodMesh_{};
    std::array<gl::Texture, 10> firewoodTextures_{};
    BbModelData playerModel_{};
    std::vector<PropGpuMesh> playerBoneMeshes_{};
    BbModelData playerFemaleModel_{};
    std::vector<PropGpuMesh> playerFemaleBoneMeshes_{};
    std::vector<glm::mat4> playerBoneMatrices_{};
    gl::Texture playerTex_;
    std::array<PropGpuMesh, kHairStyleCount> hairMeshes_{};
    gl::Texture hairTex_;
    BbModelData skeletonModel_{};
    std::vector<PropGpuMesh> skeletonBoneMeshes_{};
    std::vector<glm::vec3> skeletonBoneLocalCenter_{};
    std::vector<glm::vec3> skeletonBoneLocalHalfExtents_{};
    std::vector<glm::mat4> skeletonBoneMatrices_{};
    gl::Texture skeletonTex_;
    // Single-draw-call dynamic VBO for 3D Voronoi block fracture shards
    gl::VertexArray shardVao_;
    gl::Buffer shardVbo_;
    std::size_t shardVboCapacity_ = 0U;

    GLint locPropViewProj_ = -1;
    GLint locPropLightViewProj_ = -1;
    GLint locPropModel_ = -1;
    GLint locPropSunDir_ = -1;
    GLint locPropCameraPos_ = -1;
    GLint locPropFogStart_ = -1;
    GLint locPropFogEnd_ = -1;
    GLint locPropTimeSec_ = -1;
    GLint locPropLit_ = -1;
    GLint locPropCharAmount_ = -1;
    GLint locPropGhostAlpha_ = -1;
    GLint locPropTintColor_ = -1;
    SkyUniformLocs propSkyLocs_{};

    // 3D Blockbench Ground Foraging Props (4 Cobblestone + 4 Flint + 4 CopperBit + 4 Under-Tree Stick variants, Instanced!)
    gl::Program groundPropProgram_;
    gl::Texture cobblePropTex_;
    gl::Texture flintPropTex_;
    gl::Texture copperBitPropTex_;
    gl::Texture stickPropTex_;
    std::array<InstancedTreeMesh, 4> cobbleVariantMeshes_{};
    std::array<InstancedTreeMesh, 4> flintVariantMeshes_{};
    std::array<InstancedTreeMesh, 4> copperBitVariantMeshes_{};
    std::array<InstancedTreeMesh, 4> stickVariantMeshes_{};
    std::array<std::vector<GroundPropGpuInstance>, 4> cobbleInstances_{};
    std::array<std::vector<GroundPropGpuInstance>, 4> flintInstances_{};
    std::array<std::vector<GroundPropGpuInstance>, 4> copperBitInstances_{};
    std::array<std::vector<GroundPropGpuInstance>, 4> stickInstances_{};
    // 6 Volumetric 3D Marine Coral Reef & Benthos Props (BrainCoral, TableCoral, TubeSponge, GiantClam, SeaUrchin, Starfish)
    std::array<gl::Texture, 6> reefPropTex_{};
    std::array<InstancedTreeMesh, 6> reefPropMeshes_{};
    std::array<std::vector<GroundPropGpuInstance>, 6> reefPropInstances_{};
    // 8 Volumetric 3D Terrestrial Flora Archetypes (42 species via PlantRegistry!)
    std::array<gl::Texture, kFloraPropKindCount> floraPropTex_{};
    std::array<InstancedTreeMesh, kFloraPropKindCount> floraPropMeshes_{};
    std::array<std::vector<GroundPropGpuInstance>, kFloraPropKindCount> floraPropInstances_{};
    GLint locGroundPropViewProj_ = -1;
    GLint locGroundPropLightViewProj_ = -1;
    GLint locGroundPropSunDir_ = -1;
    GLint locGroundPropCameraPos_ = -1;
    GLint locGroundPropFogStart_ = -1;
    GLint locGroundPropFogEnd_ = -1;
    SkyUniformLocs groundPropSkyLocs_{};

    struct ToolGpuModel {
        PropGpuMesh handleMesh{};
        PropGpuMesh bladeMesh{};
        gl::Texture texture{};
        glm::vec3 boundsMin{0.0f};
        glm::vec3 boundsMax{0.0f};
    };
    std::array<ToolGpuModel, static_cast<std::size_t>(kMaxToolKind) + 1U> toolModels_{};
    ToolGpuModel scaffoldIconModel_{};
    // 4-segment flexible reel-less wooden fishing rod + floating cork bobber + 3D line cache
    std::array<PropGpuMesh, 4> fishingRodSegMeshes_{};
    std::array<glm::vec3, 4> fishingRodSegPivots_{};
    f32 fishingRodTipLenMeters_ = 0.3375f;
    PropGpuMesh fishingBobberMesh_{};
    gl::Texture fishingBobberTex_;
    glm::vec3 lastRodTipWorldPos_{0.0f};
    bool hasLastRodTipWorldPos_ = false;
    std::vector<DebugLineVertex> fishingLineVerts_;
    std::vector<UiToolIconDraw> uiToolIcons_;
    gl::Texture whiteTex_;
    gl::Texture uiFontTex_;
    UiFontAtlas uiFont_;
    UiFrameData uiFrame_;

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
    GLint locTreePlayerBend_ = -1;

    // 12-Species Freshwater & Saltwater Schooling Fish (7 Blockbench Archetypes, GPU Sine-Wave Swim Wag!)
    gl::Program fishProgram_;
    gl::Texture fishArrayTex_;
    std::array<InstancedTreeMesh, kFishArchetypeCount> fishArchetypeMeshes_{};
    GLint locFishViewProj_ = -1;
    GLint locFishLightViewProj_ = -1;
    GLint locFishCameraPos_ = -1;
    GLint locFishSunDir_ = -1;
    GLint locFishTimeSec_ = -1;
    GLint locFishFogStart_ = -1;
    GLint locFishFogEnd_ = -1;
    SkyUniformLocs fishSkyLocs_{};

    // 12-Species Multi-Biome Bird Ecosystem (6 Blockbench Archetypes, GPU Wing-Flap/Glide/Perch/Float!)
    gl::Program birdProgram_;
    gl::Texture birdArrayTex_;
    std::array<InstancedTreeMesh, kBirdArchetypeCount> birdArchetypeMeshes_{};
    GLint locBirdViewProj_ = -1;
    GLint locBirdLightViewProj_ = -1;
    GLint locBirdCameraPos_ = -1;
    GLint locBirdSunDir_ = -1;
    GLint locBirdNightVis_ = -1;
    GLint locBirdFogStart_ = -1;
    GLint locBirdFogEnd_ = -1;
    SkyUniformLocs birdSkyLocs_{};

    GLint locUiViewport_ = -1;
};

} // namespace voxel
