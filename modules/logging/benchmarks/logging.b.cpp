// Times pyish logging calls, in ns per call (best of 5); python_logging.py times the same in
// CPython.
#include <pyish/logging.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <unistd.h>

using namespace pyish;
namespace lg = pyish::logging;

namespace {

template<typename Fn>
void run(const char* name, int iterations, Fn&& fn) {
    double best = 1e300;
    for (int r = 0; r < 5; ++r) {
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < iterations; ++i) fn(i);
        best = std::min(best, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / iterations);
    }
    std::printf("  %-34s %8.1f ns\n", name, best);
}

std::shared_ptr<lg::Handler> file_handler(const std::string& path, const char* fmt) {
    auto handler = std::make_shared<lg::FileHandler>(str(path), str("w"));
    handler->setFormatter(std::make_shared<lg::Formatter>(str(fmt)));
    return handler;
}

} // namespace

int main() {
    const std::string path = (std::filesystem::temp_directory_path() / ("pyish_log_bench_" + std::to_string(::getpid()))).string();
    std::printf("logging\n");

    auto& quiet = lg::getLogger("bench.quiet");
    quiet.setLevel(lg::WARNING);
    run("disabled debug(\"%d\", i)", 2000000, [&](int i) { quiet.debug("value %d", i); });

    auto& null = lg::getLogger("bench.null");
    null.setLevel(lg::INFO);
    null.set_propagate(false);
    null.addHandler(std::make_shared<lg::NullHandler>());
    run("info -> NullHandler", 200000, [&](int i) { null.info("value %d", i); });

    // LoggerAdapter: context on every record, from a fixed set of loggers.
    const Dict context{{"request", "r-1234"}, {"page", 3}, {"stage", "render"}};
    lg::LoggerAdapter quiet_adapter(quiet, context);
    run("adapter: disabled debug(\"%d\", i)", 2000000, [&](int i) { quiet_adapter.debug("value %d", i); });
    run("adapter: make one (3-key extra)", 2000000, [&](int i) {
        lg::LoggerAdapter made(quiet, context);
        made.debug("value %d", i);
    });
    lg::LoggerAdapter null_adapter(null, context);
    run("adapter: info -> NullHandler", 200000, [&](int i) { null_adapter.info("value %d", i); });
    lg::LoggerAdapter merging(null, context, true);
    const Dict call_extra{{"page", 4}};
    run("adapter: merge_extra info -> NullHandler", 200000,
        [&](int i) { merging.info("value %d", i, kw::extra = call_extra); });
    auto& with_fields = lg::getLogger("bench.fields");
    with_fields.setLevel(lg::INFO);
    with_fields.set_propagate(false);
    with_fields.addHandler(file_handler(path, "%(levelname)s:%(request)s:%(page)s:%(message)s"));
    lg::LoggerAdapter file_adapter(with_fields, context);
    run("adapter: info -> file with extra fields", 200000, [&](int i) { file_adapter.info("value %d", i); });

    auto& plain = lg::getLogger("bench.plain");
    plain.setLevel(lg::INFO);
    plain.set_propagate(false);
    plain.addHandler(file_handler(path, "%(levelname)s:%(name)s:%(message)s"));
    run("info -> file, no time", 200000, [&](int i) { plain.info("request %d took %.2f ms", i, 1.25); });

    auto& timed = lg::getLogger("bench.timed");
    timed.setLevel(lg::INFO);
    timed.set_propagate(false);
    timed.addHandler(file_handler(path, "%(asctime)s %(levelname)s %(name)s: %(message)s"));
    run("info -> file, with asctime", 200000, [&](int i) { timed.info("request %d took %.2f ms", i, 1.25); });

    lg::root().setLevel(lg::INFO);
    lg::root().addHandler(file_handler(path, "%(levelname)s:%(name)s:%(message)s"));
    auto& deep = lg::getLogger("bench.deep.a.b");
    run("info propagated 4 levels to root", 200000, [&](int i) { deep.info("value %d", i); });

    lg::shutdown();
    std::filesystem::remove(path);
    return 0;
}
