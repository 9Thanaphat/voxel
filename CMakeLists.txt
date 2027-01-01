cmake_minimum_required(VERSION 3.25)

project(voxel
    VERSION 0.1.0
    DESCRIPTION "C++20 3D Voxel Engine (SDL3 + OpenGL 4.6 + EnTT + GLM + FastNoiseLite)"
    LANGUAGES C CXX
)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(VOXEL_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

# ---------------------------------------------------------------------------
# Dependencies via FetchContent (pinned tags, matching voxel-game engine)
# ---------------------------------------------------------------------------
include(FetchContent)

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG        release-3.4.22
    GIT_SHALLOW    TRUE
)

FetchContent_Declare(
    EnTT
    GIT_REPOSITORY https://github.com/skypjack/entt.git
    GIT_TAG        v4.0.0
    GIT_SHALLOW    TRUE
)

set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLM_BUILD_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG        1.0.3
    GIT_SHALLOW    TRUE
)

FetchContent_Declare(
    FastNoiseLite
    GIT_REPOSITORY https://github.com/Auburn/FastNoiseLite.git
    GIT_TAG        v1.1.1
    GIT_SHALLOW    TRUE
)

FetchContent_MakeAvailable(SDL3 EnTT glm FastNoiseLite)

add_library(FastNoiseLite INTERFACE)
add_library(FastNoiseLite::FastNoiseLite ALIAS FastNoiseLite)
target_include_directories(FastNoiseLite SYSTEM INTERFACE
    "${fastnoiselite_SOURCE_DIR}/Cpp"
)

# Pre-generated GLAD2 (OpenGL 4.6 Core)
add_subdirectory(external/glad)

# ---------------------------------------------------------------------------
# Shared warning options
# ---------------------------------------------------------------------------
function(voxel_apply_compiler_options target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE
            /W4
            /permissive-
            /Zc:__cplusplus
            $<$<BOOL:${VOXEL_WARNINGS_AS_ERRORS}>:/WX>
        )
    else()
        target_compile_options(${target_name} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wshadow
            -Wconversion
            -Wsign-conversion
            -Wnon-virtual-dtor
            -Woverloaded-virtual
            $<$<BOOL:${VOXEL_WARNINGS_AS_ERRORS}>:-Werror>
        )
    endif()
endfunction()

# ---------------------------------------------------------------------------
# Pure CPU world library (zero OpenGL / SDL dependencies -> testable headless)
# ---------------------------------------------------------------------------
add_library(voxel_world STATIC
    src/core/GraphicsSettings.cpp
    src/world/Chunk.cpp
    src/world/ChunkMesher.cpp
    src/world/GrassSystem.cpp
    src/world/RavineSystem.cpp
    src/world/RiverHydrology.cpp
    src/world/ErosionGrid.cpp
    src/world/ContinentSim.cpp
    src/world/GullyDetailCache.cpp
    src/world/ContinentWorld.cpp
    src/world/TerrainGenerator.cpp
    src/world/ChunkWorld.cpp
    src/world/LodWorld.cpp
    src/world/TreeSystem.cpp
    src/world/WaterMesher.cpp
    src/world/DynamicWaterSystem.cpp
    src/world/WindSystem.cpp
    src/world/SeasonSystem.cpp
    src/world/ThermoSystem.cpp
    src/world/SoilSystem.cpp
    src/world/CropSystem.cpp
    src/world/PaintOverlaySystem.cpp
    src/world/Schematic.cpp
    src/world/ProceduralStructure.cpp
    src/world/VoronoiFracture.cpp
    src/world/OreDepositSystem.cpp
    src/world/GroundPropSystem.cpp
    src/world/WorldStorage.cpp
    src/world/CharacterProfile.cpp
    src/world/MeleeCombat.cpp
    src/world/FishSystem.cpp
    src/world/FishingSystem.cpp
    src/world/BirdSystem.cpp
    src/world/SoundSystem.cpp
)
target_include_directories(voxel_world PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(voxel_world PUBLIC
    glm::glm
    FastNoiseLite::FastNoiseLite
)
target_compile_definitions(voxel_world PUBLIC
    GLM_FORCE_RADIANS
    GLM_FORCE_DEPTH_ZERO_TO_ONE=0
    GLM_ENABLE_EXPERIMENTAL
)
voxel_apply_compiler_options(voxel_world)

# ---------------------------------------------------------------------------
# Main executable target
# ---------------------------------------------------------------------------
add_executable(voxel
    src/main.cpp
    src/core/App.cpp
    src/core/McpBridge.cpp
    src/core/PerfMonitor.cpp
    src/gfx/BbModel.cpp
    src/gfx/Shader.cpp
    src/gfx/SkySystem.cpp
    src/gfx/TextureLoader.cpp
    src/gfx/Renderer.cpp
)

target_link_libraries(voxel PRIVATE
    voxel_world
    SDL3::SDL3-static
    glad
    EnTT::EnTT
)

if(WIN32)
    target_link_libraries(voxel PRIVATE psapi dxgi ws2_32)
endif()

target_compile_definitions(voxel PRIVATE
    VOXEL_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
)

voxel_apply_compiler_options(voxel)

add_custom_command(TARGET voxel POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:voxel>/assets"
    COMMENT "Copying shader/game assets to output directory"
)

# ---------------------------------------------------------------------------
# Pure CPU Unit Tests (CTest)
# ---------------------------------------------------------------------------
enable_testing()

add_executable(voxel_tests
    tests/test_core.cpp
    src/gfx/BbModel.cpp
)

target_link_libraries(voxel_tests PRIVATE
    voxel_world
)

target_compile_definitions(voxel_tests PRIVATE
    VOXEL_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
)

voxel_apply_compiler_options(voxel_tests)

add_test(NAME voxel_core_tests COMMAND voxel_tests)
