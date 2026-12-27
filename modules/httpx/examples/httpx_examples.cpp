// The examples in modules/httpx/README.md, kept true by scripts/check_examples.py. They talk to
// a small server this program starts on a free local port (see the end of the file), so the
// outputs show paths, never the port.
#include <pyish.h>
#include <pyish/httpx.h>

#include <json.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

using namespace pyish;

namespace {

std::string start_server();
std::string base;  // http://127.0.0.1:<port>

void quickstart() {
    // [example: quickstart]
    httpx::Response r = httpx::get(base + "/json");
    print(r, r.status_code(), r.reason_phrase(), r.http_version());
    print(r.headers()["content-type"]);

    AnyObject data = r.json();
    print(data.as<Dict>().at("name"), data.as<Dict>().at("tags"));
    print(httpx::get(base + "/hello").text());
    // [end]
}

void sending() {
    // [example: sending]
    httpx::Client client({.headers = {{"X-Request-Id", "42"}}, .base_url = base});

    AnyObject echo = client.get("/echo", {.params = {{"q", "pyish & c++"}, {"page", 2}}}).json();
    print(echo.as<Dict>().at("method"), echo.as<Dict>().at("path"), echo.as<Dict>().at("x-request-id"));

    echo = client.post("/echo", {.json = Dict{{"name", "pyish"}, {"stars", 42}}}).json();
    print(echo.as<Dict>().at("content-type"), echo.as<Dict>().at("body"));

    echo = client.post("/echo", {.data = Dict{{"user", "ada"}, {"lang", List{"c++", "python"}}}}).json();
    print(echo.as<Dict>().at("content-type"), echo.as<Dict>().at("body"));

    echo = client.put("/echo", {.content = "raw text", .headers = {{"Content-Type", "text/plain"}}}).json();
    print(echo.as<Dict>().at("method"), echo.as<Dict>().at("content-type"), echo.as<Dict>().at("body"));
    // [end]
}

void redirects() {
    // [example: redirects]
    httpx::Client client({.base_url = base});
    httpx::Response r = client.get("/old");  // httpx does not follow redirects by default
    print(r.status_code(), r.is_redirect(), r.headers()["location"], r.next_request()->url.path());

    r = client.get("/old", {.follow_redirects = true});
    print(r.status_code(), r.url().path(), r.text());
    for (const httpx::Response& hop : r.history()) print("  via", hop.status_code(), hop.url().path());
    // [end]
}

void errors() {
    // [example: errors]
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
    // [end]
}

void response_limit() {
    // [example: response_limit]
    httpx::Client client({.base_url = base, .max_response_bytes = 1000});
    print(client.get("/hello").content().size(), "bytes");
    try {
        client.get("/hello", {.max_response_bytes = 10});  // this request's limit, not the client's
    } catch (const httpx::ResponseTooLarge& e) {
        print("ResponseTooLarge:", e.what());
    }
    // [end]
}

// [example: async]
asyncio::Coroutine<std::size_t> fetch_all(httpx::AsyncClient& client, int n) {
    std::vector<asyncio::Coroutine<httpx::Response>> calls;
    for (int i = 0; i < n; ++i) calls.push_back(client.get(base + "/slow"));
    std::vector<httpx::Response> responses = co_await asyncio::gather(std::move(calls));
    co_return responses.size();
}
// [end]

void concurrency() {
    // [example: concurrency]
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
    // [end]
}

void models() {
    // [example: models]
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
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

// ——— The example server ———

std::string reply(int status, const std::string& reason, const std::string& type, const std::string& body,
                  const std::string& extra = "") {
    return "HTTP/1.1 " + std::to_string(status) + " " + reason + "\r\nContent-Type: " + type +
        "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n" + extra + "\r\n" + body;
}

std::string header_value(const std::string& head, const std::string& name) {
    std::string lower = head;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const std::size_t at = lower.find("\r\n" + name + ":");
    if (at == std::string::npos) return "";
    const std::size_t start = head.find_first_not_of(' ', at + 3 + name.size());
    return head.substr(start, head.find("\r\n", start) - start);
}

std::string answer(const std::string& head, const std::string& body) {
    const std::string method = head.substr(0, head.find(' '));
    const std::size_t p = head.find(' ') + 1;
    const std::string path = head.substr(p, head.find(' ', p) - p);
    if (path == "/hello") return reply(200, "OK", "text/plain; charset=utf-8", "Hello from the example server");
    if (path == "/json") return reply(200, "OK", "application/json", R"({"name": "pyish", "tags": ["c++", "python"]})");
    if (path.rfind("/echo", 0) == 0) {
        Dict echo;
        echo.set(str("method"), str(method));
        echo.set(str("path"), str(path));
        echo.set(str("x-request-id"), str(header_value(head, "x-request-id")));
        echo.set(str("content-type"), str(header_value(head, "content-type")));
        echo.set(str("body"), str(body));
        return reply(200, "OK", "application/json", json::dumps(echo).utf8());
    }
    if (path == "/status/404") return reply(404, "Not Found", "text/plain", "no such thing");
    if (path == "/old") return reply(301, "Moved Permanently", "text/plain", "", "Location: /hello\r\n");
    if (path == "/slow") {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        return reply(200, "OK", "text/plain", "finally");
    }
    return reply(404, "Not Found", "text/plain", "");
}

void serve(int fd) {
    std::string buffer;
    char chunk[16384];
    while (true) {
        std::size_t end;
        while ((end = buffer.find("\r\n\r\n")) == std::string::npos) {
            const ssize_t n = ::recv(fd, chunk, sizeof chunk, 0);
            if (n <= 0) {
                ::close(fd);
                return;
            }
            buffer.append(chunk, static_cast<std::size_t>(n));
        }
        const std::string head = buffer.substr(0, end + 2);
        const std::string length = header_value(head, "content-length");
        const std::size_t size = length.empty() ? 0 : std::stoul(length);
        while (buffer.size() < end + 4 + size) {
            const ssize_t n = ::recv(fd, chunk, sizeof chunk, 0);
            if (n <= 0) {
                ::close(fd);
                return;
            }
            buffer.append(chunk, static_cast<std::size_t>(n));
        }
        const std::string out = answer(head, buffer.substr(end + 4, size));
        buffer.erase(0, end + 4 + size);
        if (::send(fd, out.data(), out.size(), 0) < 0) {
            ::close(fd);
            return;
        }
    }
}

std::string start_server() {
    const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ::bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof addr);
    ::listen(listener, 256);
    socklen_t len = sizeof addr;
    ::getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &len);
    std::thread([listener] {
        while (true) {
            const int fd = ::accept(listener, nullptr, nullptr);
            if (fd >= 0) std::thread(serve, fd).detach();
        }
    }).detach();
    return "http://127.0.0.1:" + std::to_string(ntohs(addr.sin_port));
}

} // namespace

int main() {
    base = start_server();
    section("quickstart", quickstart);
    section("sending", sending);
    section("redirects", redirects);
    section("errors", errors);
    section("response_limit", response_limit);
    section("concurrency", concurrency);
    section("models", models);
    return 0;
}
