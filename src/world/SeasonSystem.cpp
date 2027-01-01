#include "world/SeasonSystem.hpp"

#include <algorithm>
#include <cmath>

namespace voxel {

namespace {

[[nodiscard]] inline f32 smoothstepF(f32 e0, f32 e1, f32 x) noexcept {
    if (e1 <= e0) {
        return (x >= e1) ? 1.0f : 0.0f;
    }
    const f32 t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/// Shortest signed circular distance on a unit circle `[0..1)` from `center` to `t`.
[[nodiscard]] inline f32 circularDist01(f32 t, f32 center) noexcept {
    f32 d = std::fmod(t - center + 1.5f, 1.0f) - 0.5f;
    return std::abs(d);
}

} // namespace

const char* seasonName(SeasonId id) noexcept {
    switch (id) {
        case SeasonId::Spring: return "SPRING";
        case SeasonId::Summer: return "SUMMER";
        case SeasonId::Autumn: return "AUTUMN";
        case SeasonId::Winter: return "WINTER";
    }
    return "SPRING";
}

const char* subSeasonLabel(const SeasonFrameState& state) noexcept {
    const f32 p = state.seasonProgress01;
    switch (state.season) {
        case SeasonId::Spring:
            if (p < 0.33f) return "EARLY SPRING";
            if (p < 0.68f) return "MID SPRING";
            return "LATE SPRING";
        case SeasonId::Summer:
            if (p < 0.33f) return "EARLY SUMMER";
            if (p < 0.68f) return "MID SUMMER";
            return "LATE SUMMER";
        case SeasonId::Autumn:
            if (p < 0.33f) return "EARLY AUTUMN";
            if (p < 0.68f) return "MID AUTUMN";
            return "LATE AUTUMN";
        case SeasonId::Winter:
            if (p < 0.33f) return "EARLY WINTER";
            if (p < 0.68f) return "DEEP WINTER";
            return "LATE WINTER";
    }
    return "SPRING";
}

SeasonSystem::SeasonSystem(i32 daysPerSeason) noexcept
    : daysPerSeason_(std::clamp(daysPerSeason, 1, 90)),
      yearDay_(static_cast<f32>(std::clamp(daysPerSeason, 1, 90)) * 0.32f),
      yearNumber_(1),
      timeScale_(1.0f) {}

void SeasonSystem::advanceDays(f32 deltaDays) noexcept {
    if (deltaDays == 0.0f || timeScale_ <= 0.0f) {
        return;
    }
    const f32 total = static_cast<f32>(daysPerYear());
    yearDay_ += deltaDays * timeScale_;
    while (yearDay_ >= total) {
        yearDay_ -= total;
        ++yearNumber_;
    }
    while (yearDay_ < 0.0f) {
        yearDay_ += total;
        yearNumber_ = std::max(1, yearNumber_ - 1);
    }
}

void SeasonSystem::setSeason(SeasonId season, f32 progressInSeason) noexcept {
    const f32 p = std::clamp(progressInSeason, 0.0f, 0.999f);
    const f32 dps = static_cast<f32>(daysPerSeason_);
    yearDay_ = (static_cast<f32>(static_cast<u8>(season)) + p) * dps;
}

void SeasonSystem::nextSeason() noexcept {
    const SeasonFrameState cur = evaluate();
    const u8 nextIdx = static_cast<u8>((static_cast<u8>(cur.season) + 1U) % 4U);
    if (nextIdx == 0U) {
        ++yearNumber_;
    }
    setSeason(static_cast<SeasonId>(nextIdx), 0.38f);
}

void SeasonSystem::restore(f32 yearDay, i32 yearNumber) noexcept {
    const f32 total = static_cast<f32>(daysPerYear());
    f32 wrapped = std::fmod(yearDay, total);
    if (wrapped < 0.0f) {
        wrapped += total;
    }
    yearDay_ = wrapped;
    yearNumber_ = std::max(1, yearNumber);
}

void SeasonSystem::setTimeScale(f32 scale) noexcept {
    timeScale_ = std::clamp(scale, 0.0f, 200.0f);
}

SeasonFrameState SeasonSystem::evaluate() const noexcept {
    SeasonFrameState st{};
    const f32 dps = static_cast<f32>(daysPerSeason_);
    const f32 dpy = static_cast<f32>(daysPerYear());

    f32 yd = std::fmod(yearDay_, dpy);
    if (yd < 0.0f) {
        yd += dpy;
    }
    const f32 y01 = std::clamp(yd / dpy, 0.0f, 0.999999f);
    const i32 sIdx = std::clamp(static_cast<i32>(std::floor(yd / dps)), 0, 3);
    const f32 sDay = yd - static_cast<f32>(sIdx) * dps;
    const f32 s01 = std::clamp(sDay / dps, 0.0f, 0.999999f);

    st.season = static_cast<SeasonId>(static_cast<u8>(sIdx));
    st.yearNumber = yearNumber_;
    st.daysPerSeason = daysPerSeason_;
    st.dayInSeason = std::clamp(static_cast<i32>(std::floor(sDay)) + 1, 1, daysPerSeason_);
    st.yearDay = yd;
    st.yearProgress01 = y01;
    st.seasonProgress01 = s01;

    // 1. Continuous circular season weights (centered at 0.125=Spring, 0.375=Summer, 0.625=Autumn, 0.875=Winter)
    //    Guaranteed C1 smooth transitions across every boundary with exact sum == 1.0!
    auto seasonBump = [&](f32 center) noexcept -> f32 {
        const f32 d = circularDist01(y01, center);
        return 1.0f - smoothstepF(0.08f, 0.24f, d);
    };
    const f32 rawSp = seasonBump(0.125f);
    const f32 rawSu = seasonBump(0.375f);
    const f32 rawAu = seasonBump(0.625f);
    const f32 rawWi = seasonBump(0.875f);
    const f32 sumW = std::max(1e-5f, rawSp + rawSu + rawAu + rawWi);
    st.springW = rawSp / sumW;
    st.summerW = rawSu / sumW;
    st.autumnW = rawAu / sumW;
    st.winterW = rawWi / sumW;

    // 2. Sakura Bloom Curve: blooms EXCLUSIVELY during Spring!
    //    Rises rapidly in early Spring (y01: 0.01..0.06), holds lush full pastel blossom across Mid Spring,
    //    then fades cleanly into fresh green summer cherry foliage by late Spring (0.19..0.245).
    const f32 bloomIn = smoothstepF(0.005f, 0.055f, y01);
    const f32 bloomOut = 1.0f - smoothstepF(0.185f, 0.242f, y01);
    st.sakuraBloom01 = std::clamp(bloomIn * bloomOut, 0.0f, 1.0f);

    // 3. Autumn Foliage Transformation: ramps smoothly from early Autumn (0.48) to vibrant crimson/gold peak (0.60..0.74)
    const f32 autIn = smoothstepF(0.475f, 0.595f, y01);
    const f32 autOut = 1.0f - smoothstepF(0.76f, 0.84f, y01);
    st.autumnColor01 = std::clamp(autIn * autOut, 0.0f, 1.0f);

    // 4. Deciduous Leaf Drop (Late Autumn shedding -> bare Winter branches -> Spring bud-burst!)
    const f32 dropIn = smoothstepF(0.67f, 0.82f, y01);
    const f32 dropOut = 1.0f - smoothstepF(0.975f, 1.00f, y01);
    const f32 springBudClear = 1.0f - smoothstepF(0.0f, 0.045f, y01);
    st.leafDrop01 = std::clamp(std::max(dropIn * dropOut, springBudClear * 0.55f), 0.0f, 0.96f);

    // 5. Winter Frost & Snow Dusting (rises across Winter 0.74..0.85, melts in early Spring 0.97..0.04)
    const f32 frostWinter = smoothstepF(0.74f, 0.84f, y01) * (1.0f - smoothstepF(0.965f, 1.00f, y01));
    const f32 frostMelt = (1.0f - smoothstepF(0.0f, 0.04f, y01)) * 0.35f;
    st.winterFrost01 = std::clamp(std::max(frostWinter, frostMelt), 0.0f, 1.0f);

    // 6. Gameplay & Climate Coupling (Option A: ThermoSystem + CropSystem!)
    //    Spring: ~0C (1.15x crops), Summer: +6.0C (1.25x crops), Autumn: -1.5C (0.85x crops), Winter: -11.0C (0.20x crops)
    st.tempOffsetC =
        st.springW * 0.0f +
        st.summerW * 6.0f +
        st.autumnW * -1.5f +
        st.winterW * -11.0f;
    st.cropGrowthMul =
        st.springW * 1.15f +
        st.summerW * 1.25f +
        st.autumnW * 0.85f +
        st.winterW * 0.20f;
    st.sunTiltOffset =
        st.springW * 0.04f +
        st.summerW * 0.14f +
        st.autumnW * -0.04f +
        st.winterW * -0.16f;

    // 7. Ambient Seasonal Particle Spawn Rates [0..1]
    //    Sakura petals flutter heavily throughout Spring blossom (peaking slightly stronger as blossoms begin to shed!)
    const f32 lateBloomFlurry = 0.72f + 0.48f * smoothstepF(0.11f, 0.21f, y01);
    st.petalSpawnRate = std::clamp(st.sakuraBloom01 * lateBloomFlurry, 0.0f, 1.0f);
    st.autumnLeafSpawnRate = std::clamp(
        smoothstepF(0.52f, 0.62f, y01) * (1.0f - smoothstepF(0.76f, 0.83f, y01)),
        0.0f,
        1.0f);
    st.snowSpawnRate = std::clamp(smoothstepF(0.76f, 0.84f, y01) * (1.0f - smoothstepF(0.96f, 1.0f, y01)), 0.0f, 1.0f);

    return st;
}

} // namespace voxel
