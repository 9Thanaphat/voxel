#pragma once

#include "core/Types.hpp"

#include <atomic>
#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace voxel {

/// Lightweight, thread-safe localhost TCP JSON bridge (`127.0.0.1:25580` by default)
/// allowing an external MCP server (e.g. `tools/voxel_mcp_server.py`) to inspect and
/// control the live Voxel Engine safely on the main thread.
class McpBridge {
public:
    using CommandHandler = std::function<std::string(const std::string& requestJson)>;

    explicit McpBridge(u16 port = 25580U);
    ~McpBridge() noexcept;

    McpBridge(const McpBridge&) = delete;
    McpBridge& operator=(const McpBridge&) = delete;
    McpBridge(McpBridge&&) = delete;
    McpBridge& operator=(McpBridge&&) = delete;

    [[nodiscard]] bool isListening() const noexcept { return listening_.load(std::memory_order_relaxed); }
    [[nodiscard]] u16 port() const noexcept { return port_; }

    /// Called once per frame on the MAIN thread to execute queued MCP commands safely.
    void drainPending(const CommandHandler& handler, std::size_t maxPerFrame = 8U);

private:
    struct PendingRequest {
        std::string payload;
        std::promise<std::string> response;
    };

    void serverLoop(std::stop_token stopToken);

    u16 port_ = 25580U;
    std::atomic<bool> listening_{false};
    std::mutex queueMutex_;
    std::deque<PendingRequest> pending_;
    std::jthread worker_;
};

namespace mcpjson {

/// Escapes a raw string into a valid JSON string literal (including surrounding quotes).
[[nodiscard]] std::string quote(std::string_view s);

/// Extracts a string field `"key": "value"` from a flat or nested JSON object.
[[nodiscard]] std::optional<std::string> getString(std::string_view json, std::string_view key);

/// Extracts an integer field `"key": 123` (truncating floats if needed).
[[nodiscard]] std::optional<i32> getInt(std::string_view json, std::string_view key);

/// Extracts a floating-point field `"key": 12.34`.
[[nodiscard]] std::optional<f64> getDouble(std::string_view json, std::string_view key);

/// Extracts a boolean field `"key": true|false`.
[[nodiscard]] std::optional<bool> getBool(std::string_view json, std::string_view key);

} // namespace mcpjson

} // namespace voxel
