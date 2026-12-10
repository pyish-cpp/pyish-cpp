#include <chrono>
#include <iomanip>
#include <iostream>
#include <string>

#include "json_benchmark_support.h"
#include "json.h"

namespace {

using Clock = std::chrono::steady_clock;

template<typename Fn>
double benchmark_ms(Fn&& fn, int iterations) {
    const auto start = Clock::now();
    for (int i = 0; i < iterations; ++i) {
        fn();
    }
    const auto end = Clock::now();
    return std::chrono::duration<double, std::milli>(end - start).count();
}

double mib_per_second(std::size_t bytes, int iterations, double total_ms) {
    const double total_bytes = static_cast<double>(bytes) * static_cast<double>(iterations);
    const double seconds = total_ms / 1000.0;
    return seconds > 0.0 ? (total_bytes / (1024.0 * 1024.0)) / seconds : 0.0;
}

} // namespace

int main() {
    using namespace pyish;

    const AnyObject payload = pyish::json::benchmark_support::make_payload();
    const str encoded = pyish::json::dumps(payload, {.separators = pyish::json::compact});
    const std::size_t bytes = encoded.utf8().size();

    const int dump_iterations = 50;
    const int load_iterations = 50;

    const double dump_ms = benchmark_ms([&]() {
        volatile auto out = pyish::json::dumps(payload, {.separators = pyish::json::compact});
        (void)out;
    }, dump_iterations);

    const double load_ms = benchmark_ms([&]() {
        volatile auto out = pyish::json::loads(encoded);
        (void)out;
    }, load_iterations);

    const AnyObject decoded = pyish::json::loads(encoded);

    std::cout << "module: " << pyish::json::module_name() << '\n';
    std::cout << "payload bytes: " << bytes << '\n';
    std::cout << "decoded type: " << decoded.type_name() << '\n';
    std::cout << std::fixed << std::setprecision(3);
    std::cout << "dump iterations: " << dump_iterations
              << ", total ms: " << dump_ms
              << ", avg ms: " << (dump_ms / dump_iterations)
              << ", MiB/s: " << mib_per_second(bytes, dump_iterations, dump_ms) << '\n';
    std::cout << "load iterations: " << load_iterations
              << ", total ms: " << load_ms
              << ", avg ms: " << (load_ms / load_iterations)
              << ", MiB/s: " << mib_per_second(bytes, load_iterations, load_ms) << '\n';

    return 0;
}
