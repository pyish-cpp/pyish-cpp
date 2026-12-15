// Times pyish's zlib.crc32. python_zlib.py times the same in CPython. Best of 7 runs;
// throughput for the large data, time per call for the short.
#include <pyish/zlib.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

using namespace pyish;

namespace {

using Clock = std::chrono::steady_clock;
volatile std::uint32_t sink;

template<typename Fn>
double best(int runs, Fn&& fn) {
    double b = 1e300;
    for (int r = 0; r < runs; ++r) {
        const auto start = Clock::now();
        fn();
        b = std::min(b, std::chrono::duration<double>(Clock::now() - start).count());
    }
    return b;
}

std::string random_bytes(std::size_t n) {
    std::string out(n, '\0');
    std::uint64_t seed = 88172645463325252ull;
    for (char& c : out) {
        seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17;
        c = static_cast<char>(seed);
    }
    return out;
}

} // namespace

int main() {
    const std::string big = random_bytes(64 << 20);
    double s = best(7, [&] { sink = zlib::crc32(big); });
    std::printf("  %-46s %8.2f GB/s\n", "crc32, 64 MiB", big.size() / s / 1e9);
    s = best(7, [&] { sink = zlib::detail::crc32_portable(big.data(), big.size()); });
    std::printf("  %-46s %8.2f GB/s\n", "crc32 without CRC instructions, 64 MiB", big.size() / s / 1e9);

    const int n = 1000000;
    for (std::size_t size : {4u, 10u, 64u, 1024u}) {
        std::vector<std::string> items;
        for (int i = 0; i < 1000; ++i) items.push_back(random_bytes(size + i).substr(i));
        s = best(7, [&] {
            std::uint32_t total = 0;
            for (int i = 0; i < n; ++i) total += zlib::crc32(items[i % 1000]);
            sink = total;
        });
        char name[64];
        std::snprintf(name, sizeof name, "crc32, %zu bytes", size);
        std::printf("  %-46s %8.2f ns\n", name, s / n * 1e9);
    }

    // As the feature hashing of word shapes: zlib.crc32(shape.encode()) % N.
    const str shape("Xxxxx-dd");
    s = best(7, [&] {
        std::uint32_t total = 0;
        for (int i = 0; i < n; ++i) total += zlib::crc32(shape.encode()) % 4096;
        sink = total;
    });
    std::printf("  %-46s %8.2f ns\n", "crc32(shape.encode()) % 4096, 8 characters", s / n * 1e9);
    return 0;
}
