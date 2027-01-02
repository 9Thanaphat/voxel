#pragma once

#include "core/Types.hpp"
#include "world/SoilSystem.hpp"
#include "world/VoronoiFracture.hpp"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

namespace voxel {

enum class CropKind : u8 {
    Rice = 0,
};

inline constexpr u8 kRiceStageCount = 10U; // Stages 0..9 (Seed -> Mature)

struct CropInstance {
    glm::ivec3 soilPos{0}; // World position of the Farmland block underneath
    CropKind kind = CropKind::Rice;
    u8 stage = 0U;         // [0 .. 9] (0 = Seed, 9 = Mature)
    f32 stageProgress = 0.0f; // [0 .. 1) progress toward next stage
    f32 growthRate = 1.0f;    // Last evaluated agronomy multiplier
};

struct CropHit {
    glm::ivec3 soilPos{0};
    glm::ivec3 cropPos{0}; // soilPos + (0, 1, 0)
    CropKind kind = CropKind::Rice;
    u8 stage = 0U;
    f32 stageProgress = 0.0f;
    glm::vec3 boxMin{0.0f};
    glm::vec3 boxMax{0.0f};
    f32 distance = 0.0f;
};

[[nodiscard]] constexpr const char* riceStageName(u8 stage) noexcept {
    switch (stage) {
        case 0U: return "SEED";
        case 1U: return "SPROUT";
        case 2U: return "SEEDLING";
        case 3U: return "TILLERING";
        case 4U: return "STEM ELONGATION";
        case 5U: return "BOOTING";
        case 6U: return "HEADING";
        case 7U: return "FLOWERING";
        case 8U: return "RIPENING";
        case 9U: return "MATURE";
        default: return "MATURE";
    }
}

/// Pure-CPU 10-Stage Rice Agronomy & Growth Simulator (zero OpenGL / SDL headers).
/// Couples directly with SoilSystem (NPK, pH, Moisture), water proximity, air temperature, and sunlight.
class CropSystem {
public:
    using BlockQueryFn = std::function<BlockId(i32, i32, i32)>;
    using BiomeQueryFn = std::function<BiomeId(f32, f32)>;
    using NearWaterQueryFn = std::function<bool(i32, i32, i32)>;
    using TempQueryFn = std::function<f32(const glm::vec3&)>;
    using SkyExposedQueryFn = std::function<bool(i32, i32, i32)>;

    /// Plants a Rice crop on top of `soilPos` (starting at `initialStage` in [0..9]).
    [[nodiscard]] bool plantRice(const glm::ivec3& soilPos, u8 initialStage = 0U);

    /// Removes/harvests a crop on `soilPos`, returning its stage if one existed.
    [[nodiscard]] std::optional<CropInstance> removeAt(const glm::ivec3& soilPos);

    /// Returns pointer to planted crop on `soilPos` (or nullptr if none).
    [[nodiscard]] const CropInstance* findAt(const glm::ivec3& soilPos) const noexcept;

    /// Advances all planted crops + updates underlying Farmland moisture (irrigation & rain vs evaporation).
    void step(
        f32 dt,
        f32 sunElev,
        SoilSystem& soilSystem,
        const BlockQueryFn& blockFn,
        const BiomeQueryFn& biomeFn,
        const NearWaterQueryFn& nearWaterFn,
        const TempQueryFn& tempFn,
        f32 seasonGrowthMul = 1.0f,
        f32 rainIntensity01 = 0.0f,
        const SkyExposedQueryFn& skyExposedFn = {});

    /// Raycasts against planted crops for HUD inspection & harvesting.
    [[nodiscard]] std::optional<CropHit> raycast(
        const glm::vec3& origin,
        const glm::vec3& dir,
        f32 maxDistance) const noexcept;

    /// Appends opaque 3D wind-swaying rice geometry for all planted crops into `outVerts`.
    void appendRenderVertices(
        std::vector<ShardVertex>& outVerts,
        f32 timeSec,
        const glm::vec2& windDirXZ,
        f32 windSpeedMs) const;

    void clear() noexcept { crops_.clear(); }
    [[nodiscard]] std::size_t count() const noexcept { return crops_.size(); }
    [[nodiscard]] const auto& crops() const noexcept { return crops_; }
    void restoreCrop(const glm::ivec3& soilPos, u8 stage, f32 stageProgress) {
        crops_[soilPos] = CropInstance{
            soilPos,
            CropKind::Rice,
            static_cast<u8>(std::min<u8>(stage, 9U)),
            std::clamp(stageProgress, 0.0f, 1.0f),
            1.0f,
        };
    }

private:
    struct PosHash {
        [[nodiscard]] std::size_t operator()(const glm::ivec3& p) const noexcept {
            const u64 hx = static_cast<u64>(static_cast<u32>(p.x)) * 73856093ULL;
            const u64 hy = static_cast<u64>(static_cast<u32>(p.y)) * 19349663ULL;
            const u64 hz = static_cast<u64>(static_cast<u32>(p.z)) * 83492791ULL;
            return static_cast<std::size_t>(hx ^ hy ^ hz);
        }
    };

    std::unordered_map<glm::ivec3, CropInstance, PosHash> crops_;
    f32 simAccumSec_ = 0.0f;
};

} // namespace voxel
