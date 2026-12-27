#pragma once

// httpx, the Python HTTP client, on libcurl.
//
//     httpx::Response r = httpx::get("https://example.com/api", {.params = {{"q", "pyish"}}});
//     r.raise_for_status();
//     AnyObject data = r.json();
//
//     httpx::Client client({.base_url = "https://example.com", .http2 = true});
//     auto r2 = client.post("/items", {.json = Dict{{"name", "x"}}});
//
//     // In a coroutine (see <pyish/asyncio.h>):
//     httpx::AsyncClient aclient;
//     auto [a, b] = co_await asyncio::gather(aclient.get(url1), aclient.get(url2));
//
// The models (URL, QueryParams, Headers, Request, Response), their methods and errors,
// redirects, the default headers and the exception hierarchy follow httpx 0.29. libcurl
// does the transport: connection pooling, HTTP/1.1 and HTTP/2 (multiplexed), TLS, proxies
// and decompression. A Client is safe to use from many threads at once; their requests
// share its connections. Keyword arguments are designated initializers, in httpx's order.

#include <pyish/asyncio.h>
#include <pyish/builtins/builtins.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace pyish::httpx {

class Request;
class Response;
class QueryParams;

namespace detail {
// The bytes of a Bytes (Bytes::to_string() is Python's str(bytes), b'...').
inline std::string raw_bytes(const Bytes& b) {
    return std::string(b.data().begin(), b.data().end());
}
} // namespace detail

// ——— URL ———

// httpx.URL: parsed and normalized as httpx does (lowercase scheme and host, IDNA hosts,
// default ports dropped, dot segments removed, percent-encoding of unsafe characters).
// InvalidURL for what httpx rejects.
class URL : public object<URL> {
public:
    // The components that URL(url, ...) and copy_with(...) may set, in httpx's names.
    struct Parts {
        std::optional<str> scheme;
        std::optional<str> username;
        std::optional<str> password;
        std::optional<str> userinfo;
        std::optional<str> host;
        std::optional<int> port;
        std::optional<str> netloc;
        std::optional<str> path;
        std::optional<str> query;
        std::optional<str> raw_path;
        std::optional<str> fragment;
        const QueryParams* params = nullptr;
    };

    URL();
    URL(const str& url);           // NOLINT: a str converts, as httpx accepts str for URL
    URL(const char* url);          // NOLINT
    URL(const std::string& url);   // NOLINT
    URL(const str& url, const Parts& parts);
    URL(const char* url, const Parts& parts);
    URL(const URL& url, const Parts& parts);

    str scheme() const;
    Bytes raw_scheme() const;
    Bytes userinfo() const;
    str username() const;
    str password() const;
    str host() const;        // IDNA hosts decoded to Unicode
    Bytes raw_host() const;  // as sent: lowercase, IDNA encoded
    std::optional<int> port() const;
    Bytes netloc() const;
    str path() const;        // percent-decoded; "/" when empty
    Bytes query() const;
    QueryParams params() const;
    Bytes raw_path() const;  // path and query, as sent in the request line
    str fragment() const;
    bool is_absolute_url() const;
    bool is_relative_url() const;

    URL copy_with(const Parts& parts) const;
    URL copy_set_param(const str& key, const AnyObject& value = AnyObject()) const;
    URL copy_add_param(const str& key, const AnyObject& value = AnyObject()) const;
    URL copy_remove_param(const str& key) const;
    URL copy_merge_params(const QueryParams& params) const;
    URL join(const URL& url) const;

    str __str__() const;
    str __repr__() const;  // URL('https://example.com/')
    std::size_t __hash__() const;
    bool __eq__(const URL& other) const;
    bool operator==(const URL& other) const { return __eq__(other); }
    bool operator==(const char* other) const { return __eq__(URL(other)); }
    explicit operator std::string() const;

    // The normalized URL text (what str(url) is), without allocating a str.
    const std::string& text() const noexcept;

    struct parsed;

private:
    std::shared_ptr<const parsed> p_;
};

// ——— QueryParams ———

// httpx.QueryParams: an immutable multi-dict of str to str. Values that are not str are
// written as httpx does: true, false, "" for None, else str(value).
class QueryParams : public object<QueryParams> {
public:
    QueryParams() = default;
    QueryParams(const str& query);             // NOLINT: parsed, keeping blank values
    QueryParams(const char* query);            // NOLINT
    QueryParams(const Dict& params);           // NOLINT: a List or Tuple value gives several
    QueryParams(const List& pairs);            // NOLINT: [(key, value), ...]
    QueryParams(std::initializer_list<std::pair<str, AnyObject>> pairs);
    QueryParams(std::vector<std::pair<str, str>> pairs);

    std::vector<str> keys() const;
    std::vector<str> values() const;                       // the first value of each key
    std::vector<std::pair<str, str>> items() const;        // the first value of each key
    std::vector<std::pair<str, str>> multi_items() const;  // every value
    std::optional<str> get(const str& key) const;
    std::vector<str> get_list(const str& key) const;
    QueryParams set(const str& key, const AnyObject& value = AnyObject()) const;
    QueryParams add(const str& key, const AnyObject& value = AnyObject()) const;
    QueryParams remove(const str& key) const;
    QueryParams merge(const QueryParams& params) const;

    str operator[](const str& key) const;  // KeyError if absent
    bool contains(const str& key) const;
    bool __contains__(const str& key) const { return contains(key); }
    std::size_t size() const noexcept { return entries_.size(); }
    std::size_t __len__() const noexcept { return entries_.size(); }
    bool empty() const noexcept { return entries_.empty(); }
    bool __bool__() const noexcept { return !entries_.empty(); }
    str __str__() const;   // urlencoded
    str __repr__() const;  // QueryParams('a=1&b=2')
    std::size_t __hash__() const;
    bool __eq__(const QueryParams& other) const;
    bool operator==(const QueryParams& other) const { return __eq__(other); }

private:
    void append_(const str& key, str value);
    std::vector<std::pair<str, std::vector<str>>> entries_;
};

// ——— Headers ———

// httpx.Headers: an ordered, case-insensitive multi-dict. Reading a header that appears
// several times joins the values with ", ".
class Headers : public object<Headers> {
public:
    Headers() = default;
    Headers(std::initializer_list<std::pair<str, str>> headers);
    Headers(const Dict& headers);    // NOLINT
    Headers(const List& pairs);      // NOLINT
    Headers(std::vector<std::pair<str, str>> headers);
    // Raw header bytes as received; encoding as httpx guesses it (ascii, utf-8, iso-8859-1).
    static Headers from_raw(std::vector<std::pair<std::string, std::string>> raw);

    str encoding() const;
    void set_encoding(const str& encoding);
    std::vector<std::pair<Bytes, Bytes>> raw() const;
    std::vector<str> keys() const;     // lowercase, without repeats
    std::vector<str> values() const;
    std::vector<std::pair<str, str>> items() const;        // repeats joined with ", "
    std::vector<std::pair<str, str>> multi_items() const;  // lowercase keys, every value
    std::optional<str> get(const str& key) const;
    str get(const str& key, const str& default_value) const;
    std::vector<str> get_list(const str& key, bool split_commas = false) const;
    void update(const Headers& headers);
    Headers copy() const { return *this; }
    str setdefault(const str& key, const str& value);
    std::optional<str> pop(const str& key);

    str operator[](const str& key) const;  // KeyError if absent
    void set(const str& key, const str& value);  // headers[key] = value
    void __setitem__(const str& key, const str& value) { set(key, value); }
    void __delitem__(const str& key);            // KeyError if absent
    bool contains(const str& key) const;
    bool __contains__(const str& key) const { return contains(key); }
    std::size_t size() const noexcept { return list_.size(); }
    std::size_t __len__() const noexcept { return list_.size(); }
    bool __eq__(const Headers& other) const;
    bool operator==(const Headers& other) const { return __eq__(other); }
    str __repr__() const;  // Headers({'host': 'example.com'}), with credentials as [secure]

    // Raw (name, lowercased name, value) bytes, in order.
    struct entry {
        std::string raw_key, key, value;
    };
    const std::vector<entry>& entries() const noexcept { return list_; }

private:
    std::string decode_(const std::string& bytes) const;
    std::vector<entry> list_;
    mutable std::optional<std::string> encoding_;
    bool explicit_encoding_ = false;
};

// ——— Configuration ———

// A timeout in seconds; nullopt is no timeout.
using Seconds = std::optional<double>;
inline constexpr double no_timeout = std::numeric_limits<double>::infinity();

// httpx.Timeout: separate limits for connecting, reading, writing and waiting for a
// connection from the pool.  Timeout(5.0), Timeout(std::nullopt), Timeout(10.0, {.connect = 60.0}).
// In the overrides, no_timeout stands for Python's None.
class Timeout : public object<Timeout> {
public:
    struct Overrides {
        std::optional<double> connect, read, write, pool;
    };

    Timeout(Seconds timeout = 5.0, const Overrides& overrides = {});  // NOLINT
    Timeout(Seconds connect, Seconds read, Seconds write, Seconds pool);

    Seconds connect, read, write, pool;

    str __repr__() const;  // Timeout(timeout=5.0)
    bool __eq__(const Timeout& other) const;
    bool operator==(const Timeout& other) const { return __eq__(other); }
};

// httpx.Limits: the connection pool's size.
struct Limits {
    std::optional<int> max_connections = 100;
    std::optional<int> max_keepalive_connections = 20;
    Seconds keepalive_expiry = 5.0;

    str __repr__() const;
    bool operator==(const Limits& other) const = default;
};

// HTTP Basic credentials (httpx accepts auth=(username, password)).
struct BasicAuth {
    str username;
    str password;
};

// A request body given as content=: text (sent as UTF-8) or bytes.
class Content {
public:
    Content(const str& text) : bytes_(text.utf8_ref()) {}            // NOLINT
    Content(const char* text) : bytes_(text) {}                       // NOLINT
    Content(const Bytes& bytes) : bytes_(detail::raw_bytes(bytes)) {}       // NOLINT
    static Content from_bytes(std::string bytes) {
        Content c("");
        c.bytes_ = std::move(bytes);
        return c;
    }
    const std::string& bytes() const noexcept { return bytes_; }

private:
    std::string bytes_;
};

// ——— Request ———

// Request(method, url, ...)'s keyword arguments.
struct RequestArgs {
    std::optional<QueryParams> params;  // replaces the URL's query, as in httpx
    Headers headers;
    std::vector<std::pair<str, str>> cookies;
    std::optional<Content> content;
    Dict data;                     // form fields, urlencoded
    std::optional<AnyObject> json;
};

// httpx.Request.
class Request : public object<Request> {
public:
    Request(const str& method, const URL& url, const RequestArgs& args = {});

    str method;
    URL url;
    Headers headers;

    const Bytes& content() const noexcept { return content_; }
    std::string_view body() const noexcept {
        return {reinterpret_cast<const char*>(content_.data().data()), content_.data().size()};
    }
    str __repr__() const;  // <Request('GET', 'https://example.com/')>

    // Per-request settings the client attaches (httpx's request.extensions).
    std::optional<Timeout> timeout;
    std::optional<std::size_t> max_response_bytes;  // pyish's own; see ClientArgs

private:
    friend class Client;
    friend struct ClientCore;
    Request() = default;
    Bytes content_;
};

// ——— Response ———

// Response(status_code, ...)'s keyword arguments, for building responses in tests.
struct ResponseArgs {
    Headers headers;
    std::optional<Content> content;
    std::optional<str> text;
    std::optional<str> html;
    std::optional<AnyObject> json;
    const Request* request = nullptr;
};

// httpx.Response. Copies share the response, as Python names do.
class Response : public object<Response> {
public:
    explicit Response(int status_code, const ResponseArgs& args = {});

    int status_code() const noexcept;
    const Headers& headers() const noexcept;
    Headers& headers() noexcept;
    str http_version() const;   // "HTTP/1.1", "HTTP/2"
    str reason_phrase() const;  // the server's, else the standard phrase for the code
    const URL& url() const;
    const Request& request() const;  // RuntimeError if not set
    const std::vector<Response>& history() const noexcept;  // redirects followed to get here
    const std::optional<Request>& next_request() const noexcept;  // the redirect not followed

    const Bytes& content() const;
    str text() const;
    std::optional<str> encoding() const;
    void set_encoding(const str& encoding);  // ValueError once text has been read
    std::optional<str> charset_encoding() const;
    AnyObject json() const;
    // The Link header: {rel or url: {"url": ..., param: value, ...}}.
    Dict links() const;
    std::size_t num_bytes_downloaded() const noexcept;
    // Time from sending the request to the end of the response (httpx gives a timedelta).
    std::chrono::duration<double> elapsed() const;

    bool is_informational() const noexcept;
    bool is_success() const noexcept;
    bool is_redirect() const noexcept;
    bool is_client_error() const noexcept;
    bool is_server_error() const noexcept;
    bool is_error() const noexcept;
    bool has_redirect_location() const;

    // Returns this response if it is a success (2xx); otherwise raises HTTPStatusError.
    const Response& raise_for_status() const;

    // The body in pieces (the body is read already: httpx's iter_bytes on a read response).
    std::vector<Bytes> iter_bytes(std::optional<std::size_t> chunk_size = std::nullopt) const;
    std::vector<str> iter_lines() const;

    str __repr__() const;  // <Response [200 OK]>

    struct state;
    explicit Response(std::shared_ptr<state> s) : s_(std::move(s)) {}
    const std::shared_ptr<state>& state_ptr() const noexcept { return s_; }

private:
    std::shared_ptr<state> s_;
};

// The standard reason phrase for a status code ("" if unknown), as httpx.codes.
str get_reason_phrase(int status_code);

// ——— Exceptions (httpx's hierarchy) ———

class HTTPError : public Exception {
public:
    explicit HTTPError(const std::string& message);
    const Request& request() const;  // RuntimeError if not set
    bool has_request() const noexcept { return static_cast<bool>(request_); }
    void set_request(const Request& request);

protected:
    std::shared_ptr<const Request> request_;
};

class RequestError : public HTTPError {
public:
    explicit RequestError(const std::string& message, const Request* request = nullptr);
};

#define PYISH_HTTPX_ERROR(name, base) \
    class name : public base { \
    public: \
        explicit name(const std::string& message, const Request* request = nullptr) : base(message, request) {} \
    };

PYISH_HTTPX_ERROR(TransportError, RequestError)
PYISH_HTTPX_ERROR(TimeoutException, TransportError)
PYISH_HTTPX_ERROR(ConnectTimeout, TimeoutException)
PYISH_HTTPX_ERROR(ReadTimeout, TimeoutException)
PYISH_HTTPX_ERROR(WriteTimeout, TimeoutException)
PYISH_HTTPX_ERROR(PoolTimeout, TimeoutException)
PYISH_HTTPX_ERROR(NetworkError, TransportError)
PYISH_HTTPX_ERROR(ReadError, NetworkError)
PYISH_HTTPX_ERROR(WriteError, NetworkError)
PYISH_HTTPX_ERROR(ConnectError, NetworkError)
PYISH_HTTPX_ERROR(CloseError, NetworkError)
PYISH_HTTPX_ERROR(ProxyError, TransportError)
PYISH_HTTPX_ERROR(UnsupportedProtocol, TransportError)
PYISH_HTTPX_ERROR(ProtocolError, TransportError)
PYISH_HTTPX_ERROR(LocalProtocolError, ProtocolError)
PYISH_HTTPX_ERROR(RemoteProtocolError, ProtocolError)
PYISH_HTTPX_ERROR(DecodingError, RequestError)
PYISH_HTTPX_ERROR(TooManyRedirects, RequestError)
// Not in httpx: the body is larger than max_response_bytes. Not a TransportError.
PYISH_HTTPX_ERROR(ResponseTooLarge, RequestError)

#undef PYISH_HTTPX_ERROR

class HTTPStatusError : public HTTPError {
public:
    HTTPStatusError(const std::string& message, const Request& request, const Response& response);
    const Response& response() const noexcept { return response_; }

private:
    Response response_;
};

class InvalidURL : public Exception {
public:
    explicit InvalidURL(const std::string& message);
};

class StreamError : public RuntimeError {
public:
    explicit StreamError(const std::string& message);
};

// ——— Clients ———

using RequestHook = std::function<void(Request&)>;
using ResponseHook = std::function<void(Response&)>;

struct EventHooks {
    std::vector<RequestHook> request;
    std::vector<ResponseHook> response;
};

// Client(...) and AsyncClient(...)'s keyword arguments, in httpx's order.
struct ClientArgs {
    std::optional<BasicAuth> auth;
    QueryParams params;
    Headers headers;
    std::vector<std::pair<str, str>> cookies;
    std::variant<bool, str> verify = true;  // false, or a CA bundle's path
    std::optional<std::pair<str, str>> cert;  // (certificate file, key file)
    bool trust_env = true;                  // proxies from the environment
    bool http1 = true;
    bool http2 = false;
    std::optional<str> proxy;
    Timeout timeout = Timeout(5.0);
    bool follow_redirects = false;
    Limits limits;
    int max_redirects = 20;
    EventHooks event_hooks;
    URL base_url;
    str default_encoding = str("utf-8");
    // Not in httpx: the largest response body to accept, in bytes of content() (so after
    // decompression). A larger one raises ResponseTooLarge as soon as that is known, from its
    // Content-Length or while it arrives, and the rest is not read. Unset is no limit.
    std::optional<std::size_t> max_response_bytes;
};

// client.request(...) and client.get(...)'s keyword arguments, in httpx's order.
// An unset follow_redirects, timeout, auth or max_response_bytes uses the client's.
struct RequestOptions {
    std::optional<Content> content;
    Dict data;
    std::optional<AnyObject> json;
    QueryParams params;
    Headers headers;
    std::vector<std::pair<str, str>> cookies;
    std::optional<BasicAuth> auth;
    std::optional<bool> follow_redirects;
    std::optional<Timeout> timeout;
    std::optional<std::size_t> max_response_bytes;  // pyish's own; see ClientArgs
};

// send(request, ...)'s keyword arguments.
struct SendOptions {
    std::optional<BasicAuth> auth;
    std::optional<bool> follow_redirects;
};

struct ClientCore;

// httpx.Client. Its methods block until the response has arrived. Many threads may use one
// Client at once: their requests run concurrently over its connection pool.
class Client {
public:
    explicit Client(const ClientArgs& args = {});
    ~Client();
    Client(Client&&) noexcept;
    Client& operator=(Client&&) noexcept;
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    Response request(const str& method, const URL& url, const RequestOptions& options = {});
    Response get(const URL& url, const RequestOptions& options = {});
    Response options(const URL& url, const RequestOptions& options = {});
    Response head(const URL& url, const RequestOptions& options = {});
    Response post(const URL& url, const RequestOptions& options = {});
    Response put(const URL& url, const RequestOptions& options = {});
    Response patch(const URL& url, const RequestOptions& options = {});
    Response delete_(const URL& url, const RequestOptions& options = {});  // httpx's delete

    Request build_request(const str& method, const URL& url, const RequestOptions& options = {}) const;
    Response send(Request request, const SendOptions& options = {});

    void close();
    bool is_closed() const noexcept;

    Headers& headers();
    QueryParams& params();
    const URL& base_url() const;
    void set_base_url(const URL& url);
    Timeout& timeout();
    bool& follow_redirects();
    int& max_redirects();
    std::optional<std::size_t>& max_response_bytes();
    std::optional<BasicAuth>& auth();
    EventHooks& event_hooks();

private:
    std::unique_ptr<ClientCore> core_;
};

// httpx.AsyncClient: the same API, but each call returns a coroutine to co_await. Requests
// run on the asyncio loop of the thread that first uses the client, many at once over its
// connection pool.
class AsyncClient {
public:
    explicit AsyncClient(const ClientArgs& args = {});
    ~AsyncClient();
    AsyncClient(AsyncClient&&) noexcept;
    AsyncClient& operator=(AsyncClient&&) noexcept;
    AsyncClient(const AsyncClient&) = delete;
    AsyncClient& operator=(const AsyncClient&) = delete;

    asyncio::Coroutine<Response> request(str method, URL url, RequestOptions options = {});
    asyncio::Coroutine<Response> get(URL url, RequestOptions options = {});
    asyncio::Coroutine<Response> options(URL url, RequestOptions options = {});
    asyncio::Coroutine<Response> head(URL url, RequestOptions options = {});
    asyncio::Coroutine<Response> post(URL url, RequestOptions options = {});
    asyncio::Coroutine<Response> put(URL url, RequestOptions options = {});
    asyncio::Coroutine<Response> patch(URL url, RequestOptions options = {});
    asyncio::Coroutine<Response> delete_(URL url, RequestOptions options = {});

    Request build_request(const str& method, const URL& url, const RequestOptions& options = {}) const;
    asyncio::Coroutine<Response> send(Request request, SendOptions options = {});

    asyncio::Coroutine<void> aclose();
    bool is_closed() const noexcept;

    Headers& headers();
    QueryParams& params();
    const URL& base_url() const;
    Timeout& timeout();
    bool& follow_redirects();
    std::optional<std::size_t>& max_response_bytes();
    EventHooks& event_hooks();

private:
    std::unique_ptr<ClientCore> core_;
};

// ——— Module-level functions ———

// httpx.request(...) and httpx.get(...)'s keyword arguments, in httpx's order. Each call
// opens no connection pool of its own: the calls share one, so repeated calls to the same
// host reuse connections (httpx makes a new Client per call).
struct Options {
    QueryParams params;
    std::optional<Content> content;
    Dict data;
    std::optional<AnyObject> json;
    Headers headers;
    std::vector<std::pair<str, str>> cookies;
    std::optional<BasicAuth> auth;
    std::optional<str> proxy;
    Timeout timeout = Timeout(5.0);
    bool follow_redirects = false;
    std::variant<bool, str> verify = true;
    bool trust_env = true;
    std::optional<std::size_t> max_response_bytes;  // pyish's own; see ClientArgs
};

Response request(const str& method, const URL& url, const Options& options = {});
Response get(const URL& url, const Options& options = {});
Response options(const URL& url, const Options& options = {});
Response head(const URL& url, const Options& options = {});
Response post(const URL& url, const Options& options = {});
Response put(const URL& url, const Options& options = {});
Response patch(const URL& url, const Options& options = {});
Response delete_(const URL& url, const Options& options = {});

} // namespace pyish::httpx
