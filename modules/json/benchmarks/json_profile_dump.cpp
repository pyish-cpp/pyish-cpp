#include <cstdlib>
#include <iostream>

#include "json_benchmark_support.h"
#include "json.h"

namespace {

int parse_iterations(int argc, char** argv, int default_value) {
    if (argc < 2) {
        return default_value;
    }
    const int parsed = std::atoi(argv[1]);
    return parsed > 0 ? parsed : default_value;
}

} // namespace

int main(int argc, char** argv) {
    using namespace pyish;

    const int iterations = parse_iterations(argc, argv, 500);
    const AnyObject payload = pyish::json::benchmark_support::make_payload();

    std::size_t total_bytes = 0;
    for (int i = 0; i < iterations; ++i) {
        const str encoded = pyish::json::dumps(payload, {.separators = pyish::json::compact});
        total_bytes += encoded.utf8_ref().size();
    }

    std::cout << "mode: dump\n";
    std::cout << "iterations: " << iterations << '\n';
    std::cout << "total bytes: " << total_bytes << std::endl;
    std::_Exit(0);
}
