# httpx

[httpx](https://www.python-httpx.org/), Python's HTTP client, with its API and behaviour, on
[libcurl](https://curl.se/libcurl/): connection pooling, HTTP/1.1 and HTTP/2, TLS, proxies and
decompression come from curl, and requests run concurrently from threads (`Client`) or
coroutines (`AsyncClient`).

```cpp
#include <pyish/httpx.h>  // CMake: target_link_libraries(app PRIVATE pyish::httpx)
```

Everything is in `pyish::httpx`. The models (`URL`, `QueryParams`, `Headers`, `Request`,
`Response`), the default headers, redirects, errors and their messages follow httpx 0.29;
`tests/check_urls.py` and `tests/check_client.py` compare them with httpx itself. Keyword
arguments are designated initializers, in httpx's order: `client.get(url, {.params = ...,
.headers = ...})`. `delete` is a C++ keyword, so the method is `delete_`.

libcurl is the system's, linked dynamically (macOS includes it; on Linux install
`libcurl4-openssl-dev` or `libcurl-devel`), so curl's security fixes arrive with system updates.

## Requests and responses

<!-- example: examples/httpx_examples.cpp#quickstart -->
```cpp
httpx::Response r = httpx::get(base + "/json");
print(r, r.status_code(), r.reason_phrase(), r.http_version());
print(r.headers()["content-type"]);

AnyObject data = r.json();
print(data.as<Dict>().at("name"), data.as<Dict>().at("tags"));
print(httpx::get(base + "/hello").text());
```

<!-- output: examples/httpx_examples.cpp#quickstart -->
```text
<Response [200 OK]> 200 OK HTTP/1.1
application/json
pyish ["c++", "python"]
Hello from the example server
```

`text()` decodes the body with the `charset` of `Content-Type` (UTF-8 if there is none),
replacing invalid bytes, and `json()` parses it with pyish's `json`. `content()` is the body as
`Bytes`, decompressed (`gzip`, `deflate`, and `br` and `zstd` when libcurl has them).

## Sending data

A `Client` keeps connections open between requests and holds defaults for them (`base_url`,
`headers`, `params`, `auth`, `timeout`, `follow_redirects`, ...). `params` are added to the
query, `json` sends JSON, `data` a urlencoded form, and `content` text or bytes as they are.

<!-- example: examples/httpx_examples.cpp#sending -->
```cpp
httpx::Client client({.headers = {{"X-Request-Id", "42"}}, .base_url = base});

AnyObject echo = client.get("/echo", {.params = {{"q", "pyish & c++"}, {"page", 2}}}).json();
print(echo.as<Dict>().at("method"), echo.as<Dict>().at("path"), echo.as<Dict>().at("x-request-id"));

echo = client.post("/echo", {.json = Dict{{"name", "pyish"}, {"stars", 42}}}).json();
print(echo.as<Dict>().at("content-type"), echo.as<Dict>().at("body"));

echo = client.post("/echo", {.data = Dict{{"user", "ada"}, {"lang", List{"c++", "python"}}}}).json();
print(echo.as<Dict>().at("content-type"), echo.as<Dict>().at("body"));

echo = client.put("/echo", {.content = "raw text", .headers = {{"Content-Type", "text/plain"}}}).json();
print(echo.as<Dict>().at("method"), echo.as<Dict>().at("content-type"), echo.as<Dict>().at("body"));
```

<!-- output: examples/httpx_examples.cpp#sending -->
```text
GET /echo?q=pyish+%26+c%2B%2B&page=2 42
application/json {"name":"pyish","stars":42}
application/x-www-form-urlencoded user=ada&lang=c%2B%2B&lang=python
PUT text/plain raw text
```

The headers sent are httpx's: `Host`, `Accept: */*`, `Accept-Encoding`, `Connection:
keep-alive` and `User-Agent`, then the request's own; the body's `Content-Length` and
`Content-Type` come from what is sent. The `User-Agent` is `pyish-httpx/0.29`.

## Redirects

As in httpx, redirects are not followed unless `follow_redirects` is set (on the client or the
request); the response to a redirect has `next_request`, and a followed chain is in `history()`.
303 (and 302, and 301 for a POST) turn the request into a GET without a body;
`Authorization` is dropped when the redirect leaves the origin.

<!-- example: examples/httpx_examples.cpp#redirects -->
```cpp
httpx::Client client({.base_url = base});
httpx::Response r = client.get("/old");  // httpx does not follow redirects by default
print(r.status_code(), r.is_redirect(), r.headers()["location"], r.next_request()->url.path());

r = client.get("/old", {.follow_redirects = true});
print(r.status_code(), r.url().path(), r.text());
for (const httpx::Response& hop : r.history()) print("  via", hop.status_code(), hop.url().path());
```

<!-- output: examples/httpx_examples.cpp#redirects -->
```text
301 True /hello /hello
200 /hello Hello from the example server
  via 301 /old
```

## Errors and timeouts

A response with an error status is still a response; `raise_for_status()` raises
`HTTPStatusError` for anything but 2xx. Failures to get a response raise httpx's exceptions:
`ConnectError`, `ReadError`, `RemoteProtocolError`, ..., all `RequestError`s, and timeouts as
`ConnectTimeout`, `ReadTimeout`, `WriteTimeout` and `PoolTimeout`, all `TimeoutException`s.
The default timeout is 5 seconds for each phase, as httpx's: `Timeout(10.0)` sets them all,
`Timeout(10.0, {.connect = 60.0})` one of them, and `Timeout(std::nullopt)` none.

<!-- example: examples/httpx_examples.cpp#errors -->
```cpp
httpx::Response missing = httpx::get(base + "/status/404");
print(missing.is_error(), missing.is_client_error());
try {
    missing.raise_for_status();
} catch (const httpx::HTTPStatusError& e) {
    print("HTTPStatusError:", e.response().status_code(), e.request().url.path());
}

try {
    httpx::get(base + "/slow", {.timeout = httpx::Timeout(0.1)});
} catch (const httpx::TimeoutException& e) {  // here a ReadTimeout
    print("timed out:", e.request().url.path());
}
try {
    httpx::get("http://127.0.0.1:1/");
} catch (const httpx::ConnectError&) {
    print("could not connect");
} catch (const httpx::RequestError&) {
    print("some other transport error");
}
```

<!-- output: examples/httpx_examples.cpp#errors -->
```text
True True
HTTPStatusError: 404 /status/404
timed out: /slow
could not connect
```

## Limiting the size of a response

`max_response_bytes` is pyish's own; httpx has no such option. It is the largest body to accept,
for a client, a request or a module function (`httpx::get(url, {.max_response_bytes = ...})`).
A larger body raises `ResponseTooLarge` without being read to its end: from the headers if its
`Content-Length` is over the limit, and otherwise when the bytes that have arrived pass it. So a
server cannot make the client hold a body much larger than the limit, whatever it declares.

<!-- example: examples/httpx_examples.cpp#response_limit -->
```cpp
httpx::Client client({.base_url = base, .max_response_bytes = 1000});
print(client.get("/hello").content().size(), "bytes");
try {
    client.get("/hello", {.max_response_bytes = 10});  // this request's limit, not the client's
} catch (const httpx::ResponseTooLarge& e) {
    print("ResponseTooLarge:", e.what());
}
```

<!-- output: examples/httpx_examples.cpp#response_limit -->
```text
29 bytes
ResponseTooLarge: Response body is larger than max_response_bytes (10 bytes).
```

- The limit is on `content()`, so on the decompressed size: a small `gzip` body that expands past
  the limit is stopped as it expands.
- `ResponseTooLarge` is a `RequestError`, but not a `TransportError`, so it can be told from a
  failure of the network or the server.
- There is no limit unless one is set. A request's limit replaces its client's, and
  `std::numeric_limits<std::size_t>::max()` lifts it for one request.
- With redirects, each response on the way has the same limit.
- The connection is closed, not reused. In HTTP/2 only the request's stream is reset, and the
  connection's other requests carry on.

## Many requests at once

`AsyncClient` has the same methods, returning coroutines (see [asyncio](../asyncio/README.md)):
`gather` them, and the requests run together on the event loop, sharing connections (and HTTP/2
streams). Threads may also share one `Client`: each call blocks its own thread, and the requests
run together over the client's connections.

<!-- example: examples/httpx_examples.cpp#async -->
```cpp
asyncio::Coroutine<std::size_t> fetch_all(httpx::AsyncClient& client, int n) {
    std::vector<asyncio::Coroutine<httpx::Response>> calls;
    for (int i = 0; i < n; ++i) calls.push_back(client.get(base + "/slow"));
    std::vector<httpx::Response> responses = co_await asyncio::gather(std::move(calls));
    co_return responses.size();
}
```

<!-- example: examples/httpx_examples.cpp#concurrency -->
```cpp
// 50 requests that each take 1 second at the server, all at once:
auto start = std::chrono::steady_clock::now();
httpx::AsyncClient aclient;
std::size_t done = asyncio::run(fetch_all(aclient, 50));
double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
print(done, "responses, in under 2 seconds:", seconds < 2.0);

// Threads may share one Client: their requests run together over its connections.
httpx::Client client;
std::atomic<int> ok = 0;
std::vector<std::thread> threads;
for (int t = 0; t < 8; ++t) {
    threads.emplace_back([&] {
        for (int i = 0; i < 10; ++i) ok += client.get(base + "/hello").is_success();
    });
}
for (auto& t : threads) t.join();
print(ok.load(), "requests from 8 threads");
```

<!-- output: examples/httpx_examples.cpp#concurrency -->
```text
50 responses, in under 2 seconds: True
80 requests from 8 threads
```

Like httpx's, the connection pool keeps at most 100 connections, of which 20 stay open when idle
(`Limits`). With more than 20 requests at a time to one host, raise `max_keepalive_connections`
too (`.limits = {.max_connections = 100, .max_keepalive_connections = 100}`), or connections are
closed and reopened. With `http2 = true`, requests to one host share a connection.

## URLs, query parameters and headers

`URL` parses and normalizes as httpx does: lowercase scheme and host, international hosts in
their IDNA form, default ports dropped, `.` and `..` resolved, unsafe characters percent-encoded.
`QueryParams` is an immutable multi-dict and `Headers` an ordered, case-insensitive one.

<!-- example: examples/httpx_examples.cpp#models -->
```cpp
httpx::URL url("https://user:secret@Müller.example:443/a/../b c?q=1#top");
print(url);                                  // normalized: no default port, IDNA host
print(url.host(), url.raw_host(), url.port() ? "a port" : "default port");
print(url.path(), url.raw_path(), url.params()["q"]);
print(url.join("../other"), url.copy_with({.scheme = str("http")}));

httpx::QueryParams params("a=1&a=2&b=x+y");
print(params.get_list("a"), params["b"], params.merge({{"c", true}}));

httpx::Headers headers{{"Content-Type", "text/html"}, {"Set-Cookie", "a=1"}, {"Set-Cookie", "b=2"}};
print(headers["content-type"], headers["set-cookie"], headers.get_list("set-cookie"));
print(headers);
```

<!-- output: examples/httpx_examples.cpp#models -->
```text
https://user:secret@xn--mller-kva.example/b%20c?q=1#top
müller.example b'xn--mller-kva.example' default port
/b c b'/b%20c?q=1' 1
https://user:secret@xn--mller-kva.example/other http://user:secret@xn--mller-kva.example/b%20c?q=1#top
["1", "2"] x y a=1&a=2&b=x+y&c=true
text/html a=1, b=2 ["a=1", "b=2"]
Headers([("content-type", "text/html"), ("set-cookie", "a=1"), ("set-cookie", "b=2")])
```

## Speed

Microseconds per request (less is better) or requests per second (more is better), against a
local C++ HTTP/1.1 server (`benchmarks/compare.py`, which runs `httpx.b.cpp` and
`python_httpx.py`), on an Apple M3 Ultra with httpx 0.29 on Python 3.14:

| | pyish | httpx |
|---|---:|---:|
| `Client.get`, small JSON | 41.6 µs | 159.6 µs |
| `Client.post(json=...)` | 44.0 µs | 188.7 µs |
| `Client.get`, 100 KB body | 61.8 µs | 214.2 µs |
| `httpx.get` (module function) | 42.7 µs | 2928.1 µs |
| 8 threads sharing a `Client` | 58,703 req/s | 3,682 req/s |
| `AsyncClient`, 100 requests in flight | 56,489 req/s | 501 req/s |
| `AsyncClient`, 10 requests in flight | 50,920 req/s | 1,289 req/s |
| `URL("https://example.com/a/b?x=1&y=2")` | 243 ns | 5,802 ns |
| `Response.json()`, small document | 250 ns | 1,094 ns |

`httpx.get` in httpx opens a new client, and so a new connection, for every call; pyish's
module functions share one pool. httpx's `AsyncClient` slows down as more requests are in
flight (its pool is the bottleneck); pyish's is driven by curl's multi interface.

## Differences from httpx

- Responses are read whole: there is no `stream()`, so `iter_bytes()` and `iter_lines()` work on
  the body already read, and there is no `iter_text()` or `iter_raw()`.
- `max_response_bytes` and `ResponseTooLarge` are additions (see
  [above](#limiting-the-size-of-a-response)); in httpx this takes `stream()` and `iter_bytes()`.
- No multipart uploads (`files=`), no `DigestAuth` or custom `Auth` flows (`auth` is a
  `BasicAuth`), and no `mounts` or custom transports.
- Cookies: a `Client` keeps the cookies servers set (in curl's cookie engine) and sends them back,
  as httpx's does, but `client.cookies` and `response.cookies` are not available, and the module
  functions do not carry cookies across a redirect. The `Cookie` header goes straight after
  `Host`, where httpx puts it last.
- Error messages for transport errors are curl's (`Failed to connect to 127.0.0.1 port 1 ...`),
  not those of Python's socket and ssl modules; the exception classes are httpx's.
- `content()` is a `Bytes`, whose `to_string()` is Python's `str(content)`: the representation
  (`b'...'`), not the bytes. The bytes themselves are `content().data()`.
- `Response.text()` decodes UTF-8, ASCII, Latin-1 and Windows-1252; a `charset` pyish cannot
  decode falls back to UTF-8 (httpx would use Python's codec).
- For international domain names, the IDNA checks leave out NFC normalization, the Bidi rule and
  the CONTEXTJ/CONTEXTO rules; such names are encoded the same, and a few invalid ones are
  accepted.
- `elapsed()` is a `std::chrono::duration<double>` (seconds), where httpx gives a `timedelta`.
- `AsyncClient` runs on the asyncio loop of the thread that uses it; using it from a second loop
  (another `asyncio::run`) starts a new connection pool there.
- Object reprs use pyish's double quotes: `URL("https://example.com/")`.
