#include "core/GraphicsSettings.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

namespace voxel {

namespace {

[[nodiscard]] bool roughlyEqual(f32 a, f32 b, f32 eps = 0.05f) noexcept {
    return std::abs(a - b) <= eps;
}

[[nodiscard]] bool matchesCoreFields(const GraphicsSettings& a, const GraphicsSettings& b) noexcept {
    return a.renderDistanceChunks == b.renderDistanceChunks &&
           a.lodEnabled == b.lodEnabled &&
           a.lodStyle == b.lodStyle &&
           roughlyEqual(a.lodDistanceKm, b.lodDistanceKm, 0.12f) &&
           a.lodTreeQuality == b.lodTreeQuality &&
           a.shadowQuality == b.shadowQuality &&
           roughlyEqual(a.grassDistanceM, b.grassDistanceM, 5.0f) &&
           a.fogDensity == b.fogDensity;
}

[[nodiscard]] bool extractJsonNumber(std::string_view json, std::string_view key, f64& outVal) noexcept {
    const std::string needle = std::string("\"") + std::string(key) + "\"";
    const std::size_t kPos = json.find(needle);
    if (kPos == std::string_view::npos) {
        return false;
    }
    const std::size_t colon = json.find(':', kPos + needle.size());
    if (colon == std::string_view::npos) {
        return false;
    }
    std::size_t pos = colon + 1U;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
        ++pos;
    }
    if (pos >= json.size()) {
        return false;
    }
    try {
        std::size_t consumed = 0U;
        const std::string tail(json.substr(pos, std::min<std::size_t>(32U, json.size() - pos)));
        const f64 v = std::stod(tail, &consumed);
        if (consumed == 0U || !std::isfinite(v)) {
            return false;
        }
        outVal = v;
        return true;
    } catch (...) {
        return false;
    }
}

[[nodiscard]] bool extractJsonBool(std::string_view json, std::string_view key, bool& outVal) noexcept {
    const std::string needle = std::string("\"") + std::string(key) + "\"";
    const std::size_t kPos = json.find(needle);
    if (kPos == std::string_view::npos) {
        return false;
    }
    const std::size_t colon = json.find(':', kPos + needle.size());
    if (colon == std::string_view::npos) {
        return false;
    }
    std::size_t pos = colon + 1U;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
        ++pos;
    }
    if (json.substr(pos, 4U) == "true") {
        outVal = true;
        return true;
    }
    if (json.substr(pos, 5U) == "false") {
        outVal = false;
        return true;
    }
    return false;
}

} // namespace

GraphicsSettings makeGraphicsPreset(GraphicsPreset preset) noexcept {
    GraphicsSettings s{};
    switch (preset) {
        case GraphicsPreset::Low:
            s.preset = GraphicsPreset::Low;
            s.renderDistanceChunks = 8;
            s.lodEnabled = true;
            s.lodStyle = LodStyle::Smooth;
            s.lodDistanceKm = 2.0f;
            s.lodTreeQuality = LodTreeQuality::Off;
            s.shadowQuality = ShadowQuality::Low;
            s.grassDistanceM = 120.0f;
            s.fogDensity = FogDensity::Subtle;
            break;
        case GraphicsPreset::Medium:
            s.preset = GraphicsPreset::Medium;
            s.renderDistanceChunks = 12;
            s.lodEnabled = true;
            s.lodStyle = LodStyle::Smooth;
            s.lodDistanceKm = 4.0f;
            s.lodTreeQuality = LodTreeQuality::Low;
            s.shadowQuality = ShadowQuality::Medium;
            s.grassDistanceM = 200.0f;
            s.fogDensity = FogDensity::Normal;
            break;
        case GraphicsPreset::High:
        case GraphicsPreset::Custom:
            s.preset = GraphicsPreset::High;
            s.renderDistanceChunks = 14;
            s.lodEnabled = true;
            s.lodStyle = LodStyle::Smooth;
            s.lodDistanceKm = 6.0f;
            s.lodTreeQuality = LodTreeQuality::High;
            s.shadowQuality = ShadowQuality::Medium;
            s.grassDistanceM = 280.0f;
            s.fogDensity = FogDensity::Normal;
            break;
        case GraphicsPreset::Ultra:
            s.preset = GraphicsPreset::Ultra;
            s.renderDistanceChunks = 20;
            s.lodEnabled = true;
            s.lodStyle = LodStyle::Smooth;
            s.lodDistanceKm = 10.0f;
            s.lodTreeQuality = LodTreeQuality::High;
            s.shadowQuality = ShadowQuality::High;
            s.grassDistanceM = 400.0f;
            s.fogDensity = FogDensity::Rich;
            break;
    }
    return s;
}

GraphicsPreset detectGraphicsPreset(const GraphicsSettings& settings) noexcept {
    constexpr GraphicsPreset kPresets[4] = {
        GraphicsPreset::Low,
        GraphicsPreset::Medium,
        GraphicsPreset::High,
        GraphicsPreset::Ultra,
    };
    for (const GraphicsPreset p : kPresets) {
        if (matchesCoreFields(settings, makeGraphicsPreset(p))) {
            return p;
        }
    }
    return GraphicsPreset::Custom;
}

void sanitizeGraphicsSettings(GraphicsSettings& s) noexcept {
    s.renderDistanceChunks = std::clamp(s.renderDistanceChunks, 8, 24);
    if (static_cast<u8>(s.lodStyle) > static_cast<u8>(LodStyle::VoxelStepped)) {
        s.lodStyle = LodStyle::Smooth;
    }
    s.lodDistanceKm = std::clamp(std::isfinite(s.lodDistanceKm) ? s.lodDistanceKm : 6.0f, 1.5f, 10.0f);
    // Snap to clean 0.5 km steps
    s.lodDistanceKm = std::round(s.lodDistanceKm * 2.0f) * 0.5f;
    if (static_cast<u8>(s.lodTreeQuality) > static_cast<u8>(LodTreeQuality::High)) {
        s.lodTreeQuality = LodTreeQuality::High;
    }
    if (static_cast<u8>(s.shadowQuality) > static_cast<u8>(ShadowQuality::High)) {
        s.shadowQuality = ShadowQuality::Medium;
    }
    s.grassDistanceM = std::clamp(std::isfinite(s.grassDistanceM) ? s.grassDistanceM : 280.0f, 80.0f, 440.0f);
    s.grassDistanceM = std::round(s.grassDistanceM / 10.0f) * 10.0f;
    s.fovDeg = std::clamp(std::isfinite(s.fovDeg) ? s.fovDeg : 75.0f, 55.0f, 105.0f);
    s.fovDeg = std::round(s.fovDeg);
    if (static_cast<u8>(s.fogDensity) > static_cast<u8>(FogDensity::Rich)) {
        s.fogDensity = FogDensity::Normal;
    }
    if (static_cast<u8>(s.vsync) > static_cast<u8>(VsyncMode::On)) {
        s.vsync = VsyncMode::Off;
    }
    if (static_cast<u8>(s.displayMode) > static_cast<u8>(WindowDisplayMode::Fullscreen)) {
        s.displayMode = WindowDisplayMode::Windowed;
    }
    s.preset = detectGraphicsPreset(s);
}

std::string_view graphicsPresetLabel(GraphicsPreset preset) noexcept {
    switch (preset) {
        case GraphicsPreset::Low:    return "LOW";
        case GraphicsPreset::Medium: return "MEDIUM";
        case GraphicsPreset::High:   return "HIGH";
        case GraphicsPreset::Ultra:  return "ULTRA";
        case GraphicsPreset::Custom: return "CUSTOM";
    }
    return "HIGH";
}

std::string_view lodStyleLabel(LodStyle style) noexcept {
    switch (style) {
        case LodStyle::Smooth:       return "SMOOTH";
        case LodStyle::VoxelStepped: return "VOXEL";
    }
    return "SMOOTH";
}

std::string_view lodTreeQualityLabel(LodTreeQuality quality) noexcept {
    switch (quality) {
        case LodTreeQuality::Off:  return "OFF";
        case LodTreeQuality::Low:  return "LOW";
        case LodTreeQuality::High: return "HIGH";
    }
    return "HIGH";
}

std::string_view shadowQualityLabel(ShadowQuality quality) noexcept {
    switch (quality) {
        case ShadowQuality::Off:    return "OFF";
        case ShadowQuality::Low:    return "LOW (1024)";
        case ShadowQuality::Medium: return "MED (2048)";
        case ShadowQuality::High:   return "HIGH (4096)";
    }
    return "MED (2048)";
}

std::string_view fogDensityLabel(FogDensity density) noexcept {
    switch (density) {
        case FogDensity::Off:    return "OFF";
        case FogDensity::Subtle: return "SUBTLE";
        case FogDensity::Normal: return "NORMAL";
        case FogDensity::Rich:   return "RICH";
    }
    return "NORMAL";
}

std::string_view vsyncModeLabel(VsyncMode mode) noexcept {
    switch (mode) {
        case VsyncMode::Off:      return "OFF";
        case VsyncMode::Adaptive: return "ADAPTIVE";
        case VsyncMode::On:       return "ON";
    }
    return "OFF";
}

std::string_view displayModeLabel(WindowDisplayMode mode) noexcept {
    switch (mode) {
        case WindowDisplayMode::Windowed:   return "WINDOWED";
        case WindowDisplayMode::Borderless: return "BORDERLESS";
        case WindowDisplayMode::Fullscreen: return "FULLSCREEN";
    }
    return "WINDOWED";
}

GraphicsSettings loadGraphicsSettings(const std::filesystem::path& filePath) {
    GraphicsSettings out = makeGraphicsPreset(GraphicsPreset::High);
    std::ifstream ifs(filePath);
    if (!ifs.is_open()) {
        sanitizeGraphicsSettings(out);
        return out;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    const std::string content = oss.str();

    f64 num = 0.0;
    bool flag = false;
    if (extractJsonNumber(content, "renderDistanceChunks", num)) {
        out.renderDistanceChunks = static_cast<i32>(std::llround(num));
    }
    if (extractJsonBool(content, "lodEnabled", flag)) {
        out.lodEnabled = flag;
    }
    if (extractJsonNumber(content, "lodStyle", num)) {
        out.lodStyle = static_cast<LodStyle>(std::clamp<i32>(static_cast<i32>(std::llround(num)), 0, 1));
    }
    if (extractJsonNumber(content, "lodDistanceKm", num)) {
        out.lodDistanceKm = static_cast<f32>(num);
    }
    if (extractJsonNumber(content, "lodTreeQuality", num)) {
        out.lodTreeQuality = static_cast<LodTreeQuality>(std::clamp<i32>(static_cast<i32>(std::llround(num)), 0, 2));
    }
    if (extractJsonNumber(content, "shadowQuality", num)) {
        out.shadowQuality = static_cast<ShadowQuality>(std::clamp<i32>(static_cast<i32>(std::llround(num)), 0, 3));
    }
    if (extractJsonNumber(content, "grassDistanceM", num)) {
        out.grassDistanceM = static_cast<f32>(num);
    }
    if (extractJsonNumber(content, "fovDeg", num)) {
        out.fovDeg = static_cast<f32>(num);
    }
    if (extractJsonNumber(content, "fogDensity", num)) {
        out.fogDensity = static_cast<FogDensity>(std::clamp<i32>(static_cast<i32>(std::llround(num)), 0, 3));
    }
    if (extractJsonNumber(content, "vsync", num)) {
        out.vsync = static_cast<VsyncMode>(std::clamp<i32>(static_cast<i32>(std::llround(num)), 0, 2));
    }
    if (extractJsonNumber(content, "displayMode", num)) {
        out.displayMode = static_cast<WindowDisplayMode>(std::clamp<i32>(static_cast<i32>(std::llround(num)), 0, 2));
    }

    sanitizeGraphicsSettings(out);
    return out;
}

bool saveGraphicsSettings(const std::filesystem::path& filePath, const GraphicsSettings& input) {
    GraphicsSettings s = input;
    sanitizeGraphicsSettings(s);

    std::error_code ec;
    if (filePath.has_parent_path()) {
        std::filesystem::create_directories(filePath.parent_path(), ec);
    }
    const std::filesystem::path tmpPath = filePath.string() + ".tmp";
    {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            return false;
        }
        char buf[1024];
        const int len = std::snprintf(
            buf,
            sizeof(buf),
            "{\n"
            "  \"version\": 1,\n"
            "  \"preset\": %u,\n"
            "  \"renderDistanceChunks\": %d,\n"
            "  \"lodEnabled\": %s,\n"
            "  \"lodStyle\": %u,\n"
            "  \"lodDistanceKm\": %.1f,\n"
            "  \"lodTreeQuality\": %u,\n"
            "  \"shadowQuality\": %u,\n"
            "  \"grassDistanceM\": %.0f,\n"
            "  \"fovDeg\": %.0f,\n"
            "  \"fogDensity\": %u,\n"
            "  \"vsync\": %u,\n"
            "  \"displayMode\": %u\n"
            "}\n",
            static_cast<unsigned>(s.preset),
            s.renderDistanceChunks,
            s.lodEnabled ? "true" : "false",
            static_cast<unsigned>(s.lodStyle),
            static_cast<double>(s.lodDistanceKm),
            static_cast<unsigned>(s.lodTreeQuality),
            static_cast<unsigned>(s.shadowQuality),
            static_cast<double>(s.grassDistanceM),
            static_cast<double>(s.fovDeg),
            static_cast<unsigned>(s.fogDensity),
            static_cast<unsigned>(s.vsync),
            static_cast<unsigned>(s.displayMode));
        if (len <= 0) {
            return false;
        }
        ofs.write(buf, static_cast<std::streamsize>(len));
        ofs.flush();
        if (!ofs.good()) {
            return false;
        }
    }
    std::filesystem::rename(tmpPath, filePath, ec);
    if (ec) {
        std::filesystem::remove(filePath, ec);
        ec.clear();
        std::filesystem::rename(tmpPath, filePath, ec);
        return !ec;
    }
    return true;
}

} // namespace voxel
