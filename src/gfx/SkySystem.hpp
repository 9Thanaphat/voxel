#pragma once

#include "core/Types.hpp"
#include "world/SeasonSystem.hpp"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <vector>

namespace voxel {

struct SkyTimeSettings {
    f32 dayTimeSec = 600.0f;    // 10 min day + 10 min night = 20 min full cycle (constant clock speed 24/7)
    f32 nightTimeSec = 600.0f;
    f32 sunriseTimeSec = 45.0f;
    f32 sunsetTimeSec = 45.0f;

    [[nodiscard]] f32 totalTime() const noexcept { return dayTimeSec + nightTimeSec; }
    [[nodiscard]] f32 dayPercent(f32 t) const noexcept;
    [[nodiscard]] f32 nightPercent(f32 t) const noexcept;
    [[nodiscard]] f32 timePercent(f32 t) const noexcept;
    [[nodiscard]] f32 nightTimeDistance(f32 t) const noexcept;
    [[nodiscard]] f32 time2Pi(f32 t) const noexcept;
};

struct SkyFrameState {
    std::array<glm::vec3, 4> colorStops{};
    glm::vec4 stopPositions{0.38f, 0.47f, 0.61f, 1.0f};

    glm::vec3 sunDir{0.42f, 0.78f, 0.46f};
    glm::vec3 shadowLightDir{0.42f, 0.78f, 0.46f}; // Sun by day, soft Moon by night
    glm::vec3 sunDiskColor{1.0f, 0.96f, 0.76f};
    f32 sunDiskStrength = 1.5f;
    f32 sunDiskSharpness = 364.0f;

    glm::vec3 directLightColor{1.18f, 1.06f, 0.88f};
    glm::vec3 ambientGround{0.20f, 0.21f, 0.22f};
    glm::vec3 ambientSky{0.38f, 0.48f, 0.62f};
    glm::vec3 horizonColor{0.58f, 0.70f, 0.84f};

    f32 nightVisibility = 0.0f; // [0..1] stars + aurora fade
    f32 timeOfDay01 = 0.25f;    // [0..1] 0=sunrise(06:00), 0.25=noon(12:00), 0.5=sunset(18:00), 0.75=midnight(00:00)

    // Dynamic valley & moisture mist: x=density, y=baseY, z=heightFalloff, w=sunInScatter
    glm::vec4 valleyFogParams{0.0055f, 16.0f, 0.042f, 0.35f};

    // Incrementally integrated cloud drift offset in world XZ meters (never accelerates over long uptime!)
    glm::vec2 cloudDriftXZ{0.0f, 0.0f};

    // Underwater camera vision: x = submersion depth (m, 0 = above water), yzw = biome water tint RGB
    glm::vec4 underwaterParams{0.0f, 0.08f, 0.20f, 0.24f};

    // Active seasonal simulation state (drives GPU foliage/grass/terrain/shadow shaders + HUD)
    SeasonFrameState season{};

    // Dynamic weather state: x=cloudCover01, y=precipIntensity01, z=wetness01, w=thunderFlash01
    glm::vec4 weatherParams{0.0f, 0.0f, 0.0f, 0.0f};
};

class SkyCycle {
public:
    SkyCycle();

    /// Advances sky clock and returns elapsed fraction of a full in-game day (`deltaDays`).
    f32 advance(f32 dt) noexcept;
    f32 skipSeconds(f32 deltaSec) noexcept;
    void toggleDayNight() noexcept;
    void togglePause() noexcept { autoTick_ = !autoTick_; }
    void setPaused(bool paused) noexcept { autoTick_ = !paused; }
    void setTimeOfDay01(f32 t01) noexcept {
        f32 wrapped = std::fmod(t01, 1.0f);
        if (wrapped < 0.0f) {
            wrapped += 1.0f;
        }
        timeSec_ = wrapped * settings_.totalTime();
    }

    [[nodiscard]] bool isPaused() const noexcept { return !autoTick_; }
    [[nodiscard]] f32 timeSec() const noexcept { return timeSec_; }
    [[nodiscard]] const SkyTimeSettings& settings() const noexcept { return settings_; }
    [[nodiscard]] SkyFrameState evaluate(
        const SeasonFrameState& season = {},
        const glm::vec4& weatherParams = glm::vec4{0.0f}) const noexcept;

private:
    struct ColorStop {
        f32 pos = 0.0f;
        glm::vec3 color{0.0f};
    };

    struct ColorRamp {
        std::array<ColorStop, 9> stops{};
        [[nodiscard]] glm::vec3 sample(f32 t) const noexcept;
    };

    void rebuildRamps() noexcept;

    SkyTimeSettings settings_{};
    f32 timeSec_ = 175.0f; // Start in crisp morning sunlight (~09:30)
    bool autoTick_ = true;
    std::array<ColorRamp, 4> stopRamps_{};
};

/// Generates a tileable 3D smooth value noise volume (R8, size^3 bytes) for stars mask & aurora flow.
[[nodiscard]] std::vector<u8> generateSkyNoise3D(i32 size);

/// Generates a tileable 3D Voronoi distance volume (R8, size^3 bytes) for crisp star fields.
[[nodiscard]] std::vector<u8> generateSkyVoronoi3D(i32 size);

} // namespace voxel
