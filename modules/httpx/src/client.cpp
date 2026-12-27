// httpx.Client, httpx.AsyncClient and the module-level functions (httpx 0.29's _client.py
// and _api.py) over the curl transport.
//
// A Client owns an event loop that nobody runs in the background. A thread that sends a
// request when no other thread is driving the loop drives it itself until its response has
// arrived (one thread alone never hands work to another); a thread that sends while another
// drives posts its transfer to the loop and sleeps until it is done, or until the driver
// leaves and makes it the driver. So any number of threads share the connections and
// HTTP/2 streams of one Client.
#include <pyish/httpx.h>
#include <pyish/urllib/parse.h>

#include "models_internal.h"
#include "transport.h"

#include <atomic>
#include <mutex>

namespace pyish::httpx {

namespace {

namespace up = pyish::urllib::parse;
using Loop = asyncio::detail::Loop;
using detail::Engine;
using detail::Transfer;
using detail::error_kind;

const char* const kUserAgent = "pyish-httpx/0.29";

std::string base64(std::string_view in) {
    static constexpr char kChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        const unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8) |
            static_cast<unsigned char>(in[i + 2]);
        out += kChars[v >> 18];
        out += kChars[(v >> 12) & 63];
        out += kChars[(v >> 6) & 63];
        out += kChars[v & 63];
    }
    if (i < in.size()) {
        unsigned v = static_cast<unsigned char>(in[i]) << 16;
        if (i + 1 < in.size()) v |= static_cast<unsigned char>(in[i + 1]) << 8;
        out += kChars[v >> 18];
        out += kChars[(v >> 12) & 63];
        out += i + 1 < in.size() ? kChars[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

std::string basic_auth_header(const BasicAuth& auth) {
    return "Basic " + base64(auth.username.utf8_ref() + ":" + auth.password.utf8_ref());
}

std::optional<int> port_or_default(const URL& url) {
    if (url.port()) return url.port();
    const std::string scheme = url.scheme().utf8_ref();
    if (scheme == "http") return 80;
    if (scheme == "https") return 443;
    return std::nullopt;
}

bool same_origin(const URL& a, const URL& b) {
    return a.scheme() == b.scheme() && a.host() == b.host() && port_or_default(a) == port_or_default(b);
}

bool is_https_redirect(const URL& url, const URL& location) {
    if (url.host() != location.host()) return false;
    return url.scheme() == str("http") && port_or_default(url) == 80 && location.scheme() == str("https") &&
        port_or_default(location) == 443;
}

[[noreturn]] void raise_transfer_error(const Transfer& t, const Request& request) {
    const std::string& m = t.error_message;
    switch (t.error) {
    case error_kind::connect_timeout: throw ConnectTimeout(m, &request);
    case error_kind::read_timeout: throw ReadTimeout(m, &request);
    case error_kind::write_timeout: throw WriteTimeout(m, &request);
    case error_kind::pool_timeout: throw PoolTimeout(m, &request);
    case error_kind::connect: throw ConnectError(m, &request);
    case error_kind::read: throw ReadError(m, &request);
    case error_kind::write: throw WriteError(m, &request);
    case error_kind::proxy: throw ProxyError(m, &request);
    case error_kind::unsupported_protocol: throw UnsupportedProtocol(m, &request);
    case error_kind::local_protocol: throw LocalProtocolError(m, &request);
    case error_kind::remote_protocol: throw RemoteProtocolError(m, &request);
    case error_kind::decoding: throw DecodingError(m, &request);
    case error_kind::too_large: throw ResponseTooLarge(m, &request);
    case error_kind::cancelled: throw RuntimeError("Cannot send a request, as the client has been closed.");
    default: throw TransportError(m, &request);
    }
}

// The driver protocol for blocking calls (see the top of this file).
struct SyncDriver {
    Loop loop;
    Engine engine;
    std::mutex mutex;
    bool driving = false;

    struct waiter {
        std::atomic<int> state{0};  // 0 waiting, 1 done, 2 asked to drive
    };
    std::vector<waiter*> waiting;

    explicit SyncDriver(const detail::EngineConfig& config) : engine(loop, config) {}

    ~SyncDriver() { engine.close(); }

    void run(const std::shared_ptr<Transfer>& t) {
        waiter w;
        t->on_done = [&w](Transfer&) {
            w.state.store(1, std::memory_order_release);
            w.state.notify_one();
        };
        std::unique_lock<std::mutex> lock(mutex);
        if (!driving) {
            driving = true;
            lock.unlock();
            engine.start(t);
            drive(w, lock);
            return;
        }
        lock.unlock();
        loop.call_soon_threadsafe([this, t] { engine.start(t); });
        lock.lock();
        while (true) {
            if (w.state.load(std::memory_order_acquire) == 1) return;
            if (!driving) {
                driving = true;
                lock.unlock();
                drive(w, lock);
                return;
            }
            waiting.push_back(&w);
            lock.unlock();
            w.state.wait(0, std::memory_order_acquire);
            lock.lock();
            std::erase(waiting, &w);
            int expected = 2;
            w.state.compare_exchange_strong(expected, 0);  // asked to drive: the loop above does
        }
    }

    // Runs the loop until w is done, then hands the loop to a thread still waiting.
    void drive(waiter& w, std::unique_lock<std::mutex>& lock) {
        while (w.state.load(std::memory_order_acquire) != 1) loop.run_once();
        lock.lock();
        driving = false;
        for (waiter* other : waiting) {
            int expected = 0;
            if (other->state.compare_exchange_strong(expected, 2)) {
                other->state.notify_one();
                break;
            }
        }
    }
};

detail::EngineConfig engine_config(const ClientArgs& args, bool cookies) {
    detail::EngineConfig c;
    c.limits = args.limits;
    c.http2 = args.http2;
    c.cookies = cookies;
    return c;
}

std::shared_ptr<SyncDriver> shared_driver() {
    static const std::shared_ptr<SyncDriver> driver = std::make_shared<SyncDriver>(engine_config({}, false));
    return driver;
}

} // namespace

// ——— What Client and AsyncClient share ———

struct ClientCore {
    std::optional<BasicAuth> auth;
    QueryParams params;
    Headers headers;
    std::vector<std::pair<str, str>> cookies;
    detail::TransferSettings settings;
    Timeout timeout;
    bool follow_redirects = false;
    int max_redirects = 20;
    std::optional<std::size_t> max_response_bytes;
    EventHooks hooks;
    URL base_url;
    std::string default_encoding = "utf-8";
    bool closed = false;
    bool own_cookie_jar = true;
    detail::EngineConfig engine_config;

    std::shared_ptr<SyncDriver> sync;  // Client, and the module-level functions
    Loop* async_loop = nullptr;        // AsyncClient
    std::unique_ptr<Engine> async_engine;
    std::size_t close_callback = 0;

    explicit ClientCore(const ClientArgs& a, bool cookie_jar = true)
        : auth(a.auth), params(a.params), cookies(a.cookies), timeout(a.timeout),
          follow_redirects(a.follow_redirects), max_redirects(a.max_redirects),
          max_response_bytes(a.max_response_bytes), hooks(a.event_hooks),
          default_encoding(a.default_encoding.utf8_ref()), own_cookie_jar(cookie_jar) {
        set_headers(a.headers);
        set_base_url(a.base_url);
        settings.http1 = a.http1;
        settings.http2 = a.http2;
        settings.verify = a.verify;
        settings.cert = a.cert;
        settings.proxy = a.proxy;
        settings.trust_env = a.trust_env;
        settings.keepalive_expiry = a.limits.keepalive_expiry;
        settings.cookies = cookie_jar;
        engine_config = ::pyish::httpx::engine_config(a, cookie_jar);
    }

    ~ClientCore() { drop_async_engine(); }

    void set_headers(const Headers& h) {
        headers = Headers{{"Accept", "*/*"},
                          {"Accept-Encoding", str(detail::accept_encoding())},
                          {"Connection", "keep-alive"},
                          {"User-Agent", kUserAgent}};
        headers.update(h);
    }

    void set_base_url(const URL& url) {
        const std::string raw = detail::raw_bytes(url.raw_path());
        base_url = !raw.empty() && raw.back() == '/' ? url : url.copy_with({.raw_path = str(raw + "/")});
    }

    URL merge_url(const URL& url) const {
        if (url.is_relative_url()) {
            std::string raw = detail::raw_bytes(url.raw_path());
            raw.erase(0, raw.find_first_not_of('/') == std::string::npos ? raw.size() : raw.find_first_not_of('/'));
            return base_url.copy_with({.raw_path = str(detail::raw_bytes(base_url.raw_path()) + raw)});
        }
        return url;
    }

    Request build_request(const str& method, const URL& url, const RequestOptions& o) const {
        Headers merged = headers;
        merged.update(o.headers);
        std::vector<std::pair<str, str>> merged_cookies = cookies;
        merged_cookies.insert(merged_cookies.end(), o.cookies.begin(), o.cookies.end());
        RequestArgs args;
        if (!o.params.empty() || !params.empty()) args.params = params.merge(o.params);
        args.headers = std::move(merged);
        args.cookies = std::move(merged_cookies);
        args.content = o.content;
        args.data = o.data;
        args.json = o.json;
        Request request(method, merge_url(url), args);
        request.timeout = o.timeout ? *o.timeout : timeout;
        request.max_response_bytes = o.max_response_bytes ? o.max_response_bytes : max_response_bytes;
        return request;
    }

    void apply_auth(Request& request, const std::optional<BasicAuth>& override_auth) const {
        std::optional<BasicAuth> a = override_auth ? override_auth : auth;
        if (!a) {
            const str username = request.url.username(), password = request.url.password();
            if (username.__bool__() || password.__bool__()) a = BasicAuth{username, password};
        }
        if (a) request.headers.set(str("Authorization"), str(basic_auth_header(*a)));
    }

    // The transfer for one request.
    std::shared_ptr<Transfer> make_transfer(const Request& request) const {
        const std::string scheme = request.url.scheme().utf8_ref();
        if (scheme.empty()) {
            throw UnsupportedProtocol("Request URL is missing an 'http://' or 'https://' protocol.", &request);
        }
        if (scheme != "http" && scheme != "https") {
            throw UnsupportedProtocol("Request URL has an unsupported protocol '" + scheme + "://'.", &request);
        }
        auto t = std::make_shared<Transfer>();
        t->method = request.method.utf8_ref();
        // Without the userinfo (credentials go in the Authorization header) or the fragment.
        t->url = scheme + "://" + detail::raw_bytes(request.url.netloc()) + detail::raw_bytes(request.url.raw_path());
        bool accept = false, content_type = false, accept_encoding = false;
        for (const Headers::entry& e : request.headers.entries()) {
            if (e.key == "cookie") {
                if (!t->cookie.empty()) t->cookie += "; ";
                t->cookie += e.value;
                continue;
            }
            accept |= e.key == "accept";
            content_type |= e.key == "content-type";
            accept_encoding |= e.key == "accept-encoding";
            // "Name;" is curl's way to send a header with an empty value.
            t->header_lines.push_back(e.value.empty() ? e.raw_key + ";" : e.raw_key + ": " + e.value);
        }
        // Stop curl adding headers the request does not have.
        t->header_lines.emplace_back("Expect:");
        if (!accept) t->header_lines.emplace_back("Accept:");
        if (!content_type) t->header_lines.emplace_back("Content-Type:");
        if (!accept_encoding) t->header_lines.emplace_back("Accept-Encoding:");
        t->body = std::string(request.body());
        t->settings = settings;
        t->settings.timeout = request.timeout ? *request.timeout : timeout;
        t->settings.max_response_bytes = request.max_response_bytes ? request.max_response_bytes : max_response_bytes;
        return t;
    }

    Response make_response(const Transfer& t, const Request& request) const {
        if (t.error != error_kind::none) raise_transfer_error(t, request);
        auto s = std::make_shared<Response::state>();
        s->status_code = t.status;
        s->headers = Headers::from_raw(t.headers);
        s->request = request;
        s->content = Bytes(t.content);
        s->http_version = t.http_version;
        s->reason_phrase = t.reason;
        s->default_encoding = default_encoding;
        s->elapsed = t.elapsed;
        s->num_bytes_downloaded = t.bytes_downloaded;
        return Response(std::move(s));
    }

    Request build_redirect_request(const Request& request, const Response& response) const {
        // Method.
        str method = request.method;
        const int code = response.status_code();
        if ((code == 303 || code == 302) && method != str("HEAD")) method = str("GET");
        if (code == 301 && method == str("POST")) method = str("GET");

        // URL.
        const str location = response.headers()[str("Location")];
        URL url;
        try {
            url = URL(location);
        } catch (const InvalidURL& e) {
            throw RemoteProtocolError(std::string("Invalid URL in location header: ") + e.what() + ".", &request);
        }
        if (url.scheme().__bool__() && !url.host().__bool__()) url = url.copy_with({.host = request.url.host()});
        if (url.is_relative_url()) url = request.url.join(url);
        if (request.url.fragment().__bool__() && !url.fragment().__bool__()) {
            url = url.copy_with({.fragment = request.url.fragment()});
        }

        // Headers.
        Headers h = request.headers;
        if (!same_origin(url, request.url)) {
            if (!is_https_redirect(request.url, url)) h.pop(str("Authorization"));
            h.set(str("Host"), str(detail::raw_bytes(url.netloc())));
        }
        const bool to_get = method != request.method && method == str("GET");
        if (to_get) {
            h.pop(str("Content-Length"));
            h.pop(str("Transfer-Encoding"));
        }
        h.pop(str("Cookie"));
        if (!cookies.empty()) h.set(str("Cookie"), str(detail::cookie_header(cookies)));

        Request next;
        next.method = method;
        next.url = url;
        next.headers = std::move(h);
        next.timeout = request.timeout;
        next.max_response_bytes = request.max_response_bytes;
        if (!to_get) next.content_ = request.content();
        return next;
    }

    void check_open() const {
        if (closed) throw RuntimeError("Cannot send a request, as the client has been closed.");
    }

    // ——— Blocking ———

    Response send_single(const Request& request) {
        std::shared_ptr<Transfer> t = make_transfer(request);
        sync->run(t);
        return make_response(*t, request);
    }

    Response send(Request request, const SendOptions& o) {
        check_open();
        const bool follow = o.follow_redirects.value_or(follow_redirects);
        apply_auth(request, o.auth);
        std::vector<Response> history;
        while (true) {
            if (static_cast<int>(history.size()) > max_redirects) {
                throw TooManyRedirects("Exceeded maximum allowed redirects.", &request);
            }
            for (auto& hook : hooks.request) hook(request);
            Response response = send_single(request);
            for (auto& hook : hooks.response) hook(response);
            response.state_ptr()->history = history;
            if (!response.has_redirect_location()) return response;
            Request next = build_redirect_request(request, response);
            history.push_back(response);
            if (!follow) {
                response.state_ptr()->next_request = std::move(next);
                return response;
            }
            request = std::move(next);
        }
    }

    // ——— Asynchronous ———

    void drop_async_engine() {
        if (async_loop && close_callback) async_loop->remove_close_callback(close_callback);
        if (async_engine) async_engine->close();
        async_engine.reset();
        async_loop = nullptr;
        close_callback = 0;
    }

    Engine& engine_for_running_loop() {
        Loop* loop = Loop::running();
        if (!loop) throw RuntimeError("no running event loop");
        if (loop != async_loop) {
            drop_async_engine();
            async_engine = std::make_unique<Engine>(*loop, engine_config);
            async_loop = loop;
            close_callback = loop->add_close_callback([this] {
                close_callback = 0;
                async_engine.reset();
                async_loop = nullptr;
            });
        }
        return *async_engine;
    }

    struct transfer_awaiter {
        Engine* engine;
        std::shared_ptr<Transfer> transfer;
        asyncio::detail::wait_point point;

        bool await_ready() const noexcept { return false; }
        void await_suspend(std::coroutine_handle<> h) {
            transfer->on_done = [this](Transfer&) { point.wake(); };
            point.suspend(h, [this] { engine->cancel(*transfer); });
            if (point.woken()) return;
            if (point.task() && point.task()->cancel_requested) {
                point.wake();
                return;
            }
            engine->start(transfer);
        }
        void await_resume() { point.resumed(); }
    };

    asyncio::Coroutine<Response> send_single_async(Request request) {
        std::shared_ptr<Transfer> t = make_transfer(request);
        Engine& engine = engine_for_running_loop();
        co_await transfer_awaiter{&engine, t, {}};
        co_return make_response(*t, request);
    }

    asyncio::Coroutine<Response> send_async(Request request, SendOptions o) {
        check_open();
        const bool follow = o.follow_redirects.value_or(follow_redirects);
        apply_auth(request, o.auth);
        std::vector<Response> history;
        while (true) {
            if (static_cast<int>(history.size()) > max_redirects) {
                throw TooManyRedirects("Exceeded maximum allowed redirects.", &request);
            }
            for (auto& hook : hooks.request) hook(request);
            Response response = co_await send_single_async(request);
            for (auto& hook : hooks.response) hook(response);
            response.state_ptr()->history = history;
            if (!response.has_redirect_location()) co_return response;
            Request next = build_redirect_request(request, response);
            history.push_back(response);
            if (!follow) {
                response.state_ptr()->next_request = std::move(next);
                co_return response;
            }
            request = std::move(next);
        }
    }
};

// ——— Client ———

Client::Client(const ClientArgs& args) : core_(std::make_unique<ClientCore>(args)) {
    core_->sync = std::make_shared<SyncDriver>(core_->engine_config);
}

Client::~Client() = default;
Client::Client(Client&&) noexcept = default;
Client& Client::operator=(Client&&) noexcept = default;

Request Client::build_request(const str& method, const URL& url, const RequestOptions& o) const {
    return core_->build_request(method, url, o);
}

Response Client::send(Request request, const SendOptions& o) {
    return core_->send(std::move(request), o);
}

Response Client::request(const str& method, const URL& url, const RequestOptions& o) {
    return core_->send(core_->build_request(method, url, o), {o.auth, o.follow_redirects});
}

Response Client::get(const URL& url, const RequestOptions& o) { return request(str("GET"), url, o); }
Response Client::options(const URL& url, const RequestOptions& o) { return request(str("OPTIONS"), url, o); }
Response Client::head(const URL& url, const RequestOptions& o) { return request(str("HEAD"), url, o); }
Response Client::post(const URL& url, const RequestOptions& o) { return request(str("POST"), url, o); }
Response Client::put(const URL& url, const RequestOptions& o) { return request(str("PUT"), url, o); }
Response Client::patch(const URL& url, const RequestOptions& o) { return request(str("PATCH"), url, o); }
Response Client::delete_(const URL& url, const RequestOptions& o) { return request(str("DELETE"), url, o); }

void Client::close() {
    if (core_->closed) return;
    core_->closed = true;
}

bool Client::is_closed() const noexcept { return core_->closed; }
Headers& Client::headers() { return core_->headers; }
QueryParams& Client::params() { return core_->params; }
const URL& Client::base_url() const { return core_->base_url; }
void Client::set_base_url(const URL& url) { core_->set_base_url(url); }
Timeout& Client::timeout() { return core_->timeout; }
bool& Client::follow_redirects() { return core_->follow_redirects; }
int& Client::max_redirects() { return core_->max_redirects; }
std::optional<std::size_t>& Client::max_response_bytes() { return core_->max_response_bytes; }
std::optional<BasicAuth>& Client::auth() { return core_->auth; }
EventHooks& Client::event_hooks() { return core_->hooks; }

// ——— AsyncClient ———

AsyncClient::AsyncClient(const ClientArgs& args) : core_(std::make_unique<ClientCore>(args)) {}
AsyncClient::~AsyncClient() = default;
AsyncClient::AsyncClient(AsyncClient&&) noexcept = default;
AsyncClient& AsyncClient::operator=(AsyncClient&&) noexcept = default;

Request AsyncClient::build_request(const str& method, const URL& url, const RequestOptions& o) const {
    return core_->build_request(method, url, o);
}

asyncio::Coroutine<Response> AsyncClient::send(Request request, SendOptions o) {
    return core_->send_async(std::move(request), std::move(o));
}

asyncio::Coroutine<Response> AsyncClient::request(str method, URL url, RequestOptions o) {
    // Built now, not when awaited, so the arguments need not outlive this call.
    Request r = core_->build_request(method, url, o);
    return core_->send_async(std::move(r), {o.auth, o.follow_redirects});
}

asyncio::Coroutine<Response> AsyncClient::get(URL url, RequestOptions o) { return request(str("GET"), std::move(url), std::move(o)); }
asyncio::Coroutine<Response> AsyncClient::options(URL url, RequestOptions o) { return request(str("OPTIONS"), std::move(url), std::move(o)); }
asyncio::Coroutine<Response> AsyncClient::head(URL url, RequestOptions o) { return request(str("HEAD"), std::move(url), std::move(o)); }
asyncio::Coroutine<Response> AsyncClient::post(URL url, RequestOptions o) { return request(str("POST"), std::move(url), std::move(o)); }
asyncio::Coroutine<Response> AsyncClient::put(URL url, RequestOptions o) { return request(str("PUT"), std::move(url), std::move(o)); }
asyncio::Coroutine<Response> AsyncClient::patch(URL url, RequestOptions o) { return request(str("PATCH"), std::move(url), std::move(o)); }
asyncio::Coroutine<Response> AsyncClient::delete_(URL url, RequestOptions o) { return request(str("DELETE"), std::move(url), std::move(o)); }

asyncio::Coroutine<void> AsyncClient::aclose() {
    core_->closed = true;
    core_->drop_async_engine();
    co_return;
}

bool AsyncClient::is_closed() const noexcept { return core_->closed; }
Headers& AsyncClient::headers() { return core_->headers; }
QueryParams& AsyncClient::params() { return core_->params; }
const URL& AsyncClient::base_url() const { return core_->base_url; }
Timeout& AsyncClient::timeout() { return core_->timeout; }
bool& AsyncClient::follow_redirects() { return core_->follow_redirects; }
std::optional<std::size_t>& AsyncClient::max_response_bytes() { return core_->max_response_bytes; }
EventHooks& AsyncClient::event_hooks() { return core_->hooks; }

// ——— Module-level functions ———

Response request(const str& method, const URL& url, const Options& o) {
    ClientArgs args;
    args.cookies = o.cookies;
    args.proxy = o.proxy;
    args.verify = o.verify;
    args.timeout = o.timeout;
    args.trust_env = o.trust_env;
    args.max_response_bytes = o.max_response_bytes;
    ClientCore core(args, false);
    core.sync = shared_driver();
    RequestOptions ro;
    ro.content = o.content;
    ro.data = o.data;
    ro.json = o.json;
    ro.params = o.params;
    ro.headers = o.headers;
    return core.send(core.build_request(method, url, ro), {o.auth, o.follow_redirects});
}

Response get(const URL& url, const Options& o) { return request(str("GET"), url, o); }
Response options(const URL& url, const Options& o) { return request(str("OPTIONS"), url, o); }
Response head(const URL& url, const Options& o) { return request(str("HEAD"), url, o); }
Response post(const URL& url, const Options& o) { return request(str("POST"), url, o); }
Response put(const URL& url, const Options& o) { return request(str("PUT"), url, o); }
Response patch(const URL& url, const Options& o) { return request(str("PATCH"), url, o); }
Response delete_(const URL& url, const Options& o) { return request(str("DELETE"), url, o); }

} // namespace pyish::httpx
