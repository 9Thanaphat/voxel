#include "core/App.hpp"

#include "ecs/Components.hpp"

#include <glad/gl.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <vector>

namespace voxel {

namespace {

#ifndef NDEBUG
void GLAD_API_PTR glDebugCallback(
    GLenum source,
    GLenum type,
    GLuint id,
    GLenum severity,
    GLsizei length,
    const GLchar* message,
    const void* userParam) {
    (void)source;
    (void)type;
    (void)id;
    (void)length;
    (void)userParam;
    if (severity == GL_DEBUG_SEVERITY_NOTIFICATION) {
        return;
    }
    std::fprintf(stderr, "[GL DEBUG] %s\n", message);
}
#endif

[[nodiscard]] std::filesystem::path resolveAssetsDir() {
    const std::filesystem::path localAssets = std::filesystem::current_path() / "assets";
    if (std::filesystem::exists(localAssets / "shaders" / "block.vert")) {
        return localAssets;
    }
#ifdef VOXEL_ASSETS_DIR
    const std::filesystem::path buildAssets{VOXEL_ASSETS_DIR};
    if (std::filesystem::exists(buildAssets / "shaders" / "block.vert")) {
        return buildAssets;
    }
#endif
    return localAssets;
}

} // namespace

App::App(const AppConfig& config)
    : config_(config),
      sdl_(SDL_INIT_VIDEO) {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 6);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
#ifndef NDEBUG
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);
#endif

    const SDL_WindowFlags winFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE |
                                     (config_.smokeTest ? SDL_WINDOW_HIDDEN : 0U);
    window_ = UniqueWindow("Voxel Engine (3D Cubic Chunks)", config_.windowWidth, config_.windowHeight, winFlags);
    glContext_ = UniqueGlContext(window_.get());

    if (!SDL_GL_MakeCurrent(window_.get(), glContext_.get())) {
        throw std::runtime_error(std::string("SDL_GL_MakeCurrent failed: ") + SDL_GetError());
    }
    SDL_GL_SetSwapInterval(config_.smokeTest ? 0 : 1);

    const int glVer = gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress));
    if (glVer == 0) {
        throw std::runtime_error("Failed to initialize OpenGL 4.6 via GLAD");
    }

#ifndef NDEBUG
    glEnable(GL_DEBUG_OUTPUT);
    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    glDebugMessageCallback(glDebugCallback, nullptr);
#endif

    const auto* gpuRenderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const auto* gpuVersion = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    std::printf(
        "OpenGL initialized: %s | %s\n",
        gpuRenderer ? gpuRenderer : "unknown",
        gpuVersion ? gpuVersion : "unknown");

    renderer_ = std::make_unique<Renderer>(resolveAssetsDir());

    if (config_.smokeTest) {
        // Bypass Main Menu for headless/automated --smoke-test verification
        PendingWorldInit init{};
        init.world = std::make_unique<ChunkWorld>(config_.world);
        init.lodWorld = std::make_unique<LodWorld>(config_.world.terrain, 4U, init.world->hydrology());
        init.scenic = init.world->findScenicSpawn();
        init.ready = true;
        finalizeLoadedWorld(std::move(init));
        gameState_ = GameState::Playing;
    } else {
        gameState_ = GameState::MainMenu;
        mouseCaptured_ = false;
        SDL_SetWindowRelativeMouseMode(window_.get(), false);
    }
}

App::~App() noexcept {
    if (worldInitThread_.joinable()) {
        worldInitThread_.join();
    }
}

glm::vec2 App::windowToFramebufferPos(f32 wx, f32 wy) const noexcept {
    int winW = 1;
    int winH = 1;
    int fbW = 1;
    int fbH = 1;
    SDL_GetWindowSize(window_.get(), &winW, &winH);
    SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
    const f32 sx = static_cast<f32>(std::max(1, fbW)) / static_cast<f32>(std::max(1, winW));
    const f32 sy = static_cast<f32>(std::max(1, fbH)) / static_cast<f32>(std::max(1, winH));
    return glm::vec2{wx * sx, wy * sy};
}

void App::unloadWorld() {
    if (worldInitThread_.joinable()) {
        worldInitThread_.join();
    }
    {
        std::scoped_lock lock(worldInitMutex_);
        pendingWorld_ = PendingWorldInit{};
    }
    registry_.clear();
    chunkEntities_.clear();
    lodEntities_.clear();
    columnTrees_.clear();
    columnWater_.clear();
    columnGrass_.clear();
    cameraEntity_ = entt::null;
    lodWorld_.reset();
    world_.reset();
    soilSystem_ = SoilSystem{};
    thermoSystem_ = ThermoSystem{};
    thermoSmoothedInit_ = false;
    debugLines_.clear();
    thermalCubes_.clear();
    campfires_.clear();
    campfireRenderList_.clear();
    logPiles_.clear();
    logRenderList_.clear();
    fireParticles_.clear();
    showWindVectors_ = false;
    showThermalDebug_ = false;
    hotbar_ = HotbarState{};
    creativeSearch_.clear();
    creativeCursorBlock_ = BlockId::Air;
    SDL_StopTextInput(window_.get());
}

void App::rebuildCreativeFilter() {
    creativeFiltered_.clear();
    std::string needle;
    needle.reserve(creativeSearch_.size());
    for (const char ch : creativeSearch_) {
        needle.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
    }
    for (u8 id = 1U; id <= kMaxBlockId; ++id) {
        const BlockId bid = static_cast<BlockId>(id);
        if (needle.empty()) {
            creativeFiltered_.push_back(bid);
            continue;
        }
        const std::string_view name = blockName(bid);
        if (name.find(needle) != std::string_view::npos) {
            creativeFiltered_.push_back(bid);
        }
    }
}

void App::openCreativeInventory() {
    gameState_ = GameState::CreativeInventory;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
    SDL_StartTextInput(window_.get());
    creativeCursorBlock_ = BlockId::Air;
    skipInitialEChar_ = true;
    rebuildCreativeFilter();
    f32 mx = 0.0f;
    f32 my = 0.0f;
    SDL_GetMouseState(&mx, &my);
    const glm::vec2 fbPos = windowToFramebufferPos(mx, my);
    mouseFbX_ = fbPos.x;
    mouseFbY_ = fbPos.y;
}

void App::closeCreativeInventory() {
    SDL_StopTextInput(window_.get());
    creativeCursorBlock_ = BlockId::Air;
    gameState_ = GameState::Playing;
    mouseCaptured_ = true;
    SDL_SetWindowRelativeMouseMode(window_.get(), true);
}

void App::finalizeLoadedWorld(PendingWorldInit&& init) {
    world_ = std::move(init.world);
    lodWorld_ = std::move(init.lodWorld);
    cameraEntity_ = registry_.create();
    registry_.emplace<Transform>(cameraEntity_, Transform{
        init.scenic.cameraPos,
        init.scenic.yawDeg,
        init.scenic.pitchDeg,
    });
    registry_.emplace<Camera>(cameraEntity_, Camera{65.0f, 0.1f, 9600.0f});
}

void App::beginWorldLoad(bool flatLand) {
    unloadWorld();
    gameState_ = GameState::LoadingWorld;
    mouseCaptured_ = false;
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
    loadingProgress_ = 0.04f;
    loadingElapsedSec_ = 0.0f;
    loadingStage_ = flatLand ? "INITIALIZING FLATLAND WORLD..." : "INITIALIZING WORLD AND HYDROLOGY...";

    ChunkWorldConfig worldCfg = config_.world;
    worldCfg.terrain.flatLand = flatLand;
    worldInitThread_ = std::jthread([this, worldCfg](std::stop_token) {
        PendingWorldInit init{};
        init.world = std::make_unique<ChunkWorld>(worldCfg);
        init.lodWorld = std::make_unique<LodWorld>(worldCfg.terrain, 4U, init.world->hydrology());
        init.scenic = init.world->findScenicSpawn();
        init.ready = true;
        std::scoped_lock lock(worldInitMutex_);
        pendingWorld_ = std::move(init);
    });
}

void App::applyImmediateChunkMeshes(const std::vector<CompletedChunkMesh>& meshes) {
    for (const auto& item : meshes) {
        if (item.mesh.empty()) {
            if (const auto it = chunkEntities_.find(item.coord); it != chunkEntities_.end()) {
                registry_.destroy(it->second);
                chunkEntities_.erase(it);
            }
            continue;
        }
        ChunkGpuMesh gpu = renderer_->uploadChunkMesh(item.mesh);
        if (const auto it = chunkEntities_.find(item.coord); it != chunkEntities_.end()) {
            registry_.replace<ChunkGpuMesh>(it->second, std::move(gpu));
        } else {
            const entt::entity e = registry_.create();
            registry_.emplace<ChunkTag>(e, ChunkTag{item.coord});
            registry_.emplace<ChunkGpuMesh>(e, std::move(gpu));
            chunkEntities_.emplace(item.coord, e);
        }
    }
}

std::optional<App::PlantHit> App::raycastPlant(
    const glm::vec3& origin,
    const glm::vec3& dir,
    f32 maxDistance) const noexcept {
    const f32 len = glm::length(dir);
    if (len < 1e-6f || maxDistance <= 0.0f) {
        return std::nullopt;
    }
    const glm::vec3 d = dir / len;

    auto rayBoxHit = [&](const glm::vec3& bMin, const glm::vec3& bMax, f32 bestT) noexcept -> f32 {
        f32 tMin = 0.0f;
        f32 tMax = bestT;
        for (int a = 0; a < 3; ++a) {
            if (std::abs(d[a]) < 1e-7f) {
                if (origin[a] < bMin[a] || origin[a] > bMax[a]) {
                    return -1.0f;
                }
            } else {
                const f32 invD = 1.0f / d[a];
                f32 t0 = (bMin[a] - origin[a]) * invD;
                f32 t1 = (bMax[a] - origin[a]) * invD;
                if (t0 > t1) {
                    std::swap(t0, t1);
                }
                tMin = std::max(tMin, t0);
                tMax = std::min(tMax, t1);
                if (tMin > tMax) {
                    return -1.0f;
                }
            }
        }
        return (tMin >= 0.0f && tMin <= bestT) ? tMin : -1.0f;
    };

    auto plantNameForLayer = [](i32 layer, bool isLily) noexcept -> const char* {
        if (isLily) return "LILY PAD";
        switch (layer) {
            case 0:
            case 1: return "SHORT GRASS";
            case 2:
            case 3: return "TALL GRASS";
            case 4: return "CATTAIL";
            case 5: return "REEDS";
            case 6: return "SEAGRASS";
            case 7: return "WATER FERN";
            default: return "WILD GRASS";
        }
    };

    const i32 baseCx = floorDiv(static_cast<i32>(std::floor(origin.x)), kChunkSize);
    const i32 baseCz = floorDiv(static_cast<i32>(std::floor(origin.z)), kChunkSize);

    std::optional<PlantHit> best;
    f32 bestT = maxDistance;

    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            const ColumnCoord col{baseCx + dx, baseCz + dz};
            const auto it = columnGrass_.find(col);
            if (it == columnGrass_.end() || !registry_.valid(it->second)) {
                continue;
            }
            const auto& gd = registry_.get<const ColumnGrassData>(it->second);

            for (std::size_t i = 0; i < gd.instances.size(); ++i) {
                const GrassInstanceData& inst = gd.instances[i];
                const glm::vec3 base{inst.posAndScale.x, inst.posAndScale.y, inst.posAndScale.z};
                const f32 halfW = std::clamp(0.34f * inst.posAndScale.w, 0.18f, 0.52f);
                const f32 h = std::max(0.25f, inst.heightYawVar.x);
                const glm::vec3 bMin{base.x - halfW, base.y, base.z - halfW};
                const glm::vec3 bMax{base.x + halfW, base.y + h, base.z + halfW};
                const f32 t = rayBoxHit(bMin, bMax, bestT);
                if (t >= 0.0f && t < bestT) {
                    bestT = t;
                    const i32 layer = static_cast<i32>(std::lround(inst.heightYawVar.z));
                    best = PlantHit{
                        col,
                        false,
                        i,
                        glm::ivec3{
                            static_cast<i32>(std::floor(base.x)),
                            static_cast<i32>(std::floor(base.y + 0.05f)),
                            static_cast<i32>(std::floor(base.z)),
                        },
                        bMin,
                        bMax,
                        t,
                        plantNameForLayer(layer, false),
                    };
                }
            }

            for (std::size_t i = 0; i < gd.lilyPads.size(); ++i) {
                const GrassInstanceData& inst = gd.lilyPads[i];
                const glm::vec3 base{inst.posAndScale.x, inst.posAndScale.y, inst.posAndScale.z};
                const f32 halfW = std::clamp(0.42f * inst.posAndScale.w, 0.22f, 0.55f);
                const glm::vec3 bMin{base.x - halfW, base.y - 0.04f, base.z - halfW};
                const glm::vec3 bMax{base.x + halfW, base.y + 0.08f, base.z + halfW};
                const f32 t = rayBoxHit(bMin, bMax, bestT);
                if (t >= 0.0f && t < bestT) {
                    bestT = t;
                    best = PlantHit{
                        col,
                        true,
                        i,
                        glm::ivec3{
                            static_cast<i32>(std::floor(base.x)),
                            static_cast<i32>(std::floor(base.y)),
                            static_cast<i32>(std::floor(base.z)),
                        },
                        bMin,
                        bMax,
                        t,
                        plantNameForLayer(0, true),
                    };
                }
            }
        }
    }
    return best;
}

void App::removePlant(const PlantHit& hit) noexcept {
    const auto it = columnGrass_.find(hit.column);
    if (it == columnGrass_.end() || !registry_.valid(it->second)) {
        return;
    }
    auto& gd = registry_.get<ColumnGrassData>(it->second);
    auto& vec = hit.isLilyPad ? gd.lilyPads : gd.instances;
    if (hit.index < vec.size()) {
        vec[hit.index] = vec.back();
        vec.pop_back();
    }
}

void App::clearPlantsInCell(const glm::ivec3& blockPos, f32 minY, f32 maxY) noexcept {
    const ColumnCoord col{
        floorDiv(blockPos.x, kChunkSize),
        floorDiv(blockPos.z, kChunkSize),
    };
    const auto it = columnGrass_.find(col);
    if (it == columnGrass_.end() || !registry_.valid(it->second)) {
        return;
    }
    auto& gd = registry_.get<ColumnGrassData>(it->second);
    auto prune = [&](std::vector<GrassInstanceData>& vec) {
        std::erase_if(vec, [&](const GrassInstanceData& inst) noexcept {
            const i32 ix = static_cast<i32>(std::floor(inst.posAndScale.x));
            const i32 iz = static_cast<i32>(std::floor(inst.posAndScale.z));
            return ix == blockPos.x && iz == blockPos.z &&
                   inst.posAndScale.y >= minY && inst.posAndScale.y <= maxY;
        });
    };
    prune(gd.instances);
    prune(gd.lilyPads);
}

std::optional<App::CampfireHit> App::raycastCampfire(
    const glm::vec3& origin,
    const glm::vec3& dir,
    f32 maxDistance) const noexcept {
    const f32 len = glm::length(dir);
    if (len < 1e-6f || maxDistance <= 0.0f || campfires_.empty()) {
        return std::nullopt;
    }
    const glm::vec3 d = dir / len;

    std::optional<CampfireHit> best;
    f32 bestT = maxDistance;

    for (std::size_t i = 0; i < campfires_.size(); ++i) {
        const CampfireEntity& cf = campfires_[i];
        const glm::vec3 bMin = cf.worldPos + glm::vec3{-0.48f, 0.0f, -0.48f};
        const glm::vec3 bMax = cf.worldPos + glm::vec3{ 0.48f, 0.34f,  0.48f};

        f32 tMin = 0.0f;
        f32 tMax = bestT;
        bool ok = true;
        for (int a = 0; a < 3; ++a) {
            if (std::abs(d[a]) < 1e-7f) {
                if (origin[a] < bMin[a] || origin[a] > bMax[a]) {
                    ok = false;
                    break;
                }
            } else {
                const f32 invD = 1.0f / d[a];
                f32 t0 = (bMin[a] - origin[a]) * invD;
                f32 t1 = (bMax[a] - origin[a]) * invD;
                if (t0 > t1) std::swap(t0, t1);
                tMin = std::max(tMin, t0);
                tMax = std::min(tMax, t1);
                if (tMin > tMax) {
                    ok = false;
                    break;
                }
            }
        }
        if (ok && tMin >= 0.0f && tMin < bestT) {
            bestT = tMin;
            best = CampfireHit{i, cf.blockPos, bMin, bMax, tMin, cf.lit, cf.fuel};
        }
    }
    return best;
}

std::optional<App::LogPileHit> App::raycastLogPile(
    const glm::vec3& origin,
    const glm::vec3& dir,
    f32 maxDistance) const noexcept {
    const f32 len = glm::length(dir);
    if (len < 1e-6f || maxDistance <= 0.0f || logPiles_.empty()) {
        return std::nullopt;
    }
    const glm::vec3 d = dir / len;

    std::optional<LogPileHit> best;
    f32 bestT = maxDistance;

    for (std::size_t i = 0; i < logPiles_.size(); ++i) {
        const LogPileEntity& lp = logPiles_[i];
        const i32 rows = (static_cast<i32>(lp.count) + 3) / 4;
        const f32 h = std::clamp(static_cast<f32>(rows) * 0.24f, 0.24f, 1.0f);
        const glm::vec3 bMin = lp.basePos + glm::vec3{-0.50f, 0.0f, -0.50f};
        const glm::vec3 bMax = lp.basePos + glm::vec3{ 0.50f, h,     0.50f};

        f32 tMin = 0.0f;
        f32 tMax = bestT;
        glm::ivec3 hitNormal{0, 1, 0};
        bool ok = true;
        for (int a = 0; a < 3; ++a) {
            if (std::abs(d[a]) < 1e-7f) {
                if (origin[a] < bMin[a] || origin[a] > bMax[a]) {
                    ok = false;
                    break;
                }
            } else {
                const f32 invD = 1.0f / d[a];
                f32 t0 = (bMin[a] - origin[a]) * invD;
                f32 t1 = (bMax[a] - origin[a]) * invD;
                i32 nSign = -1;
                if (t0 > t1) {
                    std::swap(t0, t1);
                    nSign = 1;
                }
                if (t0 > tMin) {
                    tMin = t0;
                    hitNormal = glm::ivec3{0};
                    hitNormal[a] = nSign;
                }
                tMax = std::min(tMax, t1);
                if (tMin > tMax) {
                    ok = false;
                    break;
                }
            }
        }
        if (ok && tMin >= 0.0f && tMin < bestT) {
            bestT = tMin;
            best = LogPileHit{i, lp.blockPos, hitNormal, bMin, bMax, tMin, lp.species, lp.count};
        }
    }
    return best;
}

void App::updateCampfireParticles(f32 dt, const WindSample& localWind) {
    if (dt <= 0.0f || !world_) {
        return;
    }
    auto nextRand01 = [&]() noexcept -> f32 {
        particleRng_ ^= particleRng_ << 13U;
        particleRng_ ^= particleRng_ >> 17U;
        particleRng_ ^= particleRng_ << 5U;
        return static_cast<f32>(particleRng_ & 0xFFFFFFU) / static_cast<f32>(0x1000000U);
    };
    auto randRange = [&](f32 lo, f32 hi) noexcept -> f32 {
        return lo + (hi - lo) * nextRand01();
    };

    const glm::vec2 flowDir = localWind.globalFlowDirXZ;
    const glm::vec2 upwindDir{-flowDir.x, -flowDir.y};
    const f32 openSpeed = std::min(localWind.globalSpeedMs, 14.0f);

    // Checks if a particle at `pos` is sheltered by an upwind wall (1..6m) or overhead roof (1..6m)
    auto particleWindAt = [&](const glm::vec3& pos) noexcept -> glm::vec3 {
        const i32 px = static_cast<i32>(std::floor(pos.x));
        const i32 py = static_cast<i32>(std::floor(pos.y));
        const i32 pz = static_cast<i32>(std::floor(pos.z));

        // Roof/ceiling check -> inside a room/cave: almost zero wind
        for (i32 dy = 1; dy <= 6; ++dy) {
            if (isSolidBlock(world_->getBlock(px, py + dy, pz))) {
                return glm::vec3{0.0f};
            }
        }
        // Upwind wall check (1..6m) -> sheltered inside a walled pit/courtyard/behind a wall!
        for (i32 d = 1; d <= 6; ++d) {
            const i32 ux = static_cast<i32>(std::floor(pos.x + upwindDir.x * static_cast<f32>(d)));
            const i32 uz = static_cast<i32>(std::floor(pos.z + upwindDir.y * static_cast<f32>(d)));
            if (isSolidBlock(world_->getBlock(ux, py, uz)) ||
                isSolidBlock(world_->getBlock(ux, py + 1, uz))) {
                return glm::vec3{flowDir.x, 0.0f, flowDir.y} * (openSpeed * 0.06f);
            }
        }
        return glm::vec3{flowDir.x, 0.0f, flowDir.y} * openSpeed;
    };

    // Burn fuel, char logs black, auto-extinguish when empty, and spawn 3D flames/embers/smoke!
    constexpr f32 kBurnRatePerSec = 1.0f / 90.0f; // Full stack burns ~90s through Full -> Low -> Empty
    for (CampfireEntity& cf : campfires_) {
        if (!cf.lit) {
            continue;
        }
        cf.fuel = std::max(0.0f, cf.fuel - kBurnRatePerSec * dt);
        cf.charAmount = std::clamp(cf.charAmount + dt * 0.032f, 0.0f, 1.0f);
        if (cf.fuel <= 0.001f) {
            cf.fuel = 0.0f;
            cf.lit = false;
            thermoSystem_.removeEmitterAt(cf.blockPos);
            continue;
        }
        const f32 fuelIntensity = 0.45f + 0.55f * cf.fuel;
        const glm::vec3 cfWind = particleWindAt(cf.worldPos + glm::vec3{0.0f, 0.45f, 0.0f});

        cf.flameAccum += dt * (42.0f * fuelIntensity);
        while (cf.flameAccum >= 1.0f && fireParticles_.size() < 2048U) {
            cf.flameAccum -= 1.0f;
            const f32 ang = randRange(0.0f, 6.2831853f);
            const f32 rad = randRange(0.0f, 0.22f * fuelIntensity);
            const bool isEmber = (nextRand01() < 0.22f);
            if (isEmber) {
                fireParticles_.push_back(FireParticle{
                    FireParticle::Kind::Ember,
                    cf.worldPos + glm::vec3{std::cos(ang) * rad, randRange(0.16f, 0.32f), std::sin(ang) * rad},
                    glm::vec3{randRange(-0.22f, 0.22f), randRange(1.0f, 1.9f) * fuelIntensity, randRange(-0.22f, 0.22f)} + cfWind * 0.10f,
                    0.0f,
                    randRange(0.85f, 1.75f),
                    0.048f,
                    0.018f,
                    randRange(0.0f, 6.2831853f),
                });
            } else {
                fireParticles_.push_back(FireParticle{
                    FireParticle::Kind::Flame,
                    cf.worldPos + glm::vec3{std::cos(ang) * rad, randRange(0.14f, 0.26f), std::sin(ang) * rad},
                    glm::vec3{randRange(-0.12f, 0.12f), randRange(0.75f, 1.45f) * fuelIntensity, randRange(-0.12f, 0.12f)} + cfWind * 0.05f,
                    0.0f,
                    randRange(0.30f, 0.58f),
                    randRange(0.12f, 0.20f) * fuelIntensity,
                    0.032f,
                    randRange(0.0f, 6.2831853f),
                });
            }
        }

        cf.smokeAccum += dt * (7.5f * fuelIntensity);
        while (cf.smokeAccum >= 1.0f && fireParticles_.size() < 2048U) {
            cf.smokeAccum -= 1.0f;
            const f32 ang = randRange(0.0f, 6.2831853f);
            const f32 rad = randRange(0.0f, 0.14f);
            fireParticles_.push_back(FireParticle{
                FireParticle::Kind::Smoke,
                cf.worldPos + glm::vec3{std::cos(ang) * rad, randRange(0.55f, 0.72f), std::sin(ang) * rad},
                glm::vec3{randRange(-0.10f, 0.10f), randRange(0.85f, 1.25f), randRange(-0.10f, 0.10f)} + cfWind * 0.14f,
                0.0f,
                randRange(2.4f, 4.0f),
                0.16f,
                randRange(0.46f, 0.68f),
                randRange(0.0f, 6.2831853f),
            });
        }
    }

    auto isBlockedPos = [&](const glm::vec3& p) noexcept -> bool {
        const i32 ix = static_cast<i32>(std::floor(p.x));
        const i32 iy = static_cast<i32>(std::floor(p.y));
        const i32 iz = static_cast<i32>(std::floor(p.z));
        const BlockId b = world_->getBlock(ix, iy, iz);
        if (!isSolidBlock(b)) {
            return false;
        }
        const f32 ly = p.y - static_cast<f32>(iy);
        return ly >= blockMinHeight(b) && ly <= blockTopHeight(b);
    };

    // Advance particles with per-particle wind sheltering + 3D voxel wall/ceiling collision!
    for (FireParticle& p : fireParticles_) {
        p.age += dt;
        const glm::vec3 pWind = particleWindAt(p.pos);
        const f32 swirl = std::sin(p.age * 5.2f + p.phase) * 0.30f;
        const f32 swirlZ = std::cos(p.age * 4.4f + p.phase) * 0.30f;
        if (p.kind == FireParticle::Kind::Flame) {
            p.vel.x += (pWind.x * 0.15f + swirl * 0.22f - p.vel.x * 1.5f) * dt;
            p.vel.z += (pWind.z * 0.15f + swirlZ * 0.22f - p.vel.z * 1.5f) * dt;
            p.vel.y += 0.45f * dt;
        } else if (p.kind == FireParticle::Kind::Ember) {
            p.vel.x += (pWind.x * 0.34f + swirl - p.vel.x * 1.0f) * dt;
            p.vel.z += (pWind.z * 0.34f + swirlZ - p.vel.z * 1.0f) * dt;
            p.vel.y += (0.25f - p.vel.y * 0.45f) * dt;
        } else {
            // Smoke rises straight inside chimneys/walls, then bends downwind once clearing the top!
            p.vel.x += (pWind.x * 0.40f + swirl * 0.35f - p.vel.x * 1.1f) * dt;
            p.vel.z += (pWind.z * 0.40f + swirlZ * 0.35f - p.vel.z * 1.1f) * dt;
            p.vel.y += (0.95f - p.vel.y) * 0.65f * dt;
        }

        // Axis-separated 3D voxel collision so smoke/flames NEVER pass through solid walls or ceilings!
        const glm::vec3 tryX{p.pos.x + p.vel.x * dt, p.pos.y, p.pos.z};
        if (!isBlockedPos(tryX)) {
            p.pos.x = tryX.x;
        } else {
            p.vel.x *= -0.15f;
        }
        const glm::vec3 tryZ{p.pos.x, p.pos.y, p.pos.z + p.vel.z * dt};
        if (!isBlockedPos(tryZ)) {
            p.pos.z = tryZ.z;
        } else {
            p.vel.z *= -0.15f;
        }
        const glm::vec3 tryY{p.pos.x, p.pos.y + p.vel.y * dt, p.pos.z};
        if (!isBlockedPos(tryY)) {
            p.pos.y = tryY.y;
        } else {
            // Hit a ceiling: spread gently sideways under the roof instead of clipping through!
            p.vel.y = 0.0f;
            p.vel.x += swirl * 0.6f * dt;
            p.vel.z += swirlZ * 0.6f * dt;
        }
    }
    std::erase_if(fireParticles_, [](const FireParticle& p) noexcept { return p.age >= p.maxAge; });
}

void App::handleEvents() {
    SDL_Event ev{};
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_QUIT) {
            running_ = false;
            continue;
        }

        // Main Menu & Loading Screen input handling
        if (gameState_ == GameState::MainMenu || gameState_ == GameState::LoadingWorld) {
            if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
            } else if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_ESCAPE && !ev.key.repeat) {
                if (gameState_ == GameState::MainMenu) {
                    running_ = false;
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                       ev.button.button == SDL_BUTTON_LEFT &&
                       gameState_ == GameState::MainMenu) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.button.x, ev.button.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
                int fbW = 1;
                int fbH = 1;
                SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
                const MainMenuLayout layout = computeMainMenuLayout(fbW, fbH);
                if (layout.playBtn.contains(mouseFbX_, mouseFbY_)) {
                    beginWorldLoad(false);
                } else if (layout.flatLandBtn.contains(mouseFbX_, mouseFbY_)) {
                    beginWorldLoad(true);
                } else if (layout.exitBtn.contains(mouseFbX_, mouseFbY_)) {
                    running_ = false;
                }
            }
            continue;
        }

        // Pause Overlay input handling
        if (gameState_ == GameState::Paused) {
            if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
            } else if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_ESCAPE && !ev.key.repeat) {
                gameState_ = GameState::Playing;
                mouseCaptured_ = true;
                SDL_SetWindowRelativeMouseMode(window_.get(), true);
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.button.x, ev.button.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
                int fbW = 1;
                int fbH = 1;
                SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
                const PauseMenuLayout layout = computePauseMenuLayout(fbW, fbH);
                if (layout.resumeBtn.contains(mouseFbX_, mouseFbY_)) {
                    gameState_ = GameState::Playing;
                    mouseCaptured_ = true;
                    SDL_SetWindowRelativeMouseMode(window_.get(), true);
                } else if (layout.mainMenuBtn.contains(mouseFbX_, mouseFbY_)) {
                    unloadWorld();
                    gameState_ = GameState::MainMenu;
                    mouseCaptured_ = false;
                    SDL_SetWindowRelativeMouseMode(window_.get(), false);
                } else if (layout.exitBtn.contains(mouseFbX_, mouseFbY_)) {
                    running_ = false;
                }
            }
            continue;
        }

        // Creative Inventory Overlay input handling (Search Box + Block Grid + Hotbar Slot Assignment)
        if (gameState_ == GameState::CreativeInventory) {
            if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.motion.x, ev.motion.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
            } else if (ev.type == SDL_EVENT_TEXT_INPUT) {
                if (ev.text.text != nullptr) {
                    if (skipInitialEChar_) {
                        skipInitialEChar_ = false;
                        if ((ev.text.text[0] == 'e' || ev.text.text[0] == 'E') && ev.text.text[1] == '\0') {
                            continue;
                        }
                    }
                    for (const char* p = ev.text.text; *p != '\0'; ++p) {
                        const unsigned char uc = static_cast<unsigned char>(*p);
                        if ((std::isalnum(uc) || uc == ' ') && creativeSearch_.size() < 28U) {
                            creativeSearch_.push_back(static_cast<char>(std::toupper(uc)));
                        }
                    }
                    rebuildCreativeFilter();
                }
            } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                if ((ev.key.key == SDLK_ESCAPE || ev.key.key == SDLK_TAB) && !ev.key.repeat) {
                    closeCreativeInventory();
                } else if (ev.key.key == SDLK_BACKSPACE) {
                    if (!creativeSearch_.empty()) {
                        creativeSearch_.pop_back();
                        rebuildCreativeFilter();
                    }
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                const glm::vec2 fbPos = windowToFramebufferPos(ev.button.x, ev.button.y);
                mouseFbX_ = fbPos.x;
                mouseFbY_ = fbPos.y;
                int fbW = 1;
                int fbH = 1;
                SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);
                const CreativeCatalogLayout cat = computeCreativeCatalogLayout(fbW, fbH);
                const HotbarLayout hb = computeHotbarLayout(fbW, fbH);

                if (ev.button.button == SDL_BUTTON_LEFT) {
                    if (cat.closeBtn.contains(mouseFbX_, mouseFbY_)) {
                        closeCreativeInventory();
                        continue;
                    }
                    if (!creativeSearch_.empty() && cat.clearSearchBtn.contains(mouseFbX_, mouseFbY_)) {
                        creativeSearch_.clear();
                        rebuildCreativeFilter();
                        continue;
                    }

                    bool handled = false;
                    // Check Creative Catalog 6x5 block grid
                    const std::size_t maxVis = static_cast<std::size_t>(CreativeCatalogLayout::kCols * CreativeCatalogLayout::kRows);
                    const std::size_t count = std::min(creativeFiltered_.size(), maxVis);
                    const bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U;
                    for (std::size_t idx = 0; idx < count; ++idx) {
                        const i32 col = static_cast<i32>(idx % static_cast<std::size_t>(CreativeCatalogLayout::kCols));
                        const i32 row = static_cast<i32>(idx / static_cast<std::size_t>(CreativeCatalogLayout::kCols));
                        if (cat.cellRect(col, row).contains(mouseFbX_, mouseFbY_)) {
                            const BlockId clickedBlock = creativeFiltered_[idx];
                            if (shiftHeld) {
                                // Shift+Click: auto-place into first empty hotbar slot (or active slot if full)
                                std::size_t targetSlot = hotbar_.selectedSlot;
                                for (std::size_t s = 0; s < hotbar_.slots.size(); ++s) {
                                    if (!isSolidBlock(hotbar_.slots[s])) {
                                        targetSlot = s;
                                        break;
                                    }
                                }
                                hotbar_.slots[targetSlot] = clickedBlock;
                                hotbar_.selectedSlot = targetSlot;
                            } else {
                                creativeCursorBlock_ = clickedBlock;
                            }
                            handled = true;
                            break;
                        }
                    }

                    // Check bottom 9-slot Hotbar click to drop / swap / select
                    if (!handled) {
                        for (std::size_t s = 0; s < hb.slots.size(); ++s) {
                            if (hb.slots[s].contains(mouseFbX_, mouseFbY_)) {
                                if (isSolidBlock(creativeCursorBlock_)) {
                                    hotbar_.slots[s] = creativeCursorBlock_;
                                    hotbar_.selectedSlot = s;
                                    creativeCursorBlock_ = BlockId::Air;
                                } else {
                                    hotbar_.selectedSlot = s;
                                    if (isSolidBlock(hotbar_.slots[s])) {
                                        creativeCursorBlock_ = hotbar_.slots[s];
                                    }
                                }
                                handled = true;
                                break;
                            }
                        }
                    }

                    // Clicking outside both panel & hotbar clears cursor block or closes catalog
                    if (!handled && !cat.panel.contains(mouseFbX_, mouseFbY_) && !hb.bar.contains(mouseFbX_, mouseFbY_)) {
                        if (isSolidBlock(creativeCursorBlock_)) {
                            creativeCursorBlock_ = BlockId::Air;
                        } else {
                            closeCreativeInventory();
                        }
                    }
                } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                    // Right-Click on a hotbar slot clears it back to empty!
                    bool clearedSlot = false;
                    for (std::size_t s = 0; s < hb.slots.size(); ++s) {
                        if (hb.slots[s].contains(mouseFbX_, mouseFbY_)) {
                            hotbar_.slots[s] = BlockId::Air;
                            clearedSlot = true;
                            break;
                        }
                    }
                    if (!clearedSlot) {
                        creativeCursorBlock_ = BlockId::Air;
                    }
                }
            }
            continue;
        }

        // Active Playing state input handling
        switch (ev.type) {
            case SDL_EVENT_KEY_DOWN:
                if (ev.key.key == SDLK_ESCAPE && !ev.key.repeat) {
                    gameState_ = GameState::Paused;
                    mouseCaptured_ = false;
                    SDL_SetWindowRelativeMouseMode(window_.get(), false);
                    f32 mx = 0.0f;
                    f32 my = 0.0f;
                    SDL_GetMouseState(&mx, &my);
                    const glm::vec2 fbPos = windowToFramebufferPos(mx, my);
                    mouseFbX_ = fbPos.x;
                    mouseFbY_ = fbPos.y;
                } else if (ev.key.key == SDLK_E && !ev.key.repeat) {
                    openCreativeInventory();
                } else if (ev.key.key == SDLK_F1 && !ev.key.repeat) {
                    hideHud_ = !hideHud_;
                } else if (ev.key.key == SDLK_TAB && !ev.key.repeat) {
                    mouseCaptured_ = !mouseCaptured_;
                    SDL_SetWindowRelativeMouseMode(window_.get(), mouseCaptured_);
                } else if (ev.key.key >= SDLK_1 && ev.key.key <= SDLK_9 && !ev.key.repeat) {
                    hotbar_.selectedSlot = static_cast<std::size_t>(ev.key.key - SDLK_1);
                } else if (ev.key.key == SDLK_R && !ev.key.repeat) {
                    // Toggle Full Block <-> Half Slab for the currently selected hotbar slot
                    BlockId& slot = hotbar_.slots[hotbar_.selectedSlot];
                    if (isSolidBlock(slot)) {
                        slot = isSlab(slot) ? baseBlock(slot) : makeSlab(slot);
                    }
                } else if (ev.key.key == SDLK_N && !ev.key.repeat) {
                    skyCycle_.toggleDayNight();
                } else if (ev.key.key == SDLK_P && !ev.key.repeat) {
                    skyCycle_.togglePause();
                } else if (ev.key.key == SDLK_T) {
                    skyCycle_.skipSeconds(12.0f);
                } else if (ev.key.key == SDLK_C && !ev.key.repeat) {
                    // Place an Unlit Blockbench Campfire on top of the targeted block!
                    const auto& cam = registry_.get<Transform>(cameraEntity_);
                    const auto hit = world_->raycastBlock(cam.position, cam.forward(), 16.0f);
                    if (hit.has_value()) {
                        const glm::ivec3 dst = hit->blockPos + hit->faceNormal;
                        const bool occupied = std::any_of(
                            campfires_.begin(),
                            campfires_.end(),
                            [&](const CampfireEntity& cf) noexcept { return cf.blockPos == dst; });
                        if (!occupied) {
                            const f32 baseY = (hit->faceNormal.y == 1)
                                ? hit->boxMax.y
                                : static_cast<f32>(dst.y);
                            const f32 yaw = glm::radians(cam.yawDeg);
                            campfires_.push_back(CampfireEntity{
                                dst,
                                glm::vec3{static_cast<f32>(dst.x) + 0.5f, baseY, static_cast<f32>(dst.z) + 0.5f},
                                yaw,
                                false, // Starts UNLIT (Right-Click to ignite!)
                                1.0f,
                                0.0f,
                                0.0f,
                                0.0f,
                            });
                            clearPlantsInCell(dst, baseY - 0.15f, baseY + 1.0f);
                        }
                    }
                } else if (ev.key.key == SDLK_V && !ev.key.repeat) {
                    showWindVectors_ = !showWindVectors_;
                } else if (ev.key.key == SDLK_K && !ev.key.repeat) {
                    showThermalDebug_ = !showThermalDebug_;
                } else if (ev.key.key == SDLK_H && !ev.key.repeat) {
                    if ((ev.key.mod & SDL_KMOD_SHIFT) != 0U) {
                        thermoSystem_.clearEmitters();
                    } else {
                        const auto& cam = registry_.get<Transform>(cameraEntity_);
                        const auto hit = world_->raycastBlock(cam.position, cam.forward(), 24.0f);
                        glm::ivec3 placePos{
                            static_cast<i32>(std::floor(cam.position.x + cam.forward().x * 4.0f)),
                            static_cast<i32>(std::floor(cam.position.y + cam.forward().y * 4.0f)),
                            static_cast<i32>(std::floor(cam.position.z + cam.forward().z * 4.0f)),
                        };
                        if (hit.has_value()) {
                            placePos = hit->blockPos + hit->faceNormal;
                        }
                        thermoSystem_.addEmitter(HeatEmitter{placePos, 170.0f, 0.85f});
                    }
                } else if (ev.key.key == SDLK_F && !ev.key.repeat) {
                    // Toss a buoyant wooden log into the river ahead of the camera to test water force!
                    const auto& cam = registry_.get<Transform>(cameraEntity_);
                    const glm::vec3 fwd = cam.forward();
                    const entt::entity fe = registry_.create();
                    registry_.emplace<FloatingBody>(fe, FloatingBody{
                        cam.position + fwd * 3.5f,
                        fwd * 5.0f + glm::vec3{0.0f, 1.5f, 0.0f},
                        glm::radians(cam.yawDeg),
                        0.4f,
                        0.28f,
                        1.55f,
                        0.0f,
                    });
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL: {
                constexpr std::size_t kSlots = 9U;
                if (ev.wheel.y > 0.0f) {
                    hotbar_.selectedSlot = (hotbar_.selectedSlot + kSlots - 1U) % kSlots;
                } else if (ev.wheel.y < 0.0f) {
                    hotbar_.selectedSlot = (hotbar_.selectedSlot + 1U) % kSlots;
                }
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (!mouseCaptured_) {
                    mouseCaptured_ = true;
                    SDL_SetWindowRelativeMouseMode(window_.get(), true);
                    break;
                }
                {
                    const auto& cam = registry_.get<Transform>(cameraEntity_);
                    const std::optional<BlockHit> hit = world_->raycastBlock(cam.position, cam.forward(), 16.0f);
                    const f32 propMaxDist = hit.has_value() ? hit->distance : 16.0f;
                    const std::optional<CampfireHit> cfHit = raycastCampfire(cam.position, cam.forward(), propMaxDist);
                    const f32 lpMaxDist = cfHit.has_value() ? cfHit->distance : propMaxDist;
                    const std::optional<LogPileHit> lpHit = raycastLogPile(cam.position, cam.forward(), lpMaxDist);
                    const f32 plantMaxDist = lpHit.has_value() ? lpHit->distance : lpMaxDist;
                    const std::optional<PlantHit> plantHit = raycastPlant(cam.position, cam.forward(), plantMaxDist);

                    auto logSpeciesForBlock = [](BlockId id) noexcept -> std::optional<u8> {
                        switch (baseBlock(id)) {
                            case BlockId::OakLog:   return u8{0};
                            case BlockId::PineLog:  return u8{1};
                            case BlockId::BirchLog: return u8{2};
                            default:                return std::nullopt;
                        }
                    };
                    auto blockForLogSpecies = [](u8 sp) noexcept -> BlockId {
                        if (sp == 1U) return BlockId::PineLog;
                        if (sp == 2U) return BlockId::BirchLog;
                        return BlockId::OakLog;
                    };

                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        if (plantHit.has_value()) {
                            removePlant(*plantHit);
                        } else if (lpHit.has_value()) {
                            // Left-Click takes 1 log from stack (Shift+LMB removes entire pile!)
                            const bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U;
                            LogPileEntity& lp = logPiles_[lpHit->index];
                            if (shiftHeld || lp.count <= 1U) {
                                logPiles_[lpHit->index] = logPiles_.back();
                                logPiles_.pop_back();
                            } else {
                                --lp.count;
                            }
                        } else if (cfHit.has_value()) {
                            const glm::ivec3 cfPos = campfires_[cfHit->index].blockPos;
                            thermoSystem_.removeEmitterAt(cfPos);
                            campfires_[cfHit->index] = campfires_.back();
                            campfires_.pop_back();
                        } else if (hit.has_value()) {
                            std::vector<CompletedChunkMesh> immediate;
                            if (world_->setBlock(hit->blockPos.x, hit->blockPos.y, hit->blockPos.z, BlockId::Air, immediate)) {
                                applyImmediateChunkMeshes(immediate);
                                soilSystem_.clearSoilAt(hit->blockPos);
                                const f32 by = static_cast<f32>(hit->blockPos.y);
                                clearPlantsInCell(hit->blockPos, by - 0.1f, by + 1.35f);
                            }
                        }
                    } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                        const BlockId heldSlot = hotbar_.slots[hotbar_.selectedSlot];
                        const std::optional<u8> heldLogSpecies = logSpeciesForBlock(heldSlot);
                        const bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U;

                        if (cfHit.has_value() && !lpHit.has_value()) {
                            CampfireEntity& cf = campfires_[cfHit->index];
                            if (heldLogSpecies.has_value() && cf.fuel < 0.98f) {
                                cf.fuel = std::min(1.0f, cf.fuel + 0.50f);
                                cf.charAmount *= 0.35f;
                            } else if (cf.fuel > 0.04f) {
                                cf.lit = !cf.lit;
                                if (cf.lit) {
                                    thermoSystem_.addEmitter(HeatEmitter{cf.blockPos, 170.0f, 0.85f});
                                } else {
                                    thermoSystem_.removeEmitterAt(cf.blockPos);
                                }
                            }
                            break;
                        }
                        if (lpHit.has_value() && heldLogSpecies.has_value()) {
                            LogPileEntity& lp = logPiles_[lpHit->index];
                            if (lp.species == *heldLogSpecies && lp.count < 16U) {
                                ++lp.count;
                            } else {
                                const glm::ivec3 dst = lp.blockPos + lpHit->faceNormal;
                                const bool occupied = std::any_of(
                                    logPiles_.begin(),
                                    logPiles_.end(),
                                    [&](const LogPileEntity& other) noexcept { return other.blockPos == dst; });
                                if (!occupied && !isSolidBlock(world_->getBlock(dst.x, dst.y, dst.z))) {
                                    const glm::vec3 f = cam.forward();
                                    const bool alongX = (std::abs(f.x) < std::abs(f.z));
                                    logPiles_.push_back(LogPileEntity{
                                        dst,
                                        glm::vec3{static_cast<f32>(dst.x) + 0.5f, static_cast<f32>(dst.y), static_cast<f32>(dst.z) + 0.5f},
                                        *heldLogSpecies,
                                        1U,
                                        alongX,
                                    });
                                }
                            }
                            break;
                        }
                        if (!hit.has_value()) {
                            break;
                        }
                        // Shift+RMB with Oak/Pine/Birch Log starts a new horizontal Firewood Log Pile!
                        if (shiftHeld && heldLogSpecies.has_value()) {
                            const glm::ivec3 dst = hit->blockPos + hit->faceNormal;
                            const bool occupied = std::any_of(
                                logPiles_.begin(),
                                logPiles_.end(),
                                [&](const LogPileEntity& other) noexcept { return other.blockPos == dst; });
                            if (!occupied) {
                                const f32 baseY = (hit->faceNormal.y == 1)
                                    ? hit->boxMax.y
                                    : static_cast<f32>(dst.y);
                                const glm::vec3 f = cam.forward();
                                const bool alongX = (std::abs(f.x) < std::abs(f.z));
                                logPiles_.push_back(LogPileEntity{
                                    dst,
                                    glm::vec3{static_cast<f32>(dst.x) + 0.5f, baseY, static_cast<f32>(dst.z) + 0.5f},
                                    *heldLogSpecies,
                                    1U,
                                    alongX,
                                });
                                clearPlantsInCell(dst, baseY - 0.15f, baseY + 1.0f);
                            }
                            break;
                        }
                        // Place selected hotbar block/slab with aim-based Top/Bottom Slab & Double-Slab merging!
                        const BlockId slotId = hotbar_.slots[hotbar_.selectedSlot];
                        if (isSolidBlock(slotId)) {
                            const bool placingSlab = isSlab(slotId);
                            const BlockId hitBlock = hit->block;
                            const bool mergeBottomToFull =
                                placingSlab && isBottomSlab(hitBlock) &&
                                baseBlock(hitBlock) == baseBlock(slotId) && hit->faceNormal.y == 1;
                            const bool mergeTopToFull =
                                placingSlab && isTopSlab(hitBlock) &&
                                baseBlock(hitBlock) == baseBlock(slotId) && hit->faceNormal.y == -1;

                            if (mergeBottomToFull || mergeTopToFull) {
                                std::vector<CompletedChunkMesh> immediate;
                                if (world_->setBlock(
                                        hit->blockPos.x,
                                        hit->blockPos.y,
                                        hit->blockPos.z,
                                        baseBlock(slotId),
                                        immediate)) {
                                    applyImmediateChunkMeshes(immediate);
                                    const f32 by = static_cast<f32>(hit->blockPos.y);
                                    clearPlantsInCell(hit->blockPos, by - 0.1f, by + 1.1f);
                                }
                            } else {
                                BlockId placeId = slotId;
                                if (placingSlab) {
                                    if (hit->faceNormal.y == -1) {
                                        placeId = makeTopSlab(slotId);
                                    } else if (hit->faceNormal.y == 1) {
                                        placeId = makeSlab(slotId);
                                    } else {
                                        const glm::vec3 hitPt = cam.position + glm::normalize(cam.forward()) * hit->distance;
                                        const f32 fracY = hitPt.y - std::floor(hitPt.y);
                                        placeId = (fracY >= 0.5f) ? makeTopSlab(slotId) : makeSlab(slotId);
                                    }
                                }
                                const glm::ivec3 dst = hit->blockPos + hit->faceNormal;
                                const f32 centerY = (blockMinHeight(placeId) + blockTopHeight(placeId)) * 0.5f;
                                const glm::vec3 dstCenter = glm::vec3(dst) + glm::vec3{0.5f, centerY, 0.5f};
                                if (glm::length(dstCenter - cam.position) > 0.78f) {
                                    std::vector<CompletedChunkMesh> immediate;
                                    if (world_->setBlock(dst.x, dst.y, dst.z, placeId, immediate)) {
                                        applyImmediateChunkMeshes(immediate);
                                        soilSystem_.clearSoilAt(dst);
                                        const f32 dy = static_cast<f32>(dst.y);
                                        clearPlantsInCell(dst, dy - 0.15f, dy + 1.05f);
                                    }
                                }
                            }
                        }
                    } else if (ev.button.button == SDL_BUTTON_MIDDLE) {
                        BlockId rawPicked = BlockId::Air;
                        if (lpHit.has_value()) {
                            rawPicked = blockForLogSpecies(lpHit->species);
                        } else if (hit.has_value()) {
                            rawPicked = hit->block;
                        }
                        if (isSolidBlock(rawPicked)) {
                            const BlockId picked = isSlab(rawPicked) ? makeSlab(rawPicked) : baseBlock(rawPicked);
                            bool foundExisting = false;
                            for (std::size_t i = 0; i < hotbar_.slots.size(); ++i) {
                                if (hotbar_.slots[i] == picked) {
                                    hotbar_.selectedSlot = i;
                                    foundExisting = true;
                                    break;
                                }
                            }
                            if (!foundExisting) {
                                hotbar_.slots[hotbar_.selectedSlot] = picked;
                            }
                        }
                    }
                }
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (mouseCaptured_) {
                    auto& cam = registry_.get<Transform>(cameraEntity_);
                    constexpr f32 kSensitivity = 0.14f;
                    cam.yawDeg += ev.motion.xrel * kSensitivity;
                    cam.pitchDeg = std::clamp(cam.pitchDeg - ev.motion.yrel * kSensitivity, -89.0f, 89.0f);
                }
                break;
            default:
                break;
        }
    }
}

void App::updateCamera(f32 dt) {
    const bool* keys = SDL_GetKeyboardState(nullptr);
    if (!keys) {
        return;
    }
    auto& cam = registry_.get<Transform>(cameraEntity_);
    const glm::vec3 fwd = cam.forward();
    const glm::vec3 right = cam.right();
    const glm::vec3 up{0.0f, 1.0f, 0.0f};

    glm::vec3 move{0.0f};
    if (keys[SDL_SCANCODE_W]) move += fwd;
    if (keys[SDL_SCANCODE_S]) move -= fwd;
    if (keys[SDL_SCANCODE_D]) move += right;
    if (keys[SDL_SCANCODE_A]) move -= right;
    if (keys[SDL_SCANCODE_SPACE]) move += up;
    if (keys[SDL_SCANCODE_LCTRL]) move -= up;

    if (glm::dot(move, move) > 1e-4f) {
        const f32 speed = keys[SDL_SCANCODE_LSHIFT] ? 96.0f : 22.0f;
        cam.position += glm::normalize(move) * (speed * dt);
    }
}

void App::updateFloatingBodies(f32 dt) {
    if (dt <= 0.0f) {
        return;
    }
    std::vector<entt::entity> expired;
    auto view = registry_.view<FloatingBody>();
    for (const auto [e, fb] : view.each()) {
        fb.ageSec += dt;
        if (fb.ageSec > 90.0f) {
            expired.push_back(e);
            continue;
        }
        const WaterForceSample ws = world_->sampleWaterForce(fb.position.x, fb.position.z);
        const f32 bedY = (ws.bankBlend > 0.01f)
            ? ws.carvedBedY
            : static_cast<f32>(world_->sampleSurfaceHeight(
                  static_cast<i32>(std::floor(fb.position.x)),
                  static_cast<i32>(std::floor(fb.position.z))) + 1);

        // Gravity
        fb.velocity.y -= 18.0f * dt;

        // Buoyancy + quadratic hydrodynamic current force when submerged in a river/waterfall/ocean!
        if (ws.hasWater && fb.position.y - fb.radius < ws.waterSurfaceY) {
            const f32 subDepth = std::clamp((ws.waterSurfaceY - (fb.position.y - fb.radius)) / (fb.radius * 2.0f), 0.0f, 1.5f);
            fb.velocity.y += (32.0f * subDepth - fb.velocity.y * 4.5f) * dt;

            const glm::vec3 relVel = ws.flowVelocity - fb.velocity;
            const f32 relSpeed = glm::length(relVel);
            // Hydrodynamic drag pulls the log smoothly up to current speed & pushes it over waterfalls!
            const f32 dragAccel = std::min(14.0f, 2.2f + relSpeed * 0.85f) * subDepth;
            fb.velocity.x += relVel.x * dragAccel * dt;
            fb.velocity.z += relVel.z * dragAccel * dt;
            if (ws.isWaterfall) {
                fb.velocity.y += (ws.flowVelocity.y - fb.velocity.y) * 2.0f * dt;
            }
            // Gently align log yaw with flow swirl
            fb.yawVel += (std::sin(fb.ageSec * 2.3f) * 0.6f - fb.yawVel * 1.5f) * dt;
        } else {
            fb.velocity.x *= std::exp(-1.2f * dt);
            fb.velocity.z *= std::exp(-1.2f * dt);
        }

        fb.position += fb.velocity * dt;
        fb.yawRad += fb.yawVel * dt;

        // Keep above solid riverbed/ground
        const f32 minPosY = bedY + fb.radius;
        if (fb.position.y < minPosY) {
            fb.position.y = minPosY;
            if (fb.velocity.y < 0.0f) {
                fb.velocity.y = 0.0f;
            }
            if (!ws.hasWater) {
                fb.velocity.x *= std::exp(-6.0f * dt);
                fb.velocity.z *= std::exp(-6.0f * dt);
                fb.yawVel *= std::exp(-6.0f * dt);
            }
        }
    }
    for (const entt::entity e : expired) {
        registry_.destroy(e);
    }
}

void App::syncChunkMeshes() {
    const auto& cam = registry_.get<Transform>(cameraEntity_);
    const glm::vec3 camFwd = cam.forward();
    std::vector<ChunkCoord> unloaded;
    world_->updateStreaming(cam.position, camFwd, unloaded);

    for (const ChunkCoord& coord : unloaded) {
        if (const auto it = chunkEntities_.find(coord); it != chunkEntities_.end()) {
            registry_.destroy(it->second);
            chunkEntities_.erase(it);
        }
    }

    auto completed = world_->drainCompletedMeshes(64U);
    for (auto& item : completed) {
        if (item.mesh.empty()) {
            if (const auto it = chunkEntities_.find(item.coord); it != chunkEntities_.end()) {
                registry_.destroy(it->second);
                chunkEntities_.erase(it);
            }
            continue;
        }
        ChunkGpuMesh gpu = renderer_->uploadChunkMesh(item.mesh);
        if (const auto it = chunkEntities_.find(item.coord); it != chunkEntities_.end()) {
            registry_.replace<ChunkGpuMesh>(it->second, std::move(gpu));
        } else {
            const entt::entity e = registry_.create();
            registry_.emplace<ChunkTag>(e, ChunkTag{item.coord});
            registry_.emplace<ChunkGpuMesh>(e, std::move(gpu));
            chunkEntities_.emplace(item.coord, e);
        }
    }

    // Distant LOD temporarily disabled (flip to true anytime to re-enable 8.8km LOD rings!)
    constexpr bool kEnableDistantLod = false;
    if constexpr (kEnableDistantLod) {
        const f32 nearRadiusM = static_cast<f32>(world_->config().horizontalRadius) * static_cast<f32>(kChunkSize);
        std::vector<LodTileKey> unloadedLod;
        lodWorld_->updateStreaming(cam.position, camFwd, nearRadiusM, unloadedLod);
        for (const LodTileKey& key : unloadedLod) {
            if (const auto it = lodEntities_.find(key); it != lodEntities_.end()) {
                registry_.destroy(it->second);
                lodEntities_.erase(it);
            }
        }
        auto completedLod = lodWorld_->drainCompletedTiles(16U);
        for (auto& item : completedLod) {
            if (item.mesh.empty()) {
                continue;
            }
            LodGpuMesh gpu = renderer_->uploadLodMesh(item.mesh);
            LodTileTag tag{item.key, item.mesh.boundsMin, item.mesh.boundsMax, std::move(item.mesh.trees)};
            if (const auto it = lodEntities_.find(item.key); it != lodEntities_.end()) {
                registry_.replace<LodTileTag>(it->second, std::move(tag));
                registry_.replace<LodGpuMesh>(it->second, std::move(gpu));
            } else {
                const entt::entity e = registry_.create();
                registry_.emplace<LodTileTag>(e, std::move(tag));
                registry_.emplace<LodGpuMesh>(e, std::move(gpu));
                lodEntities_.emplace(item.key, e);
            }
        }
    }

    // Unload trees, water, and grass for columns that moved out of streaming range
    const auto& activeCols = world_->cachedColumns();
    for (auto it = columnTrees_.begin(); it != columnTrees_.end();) {
        if (!activeCols.contains(it->first)) {
            for (const entt::entity te : it->second) {
                registry_.destroy(te);
            }
            it = columnTrees_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = columnWater_.begin(); it != columnWater_.end();) {
        if (!activeCols.contains(it->first)) {
            registry_.destroy(it->second);
            it = columnWater_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = columnGrass_.begin(); it != columnGrass_.end();) {
        if (!activeCols.contains(it->first)) {
            registry_.destroy(it->second);
            it = columnGrass_.erase(it);
        } else {
            ++it;
        }
    }

    // Drain fast water meshes from async SurfaceColumns (high priority)
    auto completedWater = world_->drainCompletedWater(48U);
    for (auto& cw : completedWater) {
        const ColumnCoord colCoord = cw.coord;
        if (!activeCols.contains(colCoord) || columnWater_.contains(colCoord)) {
            continue;
        }
        const entt::entity we = registry_.create();
        registry_.emplace<WaterColumnTag>(
            we,
            WaterColumnTag{colCoord, cw.waterMesh.boundsMin, cw.waterMesh.boundsMax});
        registry_.emplace<WaterGpuMesh>(we, renderer_->uploadWaterMesh(cw.waterMesh));
        columnWater_.emplace(colCoord, we);
    }

    // Drain background decoration bundles (Grass + 3D Space-Colonization Tree skeletons)
    auto completedDeco = world_->drainCompletedDecorations(32U);
    for (auto& deco : completedDeco) {
        const ColumnCoord colCoord = deco.coord;
        if (!activeCols.contains(colCoord)) {
            continue;
        }
        if (!columnTrees_.contains(colCoord)) {
            std::vector<entt::entity> ents;
            ents.reserve(deco.trees.size());
            for (auto& td : deco.trees) {
                const entt::entity te = registry_.create();
                TreeEntity tree{};
                tree.key = td.key;
                tree.column = td.column;
                tree.basePos = td.basePos;
                tree.boundsMin = td.boundsMin;
                tree.boundsMax = td.boundsMax;
                tree.barkColor = td.barkColor;
                tree.leafColor = td.leafColor;
                tree.foliageLayer = td.foliageLayer;
                tree.treeHeight = td.treeHeight;
                tree.treeRadius = td.treeRadius;
                tree.baseTrunkRadius = td.baseTrunkRadius;
                tree.yawRad = td.yawRad;
                tree.branches = std::move(td.branches);
                tree.shadowBranches = std::move(td.shadowBranches);
                tree.foliage = std::move(td.foliage);
                registry_.emplace<TreeEntity>(te, std::move(tree));
                ents.push_back(te);
            }
            columnTrees_.emplace(colCoord, std::move(ents));
        }
        if (!columnGrass_.contains(colCoord)) {
            const entt::entity ge = registry_.create();
            registry_.emplace<ColumnGrassData>(
                ge,
                ColumnGrassData{
                    colCoord,
                    deco.grass.boundsMin,
                    deco.grass.boundsMax,
                    std::move(deco.grass.instances),
                    std::move(deco.grass.lilyPads),
                });
            columnGrass_.emplace(colCoord, ge);
        }
    }
}

int App::run() {
    u64 prevTicks = SDL_GetPerformanceCounter();
    const f64 freq = static_cast<f64>(SDL_GetPerformanceFrequency());
    f64 smokeElapsed = 0.0;
    u32 smokeFrames = 0U;

    constexpr f32 kHorizonFogEnd = 330.0f;

    while (running_) {
        const u64 nowTicks = SDL_GetPerformanceCounter();
        const f32 dt = std::clamp(static_cast<f32>(static_cast<f64>(nowTicks - prevTicks) / freq), 0.0f, 0.1f);
        prevTicks = nowTicks;
        elapsedSec_ += dt;

        handleEvents();

        int fbW = 0;
        int fbH = 0;
        SDL_GetWindowSizeInPixels(window_.get(), &fbW, &fbH);

        if (gameState_ == GameState::MainMenu) {
            MenuUiState menu{};
            menu.mode = MenuScreenMode::MainMenu;
            menu.mouseX = mouseFbX_;
            menu.mouseY = mouseFbY_;
            renderer_->renderMenuScreen(fbW, fbH, menu);
            SDL_GL_SwapWindow(window_.get());
            continue;
        }

        if (gameState_ == GameState::LoadingWorld) {
            constexpr u32 kTargetInitialChunks = 64U;
            loadingElapsedSec_ += dt;

            if (!world_) {
                PendingWorldInit readyInit{};
                bool isReady = false;
                {
                    std::scoped_lock lock(worldInitMutex_);
                    if (pendingWorld_.ready) {
                        readyInit = std::move(pendingWorld_);
                        pendingWorld_ = PendingWorldInit{};
                        isReady = true;
                    }
                }
                if (isReady) {
                    if (worldInitThread_.joinable()) {
                        worldInitThread_.join();
                    }
                    finalizeLoadedWorld(std::move(readyInit));
                    loadingProgress_ = std::max(loadingProgress_, 0.25f);
                    loadingStage_ = "GENERATING TERRAIN AND CHUNKS...";
                } else {
                    loadingProgress_ = std::min(0.24f, loadingProgress_ + dt * 0.18f);
                }
            } else {
                syncChunkMeshes();
                const u32 loaded = static_cast<u32>(chunkEntities_.size());
                const f32 chunkFrac = std::clamp(
                    static_cast<f32>(loaded) / static_cast<f32>(kTargetInitialChunks),
                    0.0f,
                    1.0f);
                loadingProgress_ = std::max(loadingProgress_, 0.25f + chunkFrac * 0.72f);

                if (loaded >= kTargetInitialChunks || (loaded >= 16U && loadingElapsedSec_ >= 4.5f) || loadingElapsedSec_ >= 7.0f) {
                    loadingProgress_ = 1.0f;
                    loadingStage_ = "ENTERING WORLD...";
                    gameState_ = GameState::Playing;
                    mouseCaptured_ = true;
                    SDL_SetWindowRelativeMouseMode(window_.get(), true);
                }
            }

            MenuUiState menu{};
            menu.mode = MenuScreenMode::LoadingWorld;
            menu.loadingProgress = loadingProgress_;
            menu.loadingStage = loadingStage_;
            menu.loadedChunks = static_cast<u32>(chunkEntities_.size());
            menu.targetChunks = kTargetInitialChunks;
            renderer_->renderMenuScreen(fbW, fbH, menu);
            SDL_GL_SwapWindow(window_.get());
            continue;
        }

        const bool isPaused = (gameState_ == GameState::Paused || gameState_ == GameState::CreativeInventory);
        if (!isPaused) {
            skyCycle_.advance(dt);
            updateCamera(dt);
            updateFloatingBodies(dt);
        }
        syncChunkMeshes();

        const auto& cam = registry_.get<Transform>(cameraEntity_);
        const ChunkCoord camChunk = worldToChunkCoord(cam.position.x, cam.position.y, cam.position.z);
        const ColumnCoord maskOrigin{camChunk.x - 32, camChunk.z - 32};
        // Skip 4,096-entry LOD column mask rebuild when distant LOD is disabled!
        if (!lodEntities_.empty()) {
            std::array<u8, 64U * 64U> loadedMask{};
            for (i32 mz = 0; mz < 64; ++mz) {
                for (i32 mx = 0; mx < 64; ++mx) {
                    const ColumnCoord col{maskOrigin.x + mx, maskOrigin.z + mz};
                    const auto cyRange = world_->cachedColumnSurfaceCyRange(col);
                    if (!cyRange.has_value()) {
                        continue;
                    }
                    bool allSurfaceLoaded = true;
                    for (i32 cy = cyRange->first; cy <= cyRange->second; ++cy) {
                        if (!chunkEntities_.contains(ChunkCoord{col.x, cy, col.z})) {
                            allSurfaceLoaded = false;
                            break;
                        }
                    }
                    if (allSurfaceLoaded) {
                        loadedMask[static_cast<std::size_t>(mx + mz * 64)] = 255U;
                    }
                }
            }
            renderer_->updateLoadedColumnMask(loadedMask, maskOrigin);
        }

        // Sample live water force, biome, terrain-sheltered wind & targeted block or plant (grass/cattail/reed/lily)
        const WaterForceSample hudWater = world_->sampleWaterForce(cam.position.x, cam.position.z);
        const BiomeId hudBiome = world_->sampleBiomeAt(cam.position.x, cam.position.z);
        std::optional<BlockHit> targetedBlock = world_->raycastBlock(cam.position, cam.forward(), 16.0f);
        const f32 cfMaxDist = targetedBlock.has_value() ? targetedBlock->distance : 16.0f;
        if (const auto cfHit = raycastCampfire(cam.position, cam.forward(), cfMaxDist); cfHit.has_value()) {
            const int fuelPct = static_cast<int>(std::lround(cfHit->fuel * 100.0f));
            if (fuelPct <= 4) {
                std::snprintf(campfireHudLabel_, sizeof(campfireHudLabel_), "CAMPFIRE (NO FUEL) - HOLD LOG + RMB REFUEL");
            } else if (cfHit->lit) {
                std::snprintf(campfireHudLabel_, sizeof(campfireHudLabel_), "CAMPFIRE (LIT %d%%) - RMB EXTINGUISH / LOG REFUEL", fuelPct);
            } else {
                std::snprintf(campfireHudLabel_, sizeof(campfireHudLabel_), "CAMPFIRE (UNLIT %d%%) - RMB IGNITE", fuelPct);
            }
            targetedBlock = BlockHit{
                cfHit->blockPos,
                glm::ivec3{0, 1, 0},
                BlockId::Air,
                cfHit->boxMin,
                cfHit->boxMax,
                cfHit->distance,
                campfireHudLabel_,
            };
        }
        const f32 lpMaxDist = targetedBlock.has_value() ? targetedBlock->distance : 16.0f;
        if (const auto lpHit = raycastLogPile(cam.position, cam.forward(), lpMaxDist); lpHit.has_value()) {
            const char* spName = (lpHit->species == 1U) ? "PINE" : ((lpHit->species == 2U) ? "BIRCH" : "OAK");
            std::snprintf(
                campfireHudLabel_,
                sizeof(campfireHudLabel_),
                "%s LOG PILE (%u/16) - RMB STACK / LMB TAKE",
                spName,
                static_cast<unsigned>(lpHit->count));
            targetedBlock = BlockHit{
                lpHit->blockPos,
                lpHit->faceNormal,
                BlockId::Air,
                lpHit->boxMin,
                lpHit->boxMax,
                lpHit->distance,
                campfireHudLabel_,
            };
        }
        const f32 plantMaxDist = targetedBlock.has_value() ? targetedBlock->distance : 16.0f;
        if (const auto plantHit = raycastPlant(cam.position, cam.forward(), plantMaxDist); plantHit.has_value()) {
            targetedBlock = BlockHit{
                plantHit->blockPos,
                glm::ivec3{0, 1, 0},
                BlockId::Air,
                plantHit->boxMin,
                plantHit->boxMax,
                plantHit->distance,
                plantHit->name,
            };
        }

        std::optional<SoilData> targetedSoil;
        if (targetedBlock.has_value() &&
            targetedBlock->customName == nullptr &&
            isSoilBlock(targetedBlock->block)) {
            const glm::ivec3 bp = targetedBlock->blockPos;
            const f32 bx = static_cast<f32>(bp.x) + 0.5f;
            const f32 bz = static_cast<f32>(bp.z) + 0.5f;
            const BiomeId tBiome = world_->sampleBiomeAt(bx, bz);
            const WaterForceSample tWater = world_->sampleWaterForce(bx, bz);
            const bool nearWater = tWater.hasWater || tWater.bankBlend > 0.05f;
            targetedSoil = soilSystem_.getSoil(bp.x, bp.y, bp.z, targetedBlock->block, tBiome, nearWater);
        }

        const auto heightFn = [this](f32 wx, f32 wz) noexcept {
            return static_cast<f32>(world_->sampleSurfaceHeight(
                static_cast<i32>(std::floor(wx)),
                static_cast<i32>(std::floor(wz))));
        };
        const auto solidFn = [this](i32 wx, i32 wy, i32 wz) noexcept {
            return world_->getBlock(wx, wy, wz) != BlockId::Air;
        };
        const auto blockFn = [this](i32 wx, i32 wy, i32 wz) noexcept {
            return world_->getBlock(wx, wy, wz);
        };
        const auto biomeFn = [this](f32 wx, f32 wz) {
            return world_->sampleBiomeAt(wx, wz);
        };

        SkyFrameState skyState = skyCycle_.evaluate();

        WindSample hudWind = windSystem_.sampleAt(cam.position, elapsedSec_, heightFn, solidFn);
        const f32 windBlend = 1.0f - std::exp(-dt * 4.0f);
        smoothedWindSpeedMs_ += (hudWind.localSpeedMs - smoothedWindSpeedMs_) * windBlend;
        smoothedWindShelter_ += (hudWind.shelterFactor - smoothedWindShelter_) * windBlend;
        hudWind.localSpeedMs = smoothedWindSpeedMs_;
        hudWind.shelterFactor = smoothedWindShelter_;
        hudWind.velocity = glm::vec3{
            hudWind.globalFlowDirXZ.x * smoothedWindSpeedMs_,
            0.0f,
            hudWind.globalFlowDirXZ.y * smoothedWindSpeedMs_,
        };

        // Step 3D Cellular Air-Block Thermodynamics (10 Hz fixed timestep) & sample at camera
        thermoSystem_.step(
            dt,
            cam.position,
            skyState.timeOfDay01,
            skyState.sunDir.y,
            hudWind,
            biomeFn,
            heightFn,
            blockFn);

        const f32 camGroundY = heightFn(cam.position.x, cam.position.z);
        ThermoSample hudThermo = thermoSystem_.sampleAt(
            cam.position,
            hudBiome,
            skyState.timeOfDay01,
            skyState.sunDir.y,
            camGroundY,
            hudWater.hasWater,
            hudWind.localSpeedMs);
        if (!thermoSmoothedInit_) {
            smoothedAirTempC_ = hudThermo.airTempC;
            smoothedFeelsLikeC_ = hudThermo.feelsLikeC;
            thermoSmoothedInit_ = true;
        } else {
            const f32 tBlend = 1.0f - std::exp(-dt * 4.5f);
            smoothedAirTempC_ += (hudThermo.airTempC - smoothedAirTempC_) * tBlend;
            smoothedFeelsLikeC_ += (hudThermo.feelsLikeC - smoothedFeelsLikeC_) * tBlend;
        }
        hudThermo.airTempC = smoothedAirTempC_;
        hudThermo.feelsLikeC = smoothedFeelsLikeC_;
        hudThermo.comfortLabel = ThermoSystem::comfortLabelForTemp(hudThermo.feelsLikeC);

        // Optional 3D Debug Overlays: [V] Wind Vector Field & [K] Air-Block Thermal Heatmap
        debugLines_.clear();
        if (showWindVectors_) {
            constexpr f32 kStepM = 10.0f;
            constexpr i32 kHalfGrid = 4; // 9x9 horizontal x 2 height layers = 162 3D wind vectors
            const f32 snapX = std::floor(cam.position.x / kStepM) * kStepM;
            const f32 snapZ = std::floor(cam.position.z / kStepM) * kStepM;

            auto pushWindArrow3D = [&](const glm::vec3& origin, const WindSample& ws) {
                const f32 spd = ws.localSpeedMs;
                glm::vec3 rgb{};
                if (spd < 4.5f) {
                    const f32 t = std::clamp(spd / 4.5f, 0.0f, 1.0f);
                    rgb = glm::mix(glm::vec3{0.22f, 0.58f, 1.0f}, glm::vec3{0.34f, 0.92f, 0.72f}, t);
                } else if (spd < 11.5f) {
                    const f32 t = std::clamp((spd - 4.5f) / 7.0f, 0.0f, 1.0f);
                    rgb = glm::mix(glm::vec3{0.34f, 0.92f, 0.72f}, glm::vec3{0.96f, 0.88f, 0.28f}, t);
                } else {
                    const f32 t = std::clamp((spd - 11.5f) / 8.0f, 0.0f, 1.0f);
                    rgb = glm::mix(glm::vec3{0.96f, 0.88f, 0.28f}, glm::vec3{1.0f, 0.34f, 0.18f}, t);
                }
                const glm::vec4 col{rgb, 0.92f};
                const glm::vec4 tailCol{rgb * 0.75f, 0.45f};

                const glm::vec3 dir{ws.globalFlowDirXZ.x, 0.0f, ws.globalFlowDirXZ.y};
                const glm::vec3 perp{-dir.z, 0.0f, dir.x};
                const f32 arrowLen = std::clamp(spd * 0.46f, 0.45f, 8.2f);
                const glm::vec3 tip = origin + dir * arrowLen;
                const f32 headLen = std::clamp(arrowLen * 0.28f, 0.22f, 1.15f);
                const f32 headW = headLen * 0.52f;

                debugLines_.push_back(DebugLineVertex{origin, tailCol});
                debugLines_.push_back(DebugLineVertex{tip, col});
                const glm::vec3 headBase = tip - dir * headLen;
                debugLines_.push_back(DebugLineVertex{tip, col});
                debugLines_.push_back(DebugLineVertex{headBase + perp * headW, col});
                debugLines_.push_back(DebugLineVertex{tip, col});
                debugLines_.push_back(DebugLineVertex{headBase - perp * headW, col});
            };

            for (i32 gz = -kHalfGrid; gz <= kHalfGrid; ++gz) {
                for (i32 gx = -kHalfGrid; gx <= kHalfGrid; ++gx) {
                    const f32 wx = snapX + static_cast<f32>(gx) * kStepM;
                    const f32 wz = snapZ + static_cast<f32>(gz) * kStepM;
                    const f32 groundY = heightFn(wx, wz);

                    const glm::vec3 lowPos{wx, groundY + 2.5f, wz};
                    pushWindArrow3D(lowPos, windSystem_.sampleAt(lowPos, elapsedSec_, heightFn, solidFn));

                    const glm::vec3 highPos{wx, groundY + 18.0f, wz};
                    pushWindArrow3D(highPos, windSystem_.sampleAt(highPos, elapsedSec_, heightFn, solidFn));
                }
            }
        }

        // Always render bright 3D wireframe beacon for placed Heat Emitters (even if [K] heatmap is off!)
        auto pushCross3D = [&](const glm::vec3& c, f32 r, const glm::vec4& col) {
            debugLines_.push_back(DebugLineVertex{c - glm::vec3{r, 0.0f, 0.0f}, col});
            debugLines_.push_back(DebugLineVertex{c + glm::vec3{r, 0.0f, 0.0f}, col});
            debugLines_.push_back(DebugLineVertex{c - glm::vec3{0.0f, r, 0.0f}, col});
            debugLines_.push_back(DebugLineVertex{c + glm::vec3{0.0f, r, 0.0f}, col});
            debugLines_.push_back(DebugLineVertex{c - glm::vec3{0.0f, 0.0f, r}, col});
            debugLines_.push_back(DebugLineVertex{c + glm::vec3{0.0f, 0.0f, r}, col});
        };

        for (const HeatEmitter& em : thermoSystem_.emitters()) {
            const glm::vec3 c = glm::vec3(em.blockPos) + glm::vec3{0.5f};
            pushCross3D(c, 0.65f, glm::vec4{1.0f, 0.55f, 0.12f, 0.98f});
            pushCross3D(c + glm::vec3{0.0f, 0.35f, 0.0f}, 0.32f, glm::vec4{1.0f, 0.92f, 0.55f, 0.98f});
        }

        thermalCubes_.clear();
        if (showThermalDebug_ && thermoSystem_.isInitialized()) {
            // FLIR Thermal-Camera Palette: Deep Blue (Freezing) -> Cyan -> Green -> Yellow -> Red -> White (Hot Core)
            auto tempToThermalColor = [](f32 tempC) noexcept -> glm::vec3 {
                if (tempC < 0.0f) {
                    const f32 t = std::clamp((tempC + 18.0f) / 18.0f, 0.0f, 1.0f);
                    return glm::mix(glm::vec3{0.08f, 0.18f, 0.96f}, glm::vec3{0.14f, 0.76f, 1.0f}, t);
                }
                if (tempC < 18.0f) {
                    const f32 t = std::clamp(tempC / 18.0f, 0.0f, 1.0f);
                    return glm::mix(glm::vec3{0.14f, 0.76f, 1.0f}, glm::vec3{0.22f, 0.90f, 0.42f}, t);
                }
                if (tempC < 32.0f) {
                    const f32 t = std::clamp((tempC - 18.0f) / 14.0f, 0.0f, 1.0f);
                    return glm::mix(glm::vec3{0.22f, 0.90f, 0.42f}, glm::vec3{1.0f, 0.86f, 0.14f}, t);
                }
                if (tempC < 65.0f) {
                    const f32 t = std::clamp((tempC - 32.0f) / 33.0f, 0.0f, 1.0f);
                    return glm::mix(glm::vec3{1.0f, 0.86f, 0.14f}, glm::vec3{1.0f, 0.20f, 0.08f}, t);
                }
                const f32 t = std::clamp((tempC - 65.0f) / 90.0f, 0.0f, 1.0f);
                return glm::mix(glm::vec3{1.0f, 0.20f, 0.08f}, glm::vec3{1.0f, 0.97f, 0.86f}, t);
            };

            const glm::ivec3 orig = thermoSystem_.gridOrigin();
            const glm::vec3 gridCenter{
                static_cast<f32>(orig.x) + static_cast<f32>(ThermoSystem::kGridX) * 0.5f,
                static_cast<f32>(orig.y) + static_cast<f32>(ThermoSystem::kGridY) * 0.5f,
                static_cast<f32>(orig.z) + static_cast<f32>(ThermoSystem::kGridZ) * 0.5f,
            };
            const glm::vec3 gridHalf{
                static_cast<f32>(ThermoSystem::kGridX) * 0.5f,
                static_cast<f32>(ThermoSystem::kGridY) * 0.5f,
                static_cast<f32>(ThermoSystem::kGridZ) * 0.5f,
            };

            for (i32 ly = 1; ly < ThermoSystem::kGridY - 1; ++ly) {
                for (i32 lz = 1; lz < ThermoSystem::kGridZ - 1; ++lz) {
                    for (i32 lx = 1; lx < ThermoSystem::kGridX - 1; ++lx) {
                        if (isSolidBlock(thermoSystem_.cellBlockAt(lx, ly, lz))) {
                            continue;
                        }
                        const glm::vec3 cellPos{
                            static_cast<f32>(orig.x + lx) + 0.5f,
                            static_cast<f32>(orig.y + ly) + 0.5f,
                            static_cast<f32>(orig.z + lz) + 0.5f,
                        };
                        const glm::vec3 diff = cellPos - cam.position;
                        const f32 distSq = glm::dot(diff, diff);
                        if (distSq < 1.5f * 1.5f) {
                            continue;
                        }

                        const f32 tC = thermoSystem_.cellTempAt(lx, ly, lz);
                        const f32 heatExcess = std::abs(tC - hudThermo.ambientTempC);

                        // Smooth fade near the outer boundary of the 48x32x48 thermo grid
                        const glm::vec3 rel = glm::abs(cellPos - gridCenter) / gridHalf;
                        const f32 edgeT = std::max({rel.x, rel.y, rel.z});
                        const f32 edgeFade = 1.0f - std::clamp((edgeT - 0.78f) / 0.22f, 0.0f, 1.0f);

                        if (heatExcess >= 1.5f) {
                            // Full 1x1x1 voxel resolution for thermal plumes, cold sinks & heated rooms (translucent!)
                            const f32 intensity = std::clamp((heatExcess - 1.5f) / 30.0f, 0.0f, 1.0f);
                            const f32 alpha = (0.075f + intensity * 0.26f) * std::max(edgeFade, 0.25f);
                            thermalCubes_.push_back(ThermalCubeInstance{
                                glm::vec4{cellPos, 0.96f},
                                glm::vec4{tempToThermalColor(tC), alpha},
                            });
                        } else if ((lx & 3) == 0 && (ly & 3) == 0 && (lz & 3) == 0) {
                            // Ultra-sheer 4x4x4 ambient air volume so stacked layers stay crystal clear!
                            const f32 alpha = 0.022f * edgeFade;
                            if (alpha > 0.003f) {
                                thermalCubes_.push_back(ThermalCubeInstance{
                                    glm::vec4{cellPos, 3.88f},
                                    glm::vec4{tempToThermalColor(tC), alpha},
                                });
                            }
                        }
                    }
                }
            }

            // Sort back-to-front so overlapping translucent 3D heatmap voxels & particles blend cleanly!
        }

        // Update 3D Fire / Ember / Wind-Blown Smoke Particles for all Lit Campfires
        if (!isPaused) {
            updateCampfireParticles(dt, hudWind);
        }
        for (const FireParticle& p : fireParticles_) {
            const f32 life = std::clamp(p.age / std::max(p.maxAge, 1e-4f), 0.0f, 1.0f);
            const f32 sz = p.startSize + (p.endSize - p.startSize) * life;
            glm::vec4 col{};
            if (p.kind == FireParticle::Kind::Flame) {
                // Blazing yellow-white core -> vibrant orange -> deep ember crimson tip
                glm::vec3 rgb{};
                if (life < 0.35f) {
                    rgb = glm::mix(glm::vec3{1.0f, 0.98f, 0.72f}, glm::vec3{1.0f, 0.56f, 0.10f}, life / 0.35f);
                } else {
                    rgb = glm::mix(glm::vec3{1.0f, 0.56f, 0.10f}, glm::vec3{0.85f, 0.14f, 0.03f}, (life - 0.35f) / 0.65f);
                }
                const f32 a = (1.0f - life * life) * 0.92f;
                col = glm::vec4{rgb, a};
            } else if (p.kind == FireParticle::Kind::Ember) {
                const glm::vec3 rgb = glm::mix(glm::vec3{1.0f, 0.85f, 0.35f}, glm::vec3{1.0f, 0.32f, 0.05f}, life);
                col = glm::vec4{rgb, (1.0f - life) * 0.96f};
            } else {
                // Soft rising charcoal-grey smoke puff fading out as it expands
                const f32 shade = 0.24f + life * 0.22f;
                const f32 a = std::sin(std::min(life * 3.14159f, 3.14159f)) * 0.42f * (1.0f - life * 0.5f);
                col = glm::vec4{shade, shade, shade + 0.02f, std::max(0.0f, a)};
            }
            thermalCubes_.push_back(ThermalCubeInstance{glm::vec4{p.pos, sz}, col});
        }

        if (!thermalCubes_.empty()) {
            std::sort(
                thermalCubes_.begin(),
                thermalCubes_.end(),
                [&](const ThermalCubeInstance& a, const ThermalCubeInstance& b) noexcept {
                    const glm::vec3 da = glm::vec3{a.posAndScale.x, a.posAndScale.y, a.posAndScale.z} - cam.position;
                    const glm::vec3 db = glm::vec3{b.posAndScale.x, b.posAndScale.y, b.posAndScale.z} - cam.position;
                    return glm::dot(da, da) > glm::dot(db, db);
                });
        }

        campfireRenderList_.clear();
        campfireRenderList_.reserve(campfires_.size());
        for (const CampfireEntity& cf : campfires_) {
            u8 stage = 0U;
            if (cf.fuel <= 0.04f) {
                stage = 2U; // Empty ash & charcoal only (all logs burned away!)
            } else if (cf.fuel <= 0.50f) {
                stage = 1U; // Low charred bottom logs only
            }
            campfireRenderList_.push_back(CampfireRenderInstance{cf.worldPos, cf.yawRad, cf.lit, stage, cf.charAmount});
        }

        // Expand each LogPileEntity (1..16 logs) into 4x4 stacked horizontal Firewood Log instances
        logRenderList_.clear();
        for (const LogPileEntity& lp : logPiles_) {
            const f32 baseYaw = lp.alongX ? 1.5707963f : 0.0f;
            for (u8 idx = 0U; idx < lp.count; ++idx) {
                const i32 row = static_cast<i32>(idx / 4U);
                const i32 col = static_cast<i32>(idx % 4U);
                const f32 stagger = ((row & 1) != 0) ? 0.012f : -0.012f;
                const f32 lat = -0.36f + static_cast<f32>(col) * 0.24f + stagger;
                const f32 yOff = static_cast<f32>(row) * 0.238f;
                const u32 h = (static_cast<u32>(lp.blockPos.x) * 73856093U) ^
                              (static_cast<u32>(lp.blockPos.y) * 19349663U) ^
                              (static_cast<u32>(lp.blockPos.z) * 83492791U) ^
                              (static_cast<u32>(idx) * 2654435761U);
                const f32 lenJit = (static_cast<f32>(h & 0xFFU) / 255.0f - 0.5f) * 0.032f;
                const f32 yawJit = (static_cast<f32>((h >> 8U) & 0xFFU) / 255.0f - 0.5f) * 0.045f;

                const glm::vec3 localOff = lp.alongX
                    ? glm::vec3{lenJit, yOff, lat}
                    : glm::vec3{lat, yOff, lenJit};
                logRenderList_.push_back(LogRenderInstance{
                    lp.basePos + localOff,
                    baseYaw + yawJit,
                    lp.species,
                });
            }
        }
        // Dynamic valley & moisture mist: thickest in humid valleys/swamps/redwoods & at dawn/dusk, crisp in deserts!
        f32 biomeMist = 0.0048f;
        f32 targetBaseY = 18.0f;
        switch (hudBiome) {
            case BiomeId::Swamp:           biomeMist = 0.0125f; targetBaseY = 14.0f; break;
            case BiomeId::RedwoodForest:   biomeMist = 0.0095f; targetBaseY = 34.0f; break;
            case BiomeId::Lake:            biomeMist = 0.0090f; targetBaseY = std::max(14.0f, hudWater.waterSurfaceY + 12.0f); break;
            case BiomeId::Taiga:           biomeMist = 0.0072f; targetBaseY = 44.0f; break;
            case BiomeId::HighlandMoor:    biomeMist = 0.0075f; targetBaseY = 64.0f; break;
            case BiomeId::TemperateForest:
            case BiomeId::AutumnForest:
            case BiomeId::FlowerValley:    biomeMist = 0.0062f; targetBaseY = 26.0f; break;
            case BiomeId::AlpineTundra:
            case BiomeId::SnowPeaks:       biomeMist = 0.0050f; targetBaseY = 95.0f; break;
            case BiomeId::Ocean:
            case BiomeId::RockyCoast:      biomeMist = 0.0058f; targetBaseY = 16.0f; break;
            case BiomeId::Savanna:         biomeMist = 0.0020f; targetBaseY = 14.0f; break;
            case BiomeId::Desert:
            case BiomeId::Badlands:        biomeMist = 0.0010f; targetBaseY = 10.0f; break;
            case BiomeId::Meadow:
            default:                       biomeMist = 0.0046f; targetBaseY = 18.0f; break;
        }
        if (hudWater.hasWater && hudBiome != BiomeId::Ocean) {
            biomeMist = std::max(biomeMist, 0.0092f);
            targetBaseY = std::max(targetBaseY, hudWater.waterSurfaceY + 14.0f);
        }
        // Time-of-day humidity cycle: thick morning/evening valley mist, lighter at high noon
        const f32 sunElev = skyState.sunDir.y;
        const f32 dawnDuskBoost = (1.0f - std::clamp(std::abs(sunElev) / 0.35f, 0.0f, 1.0f)) * 0.85f;
        const f32 timeMult = 0.62f + dawnDuskBoost + skyState.nightVisibility * 0.25f;
        const f32 targetDensity = biomeMist * timeMult;
        const f32 blendRate = 1.0f - std::exp(-dt * 1.4f);
        smoothedFogDensity_ += (targetDensity - smoothedFogDensity_) * blendRate;
        smoothedFogBaseY_ += (targetBaseY - smoothedFogBaseY_) * blendRate;
        skyState.valleyFogParams = glm::vec4{
            smoothedFogDensity_,
            smoothedFogBaseY_,
            0.042f, // Exponential vertical scale height (~24m valley blanket)
            (1.0f - skyState.nightVisibility) * 0.38f,
        };

        MenuUiState overlayUi{};
        overlayUi.hideHud = hideHud_;
        if (gameState_ == GameState::Paused) {
            overlayUi.mode = MenuScreenMode::Paused;
            overlayUi.mouseX = mouseFbX_;
            overlayUi.mouseY = mouseFbY_;
        } else if (gameState_ == GameState::CreativeInventory) {
            overlayUi.mode = MenuScreenMode::CreativeInventory;
            overlayUi.mouseX = mouseFbX_;
            overlayUi.mouseY = mouseFbY_;
            overlayUi.searchQuery = creativeSearch_;
            overlayUi.filteredBlocks = creativeFiltered_;
            overlayUi.cursorBlock = creativeCursorBlock_;
            overlayUi.timeSec = elapsedSec_;
        }

        const RenderStats stats = renderer_->renderFrame(
            registry_, cameraEntity_, fbW, fbH, maskOrigin, kHorizonFogEnd, elapsedSec_, skyState, perfMonitor_.stats(), hudWater, hudWind, hudThermo, hotbar_, hudBiome, targetedBlock, targetedSoil, debugLines_, thermalCubes_, campfireRenderList_, logRenderList_, overlayUi);
        perfMonitor_.update(dt, stats.gpuTimeMs);
        SDL_GL_SwapWindow(window_.get());

        titleTimerSec_ += dt;
        if (!config_.smokeTest && titleTimerSec_ >= 0.25f) {
            titleTimerSec_ = 0.0f;
            char title[224]{};
            std::snprintf(
                title,
                sizeof(title),
                "Voxel Engine | Chunks %u | LOD %u | Trees %u | Tris %u",
                stats.chunksDrawn,
                stats.lodTilesDrawn,
                stats.treesDrawn,
                stats.trianglesDrawn);
            SDL_SetWindowTitle(window_.get(), title);
        }

        if (config_.smokeTest) {
            smokeElapsed += static_cast<f64>(dt);
            ++smokeFrames;
            if ((stats.chunksDrawn >= 8U && smokeFrames >= 12U) || smokeElapsed >= 4.0) {
                const GLenum glErr = glGetError();
                if (glErr != GL_NO_ERROR) {
                    std::fprintf(stderr, "Smoke test failed: GL error 0x%X\n", glErr);
                    return 1;
                }
                std::printf(
                    "Smoke test passed (%.2fs, loaded=%zu, chunks=%u, lodTiles=%u, trees=%u, tris=%u, GL_NO_ERROR)\n",
                    smokeElapsed,
                    world_->loadedChunkCount(),
                    stats.chunksDrawn,
                    stats.lodTilesDrawn,
                    stats.treesDrawn,
                    stats.trianglesDrawn);
                return 0;
            }
        }
    }
    return 0;
}

} // namespace voxel
