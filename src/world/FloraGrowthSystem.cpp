#include "world/FloraGrowthSystem.hpp"

#include <algorithm>
#include <cmath>

namespace voxel {

namespace {

[[nodiscard]] constexpr u64 mixFloraHash(u64 x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31U);
}

[[nodiscard]] f32 keyToUnit01(u64 key) noexcept {
    return static_cast<f32>(mixFloraHash(key) & 0x00FFFFFFULL) / 16777216.0f;
}

[[nodiscard]] f32 wrap01(f32 x) noexcept {
    const f32 f = x - std::floor(x);
    return (f < 0.0f) ? (f + 1.0f) : f;
}

} // namespace

void FloraGrowthSystem::advanceRainBoost(f32 deltaGameDays, f32 wetness01) noexcept {
    if (deltaGameDays <= 0.0f || wetness01 <= 0.05f) {
        return;
    }
    // Rain adds up to +1.5 extra mushroom growth-days per real game day (total 2.5x speed during rain!)
    rainBoostAccumDays_ += deltaGameDays * std::clamp(wetness01, 0.0f, 1.0f) * 1.50f;
}

f32 FloraGrowthSystem::effectiveTotalDays(const SeasonFrameState& season) const noexcept {
    const f32 yearLen = static_cast<f32>(std::max(1, season.daysPerSeason * 4));
    const f32 baseDays = static_cast<f32>(std::max(0, season.yearNumber - 1)) * yearLen + season.yearDay;
    return baseDays + debugOffsetDays_;
}

FloraGrowthSample FloraGrowthSystem::evaluate(
    const FloraSpeciesDef& def,
    u64 propKey,
    const SeasonFrameState& season,
    f32 wetness01) const noexcept {
    FloraGrowthSample out{};
    const FloraGrowthTraits traits = floraGrowthTraits(def);
    const u8 hideMode = traits.usesUvFruitSplit ? 1U : 0U;
    const u8 flowerMode = traits.usesUvFruitSplit ? 2U : 0U;
    const u8 ripeMode = traits.usesUvFruitSplit ? 3U : 0U;
    const bool isMushroom = (def.category == FloraCategory::Mushroom);

    const FloraPlantRecord* rec = findRecord(propKey);
    if (rec != nullptr && rec->uprooted) {
        out.stage = FloraGrowthStage::Dormant;
        out.scaleXZ = 0.0f;
        out.scaleY = 0.0f;
        out.fruitMode = hideMode;
        out.harvestable = false;
        return out;
    }

    // Debug showcase mode (`/flora_grow ripe`) ripens all non-uprooted plants immediately!
    if (forceAllRipe_) {
        out.stage = FloraGrowthStage::Ripe;
        out.stageProgress01 = 1.0f;
        out.scaleXZ = 1.03f;
        out.scaleY = 1.04f;
        out.fruitMode = ripeMode;
        out.harvestable = true;
        return out;
    }

    // 1) Winter Dormancy (Choice 2A): deciduous temperate/boreal flora rest in Winter frost;
    //    Desert cacti, agaves, tropical flora & arctic evergreens stay resilient year-round!
    if (!traits.evergreenHardy && season.winterFrost01 > 0.38f) {
        out.stage = FloraGrowthStage::Dormant;
        out.stageProgress01 = season.winterFrost01;
        out.fruitMode = hideMode;
        out.harvestable = false;
        if (isMushroom) {
            // Woodland mushrooms retreat to underground mycelium during hard winter freeze
            out.scaleXZ = 0.0f;
            out.scaleY = 0.0f;
        } else if (def.category == FloraCategory::WildCrop) {
            out.scaleXZ = 0.56f;
            out.scaleY = 0.42f;
        } else {
            out.scaleXZ = 0.88f;
            out.scaleY = 0.84f;
        }
        return out;
    }

    const f32 nowDays = effectiveTotalDays(season);

    // 2) Post-Harvest Regrowth Track (Choice 1A: bushes stay alive bare, mushrooms/crops regrow from sprout!)
    if (rec != nullptr && rec->hasHarvested) {
        const f32 rainBonus = traits.rainAccelerated
            ? std::max(0.0f, rainBoostAccumDays_ - rec->rainBonusAtHarvest)
            : 0.0f;
        const f32 elapsed = std::max(0.0f, (nowDays - rec->lastHarvestTotalDays) + rainBonus);
        if (elapsed < traits.regrowDays) {
            const f32 frac = std::clamp(elapsed / std::max(0.25f, traits.regrowDays), 0.0f, 0.999f);
            out.regrowingAfterHarvest = true;
            out.daysUntilRipe = std::max(0.0f, traits.regrowDays - elapsed);
            out.harvestable = false;

            if (isMushroom) {
                if (frac < 0.30f) {
                    // Mycelium recovering underground before tiny pinhead pops up
                    out.stage = FloraGrowthStage::Sprout;
                    out.stageProgress01 = frac / 0.30f;
                    out.scaleXZ = 0.0f;
                    out.scaleY = 0.0f;
                } else if (frac < 0.65f) {
                    const f32 t = (frac - 0.30f) / 0.35f;
                    out.stage = FloraGrowthStage::Sprout;
                    out.stageProgress01 = t;
                    out.scaleXZ = 0.28f + 0.16f * t;
                    out.scaleY = 0.26f + 0.18f * t;
                } else {
                    const f32 t = (frac - 0.65f) / 0.35f;
                    out.stage = FloraGrowthStage::Growing;
                    out.stageProgress01 = t;
                    out.scaleXZ = 0.56f + 0.32f * t;
                    out.scaleY = 0.58f + 0.32f * t;
                }
                out.fruitMode = 0U;
            } else if (traits.regrowsInPlace) {
                // Berry Bush / Woody Shrub / Cactus / Agave stays alive full-sized bare -> flowers -> ripens!
                if (frac < 0.55f) {
                    out.stage = FloraGrowthStage::Leafy;
                    out.stageProgress01 = frac / 0.55f;
                    out.scaleXZ = 0.96f;
                    out.scaleY = 0.95f;
                    out.fruitMode = hideMode;
                } else {
                    const f32 t = (frac - 0.55f) / 0.45f;
                    out.stage = FloraGrowthStage::Flowering;
                    out.stageProgress01 = t;
                    out.scaleXZ = 0.99f;
                    out.scaleY = 0.99f;
                    out.fruitMode = flowerMode;
                }
            } else {
                // Wild Crop regrows from fresh sprout -> growing stalks -> flowering -> ripe sheaf!
                if (frac < 0.34f) {
                    const f32 t = frac / 0.34f;
                    out.stage = FloraGrowthStage::Sprout;
                    out.stageProgress01 = t;
                    out.scaleXZ = 0.44f + 0.16f * t;
                    out.scaleY = 0.32f + 0.20f * t;
                    out.fruitMode = hideMode;
                } else if (frac < 0.68f) {
                    const f32 t = (frac - 0.34f) / 0.34f;
                    out.stage = FloraGrowthStage::Growing;
                    out.stageProgress01 = t;
                    out.scaleXZ = 0.68f + 0.20f * t;
                    out.scaleY = 0.62f + 0.24f * t;
                    out.fruitMode = hideMode;
                } else {
                    const f32 t = (frac - 0.68f) / 0.32f;
                    out.stage = FloraGrowthStage::Flowering;
                    out.stageProgress01 = t;
                    out.scaleXZ = 0.94f + 0.05f * t;
                    out.scaleY = 0.92f + 0.06f * t;
                    out.fruitMode = flowerMode;
                }
            }
            return out;
        }
        // Finished regrowing! Falls through to Ripe!
        out.stage = FloraGrowthStage::Ripe;
        out.stageProgress01 = 1.0f;
        out.scaleXZ = 1.03f;
        out.scaleY = 1.04f;
        out.fruitMode = ripeMode;
        out.harvestable = true;
        return out;
    }

    // 3) Natural Unharvested Wild Phenology (staggered per-plant phase + seasonal ripening wave!)
    //    Ensures every forest/desert naturally shows a living mix of Sprouts, Growing, Leafy,
    //    Flowering & Ripe plants, with Flowering peaking in Spring and Ripe peaking in Summer/Autumn!
    const f32 phase01 = keyToUnit01(propKey);
    const f32 cycleDays = std::max(8.0f, traits.regrowDays * 2.2f);
    const f32 rainShift = traits.rainAccelerated
        ? (rainBoostAccumDays_ * 0.25f + std::clamp(wetness01, 0.0f, 1.0f) * 0.22f)
        : 0.0f;

    // Seasonal maturity bias: Spring favors Sprout/Flowering (~35% early Ripe), Summer/Autumn peak at ~65-75% Ripe!
    const f32 seasonRipeBias =
        season.springW * 0.06f +
        season.summerW * 0.24f +
        season.autumnW * 0.22f;

    const f32 u = wrap01(phase01 + (nowDays / cycleDays) * 0.35f + rainShift);
    const f32 maturity = std::clamp(u + seasonRipeBias, 0.0f, 1.0f);

    if (isMushroom) {
        // Mushrooms flush abundantly to Ripe when wet/rainy, otherwise mix pinheads, buttons & mature caps
        if (maturity < 0.16f) {
            const f32 t = maturity / 0.16f;
            out.stage = FloraGrowthStage::Sprout;
            out.stageProgress01 = t;
            out.scaleXZ = 0.30f + 0.16f * t;
            out.scaleY = 0.28f + 0.18f * t;
            out.fruitMode = 0U;
            out.harvestable = false;
        } else if (maturity < 0.36f) {
            const f32 t = (maturity - 0.16f) / 0.20f;
            out.stage = FloraGrowthStage::Growing;
            out.stageProgress01 = t;
            out.scaleXZ = 0.58f + 0.26f * t;
            out.scaleY = 0.60f + 0.26f * t;
            out.fruitMode = 0U;
            out.harvestable = false;
        } else {
            out.stage = FloraGrowthStage::Ripe;
            out.stageProgress01 = 1.0f;
            out.scaleXZ = 1.02f;
            out.scaleY = 1.03f;
            out.fruitMode = 0U;
            out.harvestable = true;
        }
        return out;
    }

    if (maturity < 0.13f) {
        const f32 t = maturity / 0.13f;
        out.stage = FloraGrowthStage::Sprout;
        out.stageProgress01 = t;
        out.scaleXZ = 0.42f + 0.14f * t;
        out.scaleY = 0.34f + 0.16f * t;
        out.fruitMode = hideMode;
        out.harvestable = false;
    } else if (maturity < 0.28f) {
        const f32 t = (maturity - 0.13f) / 0.15f;
        out.stage = FloraGrowthStage::Growing;
        out.stageProgress01 = t;
        out.scaleXZ = 0.66f + 0.18f * t;
        out.scaleY = 0.62f + 0.22f * t;
        out.fruitMode = hideMode;
        out.harvestable = false;
    } else if (maturity < 0.42f) {
        const f32 t = (maturity - 0.28f) / 0.14f;
        out.stage = FloraGrowthStage::Leafy;
        out.stageProgress01 = t;
        out.scaleXZ = 0.94f + 0.05f * t;
        out.scaleY = 0.93f + 0.06f * t;
        out.fruitMode = hideMode;
        out.harvestable = false;
    } else if (maturity < 0.62f) {
        const f32 t = (maturity - 0.42f) / 0.20f;
        out.stage = FloraGrowthStage::Flowering;
        out.stageProgress01 = t;
        out.scaleXZ = 0.99f;
        out.scaleY = 1.00f;
        out.fruitMode = flowerMode;
        out.harvestable = false;
    } else {
        out.stage = FloraGrowthStage::Ripe;
        out.stageProgress01 = 1.0f;
        out.scaleXZ = 1.03f;
        out.scaleY = 1.04f;
        out.fruitMode = ripeMode;
        out.harvestable = true;
    }
    return out;
}

const char* FloraGrowthSystem::evaluateTier1StageLabel(
    const FloraSpeciesDef& def,
    f32 phase01,
    const SeasonFrameState& season) noexcept {
    const FloraGrowthTraits traits = floraGrowthTraits(def);
    if (!traits.evergreenHardy && season.winterFrost01 > 0.35f) {
        return "DORMANT";
    }
    if (def.shaderMode == FloraShaderMode::Flower) {
        if (season.season == SeasonId::Spring && season.seasonProgress01 < 0.35f && phase01 < 0.45f) {
            return "SPROUTING";
        }
        if (season.season == SeasonId::Autumn && season.seasonProgress01 > 0.45f) {
            return "SEEDING";
        }
        return "BLOOMING";
    }
    if (season.season == SeasonId::Spring && season.seasonProgress01 < 0.30f) {
        return "SPROUTING";
    }
    if (season.season == SeasonId::Autumn) {
        return (def.category == FloraCategory::Grass) ? "GOLDEN SEED" : "MATURE";
    }
    return "MATURE";
}

void FloraGrowthSystem::applyToProps(
    std::vector<GroundPropData>& props,
    const SeasonFrameState& season,
    f32 wetness01) const noexcept {
    for (GroundPropData& p : props) {
        if (!isFloraPropKind(p.kind)) {
            continue;
        }
        const FloraSpeciesDef* def = findTerrestrialFlora(p.floraSpeciesId);
        if (def == nullptr) {
            continue;
        }
        const FloraGrowthSample s = evaluate(*def, p.key, season, wetness01);
        p.scale = glm::vec3{
            p.baseScale.x * s.scaleXZ,
            p.baseScale.y * s.scaleY,
            p.baseScale.z * s.scaleXZ,
        };
        p.growthStage = static_cast<u8>(s.stage);
        p.fruitMode = s.fruitMode;
        p.growthProgress01 = s.stageProgress01;
        p.regrowingAfterHarvest = s.regrowingAfterHarvest;
        p.daysUntilRipe = s.daysUntilRipe;
    }
}

void FloraGrowthSystem::recordHarvest(u64 propKey, const SeasonFrameState& season) {
    auto& rec = records_[propKey];
    rec.propKey = propKey;
    rec.lastHarvestTotalDays = effectiveTotalDays(season);
    rec.rainBonusAtHarvest = rainBoostAccumDays_;
    rec.hasHarvested = true;
}

void FloraGrowthSystem::recordUproot(u64 propKey) {
    auto& rec = records_[propKey];
    rec.propKey = propKey;
    rec.uprooted = true;
}

bool FloraGrowthSystem::isUprooted(u64 propKey) const noexcept {
    const auto it = records_.find(propKey);
    return it != records_.end() && it->second.uprooted;
}

const FloraPlantRecord* FloraGrowthSystem::findRecord(u64 propKey) const noexcept {
    const auto it = records_.find(propKey);
    return (it != records_.end()) ? &it->second : nullptr;
}

std::vector<FloraPlantRecord> FloraGrowthSystem::exportRecords() const {
    std::vector<FloraPlantRecord> out;
    out.reserve(records_.size());
    for (const auto& [k, rec] : records_) {
        (void)k;
        if (rec.hasHarvested || rec.uprooted) {
            out.push_back(rec);
        }
    }
    return out;
}

void FloraGrowthSystem::importRecords(const std::vector<FloraPlantRecord>& records) {
    records_.clear();
    records_.reserve(records.size());
    for (const FloraPlantRecord& rec : records) {
        if (rec.propKey != 0ULL && (rec.hasHarvested || rec.uprooted)) {
            records_[rec.propKey] = rec;
        }
    }
}

} // namespace voxel
