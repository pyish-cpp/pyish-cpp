// Starting a program and waiting for it; python_subprocess.py does the same. The second is
// with 1 GiB of this process's memory in use, which a fork would have to map again.
#include <pyish/subprocess.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>

namespace {

void measure(const char* name) {
    using clock = std::chrono::steady_clock;
    std::vector<double> times;
    for (int i = 0; i < 400; ++i) {
        const auto start = clock::now();
        if (pyish::subprocess::Popen({"/usr/bin/true"}).wait() != 0) std::abort();
        times.push_back(std::chrono::duration<double, std::micro>(clock::now() - start).count());
    }
    std::sort(times.begin(), times.end());
    std::printf("%s: median %.0f us\n", name, times[times.size() / 2]);
}

} // namespace

int main() {
    measure("start and wait");
    const std::vector<char> memory(std::size_t{1} << 30, 1);
    measure("start and wait, 1 GiB in use");
    return memory[5] == 1 ? 0 : 1;
}
