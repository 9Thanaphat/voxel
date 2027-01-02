#pragma once

#include "core/Types.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec4.hpp>

#include <cstddef>

namespace voxel::vk {

/// Frame-global uniform buffer (Set 0, Binding 0, std140).
/// Uploaded ONCE per frame into a persistently mapped ring buffer, replacing 150+ per-draw
/// glProgramUniform* calls across all 40 shaders.
struct alignas(16) FrameGlobalUBO {
    glm::mat4 viewProj{1.0f};            // offset   0
    glm::mat4 lightViewProj{1.0f};       // offset  64
    glm::mat4 invRotViewProj{1.0f};      // offset 128

    glm::vec4 cameraPosTime{0.0f};       // offset 192: xyz = u_CameraPos, w = u_TimeSec
    glm::vec4 sunDirNightVis{0.0f};      // offset 208: xyz = u_SunDir, w = u_NightVis
    glm::vec4 sunColorFogStart{0.0f};    // offset 224: xyz = u_SunColor, w = u_FogStart
    glm::vec4 ambientGroundFogEnd{0.0f}; // offset 240: xyz = u_AmbientGround, w = u_FogEnd
    glm::vec4 ambientSkyGrassStart{0.0f};// offset 256: xyz = u_AmbientSky, w = u_GrassFadeStart
    glm::vec4 sunDiskColorStrength{0.0f};// offset 272: xyz = u_SunDiskColor, w = u_SunDiskStrength
    glm::vec4 skyExtra{0.0f};            // offset 288: x = sunDiskSharpness, y = grassFadeEnd, zw = cloudDriftXZ
    glm::vec4 viewportLilyFade{0.0f};    // offset 304: xy = u_Viewport, z = lilyFadeStart, w = lilyFadeEnd

    glm::vec4 skyStops[4]{};             // offset 320: xyz = u_SkyStops[0..3]
    glm::vec4 skyStopPos{0.0f};          // offset 384: u_SkyStopPos
    glm::vec4 valleyFogParams{0.0f};     // offset 400: u_ValleyFogParams
    glm::vec4 underwaterParams{0.0f};    // offset 416: u_UnderwaterParams
    glm::vec4 windDirSpeed{0.0f};        // offset 432: xyz = u_WindDirAndSpeed, w = 0
    glm::vec4 playerBendPos{0.0f};       // offset 448: u_PlayerBendPos
    glm::vec4 seasonParams{0.0f};        // offset 464: u_SeasonParams
    glm::vec4 seasonWeights{0.0f};       // offset 480: u_SeasonWeights
    glm::vec4 playerWaterRing{0.0f};     // offset 496: u_PlayerWaterRing
    glm::vec4 weatherParams{0.0f};       // offset 512: x=cloudCover, y=precipIntensity, z=wetness, w=thunderFlash

    glm::ivec4 intParams{0};             // offset 528: xy = u_LoadedOrigin, z = u_PointLightCount, w = u_WaterRippleCount

    glm::vec4 pointLightPosRadius[8]{};  // offset 544: u_PointLightPosRadius[8]
    glm::vec4 pointLightColor[8]{};      // offset 672: u_PointLightColor[8]
    glm::vec4 waterRipples[12]{};        // offset 800: u_WaterRipples[12]
};

static_assert(sizeof(FrameGlobalUBO) == 992U, "FrameGlobalUBO std140 size mismatch");
static_assert(offsetof(FrameGlobalUBO, cameraPosTime) == 192U);
static_assert(offsetof(FrameGlobalUBO, skyStops) == 320U);
static_assert(offsetof(FrameGlobalUBO, weatherParams) == 512U);
static_assert(offsetof(FrameGlobalUBO, intParams) == 528U);
static_assert(offsetof(FrameGlobalUBO, pointLightPosRadius) == 544U);
static_assert(offsetof(FrameGlobalUBO, waterRipples) == 800U);

/// Per-draw-call push constants (112 bytes <= 128 bytes Vulkan guaranteed minimum).
struct alignas(16) DrawPushConstants {
    glm::mat4 model{1.0f};               // offset  0: u_Model
    glm::vec4 param0{0.0f};              // offset 64: prop(lit,char,ghost,0) | tree/shadow(isFoliage) | outline(boxMin.xyz)
    glm::vec4 param1{1.0f};              // offset 80: prop(tintColor.rgb,1)  | outline(boxMax.xyz)
    glm::vec4 param2{1.0f};              // offset 96: outline(color.rgba)
};

static_assert(sizeof(DrawPushConstants) == 112U, "DrawPushConstants size mismatch");
static_assert(sizeof(DrawPushConstants) <= 128U, "DrawPushConstants exceeds 128B spec minimum");

/// Vulkan right-handed perspective projection mapping depth to NDC [0..1].
[[nodiscard]] inline glm::mat4 perspectiveVk(f32 fovyRad, f32 aspect, f32 zNear, f32 zFar) noexcept {
    return glm::perspectiveRH_ZO(fovyRad, aspect, zNear, zFar);
}

/// Vulkan right-handed orthographic projection mapping depth to NDC [0..1].
[[nodiscard]] inline glm::mat4 orthoVk(
    f32 left, f32 right, f32 bottom, f32 top, f32 zNear, f32 zFar) noexcept {
    return glm::orthoRH_ZO(left, right, bottom, top, zNear, zFar);
}

} // namespace voxel::vk
