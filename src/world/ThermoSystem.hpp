#pragma once

#include "core/Types.hpp"
#include "world/WindSystem.hpp"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <functional>
#include <vector>

namespace voxel {

struct ThermalMaterial {
    f32 conductivity = 0.04f; // Heat transfer rate per fixed tick (CFL-safe in [0..0.3])
    f32 heatCapacity = 1.0f;  // Thermal inertia (higher = heats/cools slower)
    f32 fixedTempC = 0.0f;    // Target temp if isFixedSink is true (e.g. Snow/Ice)
    bool isAir = false;
    bool isFixedSink = false;
};

struct HeatEmitter {
    glm::ivec3 blockPos{0};
    f32 targetTempC = 220.0f; // e.g. Campfire / Forge heat source
    f32 strength = 0.75f;     // [0..1] coupling rate per tick
};

struct ThermoSample {
    f32 airTempC = 18.0f;         // Live 3D air-block temperature at query position (°C)
    f32 ambientTempC = 18.0f;     // Equilibrium macro environmental temperature (°C)
    f32 feelsLikeC = 18.0f;       // Apparent temperature after Wind Chill (°C)
    f32 heatDeltaC = 0.0f;        // airTempC - ambientTempC (positive near fire/warm room)
    const char* comfortLabel = "MILD";
};

/// Pure-CPU 2-Layer Hybrid Dynamic Temperature & 3D Air-Block Thermodynamics System.
/// Zero OpenGL / SDL headers.
/// - Layer 1: O(1) Macro Climate (Biome + Lapse Rate + Diurnal Solar Lag + Cave Geothermal + Wind Chill).
/// - Layer 2: 48x32x48 Double-Buffered 3D Cellular Air-Block Grid around camera with
///            Fourier Conduction, Thermal Buoyancy (hot air rises), Wind Advection, and Wall Insulation.
class ThermoSystem {
public:
    static constexpr i32 kGridX = 48;
    static constexpr i32 kGridY = 32;
    static constexpr i32 kGridZ = 48;
    static constexpr std::size_t kGridVolume =
        static_cast<std::size_t>(kGridX) * static_cast<std::size_t>(kGridY) * static_cast<std::size_t>(kGridZ);

    using BiomeQueryFn = std::function<BiomeId(f32 wx, f32 wz)>;
    using HeightQueryFn = std::function<f32(f32 wx, f32 wz)>;
    using BlockQueryFn = std::function<BlockId(i32 wx, i32 wy, i32 wz)>;

    ThermoSystem();

    /// Layer 1: Analytical O(1) macro equilibrium temperature (°C) at any world coordinate.
    [[nodiscard]] static f32 sampleAmbientTempC(
        const glm::vec3& worldPos,
        BiomeId biome,
        f32 timeOfDay01,
        f32 sunElev,
        f32 groundY,
        bool hasWater,
        f32 seasonTempOffsetC = 0.0f) noexcept;

    /// Computes apparent "feels-like" temperature (°C) combining air temperature & local wind speed.
    [[nodiscard]] static f32 computeFeelsLikeC(f32 airTempC, f32 localWindSpeedMs) noexcept;

    /// Maps temperature (°C) to a crisp HUD comfort label.
    [[nodiscard]] static const char* comfortLabelForTemp(f32 feelsLikeC) noexcept;

    /// Material thermal properties for any BlockId (handles slabs via baseBlock).
    [[nodiscard]] static constexpr ThermalMaterial materialForBlock(BlockId rawId) noexcept {
        const BlockId id = baseBlock(rawId);
        switch (id) {
            case BlockId::Air:
                return ThermalMaterial{0.11f, 1.0f, 0.0f, true, false};
            case BlockId::Snow:
                return ThermalMaterial{0.035f, 4.0f, -1.5f, false, true};
            case BlockId::Ice:
                return ThermalMaterial{0.045f, 5.0f, -5.0f, false, true};
            case BlockId::OakLeaves:
            case BlockId::PineLeaves:
            case BlockId::AutumnLeaves:
                return ThermalMaterial{0.065f, 1.4f, 0.0f, false, false};
            case BlockId::OakLog:
            case BlockId::PineLog:
            case BlockId::BirchLog:
            case BlockId::MapleLog:
            case BlockId::SakuraLog:
            case BlockId::AcaciaLog:
            case BlockId::WillowLog:
            case BlockId::RedwoodLog:
            case BlockId::CypressLog:
            case BlockId::DeadwoodLog:
            case BlockId::JungleLog:
            case BlockId::PalmLog:
            case BlockId::OakPlanks:
            case BlockId::PinePlanks:
                return ThermalMaterial{0.012f, 4.0f, 0.0f, false, false};
            case BlockId::Stone:
            case BlockId::DeepStone:
            case BlockId::Granite:
            case BlockId::Basalt:
            case BlockId::Limestone:
            case BlockId::Sandstone:
            case BlockId::RedSandstone:
            case BlockId::Terracotta:
            case BlockId::OchreTerracotta:
            case BlockId::MossyStone:
                return ThermalMaterial{0.015f, 6.0f, 0.0f, false, false};
            default:
                return ThermalMaterial{0.022f, 4.5f, 0.0f, false, false};
        }
    }

    /// Advances the 3D cellular thermodynamics simulation (10 Hz fixed timestep) centered around `focusPos`.
    void step(
        f32 dt,
        const glm::vec3& focusPos,
        f32 timeOfDay01,
        f32 sunElev,
        const WindSample& localWind,
        const BiomeQueryFn& biomeFn,
        const HeightQueryFn& heightFn,
        const BlockQueryFn& blockFn,
        f32 seasonTempOffsetC = 0.0f);

    /// Samples trilinearly-interpolated 3D air-block temperature & full ThermoSample at `worldPos`.
    [[nodiscard]] ThermoSample sampleAt(
        const glm::vec3& worldPos,
        BiomeId biome,
        f32 timeOfDay01,
        f32 sunElev,
        f32 groundY,
        bool hasWater,
        f32 localWindSpeedMs,
        f32 seasonTempOffsetC = 0.0f) const noexcept;

    /// Returns raw cell temperature (°C) if inside the active 3D grid, else `fallbackC`.
    [[nodiscard]] f32 sampleGridTempC(const glm::vec3& worldPos, f32 fallbackC) const noexcept;

    void addEmitter(const HeatEmitter& emitter);
    void removeEmitterAt(const glm::ivec3& pos) noexcept;
    void clearEmitters() noexcept { emitters_.clear(); }
    [[nodiscard]] const std::vector<HeatEmitter>& emitters() const noexcept { return emitters_; }

    [[nodiscard]] bool isInitialized() const noexcept { return initialized_; }
    [[nodiscard]] glm::ivec3 gridOrigin() const noexcept { return origin_; }

    [[nodiscard]] static constexpr std::size_t cellIndex(i32 lx, i32 ly, i32 lz) noexcept {
        return static_cast<std::size_t>(lx) +
               static_cast<std::size_t>(lz) * static_cast<std::size_t>(kGridX) +
               static_cast<std::size_t>(ly) * static_cast<std::size_t>(kGridX * kGridZ);
    }

    [[nodiscard]] f32 cellTempAt(i32 lx, i32 ly, i32 lz) const noexcept {
        return currTemp_[cellIndex(lx, ly, lz)];
    }

    [[nodiscard]] BlockId cellBlockAt(i32 lx, i32 ly, i32 lz) const noexcept {
        return blockCache_[cellIndex(lx, ly, lz)];
    }

private:
    void recenterGrid(
        const glm::vec3& focusPos,
        f32 timeOfDay01,
        f32 sunElev,
        const BiomeQueryFn& biomeFn,
        const HeightQueryFn& heightFn,
        f32 seasonTempOffsetC);

    void tickSolver(
        f32 timeOfDay01,
        f32 sunElev,
        const WindSample& localWind,
        const BiomeQueryFn& biomeFn,
        const HeightQueryFn& heightFn,
        const BlockQueryFn& blockFn,
        f32 seasonTempOffsetC);

    glm::ivec3 origin_{0};
    bool initialized_ = false;
    f32 tickAccumSec_ = 0.0f;

    std::vector<f32> currTemp_;
    std::vector<f32> nextTemp_;
    std::vector<BlockId> blockCache_;
    std::vector<u8> outdoorMask_;
    std::vector<HeatEmitter> emitters_;
};

} // namespace voxel
