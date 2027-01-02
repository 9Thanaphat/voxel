#pragma once

#include "gfx/BbModel.hpp"
#include "gfx/IRenderer.hpp"
#include "gfx/UiComposer.hpp"
#include "gfx/UiFontAtlas.hpp"
#include "gfx/vk/VkContext.hpp"
#include "gfx/vk/VkHandle.hpp"
#include "gfx/vk/VkShaderData.hpp"
#include "gfx/vk/VkSubAllocator.hpp"
#include "gfx/vk/VkSwapchain.hpp"

#include <array>
#include <filesystem>
#include <unordered_map>
#include <utility>
#include <vector>

namespace voxel::vk {

/// Full Vulkan 1.3 Dynamic Rendering implementation of IRenderer.
/// Non-copyable, non-movable (referenced by GpuMeshToken via GpuMeshPool*).
class VkRenderer final : public IRenderer {
public:
    VkRenderer(SDL_Window* window, const std::filesystem::path& assetsDir);
    ~VkRenderer() noexcept override;

    VkRenderer(const VkRenderer&) = delete;
    VkRenderer& operator=(const VkRenderer&) = delete;
    VkRenderer(VkRenderer&&) = delete;
    VkRenderer& operator=(VkRenderer&&) = delete;

    [[nodiscard]] GraphicsBackend backend() const noexcept override { return GraphicsBackend::Vulkan; }
    [[nodiscard]] const char* backendDisplayName() const noexcept override { return ctx_.backendDisplayName().c_str(); }
    [[nodiscard]] const char* gpuDeviceName() const noexcept override { return ctx_.deviceName().c_str(); }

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
    struct PooledMesh {
        Buffer vbo;
        Buffer ibo;
        u32 indexCount = 0U;
        bool inChunkMegaBuffer = false;
        SubAllocation megaVerts{};
        SubAllocation megaIndices{};
    };

    struct RetiredChunkAlloc {
        u64 retireFrame = 0U;
        SubAllocation verts{};
        SubAllocation indices{};
    };

    struct StaticMesh {
        Buffer vbo;
        Buffer ibo;
        u32 indexCount = 0U;
    };

    struct DynamicBuffer {
        Buffer buf;
        VkDeviceSize capacity = 0U;
    };

    struct FrameDynamicBuffers {
        Buffer ubo;
        Buffer previewUbo;
        Buffer iconUbo;
        Buffer chunkOriginsSsbo;
        Buffer indirectOpaqueCmds;
        Buffer indirectLeafCmds;
        Buffer indirectShadowCmds;
        Buffer indirectCounts;
        DynamicBuffer branchInst;
        DynamicBuffer shadowBranchInst;
        DynamicBuffer foliageInst;
        DynamicBuffer grassInst;
        DynamicBuffer lilyInst;
        DynamicBuffer thermalInst;
        DynamicBuffer debugLineVerts;
        DynamicBuffer groundPropInst;
        DynamicBuffer shardVerts;
        DynamicBuffer crackVerts;
        DynamicBuffer uiVerts;
        std::array<DynamicBuffer, kFishArchetypeCount> fishInst{};
        std::array<DynamicBuffer, kBirdArchetypeCount> birdInst{};
    };

    struct PropMaterialEntry {
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkImageView texView = VK_NULL_HANDLE;
    };

    struct ToolVkModel {
        StaticMesh handleMesh;
        StaticMesh bladeMesh;
        Image tex;
        VkDescriptorSet matSet = VK_NULL_HANDLE;
        glm::vec3 boundsMin{0.0f};
        glm::vec3 boundsMax{0.0f};
    };

    struct GroundPropSet {
        Image tex;
        VkDescriptorSet matSet = VK_NULL_HANDLE;
        std::array<StaticMesh, kGroundPropVariants> variants{};
    };

    void initDescriptorLayoutsAndPool();
    void initTexturesAndSamplers(const std::filesystem::path& assetsDir);
    void initStaticMeshes(const std::filesystem::path& assetsDir);
    void initPipelines(const std::filesystem::path& spvDir);
    void initEntityAndPropPipelines(const std::filesystem::path& spvDir);
    void initEntityAndPropAssets(const std::filesystem::path& assetsDir);
    void recreateShadowMap(u32 resolution);
    void recreateAuroraTarget(u32 width, u32 height);
    [[nodiscard]] VkDescriptorSet allocatePropMaterialSet(VkImageView texView);
    void writeAllMaterialDescriptorSets();
    void writeMaterialSet(
        VkDescriptorSet dstSet,
        VkImageView tex2D0, VkSampler samp0,
        VkImageView tex2D1, VkSampler samp1,
        VkImageView texArr2, VkSampler samp2,
        VkImageView texArr3, VkSampler samp3,
        VkImageView shadowView, VkSampler shadowSamp,
        VkImageView noise3DView, VkSampler noise3DSamp,
        VkImageView voronoi3DView, VkSampler voronoi3DSamp,
        VkImageView auroraView, VkSampler auroraSamp);

    void retireBuffer(Buffer&& buf) noexcept;
    void flushRetiredBuffers(u64 completedFrame) noexcept;
    void ensureDynamicBuffer(DynamicBuffer& db, VkDeviceSize requiredBytes, VkBufferUsageFlags usage);
    void uploadDynamicData(DynamicBuffer& db, const void* data, VkDeviceSize byteSize, VkBufferUsageFlags usage);

    void setFlippedViewport(VkCommandBuffer cmd, u32 width, u32 height) noexcept;
    void setFlippedViewportRect(VkCommandBuffer cmd, f32 x, f32 y, f32 w, f32 h) noexcept;
    void pushConstants(VkCommandBuffer cmd, const DrawPushConstants& pc) noexcept;
    void drawPropMesh(
        VkCommandBuffer cmd,
        VkDescriptorSet matSet,
        const StaticMesh& mesh,
        const glm::mat4& modelMat,
        const glm::vec3& tint = glm::vec3{1.0f},
        f32 lit = 0.0f,
        f32 charAmount = 0.0f,
        f32 ghostAlpha = 1.0f) noexcept;
    void drawToolItem(
        VkCommandBuffer cmd,
        ToolKind tool,
        MetalType metal,
        const glm::mat4& modelMat,
        const glm::vec3& paintTipColor,
        f32 timeSec = 0.0f,
        f32 ghostAlpha = 1.0f,
        u32* outTrianglesDrawn = nullptr) noexcept;
    void renderBackHolsteredTools(
        VkCommandBuffer cmd,
        const glm::mat4& torsoMat,
        const std::array<BackHolsterSlotRender, 2>& backHolster,
        const glm::vec3& paintTipColor,
        f32 timeSec,
        u32* outTrianglesDrawn) noexcept;
    void renderGroundAndReefProps(
        VkCommandBuffer cmd,
        u32 slot,
        const entt::registry& registry,
        const glm::vec3& camPos,
        const glm::mat4& viewProj,
        RenderStats& stats);
    void renderEntitiesAndProps(
        VkCommandBuffer cmd,
        u32 slot,
        f32 timeSec,
        const glm::vec3& camPos,
        const std::vector<CampfireRenderInstance>& campfires,
        const std::vector<LogRenderInstance>& logProps,
        const PlayerRenderState& playerState,
        const std::vector<ShardVertex>& fractureShards,
        const std::vector<GhostBlueprintRenderInstance>& ghostBlueprints,
        const std::vector<ShardVertex>& crackOverlayVerts,
        std::span<const SkeletonRenderInstance> skeletons,
        std::span<const SkeletonBoneDebrisRenderInstance> skeletonDebris,
        std::span<const PlacedTorchRenderInstance> placedTorches,
        std::span<const GroundPlacedItemRenderInstance> placedGroundItems,
        RenderStats& stats);
    void renderCharacterPreview3D(
        VkCommandBuffer cmd,
        u32 slot,
        u32 fbW,
        u32 fbH,
        const UiRect& box,
        BodyType bodyType,
        u8 hairStyleIdx,
        const glm::vec3& hairColor,
        f32 mouseX,
        f32 mouseY,
        f32 timeSec,
        const HotbarItem& heldItem,
        const std::array<BackHolsterSlotRender, 2>& backHolster,
        const glm::vec3& paintTipColor,
        std::optional<f32> overrideYawDeg);
    void renderUiToolIcons(
        VkCommandBuffer cmd,
        u32 slot,
        u32 fbW,
        u32 fbH,
        std::span<const UiToolIconDraw> icons);
    void buildHudUi(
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
        std::span<const FloatingCombatTextRender> floatingCombatTexts);
    void buildMenuUi(int fbW, int fbH, const MenuUiState& menu);
    void recordUiFrame(VkCommandBuffer cmd, u32 slot, u32 fbW, u32 fbH, const UiFrameData& frame);

    [[nodiscard]] const PooledMesh* lookupMesh(u64 meshId) const noexcept;

    // Strict destruction order: context & swapchain declared FIRST so destroyed LAST!
    SDL_Window* window_ = nullptr;
    VkContext ctx_;
    VkSwapchain swapchain_;
    bool shuttingDown_ = false;

    // Descriptor layouts, pipeline layout, descriptor pool
    DescriptorSetLayout frameSetLayout_;
    DescriptorSetLayout materialSetLayout_;
    PipelineLayout pipelineLayout_;
    DescriptorPool descriptorPool_;

    std::array<VkDescriptorSet, VkSwapchain::kFramesInFlight> frameSets_{};
    std::array<VkDescriptorSet, VkSwapchain::kFramesInFlight> previewFrameSets_{};
    std::array<VkDescriptorSet, VkSwapchain::kFramesInFlight> iconFrameSets_{};
    VkDescriptorSet matWorldSet_ = VK_NULL_HANDLE;   // blockAtlas + loadedColumns + foliage + grass + shadow + sky3D + aurora
    VkDescriptorSet matLilySet_ = VK_NULL_HANDLE;    // lilyArray at binding 3
    VkDescriptorSet matFishSet_ = VK_NULL_HANDLE;    // fishArray at binding 3
    VkDescriptorSet matBirdSet_ = VK_NULL_HANDLE;    // birdArray at binding 3
    VkDescriptorSet matPlayerSet_ = VK_NULL_HANDLE;  // playerSkin at binding 0
    VkDescriptorSet matUiSet_ = VK_NULL_HANDLE;      // blockAtlas at binding 0
    VkDescriptorSet matFontSet_ = VK_NULL_HANDLE;    // uiFontTex (linear clamp) at binding 0
    VkDescriptorSet matWhiteSet_ = VK_NULL_HANDLE;   // 1x1 white at binding 0
    std::vector<PropMaterialEntry> propMaterialSets_;

    // Samplers
    Sampler sampPixelRepeat_;
    Sampler sampPixelClamp_;
    Sampler sampLinearRepeat_;
    Sampler sampLinearClamp_;
    Sampler sampShadowPcf_;

    // Core textures & offscreen targets
    Image dummyWhite2D_;
    Image dummyWhite2DArray_;
    Image dummy3D_;
    Image blockAtlas_;
    Image loadedColumnMask_;
    Image foliageArray_;
    Image grassArray_;
    Image lilyArray_;
    Image fishArray_;
    Image birdArray_;
    Image playerSkinTex_;
    Image skyNoise3D_;
    Image skyVoronoi3D_;
    Image uiFontTex_;
    Image shadowImage_;
    Image auroraImage_;
    u32 shadowResolution_ = 2048U;
    bool shadowEnabled_ = true;
    u32 auroraWidth_ = 320U;
    u32 auroraHeight_ = 180U;
    bool auroraInitialized_ = false;

    void initPipelineCache();
    void savePipelineCache() const;

    // Pipelines
    PipelineCache pipelineCache_;
    Pipeline pipeShadowBlock_;
    Pipeline pipeShadowTree_;
    Pipeline pipeShadowGrass_;
    Pipeline pipeAurora_;
    Pipeline pipeBlockOpaque_;
    Pipeline pipeBlockLeaf_;
    Pipeline pipeLod_;
    Pipeline pipePaintOverlay_;
    Pipeline pipeTreeBranch_;
    Pipeline pipeTreeFoliage_;
    Pipeline pipeGrass_;
    Pipeline pipeLily_;
    Pipeline pipeSky_;
    Pipeline pipeWater_;
    Pipeline pipeOutline_;
    Pipeline pipeDebugLine_;
    Pipeline pipeThermalCube_;
    Pipeline pipeFish_;
    Pipeline pipeBird_;
    Pipeline pipeProp_;
    Pipeline pipePropNoCull_;
    Pipeline pipePropGhost_;
    Pipeline pipeCrack_;
    Pipeline pipeGroundProp_;
    Pipeline pipeUi_;

    // Static unit meshes
    StaticMesh branchUnitMesh_;
    StaticMesh foliageUnitMesh_;
    StaticMesh grassUnitMesh_;
    StaticMesh lilyUnitMesh_;
    StaticMesh unitCubeMesh_;
    StaticMesh outlineCubeMesh_;
    std::array<StaticMesh, kFishArchetypeCount> fishArchetypeMeshes_{};
    std::array<StaticMesh, kBirdArchetypeCount> birdArchetypeMeshes_{};

    // Phase 4 Entity, Player, Tool, Campfire, Skeleton & Ground/Reef Prop assets
    Image campfireTex_;
    VkDescriptorSet matCampfire_ = VK_NULL_HANDLE;
    std::array<StaticMesh, 3> campfireMeshes_{};

    StaticMesh firewoodMesh_;
    std::array<Image, 10> firewoodTexs_{};
    std::array<VkDescriptorSet, 10> matFirewood_{};

    BbModelData playerModel_;
    std::vector<StaticMesh> playerBoneMeshes_;
    BbModelData playerFemaleModel_;
    std::vector<StaticMesh> playerFemaleBoneMeshes_;
    std::vector<glm::mat4> playerBoneMatrices_;

    Image hairTex_;
    VkDescriptorSet matHair_ = VK_NULL_HANDLE;
    std::array<StaticMesh, kHairStyleCount> hairMeshes_{};

    std::array<ToolVkModel, 24> toolModels_{};
    ToolVkModel scaffoldIconModel_{};
    std::array<StaticMesh, 4> fishingRodSegMeshes_{};
    std::array<glm::vec3, 4> fishingRodSegPivots_{};
    f32 fishingRodTipLenMeters_ = 0.45f;
    StaticMesh fishingBobberMesh_;
    Image fishingBobberTex_;
    VkDescriptorSet matBobber_ = VK_NULL_HANDLE;

    BbModelData skeletonModel_;
    Image skeletonTex_;
    VkDescriptorSet matSkeleton_ = VK_NULL_HANDLE;
    std::vector<StaticMesh> skeletonBoneMeshes_;
    std::vector<glm::vec3> skeletonBoneLocalCenter_;
    std::vector<glm::vec3> skeletonBoneLocalHalfExtents_;
    std::vector<glm::mat4> skeletonBoneMatrices_;

    std::array<GroundPropSet, 4> groundPropSets_{}; // 0=Cobble, 1=Stick, 2=Flint, 3=CopperBit
    std::array<Image, kReefPropKindCount> reefPropTexs_{};
    std::array<VkDescriptorSet, kReefPropKindCount> matReefProps_{};
    std::array<StaticMesh, kReefPropKindCount> reefPropMeshes_{};
    std::array<Image, kFloraPropKindCount> floraPropTexs_{};
    std::array<VkDescriptorSet, kFloraPropKindCount> matFloraProps_{};
    std::array<StaticMesh, kFloraPropKindCount> floraPropMeshes_{};
    std::vector<GroundPropGpuInstance> groundPropStaging_;

    // Chunk Mega-Buffer + Dedicated Transfer Queue Staging + Sub-Allocators (Phase 5 Indirect Draw)
    static constexpr u32 kMaxIndirectChunks = 4096U;
    static constexpr u64 kMegaChunkMaxVerts = 3000000ULL;
    static constexpr u64 kMegaChunkMaxIndices = 6000000ULL;
    static constexpr VkDeviceSize kTransferStagingBytes = 8ULL * 1024ULL * 1024ULL;
    Buffer chunkMegaVbo_;
    Buffer chunkMegaIbo_;
    Buffer chunkTransferStaging_;
    VkSubAllocator chunkVertAlloc_{kMegaChunkMaxVerts};
    VkSubAllocator chunkIdxAlloc_{kMegaChunkMaxIndices};
    std::vector<RetiredChunkAlloc> retiredChunkAllocs_;

    // Pooled dynamic world meshes (chunks, LOD, water) + single dynamic water/paint overlays
    u64 nextMeshId_ = 1ULL;
    std::unordered_map<u64, PooledMesh> pooledMeshes_;
    PooledMesh dynamicWaterMesh_;
    PooledMesh paintOverlayMesh_;

    // Per-frame-in-flight dynamic buffers & deferred buffer retirement
    std::array<FrameDynamicBuffers, VkSwapchain::kFramesInFlight> frameBufs_{};
    std::vector<std::pair<u64, Buffer>> retiredBuffers_;

    // Active frame state bridging renderFrame() -> optional captureFramebufferRgb() -> presentFrame()
    mutable AcquiredFrame activeFrame_{};
    mutable bool hasActiveFrame_ = false;

    // CPU staging vectors (reused every frame to avoid heap churn)
    UiFontAtlas uiFont_;
    UiFrameData uiFrame_;
    std::vector<UiVertex> uiBatchScratch_;
    std::vector<BranchInstanceData> branchStaging_;
    std::vector<BranchInstanceData> shadowBranchStaging_;
    std::vector<FoliageInstanceData> foliageStaging_;
    std::vector<GrassInstanceData> grassStaging_;
    std::vector<GrassInstanceData> lilyStaging_;

    GraphicsSettings graphicsSettings_{};
    glm::vec3 lastRodTipWorldPos_{0.0f};
    bool hasLastRodTipWorldPos_ = false;
};

} // namespace voxel::vk
