#include "core/McpBridge.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

namespace voxel {

namespace {

#ifdef _WIN32
class UniqueSocket {
public:
    UniqueSocket() noexcept = default;
    explicit UniqueSocket(SOCKET s) noexcept : sock_(s) {}
    ~UniqueSocket() noexcept { reset(); }

    UniqueSocket(const UniqueSocket&) = delete;
    UniqueSocket& operator=(const UniqueSocket&) = delete;

    UniqueSocket(UniqueSocket&& other) noexcept : sock_(other.sock_) {
        other.sock_ = INVALID_SOCKET;
    }
    UniqueSocket& operator=(UniqueSocket&& other) noexcept {
        if (this != &other) {
            reset();
            sock_ = other.sock_;
            other.sock_ = INVALID_SOCKET;
        }
        return *this;
    }

    void reset(SOCKET s = INVALID_SOCKET) noexcept {
        if (sock_ != INVALID_SOCKET) {
            closesocket(sock_);
        }
        sock_ = s;
    }

    [[nodiscard]] SOCKET get() const noexcept { return sock_; }
    [[nodiscard]] explicit operator bool() const noexcept { return sock_ != INVALID_SOCKET; }

private:
    SOCKET sock_ = INVALID_SOCKET;
};

class WsaGuard {
public:
    WsaGuard() noexcept {
        WSADATA wsa{};
        ok_ = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    }
    ~WsaGuard() noexcept {
        if (ok_) {
            WSACleanup();
        }
    }
    WsaGuard(const WsaGuard&) = delete;
    WsaGuard& operator=(const WsaGuard&) = delete;

    [[nodiscard]] bool ok() const noexcept { return ok_; }

private:
    bool ok_ = false;
};
#endif

[[nodiscard]] std::optional<std::size_t> findValueStart(std::string_view json, std::string_view key) noexcept {
    std::string needle;
    needle.reserve(key.size() + 2U);
    needle.push_back('"');
    needle.append(key);
    needle.push_back('"');

    std::size_t pos = 0U;
    while (pos < json.size()) {
        const std::size_t found = json.find(needle, pos);
        if (found == std::string_view::npos) {
            return std::nullopt;
        }
        std::size_t i = found + needle.size();
        while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i]))) {
            ++i;
        }
        if (i < json.size() && json[i] == ':') {
            ++i;
            while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i]))) {
                ++i;
            }
            if (i < json.size()) {
                return i;
            }
        }
        pos = found + needle.size();
    }
    return std::nullopt;
}

} // namespace

McpBridge::McpBridge(u16 port)
    : port_(port) {
    worker_ = std::jthread([this](std::stop_token st) { serverLoop(st); });
}

McpBridge::~McpBridge() noexcept {
    worker_.request_stop();
    if (worker_.joinable()) {
        worker_.join();
    }
    // Fail any unserved promises cleanly on shutdown
    std::scoped_lock lock(queueMutex_);
    while (!pending_.empty()) {
        try {
            pending_.front().response.set_value(R"({"ok":false,"error":"Game shutting down"})");
        } catch (...) {
        }
        pending_.pop_front();
    }
}

void McpBridge::drainPending(const CommandHandler& handler, std::size_t maxPerFrame) {
    for (std::size_t i = 0U; i < maxPerFrame; ++i) {
        std::optional<PendingRequest> req;
        {
            std::scoped_lock lock(queueMutex_);
            if (pending_.empty()) {
                break;
            }
            req.emplace(std::move(pending_.front()));
            pending_.pop_front();
        }
        std::string reply;
        try {
            reply = handler(req->payload);
        } catch (const std::exception& e) {
            reply = std::string(R"({"ok":false,"error":)") + mcpjson::quote(e.what()) + "}";
        } catch (...) {
            reply = R"({"ok":false,"error":"Unhandled exception in MCP command"})";
        }
        try {
            req->response.set_value(std::move(reply));
        } catch (...) {
        }
    }
}

void McpBridge::serverLoop(std::stop_token stopToken) {
#ifdef _WIN32
    WsaGuard wsa;
    if (!wsa.ok()) {
        std::fprintf(stderr, "[MCP] WSAStartup failed\n");
        return;
    }

    UniqueSocket listenSock(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!listenSock) {
        std::fprintf(stderr, "[MCP] socket() failed\n");
        return;
    }

    int opt = 1;
    setsockopt(listenSock.get(), SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port_);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (bind(listenSock.get(), reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        std::fprintf(stderr, "[MCP] Failed to bind 127.0.0.1:%u (port may be in use)\n", static_cast<unsigned>(port_));
        return;
    }

    if (listen(listenSock.get(), 8) == SOCKET_ERROR) {
        std::fprintf(stderr, "[MCP] listen() failed on port %u\n", static_cast<unsigned>(port_));
        return;
    }

    listening_.store(true, std::memory_order_relaxed);
    std::printf("[MCP] Bridge listening on 127.0.0.1:%u\n", static_cast<unsigned>(port_));

    while (!stopToken.stop_requested()) {
        fd_set readSet{};
        FD_ZERO(&readSet);
        FD_SET(listenSock.get(), &readSet);

        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 80000; // 80ms poll so shutdown is responsive

        const int ready = select(0, &readSet, nullptr, nullptr, &tv);
        if (ready <= 0) {
            continue;
        }

        UniqueSocket client(accept(listenSock.get(), nullptr, nullptr));
        if (!client) {
            continue;
        }

        const DWORD timeoutMs = 4000U;
        setsockopt(client.get(), SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
        setsockopt(client.get(), SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

        // Read newline-delimited JSON request (up to 1 MiB)
        std::string request;
        request.reserve(1024U);
        char buf[4096];
        constexpr std::size_t kMaxRequestBytes = 1024U * 1024U;
        while (request.size() < kMaxRequestBytes) {
            const int n = recv(client.get(), buf, sizeof(buf), 0);
            if (n <= 0) {
                break;
            }
            request.append(buf, static_cast<std::size_t>(n));
            const std::size_t nl = request.find('\n');
            if (nl != std::string::npos) {
                request.resize(nl);
                break;
            }
        }

        if (request.empty()) {
            continue;
        }

        std::promise<std::string> prom;
        std::future<std::string> fut = prom.get_future();
        {
            std::scoped_lock lock(queueMutex_);
            pending_.push_back(PendingRequest{std::move(request), std::move(prom)});
        }

        std::string reply;
        if (fut.wait_for(std::chrono::seconds(4)) == std::future_status::ready) {
            reply = fut.get();
        } else {
            reply = R"({"ok":false,"error":"Main thread timed out handling MCP command"})";
        }
        reply.push_back('\n');

        std::size_t totalSent = 0U;
        while (totalSent < reply.size()) {
            const int sent = send(
                client.get(),
                reply.data() + totalSent,
                static_cast<int>(reply.size() - totalSent),
                0);
            if (sent <= 0) {
                break;
            }
            totalSent += static_cast<std::size_t>(sent);
        }
    }

    listening_.store(false, std::memory_order_relaxed);
#else
    (void)stopToken;
#endif
}

namespace mcpjson {

std::string quote(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 4U);
    out.push_back('"');
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        switch (ch) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20U) {
                    char hex[8]{};
                    std::snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned>(c));
                    out += hex;
                } else {
                    out.push_back(ch);
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

std::optional<std::string> getString(std::string_view json, std::string_view key) {
    const auto startOpt = findValueStart(json, key);
    if (!startOpt.has_value()) {
        return std::nullopt;
    }
    std::size_t i = *startOpt;
    if (i >= json.size() || json[i] != '"') {
        return std::nullopt;
    }
    ++i;
    std::string out;
    while (i < json.size()) {
        const char ch = json[i++];
        if (ch == '"') {
            return out;
        }
        if (ch == '\\' && i < json.size()) {
            const char esc = json[i++];
            switch (esc) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                default:   out.push_back(esc); break;
            }
        } else {
            out.push_back(ch);
        }
    }
    return std::nullopt;
}

std::optional<f64> getDouble(std::string_view json, std::string_view key) {
    const auto startOpt = findValueStart(json, key);
    if (!startOpt.has_value()) {
        return std::nullopt;
    }
    const std::size_t start = *startOpt;
    if (start >= json.size()) {
        return std::nullopt;
    }
    const char c0 = json[start];
    if (c0 != '-' && c0 != '+' && !std::isdigit(static_cast<unsigned char>(c0))) {
        return std::nullopt;
    }
    std::string tmp(json.substr(start, std::min<std::size_t>(48U, json.size() - start)));
    char* endPtr = nullptr;
    const f64 val = std::strtod(tmp.c_str(), &endPtr);
    if (endPtr == tmp.c_str()) {
        return std::nullopt;
    }
    return val;
}

std::optional<i32> getInt(std::string_view json, std::string_view key) {
    const auto d = getDouble(json, key);
    if (!d.has_value()) {
        return std::nullopt;
    }
    return static_cast<i32>(*d);
}

std::optional<bool> getBool(std::string_view json, std::string_view key) {
    const auto startOpt = findValueStart(json, key);
    if (!startOpt.has_value()) {
        return std::nullopt;
    }
    const std::string_view rest = json.substr(*startOpt);
    if (rest.starts_with("true")) {
        return true;
    }
    if (rest.starts_with("false")) {
        return false;
    }
    return std::nullopt;
}

} // namespace mcpjson

} // namespace voxel
