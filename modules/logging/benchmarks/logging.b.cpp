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
