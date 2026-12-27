// libcurl's multi interface on an asyncio event loop.
//
// curl reports the sockets it wants watched (CURLMOPT_SOCKETFUNCTION) and when it next needs
// a call (CURLMOPT_TIMERFUNCTION); the loop watches and calls curl_multi_socket_action. Each
// transfer also has httpx's timeouts, measured per phase: waiting for a connection from the
// pool (until curl starts resolving or opens a socket), connecting (until the request can be
// sent), writing the body, and reading (the time since bytes last arrived).
#include "transport.h"

#include <curl/curl.h>

#include <algorithm>
#include <charconv>
#include <cstring>
#include <mutex>
#include <unordered_set>

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace pyish::httpx::detail {

namespace {

using Loop = asyncio::detail::Loop;
using clock = std::chrono::steady_clock;

void global_init() {
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

enum class phase { pool, connect, write, read };

} // namespace

struct Transfer::state {
    Engine::impl* engine = nullptr;
    CURL* easy = nullptr;
    curl_slist* headers = nullptr;
    char error_buffer[CURL_ERROR_SIZE] = {};
    phase current = phase::pool;
    clock::time_point started;
    clock::time_point phase_started;
    clock::time_point last_activity;
    std::size_t body_sent = 0;
    bool in_body = false;
    bool too_large = false;  // stopped by max_response_bytes
    Loop::Timer timer;
    std::shared_ptr<Transfer> self;  // keeps the transfer alive while curl has it
};

Transfer::Transfer() = default;
Transfer::~Transfer() = default;

struct Engine::impl {
    Engine* owner;
    Loop* loop;
    EngineConfig config;
    CURLM* multi = nullptr;
    CURLSH* share = nullptr;
    std::vector<CURL*> idle;
    Loop::Timer curl_timer;
    std::unordered_set<Transfer*> active;
    std::vector<Transfer*> to_stop;  // HTTP/2 transfers over their limit; see too_large
    bool closed = false;

    impl(Engine* o, Loop* l, const EngineConfig& c) : owner(o), loop(l), config(c) {
        global_init();
        multi = curl_multi_init();
        curl_multi_setopt(multi, CURLMOPT_SOCKETFUNCTION, &impl::socket_cb);
        curl_multi_setopt(multi, CURLMOPT_SOCKETDATA, this);
        curl_multi_setopt(multi, CURLMOPT_TIMERFUNCTION, &impl::timer_cb);
        curl_multi_setopt(multi, CURLMOPT_TIMERDATA, this);
        curl_multi_setopt(multi, CURLMOPT_PIPELINING, static_cast<long>(CURLPIPE_MULTIPLEX));
        const Limits& limits = config.limits;
        curl_multi_setopt(multi, CURLMOPT_MAX_TOTAL_CONNECTIONS, static_cast<long>(limits.max_connections.value_or(0)));
        curl_multi_setopt(multi, CURLMOPT_MAXCONNECTS, static_cast<long>(limits.max_keepalive_connections.value_or(10000)));
        if (config.cookies) {
            share = curl_share_init();
            curl_share_setopt(share, CURLSHOPT_SHARE, CURL_LOCK_DATA_COOKIE);
        }
    }

    ~impl() { close(); }

    void close() {
        if (closed) return;
        closed = true;
        curl_timer.cancel();
        std::vector<Transfer*> running(active.begin(), active.end());
        for (Transfer* t : running) {
            curl_multi_remove_handle(multi, t->internal->easy);
            finish(*t, error_kind::cancelled, "the client was closed");
        }
        for (CURL* e : idle) curl_easy_cleanup(e);
        idle.clear();
        curl_multi_cleanup(multi);
        multi = nullptr;
        if (share) curl_share_cleanup(share);
        share = nullptr;
    }

    // ——— curl's multi callbacks ———

    static int socket_cb(CURL*, curl_socket_t s, int what, void* userp, void*) {
        auto* self = static_cast<impl*>(userp);
        if (what == CURL_POLL_REMOVE) {
            self->loop->unwatch(static_cast<int>(s));
        } else {
            const int events = (what & CURL_POLL_IN ? Loop::READ : 0) | (what & CURL_POLL_OUT ? Loop::WRITE : 0);
            self->loop->watch(static_cast<int>(s), events, [self, s](int ev) { self->action(s, ev); });
        }
        return 0;
    }

    static int timer_cb(CURLM*, long timeout_ms, void* userp) {
        auto* self = static_cast<impl*>(userp);
        self->curl_timer.cancel();
        if (timeout_ms >= 0) {
            self->curl_timer = self->loop->call_later(static_cast<double>(timeout_ms) / 1000.0,
                                                      [self] { self->action(CURL_SOCKET_TIMEOUT, 0); });
        }
        return 0;
    }

    void action(curl_socket_t s, int events) {
        if (closed) return;
        const int flags = (events & Loop::READ ? CURL_CSELECT_IN : 0) | (events & Loop::WRITE ? CURL_CSELECT_OUT : 0);
        int running = 0;
        curl_multi_socket_action(multi, s, flags, &running);
        if (!to_stop.empty()) stop_too_large();
        check_done();
    }

    void check_done() {
        int left = 0;
        while (CURLMsg* m = curl_multi_info_read(multi, &left)) {
            if (m->msg != CURLMSG_DONE) continue;
            Transfer* t = nullptr;
            curl_easy_getinfo(m->easy_handle, CURLINFO_PRIVATE, &t);
            const CURLcode rc = m->data.result;
            curl_multi_remove_handle(multi, m->easy_handle);
            if (t->internal->too_large) {
                finish_too_large(*t);
            } else if (rc == CURLE_OK) {
                long code = 0;
                curl_easy_getinfo(m->easy_handle, CURLINFO_RESPONSE_CODE, &code);
                t->status = static_cast<int>(code);
                curl_off_t downloaded = 0;
                curl_easy_getinfo(m->easy_handle, CURLINFO_SIZE_DOWNLOAD_T, &downloaded);
                t->bytes_downloaded = static_cast<std::size_t>(downloaded);
                finish(*t, error_kind::none, {});
            } else {
                const char* detail = t->internal->error_buffer[0] ? t->internal->error_buffer : curl_easy_strerror(rc);
                finish(*t, map_error(rc, t->internal->current), detail);
            }
        }
    }

    // From a curl callback: the body is over the limit. Returns what the callback should.
    // Failing the callback makes curl stop there and close the connection, which is right for
    // HTTP/1; in HTTP/2 that would fail every request on the connection. There the callback
    // succeeds, dropping the data, and the transfer is removed (resetting its stream) as soon
    // as curl has returned.
    static size_t too_large(Transfer& t, size_t len) {
        const bool first = !t.internal->too_large;
        t.internal->too_large = true;
        if (t.http_version.rfind("HTTP/1", 0) == 0) return 0;
        if (first) t.internal->engine->to_stop.push_back(&t);
        return len;
    }

    void stop_too_large() {
        for (Transfer* t : std::exchange(to_stop, {})) {
            if (!active.count(t) || !t->internal->too_large) continue;  // finished meanwhile
            curl_multi_remove_handle(multi, t->internal->easy);
            finish_too_large(*t);
        }
    }

    void finish_too_large(Transfer& t) {
        t.content = std::string();
        finish(t, error_kind::too_large, "Response body is larger than max_response_bytes (" +
               std::to_string(*t.settings.max_response_bytes) + " bytes).");
    }

    static error_kind map_error(CURLcode rc, phase p) {
        switch (rc) {
        case CURLE_COULDNT_RESOLVE_HOST:
        case CURLE_COULDNT_CONNECT:
        case CURLE_SSL_CONNECT_ERROR:
        case CURLE_PEER_FAILED_VERIFICATION:
        case CURLE_SSL_CERTPROBLEM:
        case CURLE_SSL_CIPHER:
        case CURLE_SSL_CACERT_BADFILE:
        case CURLE_SSL_ISSUER_ERROR:
        case CURLE_SSL_PINNEDPUBKEYNOTMATCH:
        case CURLE_SSL_INVALIDCERTSTATUS:
        case CURLE_SSL_ENGINE_NOTFOUND:
        case CURLE_SSL_ENGINE_SETFAILED:
        case CURLE_SSL_ENGINE_INITFAILED:
        case CURLE_SSL_CRL_BADFILE:
        case CURLE_USE_SSL_FAILED:
            return error_kind::connect;
        case CURLE_COULDNT_RESOLVE_PROXY:
        case CURLE_PROXY:
            return error_kind::proxy;
        case CURLE_OPERATION_TIMEDOUT:
            return p == phase::pool ? error_kind::pool_timeout
                : p == phase::connect ? error_kind::connect_timeout
                : p == phase::write ? error_kind::write_timeout
                                    : error_kind::read_timeout;
        case CURLE_SEND_ERROR:
            return error_kind::write;
        case CURLE_RECV_ERROR:
            return error_kind::read;
        case CURLE_GOT_NOTHING:
        case CURLE_PARTIAL_FILE:
        case CURLE_WEIRD_SERVER_REPLY:
        case CURLE_HTTP2:
        case CURLE_HTTP2_STREAM:
        case CURLE_HTTP3:
        case CURLE_TOO_MANY_REDIRECTS:
            return error_kind::remote_protocol;
        case CURLE_BAD_CONTENT_ENCODING:
            return error_kind::decoding;
        case CURLE_UNSUPPORTED_PROTOCOL:
            return error_kind::unsupported_protocol;
        case CURLE_URL_MALFORMAT:
            return error_kind::local_protocol;
        default:
            return error_kind::transport;
        }
    }

    // ——— Transfers ———

    void finish(Transfer& t, error_kind error, std::string message) {
        Transfer::state& s = *t.internal;
        s.timer.cancel();
        active.erase(&t);
        t.error = error;
        t.error_message = std::move(message);
        t.elapsed = clock::now() - s.started;
        if (s.headers) curl_slist_free_all(s.headers);
        s.headers = nullptr;
        if (s.easy) {
            if (closed || idle.size() >= 64) {
                curl_easy_cleanup(s.easy);
            } else {
                curl_easy_reset(s.easy);
                idle.push_back(s.easy);
            }
            s.easy = nullptr;
        }
        std::shared_ptr<Transfer> keep = std::move(s.self);
        if (t.on_done) {
            auto done = std::move(t.on_done);
            done(t);
        }
    }

    // Arms the timer for the current phase's timeout.
    void arm(Transfer& t) {
        Transfer::state& s = *t.internal;
        s.timer.cancel();
        const Seconds limit = phase_limit(t);
        if (!limit) return;
        const clock::time_point base = s.current == phase::read || s.current == phase::write ? s.last_activity : s.phase_started;
        const auto deadline = base + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(*limit));
        s.timer = loop->call_at(deadline, [this, tp = &t] { on_timer(*tp); });
    }

    static Seconds phase_limit(const Transfer& t) {
        const Timeout& to = t.settings.timeout;
        switch (t.internal->current) {
        case phase::pool: return to.pool;
        case phase::connect: return to.connect;
        case phase::write: return to.write;
        case phase::read: return to.read;
        }
        return std::nullopt;
    }

    void on_timer(Transfer& t) {
        Transfer::state& s = *t.internal;
        const Seconds limit = phase_limit(t);
        if (!limit) return;
        if (s.current == phase::read || s.current == phase::write) {
            // Activity since the timer was set moves the deadline; re-arm for the rest.
            const auto deadline = s.last_activity + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(*limit));
            if (clock::now() < deadline) {
                s.timer = loop->call_at(deadline, [this, tp = &t] { on_timer(*tp); });
                return;
            }
        }
        const error_kind kind = s.current == phase::pool ? error_kind::pool_timeout
            : s.current == phase::connect ? error_kind::connect_timeout
            : s.current == phase::write ? error_kind::write_timeout
                                        : error_kind::read_timeout;
        curl_multi_remove_handle(multi, s.easy);
        finish(t, kind, "timed out");
    }

    void enter(Transfer& t, phase p) {
        Transfer::state& s = *t.internal;
        if (s.current >= p) return;
        s.current = p;
        s.phase_started = s.last_activity = clock::now();
        arm(t);
    }

    // ——— curl's easy callbacks ———

    // Whether the headers just received announce a body over the limit. A compressed body's
    // length says nothing certain about its decoded size, so write_cb alone judges those.
    static bool declares_too_much(const Transfer& t) {
        if (!t.settings.max_response_bytes || t.method == "HEAD") return false;
        long code = 0;
        curl_easy_getinfo(t.internal->easy, CURLINFO_RESPONSE_CODE, &code);
        if (code < 200 || code == 204 || code == 304) return false;  // no body, whatever they say
        const std::string* length = nullptr;
        for (const auto& [name, value] : t.headers) {
            if (curl_strequal(name.c_str(), "content-encoding") || curl_strequal(name.c_str(), "transfer-encoding")) return false;
            if (curl_strequal(name.c_str(), "content-length")) length = &value;
        }
        if (!length) return false;
        std::size_t n = 0;
        const auto [end, ec] = std::from_chars(length->data(), length->data() + length->size(), n);
        return ec == std::errc::result_out_of_range || (ec == std::errc() && n > *t.settings.max_response_bytes);
    }

    static size_t header_cb(char* buffer, size_t size, size_t n, void* userdata) {
        auto* t = static_cast<Transfer*>(userdata);
        const size_t len = size * n;
        Transfer::state& s = *t->internal;
        s.last_activity = clock::now();
        if (s.current < phase::read) s.engine->enter(*t, phase::read);
        std::string_view line(buffer, len);
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.remove_suffix(1);
        if (s.in_body) return len;  // trailers
        if (line.rfind("HTTP/", 0) == 0) {
            // A status line starts a new response (after 1xx ones).
            t->headers.clear();
            const std::size_t sp = line.find(' ');
            t->http_version = std::string(line.substr(0, sp));
            if (t->http_version == "HTTP/2.0") t->http_version = "HTTP/2";
            t->reason.reset();
            if (t->http_version.rfind("HTTP/1", 0) == 0 && sp != std::string_view::npos) {
                const std::size_t sp2 = line.find(' ', sp + 1);
                t->reason = sp2 == std::string_view::npos ? std::string() : std::string(line.substr(sp2 + 1));
            }
            return len;
        }
        if (line.empty()) {
            return declares_too_much(*t) ? too_large(*t, len) : len;
        }
        if ((line[0] == ' ' || line[0] == '\t') && !t->headers.empty()) {
            std::size_t a = line.find_first_not_of(" \t");
            if (a != std::string_view::npos) t->headers.back().second += " " + std::string(line.substr(a));
            return len;
        }
        const std::size_t colon = line.find(':');
        if (colon == std::string_view::npos) return len;
        std::string_view value = line.substr(colon + 1);
        while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
        while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) value.remove_suffix(1);
        t->headers.emplace_back(std::string(line.substr(0, colon)), std::string(value));
        return len;
    }

    static size_t write_cb(char* buffer, size_t size, size_t n, void* userdata) {
        auto* t = static_cast<Transfer*>(userdata);
        const size_t len = size * n;
        t->internal->last_activity = clock::now();
        t->internal->in_body = true;
        const auto& limit = t->settings.max_response_bytes;
        if (limit && (t->internal->too_large || len > *limit - t->content.size())) return too_large(*t, len);
        t->content.append(buffer, len);
        return len;
    }

    static size_t read_cb(char* buffer, size_t size, size_t n, void* userdata) {
        auto* t = static_cast<Transfer*>(userdata);
        Transfer::state& s = *t->internal;
        const size_t take = std::min(size * n, t->body.size() - s.body_sent);
        std::memcpy(buffer, t->body.data() + s.body_sent, take);
        s.body_sent += take;
        s.last_activity = clock::now();
        if (s.body_sent == t->body.size()) s.engine->enter(*t, phase::read);
        return take;
    }

    static int prereq_cb(void* clientp, char*, char*, int, int) {
        auto* t = static_cast<Transfer*>(clientp);
        t->internal->engine->enter(*t, t->body.empty() ? phase::read : phase::write);
        return CURL_PREREQFUNC_OK;
    }

    static int resolver_start_cb(void*, void*, void* userdata) {
        auto* t = static_cast<Transfer*>(userdata);
        t->internal->engine->enter(*t, phase::connect);
        return 0;
    }

    static curl_socket_t opensocket_cb(void* clientp, curlsocktype, curl_sockaddr* address) {
        auto* t = static_cast<Transfer*>(clientp);
        t->internal->engine->enter(*t, phase::connect);
        const curl_socket_t fd = ::socket(address->family, address->socktype, address->protocol);
        if (fd != CURL_SOCKET_BAD) fcntl(fd, F_SETFD, FD_CLOEXEC);
        return fd;
    }

    void start(const std::shared_ptr<Transfer>& tp) {
        Transfer& t = *tp;
        t.internal = std::make_unique<Transfer::state>();
        Transfer::state& s = *t.internal;
        s.engine = this;
        s.self = tp;
        s.started = s.phase_started = s.last_activity = clock::now();
        if (closed) {
            finish(t, error_kind::cancelled, "the client was closed");
            return;
        }
        if (!idle.empty()) {
            s.easy = idle.back();
            idle.pop_back();
        } else {
            s.easy = curl_easy_init();
        }
        CURL* e = s.easy;
        const TransferSettings& cfg = t.settings;
        curl_easy_setopt(e, CURLOPT_URL, t.url.c_str());
        curl_easy_setopt(e, CURLOPT_PRIVATE, &t);
        curl_easy_setopt(e, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(e, CURLOPT_PATH_AS_IS, 1L);
#if LIBCURL_VERSION_NUM >= 0x075500  // 7.85
        curl_easy_setopt(e, CURLOPT_PROTOCOLS_STR, "http,https");
#else
        curl_easy_setopt(e, CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
        curl_easy_setopt(e, CURLOPT_FOLLOWLOCATION, 0L);
        curl_easy_setopt(e, CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
        curl_easy_setopt(e, CURLOPT_ERRORBUFFER, s.error_buffer);
        curl_easy_setopt(e, CURLOPT_BUFFERSIZE, 128L * 1024);
        long version = CURL_HTTP_VERSION_1_1;
        if (cfg.http2) version = cfg.http1 ? CURL_HTTP_VERSION_2TLS : CURL_HTTP_VERSION_2_PRIOR_KNOWLEDGE;
        curl_easy_setopt(e, CURLOPT_HTTP_VERSION, version);
        if (cfg.http2) curl_easy_setopt(e, CURLOPT_PIPEWAIT, 1L);
        // Decoding needs CURLOPT_ACCEPT_ENCODING; the header itself is the request's.
        curl_easy_setopt(e, CURLOPT_ACCEPT_ENCODING, accept_encoding().c_str());
        curl_easy_setopt(e, CURLOPT_HTTP_CONTENT_DECODING, 1L);
        if (std::holds_alternative<bool>(cfg.verify)) {
            const long on = std::get<bool>(cfg.verify) ? 1L : 0L;
            curl_easy_setopt(e, CURLOPT_SSL_VERIFYPEER, on);
            curl_easy_setopt(e, CURLOPT_SSL_VERIFYHOST, on ? 2L : 0L);
        } else {
            curl_easy_setopt(e, CURLOPT_CAINFO, std::get<str>(cfg.verify).utf8_ref().c_str());
        }
        if (cfg.cert) {
            curl_easy_setopt(e, CURLOPT_SSLCERT, cfg.cert->first.utf8_ref().c_str());
            curl_easy_setopt(e, CURLOPT_SSLKEY, cfg.cert->second.utf8_ref().c_str());
        }
        if (cfg.proxy) {
            curl_easy_setopt(e, CURLOPT_PROXY, cfg.proxy->utf8_ref().c_str());
        } else if (!cfg.trust_env) {
            curl_easy_setopt(e, CURLOPT_PROXY, "");  // no proxy from the environment either
        }
        if (cfg.keepalive_expiry) {
            curl_easy_setopt(e, CURLOPT_MAXAGE_CONN, std::max(1L, static_cast<long>(*cfg.keepalive_expiry + 0.5)));
        }
        for (const std::string& line : t.header_lines) s.headers = curl_slist_append(s.headers, line.c_str());
        curl_easy_setopt(e, CURLOPT_HTTPHEADER, s.headers);
        if (share) {
            curl_easy_setopt(e, CURLOPT_SHARE, share);
            curl_easy_setopt(e, CURLOPT_COOKIEFILE, "");
        }
        if (!t.cookie.empty()) curl_easy_setopt(e, CURLOPT_COOKIE, t.cookie.c_str());
        curl_easy_setopt(e, CURLOPT_CUSTOMREQUEST, t.method.c_str());
        if (t.method == "HEAD") {
            curl_easy_setopt(e, CURLOPT_NOBODY, 1L);
        } else if (!t.body.empty() || t.method == "POST" || t.method == "PUT" || t.method == "PATCH") {
            curl_easy_setopt(e, CURLOPT_POST, 1L);
            curl_easy_setopt(e, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(t.body.size()));
            curl_easy_setopt(e, CURLOPT_READFUNCTION, &impl::read_cb);
            curl_easy_setopt(e, CURLOPT_READDATA, &t);
        } else {
            curl_easy_setopt(e, CURLOPT_HTTPGET, 1L);
        }
        curl_easy_setopt(e, CURLOPT_HEADERFUNCTION, &impl::header_cb);
        curl_easy_setopt(e, CURLOPT_HEADERDATA, &t);
        curl_easy_setopt(e, CURLOPT_WRITEFUNCTION, &impl::write_cb);
        curl_easy_setopt(e, CURLOPT_WRITEDATA, &t);
        curl_easy_setopt(e, CURLOPT_PREREQFUNCTION, &impl::prereq_cb);
        curl_easy_setopt(e, CURLOPT_PREREQDATA, &t);
        curl_easy_setopt(e, CURLOPT_RESOLVER_START_FUNCTION, &impl::resolver_start_cb);
        curl_easy_setopt(e, CURLOPT_RESOLVER_START_DATA, &t);
        curl_easy_setopt(e, CURLOPT_OPENSOCKETFUNCTION, &impl::opensocket_cb);
        curl_easy_setopt(e, CURLOPT_OPENSOCKETDATA, &t);

        active.insert(&t);
        const CURLMcode rc = curl_multi_add_handle(multi, e);
        if (rc != CURLM_OK) {
            finish(t, error_kind::transport, curl_multi_strerror(rc));
            return;
        }
        arm(t);
    }

    void cancel(Transfer& t) {
        if (!t.internal || !active.count(&t)) return;
        curl_multi_remove_handle(multi, t.internal->easy);
        finish(t, error_kind::cancelled, "cancelled");
    }
};

Engine::Engine(Loop& loop, const EngineConfig& config) : loop_(&loop), impl_(std::make_unique<impl>(this, &loop, config)) {}

Engine::~Engine() = default;

void Engine::start(const std::shared_ptr<Transfer>& transfer) {
    impl_->start(transfer);
}

void Engine::cancel(Transfer& transfer) {
    impl_->cancel(transfer);
}

void Engine::close() {
    impl_->close();
}

const std::string& accept_encoding() {
    static const std::string value = [] {
        global_init();
        const curl_version_info_data* info = curl_version_info(CURLVERSION_NOW);
        std::string out;
        if (info->features & CURL_VERSION_LIBZ) out = "gzip, deflate";
        if (info->features & CURL_VERSION_BROTLI) out += out.empty() ? "br" : ", br";
        if (info->features & CURL_VERSION_ZSTD) out += out.empty() ? "zstd" : ", zstd";
        return out;
    }();
    return value;
}

std::string curl_version() {
    return curl_version_info(CURLVERSION_NOW)->version;
}

} // namespace pyish::httpx::detail
