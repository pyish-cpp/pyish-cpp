// Creating, filling and freeing a block, and filling one that is kept; python_shared_memory.py
// does the same.
#include <pyish/multiprocessing/shared_memory.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

template<typename Fn>
void measure(const char* name, std::size_t size, Fn&& fn) {
    using clock = std::chrono::steady_clock;
    std::vector<double> times;
    const auto end = clock::now() + std::chrono::milliseconds(700);
    for (auto start = clock::now(); start < end; start = clock::now()) {
        fn();
        times.push_back(std::chrono::duration<double, std::micro>(clock::now() - start).count());
    }
    std::sort(times.begin(), times.end());
    std::printf("%-24s %9zu bytes: median %8.1f us\n", name, size, times[times.size() / 2]);
}

int main() {
    using pyish::multiprocessing::shared_memory::SharedMemory;
    for (const std::size_t size : {std::size_t{4096}, std::size_t{1} << 20, std::size_t{32} << 20}) {
        const std::vector<std::uint8_t> data(size, 1);
        const auto length = static_cast<std::int64_t>(size);
        measure("create, fill, free", size, [&] {
            SharedMemory shm({.create = true, .size = length});
            shm.unlink();
            std::memcpy(shm.buf().data(), data.data(), size);
        });
        SharedMemory kept({.create = true, .size = length});
        kept.unlink();
        measure("fill one that is kept", size, [&] { std::memcpy(kept.buf().data(), data.data(), size); });
    }
    return 0;
}
