#include "gfx/SkySystem.hpp"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>

namespace voxel {

namespace {

constexpr f32 kPi = 3.14159265358979323846f;
constexpr f32 kTwoPi = 6.28318530717958647692f;

[[nodiscard]] inline glm::vec3 srgbU8(u8 r, u8 g, u8 b) noexcept {
    return glm::vec3{
        static_cast<f32>(r) / 255.0f,
        static_cast<f32>(g) / 255.0f,
        static_cast<f32>(b) / 255.0f,
    };
}

[[nodiscard]] inline f32 smoothstepF(f32 e0, f32 e1, f32 x) noexcept {
    if (e1 <= e0) {
        return (x >= e1) ? 1.0f : 0.0f;
    }
    const f32 t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

[[nodiscard]] inline glm::vec4 mod289(const glm::vec4& x) noexcept {
    return x - glm::floor(x * (1.0f / 289.0f)) * 289.0f;
}

[[nodiscard]] inline glm::vec4 perm4(const glm::vec4& x) noexcept {
    return mod289(((x * 34.0f) + 1.0f) * x);
}

[[nodiscard]] f32 evalNoise3(const glm::vec3& p) noexcept {
    const glm::vec3 a = glm::floor(p);
    glm::vec3 d = p - a;
    d = d * d * (3.0f - 2.0f * d);

    const glm::vec4 b{a.x, a.x, a.x + 1.0f, a.x + 1.0f};
    const glm::vec4 c{a.y, a.y + 1.0f, a.y, a.y + 1.0f};

    const glm::vec4 k1 = perm4(glm::vec4{b.x, b.y, b.x, b.y});
    const glm::vec4 k2 = perm4(glm::vec4{k1.x, k1.y, k1.x, k1.y} + glm::vec4{c.x, c.x, c.w, c.w});

    const glm::vec4 c2 = k2 + glm::vec4{a.z, a.z, a.z + 1.0f, a.z + 1.0f};
    const glm::vec4 k3 = perm4(c2);
    const glm::vec4 k4 = perm4(c2 + glm::vec4{1.0f});

    const glm::vec4 o1 = glm::fract(k3 * (1.0f / 41.0f));
    const glm::vec4 o2 = glm::fract(k4 * (1.0f / 41.0f));

    const glm::vec4 o3 = o2 * d.z + o1 * (1.0f - d.z);
    const glm::vec4 o4 = glm::vec4{o3.y, o3.w, o3.x, o3.z} * d.x +
                         glm::vec4{o3.x, o3.z, o3.y, o3.w} * (1.0f - d.x);

    return o4.y * d.y + o4.x * (1.0f - d.y);
}

[[nodiscard]] inline glm::vec3 hash33(const glm::vec3& p) noexcept {
    glm::vec3 p3 = glm::fract(p * glm::vec3{0.1031f, 0.1030f, 0.0973f});
    p3 += glm::dot(p3, glm::vec3{p3.y, p3.x, p3.z} + 33.33f);
    return glm::fract((glm::vec3{p3.x, p3.x, p3.y} + glm::vec3{p3.y, p3.x, p3.x}) *
                      glm::vec3{p3.z, p3.y, p3.x});
}

[[nodiscard]] f32 evalTileableVoronoi3(const glm::vec3& p, i32 period) noexcept {
    const glm::vec3 n = glm::floor(p);
    const glm::vec3 f = p - n;
    const f32 periodF = static_cast<f32>(period);
    f32 minDist = 1.0f;

    for (i32 k = -1; k <= 1; ++k) {
        for (i32 j = -1; j <= 1; ++j) {
            for (i32 i = -1; i <= 1; ++i) {
                const glm::vec3 g{static_cast<f32>(i), static_cast<f32>(j), static_cast<f32>(k)};
                glm::vec3 cell = n + g;
                cell.x = std::fmod(std::fmod(cell.x, periodF) + periodF, periodF);
                cell.y = std::fmod(std::fmod(cell.y, periodF) + periodF, periodF);
                cell.z = std::fmod(std::fmod(cell.z, periodF) + periodF, periodF);
                const glm::vec3 o = hash33(cell);
                const glm::vec3 r = g + o - f;
                const f32 d = glm::length(r);
                if (d < minDist) {
                    minDist = d;
                }
            }
        }
    }
    return minDist;
}

} // namespace

f32 SkyTimeSettings::dayPercent(f32 t) const noexcept {
    return std::min(t / std::max(dayTimeSec, 0.001f), 1.0f);
}

f32 SkyTimeSettings::nightPercent(f32 t) const noexcept {
    return std::max((t - dayTimeSec) / std::max(nightTimeSec, 0.001f), 0.0f);
}

f32 SkyTimeSettings::timePercent(f32 t) const noexcept {
    return (dayPercent(t) + nightPercent(t)) * 0.5f;
}

f32 SkyTimeSettings::nightTimeDistance(f32 t) const noexcept {
    return 1.0f - std::abs(nightPercent(t) - 0.5f) * 2.0f;
}

f32 SkyTimeSettings::time2Pi(f32 t) const noexcept {
    return dayPercent(t) * kPi + nightPercent(t) * kPi;
}

glm::vec3 SkyCycle::ColorRamp::sample(f32 t) const noexcept {
    const f32 tc = std::clamp(t, 0.0f, 1.0f);
    if (tc <= stops.front().pos) {
        return stops.front().color;
    }
    if (tc >= stops.back().pos) {
        return stops.back().color;
    }
    for (std::size_t i = 1; i < stops.size(); ++i) {
        if (tc <= stops[i].pos) {
            const f32 span = std::max(stops[i].pos - stops[i - 1].pos, 1e-5f);
            const f32 f = std::clamp((tc - stops[i - 1].pos) / span, 0.0f, 1.0f);
            return glm::mix(stops[i - 1].color, stops[i].color, f);
        }
    }
    return stops.back().color;
}

SkyCycle::SkyCycle() {
    rebuildRamps();
}

void SkyCycle::rebuildRamps() noexcept {
    const f32 sunriseEnd = (settings_.sunriseTimeSec / settings_.dayTimeSec) * 0.5f;
    const f32 sunsetStart = 0.5f - (settings_.sunsetTimeSec / settings_.dayTimeSec) * 0.5f;
    const f32 sunsetEnd = 0.5f + (settings_.sunsetTimeSec / settings_.nightTimeSec) * 0.5f;
    const f32 sunriseStart = 1.0f - (settings_.sunriseTimeSec / settings_.nightTimeSec) * 0.5f;

    auto makeRamp = [&](glm::vec3 sunrise,
                        glm::vec3 dayLow,
                        glm::vec3 dayHigh,
                        glm::vec3 sunset,
                        glm::vec3 nightLow,
                        glm::vec3 nightHigh) noexcept -> ColorRamp {
        ColorRamp r{};
        r.stops = {{
            {0.0f, sunrise},
            {sunriseEnd, dayLow},
            {(sunriseEnd + sunsetStart) * 0.5f, dayHigh},
            {sunsetStart, dayLow},
            {0.5f, sunset},
            {sunsetEnd, nightLow},
            {(sunsetEnd + sunriseStart) * 0.5f, nightHigh},
            {sunriseStart, nightLow},
            {1.0f, sunrise},
        }};
        return r;
    };

    // Exact 4-stop color palette ported from bevy_sky_gradient/assets/sky_presets/default.ron
    // (slightly softened daytime saturation so it pairs harmoniously with our naturalistic voxel biomes)
    stopRamps_[0] = makeRamp(
        srgbU8(245, 96, 76),   // sunrise
        srgbU8(168, 186, 224), // day_low
        srgbU8(116, 152, 212), // day_high
        srgbU8(245, 96, 76),   // sunset
        srgbU8(4, 10, 44),     // night_low
        srgbU8(2, 6, 38)       // night_high
    );
    stopRamps_[1] = makeRamp(
        srgbU8(243, 114, 68),  // sunrise
        srgbU8(194, 216, 232), // day_low
        srgbU8(152, 194, 224), // day_high
        srgbU8(243, 114, 68),  // sunset
        srgbU8(32, 14, 72),    // night_low
        srgbU8(6, 28, 82)      // night_high
    );
    stopRamps_[2] = makeRamp(
        srgbU8(255, 220, 106), // sunrise
        srgbU8(162, 196, 236), // day_low
        srgbU8(86, 158, 222),  // day_high
        srgbU8(255, 220, 106), // sunset
        srgbU8(4, 34, 88),     // night_low
        srgbU8(4, 14, 92)      // night_high
    );
    stopRamps_[3] = makeRamp(
        srgbU8(78, 156, 232),  // sunrise
        srgbU8(146, 184, 230), // day_low
        srgbU8(64, 134, 208),  // day_high
        srgbU8(78, 156, 232),  // sunset
        srgbU8(44, 8, 68),     // night_low
        srgbU8(6, 8, 42)       // night_high
    );
}

f32 SkyCycle::advance(f32 dt) noexcept {
    if (!autoTick_ || dt <= 0.0f) {
        return 0.0f;
    }
    return skipSeconds(dt);
}

f32 SkyCycle::skipSeconds(f32 deltaSec) noexcept {
    const f32 total = settings_.totalTime();
    timeSec_ = std::fmod(timeSec_ + deltaSec, total);
    if (timeSec_ < 0.0f) {
        timeSec_ += total;
    }
    return (total > 1e-4f) ? (deltaSec / total) : 0.0f;
}

void SkyCycle::toggleDayNight() noexcept {
    const f32 p = settings_.timePercent(timeSec_);
    if (p < 0.5f) {
        // Jump straight to clear midnight (peak stars + aurora!)
        timeSec_ = settings_.dayTimeSec + settings_.nightTimeSec * 0.5f;
    } else {
        // Jump straight to crisp mid-morning/noon daylight
        timeSec_ = settings_.dayTimeSec * 0.35f;
    }
}

SkyFrameState SkyCycle::evaluate(
    const SeasonFrameState& season,
    const glm::vec4& weatherParams) const noexcept {
    SkyFrameState s{};
    s.season = season;
    s.weatherParams = weatherParams;
    const f32 pct = settings_.timePercent(timeSec_);
    s.timeOfDay01 = pct;

    for (std::size_t i = 0; i < 4; ++i) {
        s.colorStops[i] = stopRamps_[i].sample(pct);
    }
    s.stopPositions = glm::vec4{0.38f, 0.47f, 0.61f, 1.0f};

    // Orbit sun across sky with seasonal solar tilt (higher warm summer arc, lower crisp winter sun!)
    const f32 angle = settings_.time2Pi(timeSec_); // 0=sunrise, pi/2=noon, pi=sunset, 3pi/2=midnight
    const glm::vec3 rawSun{
        std::cos(angle) * 0.92f,
        std::sin(angle) + season.sunTiltOffset * 0.16f,
        0.38f - season.sunTiltOffset * 0.45f,
    };
    s.sunDir = glm::normalize(rawSun);

    const f32 nightDist = settings_.nightTimeDistance(timeSec_);
    s.nightVisibility = smoothstepF(0.0f, 0.42f, nightDist);

    const f32 sunElev = s.sunDir.y;
    const f32 dayFactor = smoothstepF(-0.08f, 0.22f, sunElev);
    const f32 goldenFactor = (1.0f - smoothstepF(0.05f, 0.34f, std::abs(sunElev))) *
                             smoothstepF(-0.18f, 0.04f, sunElev);

    // Sun disk tint warms to amber/crimson near horizon
    s.sunDiskColor = glm::mix(glm::vec3{1.0f, 0.96f, 0.72f}, glm::vec3{1.0f, 0.52f, 0.22f}, goldenFactor);
    s.sunDiskStrength = 1.5f;
    s.sunDiskSharpness = 364.0f;

    // Shadow casting light direction: Sun during day, high Moon during night (keeps shadow map stable!)
    if (sunElev >= 0.08f) {
        s.shadowLightDir = s.sunDir;
    } else if (sunElev <= -0.08f) {
        s.shadowLightDir = glm::normalize(glm::vec3{-rawSun.x, std::max(0.28f, -rawSun.y), -0.32f});
    } else {
        // Gentle horizon blend to avoid sudden shadow flip
        s.shadowLightDir = glm::normalize(glm::vec3{rawSun.x, 0.16f, rawSun.z});
    }

    // Dynamic world lighting synced to time of day
    const glm::vec3 noonDirect{1.18f, 1.06f, 0.88f};
    const glm::vec3 goldenDirect{1.32f, 0.68f, 0.36f};
    const glm::vec3 moonDirect{0.20f, 0.28f, 0.46f};
    const glm::vec3 dayDirect = glm::mix(noonDirect, goldenDirect, goldenFactor);
    s.directLightColor = glm::mix(moonDirect, dayDirect, dayFactor);

    const glm::vec3 dayAmbGround{0.20f, 0.21f, 0.22f};
    const glm::vec3 dayAmbSky{0.38f, 0.48f, 0.62f};
    const glm::vec3 nightAmbGround{0.05f, 0.07f, 0.12f};
    const glm::vec3 nightAmbSky{0.10f, 0.16f, 0.30f};
    const glm::vec3 goldenAmbSky{0.48f, 0.34f, 0.36f};
    s.ambientGround = glm::mix(nightAmbGround, dayAmbGround, dayFactor);
    s.ambientSky = glm::mix(nightAmbSky, glm::mix(dayAmbSky, goldenAmbSky, goldenFactor * 0.65f), dayFactor);

    // Weather atmospheric coupling: overcast cloud blanket dims sun, shifts sky to slate-silver, thunder flashes!
    const f32 cloudCover = std::clamp(weatherParams.x, 0.0f, 1.0f);
    const f32 precip = std::clamp(weatherParams.y, 0.0f, 1.0f);
    const f32 thunder = std::clamp(weatherParams.w, 0.0f, 1.0f);
    if (cloudCover > 0.005f || thunder > 0.005f) {
        const glm::vec3 stormSkyDay = glm::mix(glm::vec3{0.46f, 0.51f, 0.57f}, glm::vec3{0.26f, 0.30f, 0.36f}, precip);
        const glm::vec3 stormSkyNight = glm::vec3{0.05f, 0.06f, 0.10f};
        const glm::vec3 stormSky = glm::mix(stormSkyNight, stormSkyDay, dayFactor);
        for (std::size_t i = 0; i < 4U; ++i) {
            s.colorStops[i] = glm::mix(s.colorStops[i], stormSky * (0.88f + 0.05f * static_cast<f32>(i)), cloudCover * 0.78f);
            s.colorStops[i] += glm::vec3{0.42f, 0.46f, 0.56f} * thunder;
        }
        s.sunDiskStrength *= (1.0f - cloudCover * 0.88f);
        s.directLightColor *= (1.0f - cloudCover * 0.62f - precip * 0.14f);
        s.directLightColor += glm::vec3{0.48f, 0.52f, 0.64f} * thunder;
        s.ambientSky = glm::mix(s.ambientSky, stormSky * 0.92f, cloudCover * 0.68f) + glm::vec3{0.18f, 0.20f, 0.26f} * thunder;
        s.ambientGround = glm::mix(s.ambientGround, stormSky * 0.44f, cloudCover * 0.52f);
    }

    // Horizon fog color (viewDir.y = 0 -> t = 0.50 -> interpolated between stop 1 (0.47) and stop 2 (0.61))
    const f32 hT = (0.50f - s.stopPositions.y) / (s.stopPositions.z - s.stopPositions.y);
    s.horizonColor = glm::mix(s.colorStops[1], s.colorStops[2], std::clamp(hT, 0.0f, 1.0f));
    return s;
}

std::vector<u8> generateSkyNoise3D(i32 size) {
    const std::size_t s = static_cast<std::size_t>(std::max(size, 4));
    std::vector<u8> voxels(s * s * s, 0U);
    const f32 invS = 1.0f / static_cast<f32>(s);
    constexpr f32 kUnits = 10.0f;

    for (std::size_t z = 0; z < s; ++z) {
        const f32 fz = static_cast<f32>(z) * invS * kTwoPi;
        const f32 sz = std::sin(fz);
        const f32 cz = std::cos(fz);
        for (std::size_t y = 0; y < s; ++y) {
            const f32 fy = static_cast<f32>(y) * invS * kTwoPi;
            const f32 sy = std::sin(fy);
            const f32 cy = std::cos(fy);
            for (std::size_t x = 0; x < s; ++x) {
                const f32 fx = static_cast<f32>(x) * invS * kTwoPi;
                const glm::vec3 p =
                    glm::vec3{std::sin(fx), sy, sz} * kUnits +
                    glm::vec3{std::cos(fx), cy, cz} * kUnits;
                const f32 n = std::clamp(evalNoise3(p), 0.0f, 1.0f);
                voxels[z * s * s + y * s + x] = static_cast<u8>(n * 255.0f);
            }
        }
    }
    return voxels;
}

std::vector<u8> generateSkyVoronoi3D(i32 size) {
    const std::size_t s = static_cast<std::size_t>(std::max(size, 4));
    std::vector<u8> voxels(s * s * s, 0U);
    constexpr i32 kScale = 7;
    const f32 mult = static_cast<f32>(kScale) / static_cast<f32>(s);

    for (std::size_t z = 0; z < s; ++z) {
        for (std::size_t y = 0; y < s; ++y) {
            for (std::size_t x = 0; x < s; ++x) {
                const glm::vec3 p{
                    static_cast<f32>(x) * mult,
                    static_cast<f32>(y) * mult,
                    static_cast<f32>(z) * mult,
                };
                const f32 v = std::clamp(evalTileableVoronoi3(p, kScale), 0.0f, 1.0f);
                voxels[z * s * s + y * s + x] = static_cast<u8>(v * 255.0f);
            }
        }
    }
    return voxels;
}

} // namespace voxel
