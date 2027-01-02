#pragma once

#include "core/Types.hpp"
#include "world/SeasonSystem.hpp"

#include <glm/vec4.hpp>

#include <optional>
#include <string_view>

namespace voxel {

enum class WeatherKind : u8 {
    Clear = 0,
    Overcast = 1,
    LightPrecip = 2,
    HeavyPrecip = 3,
    Storm = 4,
};

enum class LocalPrecipKind : u8 {
    None = 0,
    Rain = 1,
    Sleet = 2,
    Snow = 3,
};

struct WeatherFrameState {
    WeatherKind targetKind = WeatherKind::Clear;
    f32 cloudCover01 = 0.0f;      // 0 = clear blue sky, 1 = dense storm blanket
    f32 precipIntensity01 = 0.0f; // 0 = dry, 0.45 = light, 0.80 = heavy, 1.0 = storm/blizzard
    f32 wetness01 = 0.0f;         // Slowly ramps up in rain & dries gradually after rain stops
    f32 thunderFlash01 = 0.0f;    // Brief sky lightning pulse during Storm
    bool manualOverride = false;

    /// Packed shader uniform: (cloudCover01, precipIntensity01, wetness01, thunderFlash01)
    [[nodiscard]] glm::vec4 shaderParams() const noexcept {
        return glm::vec4{cloudCover01, precipIntensity01, wetness01, thunderFlash01};
    }
};

[[nodiscard]] constexpr const char* weatherKindName(WeatherKind kind) noexcept {
    switch (kind) {
        case WeatherKind::Clear:       return "CLEAR";
        case WeatherKind::Overcast:    return "OVERCAST";
        case WeatherKind::LightPrecip: return "LIGHT PRECIP";
        case WeatherKind::HeavyPrecip: return "HEAVY PRECIP";
        case WeatherKind::Storm:       return "STORM";
    }
    return "CLEAR";
}

[[nodiscard]] constexpr const char* localPrecipHudLabel(
    LocalPrecipKind localKind,
    const WeatherFrameState& w) noexcept {
    switch (localKind) {
        case LocalPrecipKind::Rain:
            return (w.precipIntensity01 >= 0.85f) ? "STORM"
                 : ((w.precipIntensity01 >= 0.58f) ? "HEAVY RAIN" : "RAIN");
        case LocalPrecipKind::Sleet:
            return "SLEET";
        case LocalPrecipKind::Snow:
            return (w.precipIntensity01 >= 0.85f) ? "BLIZZARD"
                 : ((w.precipIntensity01 >= 0.58f) ? "HEAVY SNOW" : "SNOW");
        case LocalPrecipKind::None:
            return (w.cloudCover01 >= 0.55f) ? "OVERCAST" : "CLEAR";
    }
    return "CLEAR";
}

/// Pure-CPU Dynamic Weather & Temperature-Gated Precipitation Controller (zero OpenGL / Vulkan / SDL headers).
class WeatherSystem {
public:
    WeatherSystem() noexcept = default;

    /// Resolves whether precipitation at a specific world spot falls as Rain, Sleet, Snow, or None
    /// based on live air temperature (ThermoSystem) and biome aridity.
    [[nodiscard]] static LocalPrecipKind resolveLocalPrecip(
        BiomeId biome,
        f32 airTempC,
        f32 precipIntensity01) noexcept;

    /// Advances natural weather transitions, cloud cover, ground wetness, and storm thunder flashes.
    void update(
        f32 dt,
        const SeasonFrameState& season,
        BiomeId playerBiome,
        f32 playerAirTempC) noexcept;

    /// Forces a specific weather state (or clears manual override via `clearOverride()`).
    void setManualWeather(WeatherKind kind, bool immediate = false) noexcept;
    void clearOverride() noexcept;

    /// Parses a console token ("clear", "overcast", "rain", "heavy", "storm", "snow", "blizzard", "auto").
    [[nodiscard]] static std::optional<WeatherKind> parseWeatherToken(std::string_view token) noexcept;

    [[nodiscard]] const WeatherFrameState& state() const noexcept { return state_; }
    [[nodiscard]] f32 timeUntilNextChangeSec() const noexcept { return stateTimerSec_; }

    void reset(u32 seed = 1337U) noexcept;

private:
    [[nodiscard]] f32 nextRand01() noexcept;
    void pickNextNaturalState(const SeasonFrameState& season, BiomeId playerBiome) noexcept;

    WeatherFrameState state_{};
    f32 stateTimerSec_ = 220.0f; // Start worlds in crisp clear weather for ~3.5 min before first shift
    f32 thunderCooldownSec_ = 8.0f;
    u64 rngState_ = 0x57EA78E21337ULL;
};

} // namespace voxel
