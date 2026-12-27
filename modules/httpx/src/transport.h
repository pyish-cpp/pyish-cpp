#pragma once

// The HTTP transport: libcurl's multi interface, driven by an asyncio event loop (curl says
// which sockets to watch and when to call it back; the loop does the waiting). It knows
// nothing of httpx's models: a Transfer goes in as a method, URL, header lines and body, and
// comes out as a status line, raw headers and a decoded body, or an error kind.

#include <pyish/asyncio.h>
#include <pyish/httpx.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace pyish::httpx::detail {

// Which httpx exception a failed transfer raises.
enum class error_kind {
    none,
    connect_timeout,
    read_timeout,
    write_timeout,
    pool_timeout,
    connect,
    read,
    write,
    proxy,
    unsupported_protocol,
    local_protocol,
    remote_protocol,
    decoding,
    too_large,
    transport,
    cancelled,
};

// The settings of one transfer that come from the client.
struct TransferSettings {
    bool http1 = true;
    bool http2 = false;
    std::variant<bool, str> verify = true;
    std::optional<std::pair<str, str>> cert;
    std::optional<str> proxy;
    bool trust_env = true;
    Timeout timeout;
    std::optional<std::size_t> max_response_bytes;  // of the decoded body
    Seconds keepalive_expiry = 5.0;
    bool cookies = false;  // the engine's cookie jar is used
};

struct Transfer {
    // In.
    std::string method;
    std::string url;
    std::vector<std::string> header_lines;  // "Name: value", in order
    std::string cookie;                     // the request's Cookie header, merged with the jar
    std::string body;
    TransferSettings settings;

    // Out.
    int status = 0;
    std::string http_version = "HTTP/1.1";
    std::optional<std::string> reason;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string content;
    std::size_t bytes_downloaded = 0;
    std::chrono::duration<double> elapsed{0};
    error_kind error = error_kind::none;
    std::string error_message;

    // Called on the loop's thread when the transfer is done (succeeded or failed).
    std::function<void(Transfer&)> on_done;

    // The engine's state for this transfer.
    struct state;
    std::unique_ptr<state> internal;

    Transfer();
    ~Transfer();
};

struct EngineConfig {
    Limits limits;
    bool http2 = false;
    bool cookies = false;  // keep a cookie jar (a Client's), shared by its transfers
};

class Engine {
public:
    Engine(asyncio::detail::Loop& loop, const EngineConfig& config);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // On the loop's thread. The transfer must stay alive until on_done has run.
    void start(const std::shared_ptr<Transfer>& transfer);
    // Stops a transfer that has not finished; on_done runs with error cancelled.
    void cancel(Transfer& transfer);
    // Stops every transfer (each gets on_done with error cancelled) and releases curl.
    void close();

    asyncio::detail::Loop& loop() const noexcept { return *loop_; }

    struct impl;

private:
    asyncio::detail::Loop* loop_;
    std::unique_ptr<impl> impl_;
};

// What curl can decode, for the Accept-Encoding header ("gzip, deflate", and br and zstd if
// this libcurl was built with them).
const std::string& accept_encoding();

// The libcurl version, for diagnostics.
std::string curl_version();

} // namespace pyish::httpx::detail
