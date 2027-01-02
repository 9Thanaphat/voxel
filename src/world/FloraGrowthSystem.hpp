#pragma once

#include "core/Types.hpp"
#include "world/GroundPropSystem.hpp"
#include "world/PlantRegistry.hpp"
#include "world/SeasonSystem.hpp"

#include <unordered_map>
#include <vector>

namespace voxel {

enum class FloraGrowthStage : u8 {
    Sprout = 0,
    Growing = 1,
    Leafy = 2,
    Flowering = 3,
    Ripe = 4,
    Dormant = 5,
};

[[nodiscard]] constexpr const char* floraGrowthStageName(FloraGrowthStage s) noexcept {
    switch (s) {
        case FloraGrowthStage::Sprout:    return "SPROUT";
        case FloraGrowthStage::Growing:   return "GROWING";
        case FloraGrowthStage::Leafy:     return "LEAFY";
        case FloraGrowthStage::Flowering: return "FLOWERING";
        case FloraGrowthStage::Ripe:      return "RIPE";
        case FloraGrowthStage::Dormant:   return "DORMANT";
    }
    return "RIPE";
}

/// Sparse persistent override stored ONLY for flora instances the player harvested or uprooted.
struct FloraPlantRecord {
    u64 propKey = 0ULL;
    f32 lastHarvestTotalDays = -1000.0f;
    f32 rainBonusAtHarvest = 0.0f;
    bool hasHarvested = false;
    bool uprooted = false;
};

struct FloraGrowthSample {
    FloraGrowthStage stage = FloraGrowthStage::Ripe;
    f32 stageProgress01 = 1.0f;
    f32 scaleXZ = 1.0f;
    f32 scaleY = 1.0f;
    u8 fruitMode = 0U;          // 0=FullTint(Mushroom), 1=HideFruit(u>=0.5), 2=Flowering, 3=Ripe
    bool harvestable = false;   // True only when stage == Ripe (or non-forageable mature plant)
    bool regrowingAfterHarvest = false;
    f32 daysUntilRipe = 0.0f;
};

struct FloraStageSummary {
    std::size_t sprout = 0U;
    std::size_t growing = 0U;
    std::size_t leafy = 0U;
    std::size_t flowering = 0U;
    std::size_t ripe = 0U;
    std::size_t dormant = 0U;
    std::size_t total = 0U;
};

/// Pure-CPU deterministic botanical growth, flowering, fruiting & regrowth evaluator.
/// Zero OpenGL / Vulkan / SDL headers.
class FloraGrowthSystem {
public:
    void clear() noexcept {
        records_.clear();
        rainBoostAccumDays_ = 0.0f;
        debugOffsetDays_ = 0.0f;
        forceAllRipe_ = false;
    }

    /// Accumulates rainfall growth acceleration (mushrooms regrow 2.5x faster during/after rain).
    void advanceRainBoost(f32 deltaGameDays, f32 wetness01) noexcept;

    /// Computes continuous world calendar day count (year 1, day 0 -> 0.0f).
    [[nodiscard]] f32 effectiveTotalDays(const SeasonFrameState& season) const noexcept;

    /// Advances or resets debug growth offset (used by `/flora_grow [days|ripe|reset]`).
    void addDebugDays(f32 days) noexcept {
        forceAllRipe_ = false;
        debugOffsetDays_ += days;
    }
    void setForceAllRipe(bool enable) noexcept { forceAllRipe_ = enable; }
    void resetDebugGrowth() noexcept {
        debugOffsetDays_ = 0.0f;
        forceAllRipe_ = false;
    }
    [[nodiscard]] f32 rainBoostAccumDays() const noexcept { return rainBoostAccumDays_; }

    /// Evaluates exact biological stage, live scale & UV fruitMode for any 3D flora prop in O(1).
    [[nodiscard]] FloraGrowthSample evaluate(
        const FloraSpeciesDef& def,
        u64 propKey,
        const SeasonFrameState& season,
        f32 wetness01) const noexcept;

    /// Evaluates seasonal phenology tag for Tier-1 wildflowers & grasses (for Target Inspector).
    [[nodiscard]] static const char* evaluateTier1StageLabel(
        const FloraSpeciesDef& def,
        f32 phase01,
        const SeasonFrameState& season) noexcept;

    /// Applies live growth stages & proportions to every flora prop inside a column.
    void applyToProps(
        std::vector<GroundPropData>& props,
        const SeasonFrameState& season,
        f32 wetness01) const noexcept;

    /// Records a `[F]` fruit/mushroom/crop harvest (perennials stay alive & regrow; mushrooms shrink & regrow).
    void recordHarvest(u64 propKey, const SeasonFrameState& season);

    /// Records permanent left-click clearing/uprooting of a flora prop.
    void recordUproot(u64 propKey);

    [[nodiscard]] bool isUprooted(u64 propKey) const noexcept;
    [[nodiscard]] const FloraPlantRecord* findRecord(u64 propKey) const noexcept;

    /// Serialization helpers for WorldStorage (`edits.dat`).
    [[nodiscard]] std::vector<FloraPlantRecord> exportRecords() const;
    void importRecords(const std::vector<FloraPlantRecord>& records);

private:
    std::unordered_map<u64, FloraPlantRecord> records_;
    f32 rainBoostAccumDays_ = 0.0f;
    f32 debugOffsetDays_ = 0.0f;
    bool forceAllRipe_ = false;
};

} // namespace voxel
