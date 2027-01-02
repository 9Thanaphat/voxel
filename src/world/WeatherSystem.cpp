#include "world/WeatherSystem.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace voxel {

LocalPrecipKind WeatherSystem::resolveLocalPrecip(
    BiomeId biome,
    f32 airTempC,
    f32 precipIntensity01) noexcept {
    if (precipIntensity01 < 0.08f) {
        return LocalPrecipKind::None;
    }
    if (biome == BiomeId::Desert || biome == BiomeId::RedDesert ||
        biome == BiomeId::Badlands || biome == BiomeId::SaltFlats) {
        return LocalPrecipKind::None;
    }
    if (airTempC <= 0.5f) {
        return LocalPrecipKind::Snow;
    }
    if (airTempC <= 1.8f) {
        return LocalPrecipKind::Sleet;
    }
    return LocalPrecipKind::Rain;
}

void WeatherSystem::reset(u32 seed) noexcept {
    state_ = WeatherFrameState{};
    stateTimerSec_ = 220.0f;
    thunderCooldownSec_ = 8.0f;
    rngState_ = 0x57EA78E200000000ULL ^ (static_cast<u64>(seed) * 0x9E3779B97F4A7C15ULL);
}

f32 WeatherSystem::nextRand01() noexcept {
    rngState_ += 0x9E3779B97F4A7C15ULL;
    u64 z = rngState_;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    z ^= (z >> 31U);
    return static_cast<f32>(z & 0xFFFFFFU) / static_cast<f32>(0x1000000U);
}

void WeatherSystem::pickNextNaturalState(const SeasonFrameState& season, BiomeId playerBiome) noexcept {
    const f32 r = nextRand01();

    // Regional & seasonal precipitation bias:
    // Spring/Autumn bring frequent showers; Winter brings snowy fronts; Desert stays mostly clear.
    f32 precipBias = 0.34f;
    if (season.season == SeasonId::Spring) precipBias = 0.44f;
    else if (season.season == SeasonId::Autumn) precipBias = 0.46f;
    else if (season.season == SeasonId::Winter) precipBias = 0.48f;
    else if (season.season == SeasonId::Summer) precipBias = 0.28f;

    if (playerBiome == BiomeId::TropicalRainforest || playerBiome == BiomeId::MangroveSwamp ||
        playerBiome == BiomeId::BambooForest) {
        precipBias += 0.18f;
    } else if (playerBiome == BiomeId::Swamp || playerBiome == BiomeId::RedwoodForest ||
        playerBiome == BiomeId::Taiga || playerBiome == BiomeId::HighlandMoor ||
        playerBiome == BiomeId::KarstPeaks) {
        precipBias += 0.10f;
    } else if (playerBiome == BiomeId::Desert || playerBiome == BiomeId::RedDesert ||
               playerBiome == BiomeId::Badlands || playerBiome == BiomeId::SaltFlats ||
               playerBiome == BiomeId::Savanna || playerBiome == BiomeId::MediterraneanChaparral) {
        precipBias *= 0.35f;
    }
    precipBias = std::clamp(precipBias, 0.10f, 0.65f);

    // Avoid back-to-back long storms: after HeavyPrecip/Storm bias back toward Clear/Overcast
    if (state_.targetKind == WeatherKind::HeavyPrecip || state_.targetKind == WeatherKind::Storm) {
        state_.targetKind = (r < 0.62f) ? WeatherKind::Clear : WeatherKind::Overcast;
        stateTimerSec_ = 160.0f + nextRand01() * 200.0f;
        return;
    }
    if (state_.targetKind == WeatherKind::LightPrecip) {
        if (r < 0.50f) {
            state_.targetKind = WeatherKind::Overcast;
            stateTimerSec_ = 75.0f + nextRand01() * 90.0f;
        } else if (r < 0.78f) {
            state_.targetKind = WeatherKind::Clear;
            stateTimerSec_ = 180.0f + nextRand01() * 220.0f;
        } else {
            state_.targetKind = WeatherKind::HeavyPrecip;
            stateTimerSec_ = 95.0f + nextRand01() * 110.0f;
        }
        return;
    }

    // From Clear or Overcast: decide next weather front
    if (r < (1.0f - precipBias) * 0.75f) {
        state_.targetKind = WeatherKind::Clear;
        stateTimerSec_ = 180.0f + nextRand01() * 240.0f;
    } else if (r < (1.0f - precipBias)) {
        state_.targetKind = WeatherKind::Overcast;
        stateTimerSec_ = 70.0f + nextRand01() * 90.0f;
    } else {
        const f32 sub = nextRand01();
        if (sub < 0.52f) {
            state_.targetKind = WeatherKind::LightPrecip;
            stateTimerSec_ = 100.0f + nextRand01() * 110.0f;
        } else if (sub < 0.84f) {
            state_.targetKind = WeatherKind::HeavyPrecip;
            stateTimerSec_ = 90.0f + nextRand01() * 100.0f;
        } else {
            state_.targetKind = WeatherKind::Storm;
            stateTimerSec_ = 75.0f + nextRand01() * 85.0f;
        }
    }
}

void WeatherSystem::setManualWeather(WeatherKind kind, bool immediate) noexcept {
    state_.targetKind = kind;
    state_.manualOverride = true;
    stateTimerSec_ = 9999.0f;
    if (immediate) {
        switch (kind) {
            case WeatherKind::Clear:
                state_.cloudCover01 = 0.0f;
                state_.precipIntensity01 = 0.0f;
                state_.wetness01 = 0.0f;
                state_.thunderFlash01 = 0.0f;
                break;
            case WeatherKind::Overcast:
                state_.cloudCover01 = 0.72f;
                state_.precipIntensity01 = 0.0f;
                state_.thunderFlash01 = 0.0f;
                break;
            case WeatherKind::LightPrecip:
                state_.cloudCover01 = 0.82f;
                state_.precipIntensity01 = 0.45f;
                state_.wetness01 = std::max(state_.wetness01, 0.35f);
                break;
            case WeatherKind::HeavyPrecip:
                state_.cloudCover01 = 0.94f;
                state_.precipIntensity01 = 0.80f;
                state_.wetness01 = std::max(state_.wetness01, 0.65f);
                break;
            case WeatherKind::Storm:
                state_.cloudCover01 = 1.00f;
                state_.precipIntensity01 = 1.00f;
                state_.wetness01 = std::max(state_.wetness01, 0.85f);
                break;
        }
    }
}

void WeatherSystem::clearOverride() noexcept {
    state_.manualOverride = false;
    stateTimerSec_ = 120.0f;
}

std::optional<WeatherKind> WeatherSystem::parseWeatherToken(std::string_view token) noexcept {
    std::string low;
    low.reserve(token.size());
    for (char ch : token) {
        if (ch == '_' || ch == '-' || ch == ' ') continue;
        low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    if (low == "clear" || low == "sun" || low == "sunny" || low == "dry") return WeatherKind::Clear;
    if (low == "overcast" || low == "cloudy" || low == "clouds") return WeatherKind::Overcast;
    if (low == "light" || low == "lightrain" || low == "drizzle" || low == "lightsnow") return WeatherKind::LightPrecip;
    if (low == "rain" || low == "heavy" || low == "heavyrain" || low == "snow" || low == "heavysnow") return WeatherKind::HeavyPrecip;
    if (low == "storm" || low == "thunder" || low == "blizzard") return WeatherKind::Storm;
    return std::nullopt;
}

void WeatherSystem::update(
    f32 dt,
    const SeasonFrameState& season,
    BiomeId playerBiome,
    f32 playerAirTempC) noexcept {
    if (dt <= 0.0f) {
        return;
    }
    const f32 stepDt = std::min(dt, 0.25f);

    if (!state_.manualOverride) {
        stateTimerSec_ -= stepDt;
        if (stateTimerSec_ <= 0.0f) {
            pickNextNaturalState(season, playerBiome);
        }
    }

    f32 targetCloud = 0.0f;
    f32 targetPrecip = 0.0f;
    switch (state_.targetKind) {
        case WeatherKind::Clear:
            targetCloud = 0.0f;
            targetPrecip = 0.0f;
            break;
        case WeatherKind::Overcast:
            targetCloud = 0.72f;
            targetPrecip = 0.0f;
            break;
        case WeatherKind::LightPrecip:
            targetCloud = 0.82f;
            targetPrecip = 0.45f;
            break;
        case WeatherKind::HeavyPrecip:
            targetCloud = 0.94f;
            targetPrecip = 0.80f;
            break;
        case WeatherKind::Storm:
            targetCloud = 1.00f;
            targetPrecip = 1.00f;
            break;
    }

    // Smooth atmospheric transitions (clouds roll in over ~12s; precipitation follows smoothly)
    const f32 cloudRate = 1.0f - std::exp(-stepDt * 0.22f);
    const f32 precipRate = 1.0f - std::exp(-stepDt * 0.28f);
    state_.cloudCover01 += (targetCloud - state_.cloudCover01) * cloudRate;
    state_.precipIntensity01 += (targetPrecip - state_.precipIntensity01) * precipRate;

    if (std::abs(state_.cloudCover01 - targetCloud) < 0.002f) state_.cloudCover01 = targetCloud;
    if (std::abs(state_.precipIntensity01 - targetPrecip) < 0.002f) state_.precipIntensity01 = targetPrecip;

    // Ground & soil surface wetness ramps up during liquid rain/sleet and dries slowly afterward
    const LocalPrecipKind localKind = resolveLocalPrecip(playerBiome, playerAirTempC, state_.precipIntensity01);
    if (localKind == LocalPrecipKind::Rain || localKind == LocalPrecipKind::Sleet) {
        const f32 wetMul = (localKind == LocalPrecipKind::Rain) ? 1.0f : 0.65f;
        const f32 wetRise = (0.045f + 0.095f * state_.precipIntensity01) * wetMul * stepDt;
        state_.wetness01 = std::min(1.0f, state_.wetness01 + wetRise);
    } else {
        // Warmer air dries ground faster; freezing snow freezes/dries liquid sheen gently
        const f32 dryRate = (playerAirTempC > 18.0f) ? 0.016f : 0.008f;
        state_.wetness01 = std::max(0.0f, state_.wetness01 - dryRate * stepDt);
    }

    // Occasional dramatic sky lightning pulse during active Storms (warm or freezing thunderstorms)
    state_.thunderFlash01 = std::max(0.0f, state_.thunderFlash01 - stepDt * 3.8f);
    if (state_.targetKind == WeatherKind::Storm && state_.precipIntensity01 > 0.72f) {
        thunderCooldownSec_ -= stepDt;
        if (thunderCooldownSec_ <= 0.0f) {
            state_.thunderFlash01 = 0.75f + nextRand01() * 0.25f;
            thunderCooldownSec_ = 9.0f + nextRand01() * 14.0f;
        }
    } else {
        thunderCooldownSec_ = std::min(thunderCooldownSec_, 6.0f);
    }
}

} // namespace voxel
