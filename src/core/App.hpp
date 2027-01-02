#pragma once

#include "core/GraphicsSettings.hpp"
#include "core/McpBridge.hpp"
#include "core/PerfMonitor.hpp"
#include "core/SdlContext.hpp"
#include "core/Types.hpp"
#include "gfx/IRenderer.hpp"
#include "gfx/SkySystem.hpp"
#include "world/BirdSystem.hpp"
#include "world/ChunkWorld.hpp"
#include "world/CropSystem.hpp"
#include "world/DynamicWaterSystem.hpp"
#include "world/FishSystem.hpp"
#include "world/FishingSystem.hpp"
#include "world/FloraGrowthSystem.hpp"
#include "world/GroundStorageSystem.hpp"
#include "world/LodWorld.hpp"
#include "world/PaintOverlaySystem.hpp"
#include "world/ProceduralStructure.hpp"
#include "world/Schematic.hpp"
#include "world/SoilSystem.hpp"
#include "world/SoundSystem.hpp"
#include "world/ThermoSystem.hpp"
#include "world/VoronoiFracture.hpp"
#include "world/SeasonSystem.hpp"
#include "world/WeatherSystem.hpp"
#include "world/WindSystem.hpp"
#include "world/WorldStorage.hpp"
#include "world/MeleeCombat.hpp"

#include <entt/entt.hpp>

#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace voxel {

struct AppConfig {
    bool smokeTest = false;
    GraphicsBackend backend = GraphicsBackend::Auto;
    std::string captureWikiDir{};
    std::string captureFishDir{};
    std::string captureBirdDir{};
    std::string captureSeasonsDir{};
    std::string captureWorldMapDir{};
    int windowWidth = 1280;
    int windowHeight = 720;
    ChunkWorldConfig world{};
};

class App {
public:
    explicit App(const AppConfig& config);
    ~App() noexcept;

    App(const App&) = delete;
    App& operator=(const App&) = delete;
    App(App&&) = delete;
    App& operator=(App&&) = delete;

    [[nodiscard]] int run();

private:
    enum class GameState : u8 {
        MainMenu = 0,
        LoadingWorld = 1,
        Playing = 2,
        Paused = 3,
        CreativeInventory = 4,
        BuildMenu = 5,
        SaveSchematic = 6,
        LoadSchematic = 7,
        SinglePlayerWorlds = 8,
        CreateWorld = 9,
        MultiPlayer = 10,
        DeadRespawn = 11,
        SurvivalInventory = 12,
        CharacterSelect = 13,
        CharacterCreator = 14,
        Options = 15,
    };

    enum class CameraMode : u8 {
        FirstPerson = 0,
        ThirdPersonBack = 1,
        ThirdPersonFront = 2,
    };

    struct PendingWorldInit {
        std::unique_ptr<ChunkWorld> world;
        std::unique_ptr<LodWorld> lodWorld;
        ScenicSpawn scenic{};
        WorldEditDelta loadedEdits{};
        bool ready = false;
    };

    struct PlantHit {
        ColumnCoord column{};
        bool isLilyPad = false;
        std::size_t index = 0U;
        glm::ivec3 blockPos{0};
        glm::vec3 boxMin{0.0f};
        glm::vec3 boxMax{0.0f};
        f32 distance = 0.0f;
        const char* name = "GRASS";
        i32 layer = 0;
        u16 floraSpeciesId = 0xFFFFU;
        f32 phase01 = 0.5f;
    };

    struct CampfireEntity {
        glm::ivec3 blockPos{0};
        glm::vec3 worldPos{0.0f};
        f32 yawRad = 0.0f;
        bool lit = false;
        f32 fuel = 1.0f;       // [0..1] burns down over ~90s; refuel with Oak/Pine/Birch Log!
        f32 charAmount = 0.0f; // [0..1] darkens wood to black as it burns
        f32 flameAccum = 0.0f;
        f32 smokeAccum = 0.0f;
    };

    struct CampfireHit {
        std::size_t index = 0U;
        glm::ivec3 blockPos{0};
        glm::vec3 boxMin{0.0f};
        glm::vec3 boxMax{0.0f};
        f32 distance = 0.0f;
        bool lit = false;
        f32 fuel = 1.0f;
    };

    struct LogPileEntity {
        glm::ivec3 blockPos{0};
        glm::vec3 basePos{0.0f};
        u8 species = 0U; // Matches TreeSpecies (0=Oak..9=Deadwood)
        u8 count = 1U;   // 1..16 logs (4x4 stack per voxel!)
        bool alongX = false;
    };

    struct LogPileHit {
        std::size_t index = 0U;
        glm::ivec3 blockPos{0};
        glm::ivec3 faceNormal{0, 1, 0};
        glm::vec3 boxMin{0.0f};
        glm::vec3 boxMax{0.0f};
        f32 distance = 0.0f;
        u8 species = 0U;
        u8 count = 1U;
    };

    struct DroppedLogEntity {
        glm::vec3 pos{0.0f};
        glm::vec3 vel{0.0f};
        f32 yawRad = 0.0f;
        u8 species = 0U; // Matches TreeSpecies (0=Oak..9=Deadwood)
        f32 scale = 1.4f;
    };

    struct DroppedLogHit {
        std::size_t index = 0U;
        glm::ivec3 blockPos{0};
        glm::vec3 boxMin{0.0f};
        glm::vec3 boxMax{0.0f};
        f32 distance = 0.0f;
        u8 species = 0U;
    };

    struct GroundPropHit {
        ColumnCoord column{};
        std::size_t index = 0U;
        glm::ivec3 blockPos{0};
        glm::vec3 boxMin{0.0f};
        glm::vec3 boxMax{0.0f};
        f32 distance = 0.0f;
        GroundPropKind kind = GroundPropKind::Cobblestone;
        u16 floraSpeciesId = 0xFFFFU;
        u8 growthStage = 4U;
        f32 growthProgress01 = 1.0f;
        bool regrowingAfterHarvest = false;
        f32 daysUntilRipe = 0.0f;
    };

    struct GhostBlueprintEntity {
        BlueprintKind kind = BlueprintKind::Campfire;
        glm::ivec3 blockPos{0};
        glm::vec3 worldPos{0.0f};
        f32 yawRad = 0.0f;
        bool alongX = false;
        u8 stonesAdded = 0U;
        u8 stonesRequired = 4U;
        u8 logsAdded = 0U;
        u8 logsRequired = 4U;
        u8 lastLogSpecies = 0U;
    };

    struct GhostBlueprintHit {
        std::size_t index = 0U;
        glm::ivec3 blockPos{0};
        glm::vec3 boxMin{0.0f};
        glm::vec3 boxMax{0.0f};
        f32 distance = 0.0f;
    };

    struct PlacedTorchEntity {
        glm::ivec3 blockPos{0};
        glm::vec3 worldPos{0.0f};
        glm::ivec3 attachNormal{0, 1, 0};
        bool lit = true;
        f32 particleAccum = 0.0f;
    };

    struct PlacedTorchHit {
        std::size_t index = 0U;
        glm::ivec3 blockPos{0};
        glm::vec3 worldPos{0.0f};
        glm::vec3 boxMin{0.0f};
        glm::vec3 boxMax{0.0f};
        f32 distance = 0.0f;
        bool lit = true;
    };

    enum class FireSessionGoal : u8 {
        None = 0,
        LightCampfireWithFirestarter = 1,
        LightCampfireWithFlintSteel = 2,
        LightCampfireWithTorch = 3,
        LightTorchFromCampfire = 4,
        LightTorchFromPlacedTorch = 5,
        LightPlacedTorchWithTool = 6,
    };

    struct FireStartSession {
        FireSessionGoal goal = FireSessionGoal::None;
        FireActionKind animKind = FireActionKind::None;
        glm::ivec3 targetBlockPos{0};
        glm::vec3 targetWorldPos{0.0f};
        f32 elapsedSec = 0.0f;
        f32 durationSec = 1.5f;
        f32 particleAccum = 0.0f;
        const char* label = "STARTING FIRE";
    };

    struct TreeTargetHit {
        entt::entity entity{entt::null};
        glm::vec3 hitPoint{0.0f};
        glm::vec3 boxMin{0.0f};
        glm::vec3 boxMax{0.0f};
        f32 distance = 0.0f;
        TreeSpecies species = TreeSpecies::Oak;
        f32 baseTrunkRadius = 0.45f;
        f32 chopProgress = 0.0f;
        u8 chopCount = 0U;
        bool stumpOnly = false;
    };

    struct FireParticle {
        enum class Kind : u8 { Flame = 0, Ember = 1, Smoke = 2 };
        Kind kind = Kind::Flame;
        glm::vec3 pos{0.0f};
        glm::vec3 vel{0.0f};
        f32 age = 0.0f;
        f32 maxAge = 0.5f;
        f32 startSize = 0.14f;
        f32 endSize = 0.04f;
        f32 phase = 0.0f;
    };

    struct WaterBubble {
        glm::vec3 pos{0.0f};
        glm::vec3 vel{0.0f};
        f32 age = 0.0f;
        f32 maxAge = 1.4f;
        f32 size = 0.06f;
        f32 surfaceY = 0.0f;
        bool isSplash = false;
    };

    struct SeasonalParticle {
        enum class Kind : u8 { SakuraPetal = 0, AutumnLeaf = 1, Snowflake = 2, WindLeaf = 3, RainSplash = 4 };
        Kind kind = Kind::SakuraPetal;
        glm::vec3 pos{0.0f};
        glm::vec3 vel{0.0f};
        glm::vec3 color{0.98f, 0.78f, 0.86f};
        f32 age = 0.0f;
        f32 maxAge = 6.0f;
        f32 size = 0.08f;
        f32 phase = 0.0f;
    };

    struct RainDropParticle {
        glm::vec3 pos{0.0f};
        glm::vec3 vel{0.0f, -18.0f, 0.0f};
        f32 age = 0.0f;
        f32 maxAge = 1.6f;
    };

    struct PlayerWaterSample {
        bool inWater = false;
        bool canSwim = false;
        bool eyesUnderwater = false;
        f32 waterSurfaceY = 0.0f;
        f32 submergeDepth = 0.0f;
        glm::vec2 flowVelXZ{0.0f};
    };

    struct ActiveNodeDrag {
        std::size_t strokeIndex = 0U;
        std::size_t nodeIndex = 0U; // For polyline: waypoint index; for rect: 0=startCorner, 1=endCorner
        bool isRectStroke = false;
        glm::ivec3 originalPos{0};
        glm::ivec3 currentPos{0};
    };

    void handleEvents();
    void beginWorldLoad(bool flatLand, bool schematicMode = false);
    void beginWorldLoadFromMeta(const WorldMetadata& meta);
    void refreshSavedWorlds();
    void openSinglePlayerMenu();
    void openCreateWorldMenu();
    void openMultiPlayerMenu();
    void saveActiveWorld();
    void respawnSurvivalPlayer();
    bool addItemToHotbar(const HotbarItem& item);
    void consumeActiveHotbarItem() noexcept;
    void applySurvivalDamage(f32 amount, const char* reason);
    void unloadWorld();
    void finalizeLoadedWorld(PendingWorldInit&& init);
    void openCreativeInventory();
    void closeCreativeInventory();
    void openSurvivalInventory();
    void closeSurvivalInventory();
    void openBuildMenu(const glm::ivec3& blockPos, f32 baseY, f32 yawRad, bool alongX);
    void closeBuildMenu();
    void openSaveSchematicModal();
    void closeSaveSchematicModal();
    void openLoadSchematicModal();
    void closeLoadSchematicModal();
    void saveCurrentSchematic();
    void pasteSchematicByIndex(std::size_t idx);
    void clearSchematicPad();
    void toggleTopDownMode();
    void requestWorldMapRebuild();
    void updateWorldMap();
    [[nodiscard]] std::optional<glm::ivec3> pickTopDownGridCell() const noexcept;
    std::size_t bakeCastleZone(const glm::ivec3& c0, const glm::ivec3& c1, bool addCornerRoofs = false);
    std::size_t bakeStructureStroke(ZoneStroke stroke);
    std::size_t bakeCastlePolyline(const std::vector<glm::ivec3>& waypoints, bool closedLoop, bool addCornerRoofs = false);
    std::size_t updateBakedStrokeNode(const ActiveNodeDrag& drag);
    std::size_t rerollSelectedStroke();
    std::size_t deleteSelectedStroke();
    std::size_t undoLastStructure();
    std::size_t redoLastStructure();
    void applyStructureSideEffects(
        const std::vector<CropSpawnIntent>& crops,
        const std::vector<PropSpawnIntent>& props);
    void revertStructureSideEffects(
        const std::vector<CropSpawnIntent>& crops,
        const std::vector<PropSpawnIntent>& props);
    void updateAutoWorldSettlements();
    void showToast(std::string msg, f32 durationSec = 3.2f);
    [[nodiscard]] std::string handleMcpCommand(const std::string& requestJson);
    void placeGhostBlueprint(BlueprintKind kind);
    void rebuildCreativeFilter();
    [[nodiscard]] glm::vec2 windowToFramebufferPos(f32 wx, f32 wy) const noexcept;
    void updateCamera(f32 dt);
    void syncCameraToPlayer() noexcept;
    [[nodiscard]] bool playerCollidesAt(const glm::vec3& feetPos, f32 heightOverride = -1.0f) const noexcept;
    [[nodiscard]] bool playerHasGroundSupportAt(const glm::vec3& feetPos) const noexcept;
    [[nodiscard]] PlayerWaterSample samplePlayerWaterState() const noexcept;
    [[nodiscard]] bool tryStartLedgeClimb(const glm::vec3& probeDirXZ, bool fromGround) noexcept;
    [[nodiscard]] glm::vec3 playerEyePos() const noexcept;
    [[nodiscard]] glm::vec3 playerLookDir() const noexcept;
    struct SkeletonNpc;
    void updateFloatingBodies(f32 dt);
    void updateMeleeCombatAndSkeletons(f32 dt);
    void spawnSkeletonInFrontOfPlayer(f32 distMeters = 4.5f, f32 lateralOffset = 0.0f);
    void spawnSkeletonDeathDebris(const SkeletonNpc& sk);
    void updateSkeletonDebris(f32 dt);
    void spawnFloatingDamagePopup(
        const glm::vec3& worldPos,
        std::string text,
        const glm::vec3& rgb,
        f32 baseScale = 2.7f);
    [[nodiscard]] std::optional<f32> sampleDebrisGroundY(f32 wx, f32 wy, f32 wz) const noexcept;
    void openConsole(bool prefillSlash);
    void closeConsole();
    void executeConsoleCommand(std::string_view raw);
    void pushConsoleLog(std::string line);
    void selectHotbarSlot(std::size_t newSlot, bool allowToggleHolster = false);
    void updateWeaponEquipAnim(f32 dt);
    [[nodiscard]] HotbarItem activeHeldHotbarItem() const noexcept;
    [[nodiscard]] u8 holsterShoulderForSlot(std::size_t slotIdx) const noexcept;
    [[nodiscard]] const WeaponMeleeConfig* activePlayerMeleeWeapon() const noexcept;
    [[nodiscard]] const ShieldConfig* activePlayerCombatShield() const noexcept;
    void syncChunkMeshes(bool loadingBurst = false);
    void applyImmediateChunkMeshes(const std::vector<CompletedChunkMesh>& meshes);
    [[nodiscard]] std::optional<PlantHit> raycastPlant(
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDistance) const noexcept;
    [[nodiscard]] std::optional<CampfireHit> raycastCampfire(
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDistance) const noexcept;
    [[nodiscard]] std::optional<PlacedTorchHit> raycastPlacedTorch(
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDistance) const noexcept;
    [[nodiscard]] GroundPlacementPreview evalHeldGroundPlacementPreview() const;
    bool tryPlaceHeldItemInWorld(bool showFailToast = true);
    bool tryPickupPlacedGroundItem(u64 id, bool takeAll);
    void updateFireStartSession(f32 dt, const WindSample& hudWind);
    [[nodiscard]] std::optional<LogPileHit> raycastLogPile(
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDistance) const noexcept;
    [[nodiscard]] std::optional<DroppedLogHit> raycastDroppedLog(
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDistance) const noexcept;
    [[nodiscard]] std::optional<GroundPropHit> raycastGroundProp(
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDistance) const noexcept;
    void clearGroundPropsInCell(const glm::ivec3& blockPos, f32 minY, f32 maxY) noexcept;
    [[nodiscard]] std::optional<GhostBlueprintHit> raycastGhostBlueprint(
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDistance) const noexcept;
    [[nodiscard]] std::optional<TreeTargetHit> raycastTree(
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDistance) const noexcept;
    bool applyAxeChopToTree(entt::entity treeEntity, const glm::vec3& hitPoint, MetalType axeMetal);
    bool applyPickaxeHitToBlock(const glm::ivec3& blockPos, const glm::ivec3& faceNormal, MetalType pickMetal, bool& outBrokeBlock);
    bool applyShovelHitToBlock(const glm::ivec3& blockPos, const glm::ivec3& faceNormal, MetalType shovelMetal, bool& outBrokeBlock);
    bool applySurvivalHandHitToBlock(const glm::ivec3& blockPos, const glm::ivec3& faceNormal, bool& outBrokeBlock);
    bool applyHoeTillAt(const glm::ivec3& blockPos, const glm::ivec3& faceNormal);
    bool applyKnifeCutInFront();
    void clearActiveBlockDamage();
    bool tryPickupGroundItem();
    void refreshLoadedFloraGrowth();
    void updateFallingTrees(f32 dt);
    void updateCampfireParticles(f32 dt, const WindSample& localWind);
    void updateSeasonalParticles(f32 dt, const SeasonFrameState& season, const WindSample& localWind, BiomeId hudBiome, f32 weatherSnowRate = 0.0f);
    void updateWeatherPrecipitationAndSnowPads(f32 dt, const WindSample& localWind, BiomeId hudBiome, f32 airTempC);
    bool tryClearSnowPadAt(const glm::ivec3& blockPos, const glm::ivec3& faceNormal, bool withShovel);
    void removePlant(const PlantHit& hit) noexcept;
    [[nodiscard]] bool isSoilNearWater(i32 wx, i32 wy, i32 wz) const noexcept;
    void clearPlantsInCell(const glm::ivec3& blockPos, f32 minY, f32 maxY) noexcept;
    bool breakVoxelBlock(const glm::ivec3& blockPos);
    void startPlayerAction(PlayerActionAnim kind, f32 durationSec) noexcept;
    void openCharacterSelectMenu(bool forSinglePlayerPlay);
    void openCharacterCreatorMenu(std::optional<std::size_t> editIndex);
    void applyCharacterSkinToGpu(const CharacterProfile& profile);

    AppConfig config_{};

    // Strict destruction order:
    // 1. world_/lodWorld_ stop background worker threads first.
    // 2. registry_ destroys all ECS GpuMeshTokens while renderer_ (GpuMeshPool + GPU context) is STILL ALIVE.
    // 3. renderer_ tears down all GPU resources & graphics context before window_ and sdl_.
    SdlSession sdl_;
    UniqueWindow window_;
    std::unique_ptr<IRenderer> renderer_;
    entt::registry registry_;
    std::unique_ptr<ChunkWorld> world_;
    std::unique_ptr<LodWorld> lodWorld_;
    std::unordered_map<ChunkCoord, entt::entity, ChunkCoordHash> chunkEntities_;
    std::unordered_map<LodTileKey, entt::entity, LodTileKeyHash> lodEntities_;
    std::unordered_map<ColumnCoord, std::vector<entt::entity>, ColumnCoordHash> columnTrees_;
    std::unordered_set<u64> felledTreeKeys_;
    std::unordered_map<ColumnCoord, entt::entity, ColumnCoordHash> columnWater_;
    std::unordered_map<ColumnCoord, entt::entity, ColumnCoordHash> columnGrass_;
    std::unordered_map<ColumnCoord, entt::entity, ColumnCoordHash> columnGroundProps_;
    std::unordered_set<u64> pickedGroundPropKeys_;

    entt::entity cameraEntity_{entt::null};
    SkyCycle skyCycle_{};
    SeasonSystem seasonSystem_{};
    WeatherSystem weatherSystem_{};
    WindSystem windSystem_{};
    ThermoSystem thermoSystem_{};
    SoilSystem soilSystem_{};
    CropSystem cropSystem_{};
    DynamicWaterSystem dynamicWater_{};
    ProceduralStructurePipeline structurePipeline_{};
    StructureHistory structureHistory_{};
    u64 nextStrokeId_ = 1ULL;
    std::optional<glm::ivec3> zoneDragStart_;
    bool topDownMode_ = false;
    bool isFlatLandWorld_ = false;
    bool enableAutoWorldSettlements_ = false; // Disabled while village generation is being refined
    StructureKind architectTool_ = StructureKind::MedievalCastle;
    std::optional<std::size_t> selectedStrokeIndex_;
    glm::vec2 topDownCenterXZ_{12.0f, 12.0f};
    f32 topDownHeight_ = 28.0f;
    i32 topDownBaseY_ = 1;

    // Fullscreen World Map ([M]) generated asynchronously from the pure-CPU TerrainGenerator
    struct WorldMapImage {
        i32 cells = 0;
        f32 blocksPerCell = 0.0f;
        glm::vec2 originXZ{0.0f};
        std::vector<glm::vec4> colors;
    };
    bool worldMapOpen_ = false;
    bool worldMapDirty_ = false;
    bool worldMapBuilding_ = false;
    f32 worldMapBlocksPerCell_ = 8.0f;
    WorldMapImage worldMapImage_{};
    std::mutex worldMapMutex_;
    std::optional<WorldMapImage> worldMapPending_;
    std::jthread worldMapWorker_; // Declared after its mutex/result so it is joined first
    std::vector<glm::ivec3> architectWaypoints_;
    std::optional<ActiveNodeDrag> activeNodeDrag_;
    std::unordered_map<RegionCoord, bool, RegionCoordHash> evaluatedSettlementRegions_;
    std::vector<PlannedWorldSettlement> pendingWorldSettlements_;
    f32 settlementScanTimerSec_ = 0.0f;
    HotbarState hotbar_{};
    bool rKeyHeld_ = false;
    f32 rHoldSec_ = 0.0f;
    bool radialWheelOpen_ = false;
    i32 radialWheelHovered_ = -1;
    glm::vec2 radialCursorOffset_{0.0f, 0.0f};
    PerfMonitor perfMonitor_{};
    GameState gameState_ = GameState::MainMenu;
    bool running_ = true;
    bool mouseCaptured_ = false;
    f32 mouseFbX_ = -1.0f;
    f32 mouseFbY_ = -1.0f;
    f32 loadingProgress_ = 0.0f;
    f32 loadingElapsedSec_ = 0.0f;
    f32 loadingStreamElapsedSec_ = 0.0f;
    i32 loadingWarmupFrames_ = 0;
    bool gpuShadersWarmed_ = false;
    std::string loadingTitle_{"GENERATING WORLD"};
    std::string loadingSubtitle_{};
    std::string loadingStage_{"INITIALIZING WORLD..."};
    std::string loadingDetail_{};
    i32 loadingStepIndex_ = 0;
    std::mutex worldInitMutex_;
    std::string asyncLoadingStage_;
    std::string asyncLoadingDetail_;
    i32 asyncLoadingStepIndex_ = 0;
    f32 asyncLoadingMinProgress_ = 0.0f;
    PendingWorldInit pendingWorld_{};
    std::jthread worldInitThread_;
    std::unique_ptr<McpBridge> mcpBridge_;
    bool showWindVectors_ = false;
    bool showThermalDebug_ = false;
    bool showSoundDebug_ = false;
    enum class SoundRingMode : u8 {
        Always = 0,
        SneakOnly = 1,
        Off = 2,
    };
    SoundRingMode soundRingMode_ = SoundRingMode::Always;
    SoundSystem soundSystem_{};
    bool hideHud_ = false;
    bool schematicMode_ = false;
    std::string schematicNameInput_;
    std::vector<std::filesystem::path> schematicPaths_;
    std::vector<std::string> schematicLabels_;
    std::string toastMessage_;
    f32 toastTimerSec_ = 0.0f;

    // Single Player World Manager & Survival Mode state
    std::filesystem::path worldsDir_{"worlds"};
    std::filesystem::path charactersDir_{"characters"};
    CharacterLayerBank characterLayerBank_{};
    CharacterRoster characterRoster_{};
    i32 selectedCharacterIndex_ = 0;
    i32 characterListScroll_ = 0;
    bool confirmDeleteCharacter_ = false;
    bool characterSelectForPlay_ = true;
    f32 lastCharRowClickSec_ = -10.0f;
    i32 lastCharRowClickIdx_ = -1;
    CharacterProfile editingCharacter_{};
    std::optional<std::size_t> editingCharacterIndex_{};
    bool creatorNameFocused_ = false;
    f32 previewYawDeg_ = 180.0f;
    bool draggingCharPreview_ = false;
    f32 lastPreviewDragX_ = 0.0f;
    std::vector<WorldMetadata> savedWorlds_;
    i32 selectedWorldIndex_ = -1;
    i32 worldListScroll_ = 0;
    bool confirmDeleteWorld_ = false;
    f32 lastWorldRowClickSec_ = -10.0f;
    i32 lastWorldRowClickIdx_ = -1;
    std::string createWorldName_;
    std::string createWorldSeed_;
    GameMode createWorldMode_ = GameMode::Survival;
    bool createWorldFlat_ = false;
    i32 createWorldFocusedField_ = 0; // 0 = Name, 1 = Seed
    std::optional<WorldMetadata> activeWorldMeta_;
    GameMode activeGameMode_ = GameMode::Creative;
    f32 playerHealth_ = 100.0f;
    f32 playerHunger_ = 100.0f;
    f32 damageFlashAlpha_ = 0.0f;
    const char* deathReason_ = "YOU DIED";
    f32 fallStartY_ = 0.0f;
    bool wasAirborne_ = false;
    glm::vec3 worldSpawnPos_{8.5f, 34.0f, 8.5f};
    f32 worldSpawnYawDeg_ = -45.0f;
    std::array<HotbarItem, kBackpackSlotCount> survivalBackpack_{};
    HotbarItem survivalCursorItem_{};
    CraftCategory craftCategory_ = CraftCategory::All;
    i32 craftScroll_ = 0;
    i32 craftingRecipeIndex_ = -1;
    f32 craftingHeldSec_ = 0.0f;
    bool craftLmbHeld_ = false;
    bool craftDoneWaitRelease_ = false;
    i32 vsyncMode_ = 0; // 0 = OFF (uncapped), -1 = Adaptive, 1 = ON
    std::string creativeSearch_;
    std::vector<HotbarItem> creativeFiltered_;
    HotbarItem creativeCursorItem_{};
    i32 creativeScrollRow_ = 0;
    CreativeCategory creativeCategory_ = CreativeCategory::All;
    bool skipInitialEChar_ = false;
    std::vector<DebugLineVertex> debugLines_;
    std::vector<ThermalCubeInstance> thermalCubes_;
    std::vector<CampfireEntity> campfires_;
    std::vector<CampfireRenderInstance> campfireRenderList_;
    std::vector<PlacedTorchEntity> placedTorches_;
    std::vector<PlacedTorchRenderInstance> placedTorchRenderList_;
    GroundStorageSystem groundStorage_{};
    FloraGrowthSystem floraGrowth_{};
    f32 floraGrowthTickAccum_ = 0.0f;
    std::vector<GroundPlacedItemRenderInstance> placedGroundItemRenderList_;
    std::string groundPlacementPrompt_;
    FishSystem fishSystem_{};
    std::array<std::vector<FishRenderInstance>, kFishArchetypeCount> fishRenderBuckets_{};
    BirdSystem birdSystem_{};
    std::vector<BirdTreePerch> birdTreePerches_;
    std::array<std::vector<BirdRenderInstance>, kBirdArchetypeCount> birdRenderBuckets_{};
    FireStartSession fireSession_{};
    f32 heldTorchParticleAccum_ = 0.0f;
    std::vector<LogPileEntity> logPiles_;
    std::vector<DroppedLogEntity> droppedLogs_;
    std::vector<LogRenderInstance> logRenderList_;
    std::vector<FireParticle> fireParticles_;
    std::vector<WaterBubble> waterBubbles_;
    std::vector<SeasonalParticle> seasonalParticles_;
    std::vector<RainDropParticle> rainDrops_;
    f32 seasonalParticleAccum_ = 0.0f;
    f32 windLeafAccum_ = 0.0f;
    f32 rainDropAccum_ = 0.0f;
    f32 snowPadTickAccum_ = 0.0f;
    u64 snowPadRng_ = 0x5A0F12349876ULL;
    LocalPrecipKind lastLocalPrecipKind_ = LocalPrecipKind::None;
    std::vector<VoronoiShard> fractureShards_;
    std::vector<ShardVertex> fractureRenderVerts_;
    std::vector<GhostBlueprintEntity> ghostBlueprints_;
    std::vector<GhostBlueprintRenderInstance> ghostRenderList_;
    glm::ivec3 pendingBuildBlockPos_{0};
    f32 pendingBuildBaseY_ = 0.0f;
    f32 pendingBuildYawRad_ = 0.0f;
    bool pendingBuildAlongX_ = false;
    char campfireHudLabel_[128]{};
    char cropHudLabel_[128]{};
    char treeHudLabel_[128]{};
    char mineHudLabel_[128]{};
    u32 particleRng_ = 0x9E3779B9U;
    f32 titleTimerSec_ = 0.0f;
    f32 elapsedSec_ = 0.0f;
    f32 smoothedFogDensity_ = 0.0055f;
    f32 smoothedFogBaseY_ = 16.0f;
    glm::vec3 smoothedUnderwaterTint_{0.08f, 0.20f, 0.24f};
    bool underwaterTintInit_ = false;
    f32 smoothedWindSpeedMs_ = 8.5f;
    f32 smoothedWindShelter_ = 0.0f;
    f32 smoothedAirTempC_ = 18.0f;
    f32 smoothedFeelsLikeC_ = 18.0f;
    glm::vec2 cloudDriftXZ_{0.0f, 0.0f};
    bool thermoSmoothedInit_ = false;

    // Articulated Player State (True-FPS / TPS [F5], Walk + Slab Step-Up + Double-Tap Space Fly)
    CameraMode cameraMode_ = CameraMode::FirstPerson;
    glm::vec3 playerPos_{0.0f};
    glm::vec3 playerVel_{0.0f};
    f32 playerBodyYawDeg_ = -90.0f;
    f32 playerLookYawDeg_ = -90.0f;
    f32 playerLookPitchDeg_ = -8.0f;
    bool playerOnGround_ = false;
    bool playerFlyMode_ = false;
    f32 lastSpacePressSec_ = -10.0f;
    f32 playerAnimTimeSec_ = 0.0f;
    f32 playerLocomotion01_ = 0.0f;
    bool playerIsRunning_ = false;
    PlayerStance playerStance_ = PlayerStance::Standing;
    PlayerStance playerToggleStance_ = PlayerStance::Standing;
    f32 playerCurrentHeight_ = 1.78f;
    f32 playerCurrentEyeHeight_ = 1.62f;
    f32 playerStepVisualOffsetY_ = 0.0f;
    f32 playerSneakBlend_ = 0.0f;
    f32 playerCrouchBlend_ = 0.0f;
    f32 playerProneBlend_ = 0.0f;
    bool playerInWater_ = false;
    bool playerSwimming_ = false;
    bool playerDiving_ = false;
    bool playerEyesUnderwater_ = false;
    f32 playerSwimBlend_ = 0.0f;
    f32 playerDiveBlend_ = 0.0f;
    f32 playerSwimPitchDeg_ = 0.0f;
    f32 playerOxygen_ = 100.0f;
    f32 waterBubbleAccum_ = 0.0f;
    bool wasInWater_ = false;
    bool wasEyesUnderwater_ = false;
    std::array<glm::vec4, PlayerRenderState::kMaxWaterRipples> waterRipples_{};
    u32 waterRippleCursor_ = 0U;
    u32 waterRippleCount_ = 0U;
    f32 waterRippleTimer_ = 0.0f;
    glm::vec2 lastWaterRipplePosXZ_{0.0f};
    f32 playerWaterCollar01_ = 0.0f;
    bool playerClimbing_ = false;
    glm::vec3 climbStartPos_{0.0f};
    glm::vec3 climbEndPos_{0.0f};
    f32 climbLedgeY_ = 0.0f;
    f32 climbYawDeg_ = 0.0f;
    f32 climbElapsedSec_ = 0.0f;
    f32 climbDurationSec_ = 0.56f;
    f32 climbCooldownSec_ = 0.0f;
    f32 playerClimbBlend_ = 0.0f;
    f32 playerClimbProgress01_ = 0.0f;
    bool climbFinishCrouch_ = false;
    PlayerActionAnim playerActionAnim_ = PlayerActionAnim::None;
    f32 playerActionDuration_ = 0.32f;
    f32 playerSwingTimer_ = 0.0f;
    f32 playerHitStopTimer_ = 0.0f;
    bool lmbHeld_ = false;
    bool rmbHeld_ = false;
    bool combatLmbPressed_ = false;
    bool combatLmbReleased_ = false;
    bool combatStabPulse_ = false;
    f32 lmbHoldSec_ = 0.0f;

    // Data-Oriented Melee Combat FSM + Cross-Era Defense Resolver (Player & Skeleton NPCs)
    MeleeConfigDatabase meleeDb_{};
    CombatRuntimeState playerCombat_{};
    CombatAnimPose playerCombatPose_{};
    u8 playerShieldMode_ = 0U; // 0 = None, 1 = wooden_shield, 2 = iron_shield

    // Smart Auto-Holster (up to 2 tools strapped on back + seamless draw/holster animations + quick-holster toggle)
    BackHolsterAssignment backHolster_{};
    bool toolHolstered_ = false;
    EquipAnimPhase equipAnimPhase_ = EquipAnimPhase::None;
    f32 equipAnimTimerSec_ = 0.0f;
    f32 equipAnimDurationSec_ = 0.30f;
    u8 equipAnimHolsterSlot_ = 0U; // 0 = right shoulder, 1 = left shoulder
    HotbarItem equipVisualHeldItem_{};
    std::size_t equipVisualHeldSlot_ = BackHolsterAssignment::kNone;
    bool equipVisualInHand_ = false;
    bool equipHandoffDone_ = false;
    bool equipDrawAfterHolster_ = false;
    std::size_t equipDrawTargetSlot_ = 0U;

    struct SkeletonNpc {
        u64 id = 0ULL;
        glm::vec3 pos{0.0f};
        glm::vec3 vel{0.0f};
        bool onGround = false;
        f32 yawDeg = 0.0f;
        f32 hp = 100.0f;
        f32 maxHp = 100.0f;
        f32 hitFlashSec = 0.0f;
        f32 animTimeSec = 0.0f;
        f32 aiTimerSec = 0.0f;
        u8 aiPhase = 0U;
        glm::vec3 lastHitDir{0.0f, 0.0f, 1.0f};
        f32 lastHitPower = 1.0f;
        std::string weaponId = "longsword";
        std::string shieldId = "wooden_shield";
        CombatRuntimeState combat{};
        CombatAnimPose animPose{};
    };
    struct SkeletonBoneDebris {
        i32 boneIndex = -1; // >= 0: skeleton bone mesh, -1: rusty iron sword
        glm::vec3 pos{0.0f};
        glm::vec3 vel{0.0f};
        glm::quat rot{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 angVel{0.0f};
        glm::vec3 localCenter{0.0f};
        glm::vec3 localHalfExtents{0.06f};
        f32 ageSec = 0.0f;
        f32 maxAgeSec = 45.0f;
        f32 restitution = 0.36f;
        bool isSkull = false;
        bool resting = false;
    };
    struct CombatFlashBurst {
        glm::vec3 pos{0.0f};
        glm::vec3 color{1.0f, 0.90f, 0.35f};
        f32 ageSec = 0.0f;
        f32 durationSec = 0.24f;
        f32 maxRadius = 0.85f;
    };
    std::vector<CombatFlashBurst> combatFlashes_;
    f32 playerCombatFeedbackFlash_ = 0.0f;
    glm::vec3 playerCombatFeedbackColor_{1.0f, 0.90f, 0.35f};
    std::vector<SkeletonNpc> skeletons_;
    std::vector<SkeletonRenderInstance> skeletonRenderList_;
    std::vector<SkeletonBoneDebris> skeletonDebris_;
    std::vector<SkeletonBoneDebrisRenderInstance> skeletonDebrisRenderList_;
    struct FloatingDamagePopup {
        glm::vec3 worldPos{0.0f};
        glm::vec3 vel{0.0f};
        std::string text;
        glm::vec3 rgb{1.0f, 1.0f, 1.0f};
        f32 baseScale = 2.7f;
        f32 ageSec = 0.0f;
        f32 maxAgeSec = 0.95f;
    };
    std::vector<FloatingDamagePopup> damagePopups_;
    std::vector<FloatingCombatTextRender> damagePopupRenderList_;
    u64 nextSkeletonId_ = 1ULL;

    // In-game Command Console ([/] or [Enter], e.g. "summon skeleton_warrior")
    bool consoleOpen_ = false;
    bool consoleIgnoreFirstText_ = false;
    std::string consoleInput_;
    std::vector<std::string> consoleTabMatches_;
    std::vector<std::string> consoleTabLabels_;
    std::size_t consoleTabIdx_ = 0U;
    bool consoleTabActive_ = false;
    std::string consoleTabHint_;
    std::vector<std::string> consoleHistory_;
    i32 consoleHistoryIdx_ = -1;
    std::vector<std::string> consoleLog_;
    f32 consoleLogTimerSec_ = 0.0f;
    bool axePendingImpact_ = false;
    glm::ivec3 axeImpactBlockPos_{0};
    bool axeImpactIsLogPile_ = false;
    entt::entity axeImpactTreeEntity_{entt::null};
    glm::vec3 axeImpactTreePoint_{0.0f};
    struct ActiveBlockDamage {
        glm::ivec3 blockPos{0};
        glm::ivec3 faceNormal{0, 1, 0};
        BlockId blockId = BlockId::Air;
        u8 hits = 0U;
        u8 requiredHits = 4U;
        f32 idleSec = 0.0f;
    };
    std::optional<ActiveBlockDamage> activeBlockDamage_;
    std::vector<ShardVertex> carvedBlockVerts_;
    bool pickaxePendingImpact_ = false;
    glm::ivec3 pickaxeImpactBlockPos_{0};
    glm::ivec3 pickaxeImpactFaceNormal_{0, 1, 0};
    bool shovelPendingImpact_ = false;
    glm::ivec3 shovelImpactBlockPos_{0};
    glm::ivec3 shovelImpactFaceNormal_{0, 1, 0};
    bool hoePendingImpact_ = false;
    bool hoeImpactIsTill_ = false;
    glm::ivec3 hoeImpactBlockPos_{0};
    glm::ivec3 hoeImpactFaceNormal_{0, 1, 0};
    bool knifePendingImpact_ = false;
    f32 cameraPunchPitch_ = 0.0f;
    f32 cameraPunchYaw_ = 0.0f;

    // Counter-direction Tug-of-War Fishing System
    FishingSystem fishingSystem_;
    bool fishingRmbPressed_ = false;
    bool fishingRmbReleased_ = false;
    std::vector<FishingEvent> fishingEvents_;

    // Live Graphics Settings & Options Menu State (persisted to settings.json)
    std::filesystem::path settingsFilePath_{"settings.json"};
    GraphicsSettings graphicsSettings_{};
    GameState optionsReturnState_ = GameState::Paused;
    i32 optionsDragSlider_ = -1; // -1=none, 0=renderDist, 1=lodHorizon, 2=grassDist, 3=fov

    // Per-Block 16x16 Pixel Paintbrush System & [R] Palette Overlay
    PaintOverlaySystem paintOverlay_{};
    u64 uploadedPaintOverlayVersion_ = 0ULL;
    bool paintMenuOpen_ = false;
    PaintBrushMode paintBrushMode_ = PaintBrushMode::Px1;
    i32 paintColorIndex_ = 8; // Default: Crimson (0 = Transparent Eraser)
    f32 paintOpacity_ = 1.0f; // [0.10..1.00] adjustable paint opacity
    bool paintDraggingOpacity_ = false;
    bool hasLastPaintDrag_ = false;
    glm::ivec3 lastPaintDragBlock_{0};
    u8 lastPaintDragFace_ = 255U;
    i32 lastPaintDragPx_ = -1;
    i32 lastPaintDragPy_ = -1;

    void openPaintMenu();
    void closePaintMenu();
    bool applyPaintAtCrosshair(bool isDrag);
    void pickPaintColorAtCrosshair();
    void syncPaintOverlayGpu();

    void applyGraphicsSettings(bool saveToDisk);
    void openOptionsMenu(GameState returnState);
    void updateOptionsSliderAt(i32 sliderId, f32 mx, const OptionsMenuLayout& L, bool saveToDisk);
};

} // namespace voxel
