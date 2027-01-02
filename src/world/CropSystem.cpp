#include "world/CropSystem.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>

namespace voxel {

namespace {

constexpr f32 kAtlasMaterials = 44.0f;
constexpr f32 kBaseSecondsPerStage = 12.0f; // ~108s Seed -> Mature under good irrigated conditions

[[nodiscard]] inline u32 hashCrop(i32 x, i32 y, i32 z, u32 salt) noexcept {
    u32 h = static_cast<u32>(x) * 374761393U +
            static_cast<u32>(y) * 668265263U +
            static_cast<u32>(z) * 2147483647U +
            salt * 1274126177U;
    h = (h ^ (h >> 13U)) * 1274126177U;
    return h ^ (h >> 16U);
}

[[nodiscard]] inline f32 rand01(i32 x, i32 y, i32 z, u32 salt) noexcept {
    return static_cast<f32>(hashCrop(x, y, z, salt) & 0xFFFFU) / 65535.0f;
}

void pushCrossedTuft(
    std::vector<ShardVertex>& out,
    const glm::vec3& baseCenter,
    f32 width,
    f32 height,
    f32 leanX,
    f32 leanZ,
    i32 atlasTile) {
    const f32 u0 = (static_cast<f32>(atlasTile) + 0.16f) / kAtlasMaterials;
    const f32 u1 = (static_cast<f32>(atlasTile) + 0.84f) / kAtlasMaterials;
    const f32 v0 = 0.16f;
    const f32 v1 = 0.84f;
    const f32 hw = width * 0.5f;

    auto pushDoubleQuad = [&](const glm::vec3& d) {
        const glm::vec3 b0 = baseCenter - d;
        const glm::vec3 b1 = baseCenter + d;
        const glm::vec3 t1 = b1 + glm::vec3{leanX, height, leanZ};
        const glm::vec3 t0 = b0 + glm::vec3{leanX, height, leanZ};
        const glm::vec3 n = glm::normalize(glm::vec3{-d.z, 0.35f, d.x});
        // Front face
        out.push_back(ShardVertex{b0, n, {u0, v0}});
        out.push_back(ShardVertex{b1, n, {u1, v0}});
        out.push_back(ShardVertex{t1, n, {u1, v1}});
        out.push_back(ShardVertex{b0, n, {u0, v0}});
        out.push_back(ShardVertex{t1, n, {u1, v1}});
        out.push_back(ShardVertex{t0, n, {u0, v1}});
        // Back face
        const glm::vec3 nb{-n.x, n.y, -n.z};
        out.push_back(ShardVertex{b1, nb, {u0, v0}});
        out.push_back(ShardVertex{b0, nb, {u1, v0}});
        out.push_back(ShardVertex{t0, nb, {u1, v1}});
        out.push_back(ShardVertex{b1, nb, {u0, v0}});
        out.push_back(ShardVertex{t0, nb, {u1, v1}});
        out.push_back(ShardVertex{t1, nb, {u0, v1}});
    };

    pushDoubleQuad({hw, 0.0f, hw});
    pushDoubleQuad({hw, 0.0f, -hw});
}

void pushBox(
    std::vector<ShardVertex>& out,
    const glm::vec3& center,
    const glm::vec3& halfExt,
    f32 leanX,
    f32 leanZ,
    i32 atlasTile) {
    const f32 u0 = (static_cast<f32>(atlasTile) + 0.18f) / kAtlasMaterials;
    const f32 u1 = (static_cast<f32>(atlasTile) + 0.82f) / kAtlasMaterials;
    const f32 v0 = 0.18f;
    const f32 v1 = 0.82f;

    const glm::vec3 b0{center.x - halfExt.x, center.y - halfExt.y, center.z - halfExt.z};
    const glm::vec3 b1{center.x + halfExt.x, center.y - halfExt.y, center.z - halfExt.z};
    const glm::vec3 b2{center.x + halfExt.x, center.y - halfExt.y, center.z + halfExt.z};
    const glm::vec3 b3{center.x - halfExt.x, center.y - halfExt.y, center.z + halfExt.z};

    const glm::vec3 t0{center.x - halfExt.x + leanX, center.y + halfExt.y, center.z - halfExt.z + leanZ};
    const glm::vec3 t1{center.x + halfExt.x + leanX, center.y + halfExt.y, center.z - halfExt.z + leanZ};
    const glm::vec3 t2{center.x + halfExt.x + leanX, center.y + halfExt.y, center.z + halfExt.z + leanZ};
    const glm::vec3 t3{center.x - halfExt.x + leanX, center.y + halfExt.y, center.z + halfExt.z + leanZ};

    auto pushQuad = [&](const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, const glm::vec3& n) {
        out.push_back(ShardVertex{p0, n, {u0, v0}});
        out.push_back(ShardVertex{p1, n, {u1, v0}});
        out.push_back(ShardVertex{p2, n, {u1, v1}});
        out.push_back(ShardVertex{p0, n, {u0, v0}});
        out.push_back(ShardVertex{p2, n, {u1, v1}});
        out.push_back(ShardVertex{p3, n, {u0, v1}});
    };

    pushQuad(t0, t1, t2, t3, {0.0f, 1.0f, 0.0f});
    pushQuad(b0, b1, t1, t0, {0.0f, 0.0f, -1.0f});
    pushQuad(b2, b3, t3, t2, {0.0f, 0.0f, 1.0f});
    pushQuad(b1, b2, t2, t1, {1.0f, 0.0f, 0.0f});
    pushQuad(b3, b0, t0, t3, {-1.0f, 0.0f, 0.0f});
}

} // namespace

bool CropSystem::plantRice(const glm::ivec3& soilPos, u8 initialStage) {
    if (crops_.contains(soilPos)) {
        return false;
    }
    const u8 clampedStage = std::min<u8>(initialStage, kRiceStageCount - 1U);
    crops_.emplace(soilPos, CropInstance{soilPos, CropKind::Rice, clampedStage, 0.0f, 1.0f});
    return true;
}

std::optional<CropInstance> CropSystem::removeAt(const glm::ivec3& soilPos) {
    const auto it = crops_.find(soilPos);
    if (it == crops_.end()) {
        return std::nullopt;
    }
    const CropInstance removed = it->second;
    crops_.erase(it);
    return removed;
}

const CropInstance* CropSystem::findAt(const glm::ivec3& soilPos) const noexcept {
    const auto it = crops_.find(soilPos);
    return (it != crops_.end()) ? &it->second : nullptr;
}

void CropSystem::step(
    f32 dt,
    f32 sunElev,
    SoilSystem& soilSystem,
    const BlockQueryFn& blockFn,
    const BiomeQueryFn& biomeFn,
    const NearWaterQueryFn& nearWaterFn,
    const TempQueryFn& tempFn,
    f32 seasonGrowthMul,
    f32 rainIntensity01,
    const SkyExposedQueryFn& skyExposedFn) {
    if (crops_.empty() || dt <= 0.0f) {
        return;
    }
    simAccumSec_ += dt;
    if (simAccumSec_ < 0.25f) {
        return;
    }
    const f32 stepDt = simAccumSec_;
    simAccumSec_ = 0.0f;

    std::vector<glm::ivec3> toRemove;
    for (auto& [pos, crop] : crops_) {
        // If farmland underneath was broken or covered by a solid block, uproot crop cleanly
        if (blockFn) {
            if (baseBlock(blockFn(pos.x, pos.y, pos.z)) != BlockId::Farmland ||
                isSolidBlock(blockFn(pos.x, pos.y + 1, pos.z))) {
                toRemove.push_back(pos);
                continue;
            }
        }

        const f32 fx = static_cast<f32>(pos.x) + 0.5f;
        const f32 fy = static_cast<f32>(pos.y) + 1.0f;
        const f32 fz = static_cast<f32>(pos.z) + 0.5f;
        const BiomeId biome = biomeFn ? biomeFn(fx, fz) : BiomeId::Meadow;
        const bool nearWater = nearWaterFn ? nearWaterFn(pos.x, pos.y, pos.z) : false;
        const f32 airTempC = tempFn ? tempFn(glm::vec3{fx, fy, fz}) : 22.0f;

        const bool skyExposed = skyExposedFn ? skyExposedFn(pos.x, pos.y, pos.z) : true;
        const bool rainingHere = skyExposed && (rainIntensity01 > 0.08f) && (airTempC > 0.5f) &&
                                 (biome != BiomeId::Desert && biome != BiomeId::Badlands);
        SoilData soil = soilSystem.getSoil(pos.x, pos.y, pos.z, BlockId::Farmland, biome, nearWater, skyExposed);

        // Dynamic farmland moisture balance: live rain soaking + water wicking vs warm-air evaporation
        f32 dMoist = 0.0f;
        if (rainingHere && soil.moisture < 98.0f) {
            dMoist = (3.6f + 5.4f * std::clamp(rainIntensity01, 0.0f, 1.0f)) * stepDt;
        } else if (nearWater && soil.moisture < 90.0f) {
            dMoist = 2.4f * stepDt; // Irrigated rice paddy wicks moisture quickly!
        } else if (!nearWater && !rainingHere && airTempC > 14.0f && soil.moisture > 12.0f) {
            const f32 evapRate = (0.12f + std::max(0.0f, airTempC - 18.0f) * 0.025f) * (sunElev > 0.0f ? 1.35f : 0.45f);
            dMoist = -evapRate * stepDt;
        }
        if (std::abs(dMoist) > 0.01f) {
            soil = soilSystem.applyAmendment(pos, BlockId::Farmland, biome, nearWater, 0.0f, 0.0f, 0.0f, 0.0f, dMoist);
        }

        if (crop.stage >= kRiceStageCount - 1U) {
            crop.stageProgress = 1.0f;
            crop.growthRate = 0.0f;
            continue;
        }

        // Agronomy growth factors for Rice:
        // 1) Moisture (rice loves damp/wet paddies!)
        f32 moistFactor = 0.0f;
        if (soil.moisture >= 55.0f) {
            moistFactor = 1.0f + std::clamp((soil.moisture - 55.0f) / 45.0f, 0.0f, 1.0f) * 0.30f;
        } else if (soil.moisture >= 18.0f) {
            moistFactor = 0.25f + ((soil.moisture - 18.0f) / 37.0f) * 0.75f;
        }

        // 2) NPK fertility + pH suitability (ideal rice pH 5.5 .. 7.2)
        const f32 npkAvg = (soil.nitrogen + soil.phosphorus + soil.potassium) / 300.0f;
        const f32 phDist = (soil.ph < 5.5f) ? (5.5f - soil.ph) : ((soil.ph > 7.2f) ? (soil.ph - 7.2f) : 0.0f);
        const f32 phFactor = std::clamp(1.0f - phDist * 0.28f, 0.25f, 1.0f);
        const f32 nutrientFactor = (0.45f + npkAvg * 0.90f) * phFactor;

        // 3) Temperature (optimal 18..34 C, dormant below 4 C in Winter!)
        f32 tempFactor = 1.0f;
        if (airTempC < 4.0f) {
            tempFactor = 0.0f;
        } else if (airTempC < 18.0f) {
            tempFactor = (airTempC - 4.0f) / 14.0f;
        } else if (airTempC > 36.0f) {
            tempFactor = std::clamp(1.0f - (airTempC - 36.0f) * 0.08f, 0.2f, 1.0f);
        }

        // 4) Daylight & Season agronomy multiplier
        const f32 lightFactor = (sunElev > -0.05f) ? 1.0f : 0.25f;

        crop.growthRate = moistFactor * nutrientFactor * tempFactor * lightFactor * std::max(0.0f, seasonGrowthMul);
        crop.stageProgress += (stepDt / kBaseSecondsPerStage) * crop.growthRate;

        while (crop.stageProgress >= 1.0f && crop.stage < kRiceStageCount - 1U) {
            crop.stageProgress -= 1.0f;
            ++crop.stage;
            // Growing rice consumes a gentle amount of N/P/K & moisture per stage transition
            soilSystem.applyAmendment(pos, BlockId::Farmland, biome, nearWater, -1.8f, -1.0f, -1.2f, 0.0f, -2.5f);
        }
        if (crop.stage >= kRiceStageCount - 1U) {
            crop.stageProgress = 1.0f;
        }
    }

    for (const glm::ivec3& dead : toRemove) {
        crops_.erase(dead);
    }
}

std::optional<CropHit> CropSystem::raycast(
    const glm::vec3& origin,
    const glm::vec3& dir,
    f32 maxDistance) const noexcept {
    const f32 len = glm::length(dir);
    if (len < 1e-6f || crops_.empty()) {
        return std::nullopt;
    }
    const glm::vec3 d = dir / len;
    std::optional<CropHit> best;
    f32 bestT = maxDistance;

    for (const auto& [soilPos, crop] : crops_) {
        const f32 h = 0.16f + static_cast<f32>(crop.stage) * 0.095f;
        const glm::vec3 bMin{
            static_cast<f32>(soilPos.x) + 0.08f,
            static_cast<f32>(soilPos.y) + 0.88f,
            static_cast<f32>(soilPos.z) + 0.08f,
        };
        const glm::vec3 bMax{
            static_cast<f32>(soilPos.x) + 0.92f,
            static_cast<f32>(soilPos.y) + 0.88f + h,
            static_cast<f32>(soilPos.z) + 0.92f,
        };
        f32 tMin = 0.0f;
        f32 tMax = bestT;
        bool hit = true;
        for (int a = 0; a < 3; ++a) {
            if (std::abs(d[a]) < 1e-7f) {
                if (origin[a] < bMin[a] || origin[a] > bMax[a]) {
                    hit = false;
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
                    hit = false;
                    break;
                }
            }
        }
        if (hit && tMin >= 0.0f && tMin < bestT) {
            bestT = tMin;
            best = CropHit{
                soilPos,
                soilPos + glm::ivec3{0, 1, 0},
                crop.kind,
                crop.stage,
                crop.stageProgress,
                bMin,
                bMax,
                tMin,
            };
        }
    }
    return best;
}

void CropSystem::appendRenderVertices(
    std::vector<ShardVertex>& outVerts,
    f32 timeSec,
    const glm::vec2& windDirXZ,
    f32 windSpeedMs) const {
    if (crops_.empty()) {
        return;
    }

    // Atlas tile indices:
    // 31 = HeatherGrass (lush green), 26 = PineLeaves (deep green), 6 = Sand (pale seed/cream), 30 = OchreTerracotta (golden ripe rice!)
    const f32 windAmp = std::clamp(windSpeedMs / 12.0f, 0.15f, 1.35f);

    for (const auto& [soilPos, crop] : crops_) {
        const f32 baseX = static_cast<f32>(soilPos.x);
        const f32 baseY = static_cast<f32>(soilPos.y) + 0.89f;
        const f32 baseZ = static_cast<f32>(soilPos.z);
        const u8 st = crop.stage;

        // Stage 0: Rice Seeds nestled directly in the 3D plowed furrow troughs (3 lightweight seeds = 30 tris)
        if (st == 0U) {
            for (u32 i = 0; i < 3U; ++i) {
                const f32 ox = 0.20f + rand01(soilPos.x, soilPos.y, soilPos.z, 10U + i) * 0.60f;
                const f32 oz = 0.25f * static_cast<f32>(i + 1U) + 0.03125f +
                               (rand01(soilPos.x, soilPos.y, soilPos.z, 30U + i) - 0.5f) * 0.028f;
                pushBox(outVerts, {baseX + ox, static_cast<f32>(soilPos.y) + 0.858f, baseZ + oz}, {0.048f, 0.025f, 0.028f}, 0.0f, 0.0f, 6);
            }
            continue;
        }

        // Stages 1..9: Fast, crisp 3D crossed-blade rice tufts (~12-20 tris per plant -> 10x faster!)
        const f32 stalkH = 0.14f + static_cast<f32>(st) * 0.095f;
        const f32 tuftW = 0.18f + static_cast<f32>(st) * 0.045f;
        const i32 stalkTile = (st >= 9U) ? 30 : ((st >= 8U) ? 31 : 26);

        const f32 phase = static_cast<f32>(soilPos.x) * 0.65f + static_cast<f32>(soilPos.z) * 0.45f;
        const f32 sway = std::sin(timeSec * (1.8f + windAmp * 1.4f) + phase) * (0.04f + 0.06f * windAmp) * (static_cast<f32>(st) / 9.0f);
        const f32 lx = windDirXZ.x * sway;
        const f32 lz = windDirXZ.y * sway;

        const u32 clumpCount = (st <= 3U) ? 2U : 3U;
        for (u32 i = 0; i < clumpCount; ++i) {
            const f32 ox = 0.24f + static_cast<f32>(i) * 0.26f + (rand01(soilPos.x, soilPos.y, soilPos.z, 50U + i) - 0.5f) * 0.12f;
            const f32 oz = 0.26f + rand01(soilPos.x, soilPos.y, soilPos.z, 80U + i) * 0.48f;
            const f32 hVar = stalkH * (0.86f + rand01(soilPos.x, soilPos.y, soilPos.z, 110U + i) * 0.26f);
            pushCrossedTuft(outVerts, {baseX + ox, baseY, baseZ + oz}, tuftW, hVar, lx, lz, stalkTile);

            // Stage 6..9: Golden drooping rice ear panicle crown
            if (st >= 6U) {
                const i32 earTile = (st >= 8U) ? 30 : 6;
                const f32 earH = 0.14f + static_cast<f32>(st - 6U) * 0.045f;
                const f32 earW = (st >= 8U) ? 0.14f : 0.10f;
                const f32 ang = rand01(soilPos.x, soilPos.y, soilPos.z, 150U + i) * 6.28318f;
                const f32 droopX = std::cos(ang) * ((st >= 8U) ? 0.12f : 0.04f);
                const f32 droopZ = std::sin(ang) * ((st >= 8U) ? 0.12f : 0.04f);
                pushCrossedTuft(
                    outVerts,
                    {baseX + ox + lx, baseY + hVar - 0.06f, baseZ + oz + lz},
                    earW,
                    earH,
                    droopX,
                    droopZ,
                    earTile);
            }
        }
    }
}

} // namespace voxel
