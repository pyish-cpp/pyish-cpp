// Times pyish's httpx against a local bench_server. Usage: httpx_benchmarks <base url>.
// python_httpx.py times the same work with httpx; compare.py runs both. Each row is the best
// of several runs: microseconds per request, or requests per second for the concurrent rows.
#include <pyish/httpx.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace pyish;

namespace {

using Clock = std::chrono::steady_clock;

volatile std::size_t sink;

template<typename Fn>
double best_seconds(int runs, Fn&& fn) {
    double best = 1e300;
    for (int r = 0; r < runs; ++r) {
        const auto start = Clock::now();
        fn();
        best = std::min(best, std::chrono::duration<double>(Clock::now() - start).count());
    }
    return best;
}

void per_request(const char* name, int n, double seconds) {
    std::printf("  %-44s %10.1f us\n", name, seconds / n * 1e6);
}

void per_call_ns(const char* name, int n, double seconds) {
    std::printf("  %-44s %10.1f ns\n", name, seconds / n * 1e9);
}

void rate(const char* name, int n, double seconds) {
    std::printf("  %-44s %10.0f req/s\n", name, n / seconds);
}

asyncio::Coroutine<std::size_t> one(httpx::AsyncClient& client, asyncio::Semaphore& sem, const std::string& url) {
    co_await sem.acquire();
    httpx::Response r = co_await client.get(url);
    sem.release();
    co_return r.content().size();
}

asyncio::Coroutine<std::size_t> many(const std::string& url, int n, int in_flight) {
    // Keep a connection per request in flight (the default keeps 20 and churns the rest).
    httpx::AsyncClient client({.limits = {.max_connections = 100, .max_keepalive_connections = 100}});
    asyncio::Semaphore sem(in_flight);
    std::vector<asyncio::Coroutine<std::size_t>> calls;
    calls.reserve(n);
    for (int i = 0; i < n; ++i) calls.push_back(one(client, sem, url));
    std::vector<std::size_t> sizes = co_await asyncio::gather(std::move(calls));
    std::size_t total = 0;
    for (std::size_t s : sizes) total += s;
    co_return total;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: httpx_benchmarks <base url>\n");
        return 2;
    }
    const std::string base = argv[1];
    const std::string small = base + "/small";
    const std::string big = base + "/big";

    std::printf("pyish httpx (libcurl %s)\n", "system");
    {
        httpx::Client client;
        client.get(small);  // connect once
        const int n = 2000;
        per_request("Client.get, small JSON", n, best_seconds(5, [&] {
            for (int i = 0; i < n; ++i) sink = client.get(small).content().size();
        }));
        per_request("Client.post(json=...)", n, best_seconds(5, [&] {
            for (int i = 0; i < n; ++i) sink = client.post(small, {.json = Dict{{"a", 1}, {"b", "two"}}}).content().size();
        }));
        per_request("Client.get, 100 KB body", 500, best_seconds(5, [&] {
            for (int i = 0; i < 500; ++i) sink = client.get(big).content().size();
        }));
        per_request("httpx.get (module function)", 200, best_seconds(3, [&] {
            for (int i = 0; i < 200; ++i) sink = httpx::get(small).content().size();
        }));

        const int threads = 8, each = 500;
        rate("8 threads sharing a Client", threads * each, best_seconds(3, [&] {
            std::vector<std::thread> pool;
            for (int t = 0; t < threads; ++t) {
                pool.emplace_back([&] {
                    for (int i = 0; i < each; ++i) sink = client.get(small).content().size();
                });
            }
            for (auto& t : pool) t.join();
        }));
    }
    {
        const int n = 5000;
        rate("AsyncClient, 100 in flight", n, best_seconds(3, [&] { sink = asyncio::run(many(small, n, 100)); }));
        rate("AsyncClient, 10 in flight", n, best_seconds(3, [&] { sink = asyncio::run(many(small, n, 10)); }));
    }
    {
        const int n = 100000;
        per_call_ns("URL(\"https://example.com/a/b?x=1&y=2\")", n, best_seconds(5, [&] {
            for (int i = 0; i < n; ++i) sink = httpx::URL("https://example.com/a/b?x=1&y=2").text().size();
        }));
        httpx::Response r(200, {.content = R"({"ok": true, "value": 42, "items": [1, 2, 3], "name": "pyish"})"});
        per_call_ns("Response.json(), small document", n, best_seconds(5, [&] {
            for (int i = 0; i < n; ++i) sink = r.json().as<Dict>().size();
        }));
    }
}
