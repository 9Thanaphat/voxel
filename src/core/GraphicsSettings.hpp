#pragma once

#include "core/Types.hpp"

#include <filesystem>
#include <string_view>

namespace voxel {

enum class GraphicsPreset : u8 {
    Low = 0,
    Medium = 1,
    High = 2,
    Ultra = 3,
    Custom = 4,
};

enum class LodStyle : u8 {
    Smooth = 0,
    VoxelStepped = 1,
};

enum class LodTreeQuality : u8 {
    Off = 0,
    Low = 1,
    High = 2,
};

enum class ShadowQuality : u8 {
    Off = 0,
    Low = 1,    // 1024x1024
    Medium = 2, // 2048x2048
    High = 3,   // 4096x4096
};

enum class VsyncMode : u8 {
    Off = 0,
    Adaptive = 1,
    On = 2,
};

enum class WindowDisplayMode : u8 {
    Windowed = 0,
    Borderless = 1,
    Fullscreen = 2,
};

enum class FogDensity : u8 {
    Off = 0,
    Subtle = 1,
    Normal = 2,
    Rich = 3,
};

/// Persistent, live-configurable graphics settings (defaults to HIGH preset: 14 chunks + 6.0 km Smooth LOD).
struct GraphicsSettings {
    GraphicsPreset preset = GraphicsPreset::High;
    i32 renderDistanceChunks = 14;         // [8 .. 24] full-detail 1m voxel chunks
    bool lodEnabled = true;                // Distant multi-tier LOD horizon
    LodStyle lodStyle = LodStyle::Smooth;  // Smooth sculpted heightfield vs stepped voxel
    f32 lodDistanceKm = 6.0f;              // [1.5 .. 10.0] distant horizon in km
    LodTreeQuality lodTreeQuality = LodTreeQuality::High;
    ShadowQuality shadowQuality = ShadowQuality::Medium;
    f32 grassDistanceM = 280.0f;           // [80 .. 440] grass & aquatic flora render distance
    f32 fovDeg = 75.0f;                    // [55 .. 105] vertical field of view
    FogDensity fogDensity = FogDensity::Normal;
    VsyncMode vsync = VsyncMode::Off;
    WindowDisplayMode displayMode = WindowDisplayMode::Windowed;

    [[nodiscard]] constexpr i32 shadowMapResolution() const noexcept {
        switch (shadowQuality) {
            case ShadowQuality::Off:    return 0;
            case ShadowQuality::Low:    return 1024;
            case ShadowQuality::Medium: return 2048;
            case ShadowQuality::High:   return 4096;
        }
        return 2048;
    }

    [[nodiscard]] constexpr f32 fogMultiplier() const noexcept {
        switch (fogDensity) {
            case FogDensity::Off:    return 0.0f;
            case FogDensity::Subtle: return 0.55f;
            case FogDensity::Normal: return 1.0f;
            case FogDensity::Rich:   return 1.55f;
        }
        return 1.0f;
    }
};

/// Clamps every field of `settings` into valid safe bounds and updates `preset`.
void sanitizeGraphicsSettings(GraphicsSettings& settings) noexcept;

/// Returns a complete preset configuration (`Low`, `Medium`, `High`, or `Ultra`).
[[nodiscard]] GraphicsSettings makeGraphicsPreset(GraphicsPreset preset) noexcept;

/// Detects whether `settings` matches one of the 4 named presets (otherwise `GraphicsPreset::Custom`).
[[nodiscard]] GraphicsPreset detectGraphicsPreset(const GraphicsSettings& settings) noexcept;

[[nodiscard]] std::string_view graphicsPresetLabel(GraphicsPreset preset) noexcept;
[[nodiscard]] std::string_view lodStyleLabel(LodStyle style) noexcept;
[[nodiscard]] std::string_view lodTreeQualityLabel(LodTreeQuality quality) noexcept;
[[nodiscard]] std::string_view shadowQualityLabel(ShadowQuality quality) noexcept;
[[nodiscard]] std::string_view fogDensityLabel(FogDensity density) noexcept;
[[nodiscard]] std::string_view vsyncModeLabel(VsyncMode mode) noexcept;
[[nodiscard]] std::string_view displayModeLabel(WindowDisplayMode mode) noexcept;

/// Loads graphics settings from JSON file (returns sanitized HIGH default if file does not exist).
[[nodiscard]] GraphicsSettings loadGraphicsSettings(const std::filesystem::path& filePath);

/// Atomically persists graphics settings as readable JSON.
[[nodiscard]] bool saveGraphicsSettings(const std::filesystem::path& filePath, const GraphicsSettings& settings);

} // namespace voxel
