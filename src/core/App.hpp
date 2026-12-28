#pragma once

#include "core/PerfMonitor.hpp"
#include "core/SdlContext.hpp"
#include "core/Types.hpp"
#include "gfx/Renderer.hpp"
#include "gfx/SkySystem.hpp"
#include "world/ChunkWorld.hpp"
#include "world/LodWorld.hpp"
#include "world/SoilSystem.hpp"
#include "world/ThermoSystem.hpp"
#include "world/WindSystem.hpp"

#include <entt/entt.hpp>

#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace voxel {

struct AppConfig {
    bool smokeTest = false;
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
    };

    struct PendingWorldInit {
        std::unique_ptr<ChunkWorld> world;
        std::unique_ptr<LodWorld> lodWorld;
        ScenicSpawn scenic{};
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
        u8 species = 0U; // 0 = Oak, 1 = Pine, 2 = Birch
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

    void handleEvents();
    void beginWorldLoad(bool flatLand);
    void unloadWorld();
    void finalizeLoadedWorld(PendingWorldInit&& init);
    void openCreativeInventory();
    void closeCreativeInventory();
    void rebuildCreativeFilter();
    [[nodiscard]] glm::vec2 windowToFramebufferPos(f32 wx, f32 wy) const noexcept;
    void updateCamera(f32 dt);
    void updateFloatingBodies(f32 dt);
    void syncChunkMeshes();
    void applyImmediateChunkMeshes(const std::vector<CompletedChunkMesh>& meshes);
    [[nodiscard]] std::optional<PlantHit> raycastPlant(
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDistance) const noexcept;
    [[nodiscard]] std::optional<CampfireHit> raycastCampfire(
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDistance) const noexcept;
    [[nodiscard]] std::optional<LogPileHit> raycastLogPile(
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDistance) const noexcept;
    void updateCampfireParticles(f32 dt, const WindSample& localWind);
    void removePlant(const PlantHit& hit) noexcept;
    void clearPlantsInCell(const glm::ivec3& blockPos, f32 minY, f32 maxY) noexcept;

    AppConfig config_{};

    // Strict destruction order: GPU/ECS owners declared AFTER UniqueGlContext
    // so they are destroyed BEFORE the OpenGL context is torn down.
    SdlSession sdl_;
    UniqueWindow window_;
    UniqueGlContext glContext_;

    entt::registry registry_;
    std::unique_ptr<Renderer> renderer_;
    std::unique_ptr<ChunkWorld> world_;
    std::unique_ptr<LodWorld> lodWorld_;
    std::unordered_map<ChunkCoord, entt::entity, ChunkCoordHash> chunkEntities_;
    std::unordered_map<LodTileKey, entt::entity, LodTileKeyHash> lodEntities_;
    std::unordered_map<ColumnCoord, std::vector<entt::entity>, ColumnCoordHash> columnTrees_;
    std::unordered_map<ColumnCoord, entt::entity, ColumnCoordHash> columnWater_;
    std::unordered_map<ColumnCoord, entt::entity, ColumnCoordHash> columnGrass_;

    entt::entity cameraEntity_{entt::null};
    SkyCycle skyCycle_{};
    WindSystem windSystem_{};
    ThermoSystem thermoSystem_{};
    SoilSystem soilSystem_{};
    HotbarState hotbar_{};
    PerfMonitor perfMonitor_{};
    GameState gameState_ = GameState::MainMenu;
    bool running_ = true;
    bool mouseCaptured_ = false;
    f32 mouseFbX_ = -1.0f;
    f32 mouseFbY_ = -1.0f;
    f32 loadingProgress_ = 0.0f;
    f32 loadingElapsedSec_ = 0.0f;
    const char* loadingStage_ = "INITIALIZING WORLD...";
    std::mutex worldInitMutex_;
    PendingWorldInit pendingWorld_{};
    std::jthread worldInitThread_;
    bool showWindVectors_ = false;
    bool showThermalDebug_ = false;
    bool hideHud_ = false;
    std::string creativeSearch_;
    std::vector<BlockId> creativeFiltered_;
    BlockId creativeCursorBlock_ = BlockId::Air;
    bool skipInitialEChar_ = false;
    std::vector<DebugLineVertex> debugLines_;
    std::vector<ThermalCubeInstance> thermalCubes_;
    std::vector<CampfireEntity> campfires_;
    std::vector<CampfireRenderInstance> campfireRenderList_;
    std::vector<LogPileEntity> logPiles_;
    std::vector<LogRenderInstance> logRenderList_;
    std::vector<FireParticle> fireParticles_;
    char campfireHudLabel_[96]{};
    u32 particleRng_ = 0x9E3779B9U;
    f32 titleTimerSec_ = 0.0f;
    f32 elapsedSec_ = 0.0f;
    f32 smoothedFogDensity_ = 0.0055f;
    f32 smoothedFogBaseY_ = 16.0f;
    f32 smoothedWindSpeedMs_ = 8.5f;
    f32 smoothedWindShelter_ = 0.0f;
    f32 smoothedAirTempC_ = 18.0f;
    f32 smoothedFeelsLikeC_ = 18.0f;
    bool thermoSmoothedInit_ = false;
};

} // namespace voxel
