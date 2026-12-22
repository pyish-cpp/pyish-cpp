// Round trips of a message to another process and back; python_connection.py does the same.
#include <pyish/multiprocessing/connection.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

int main() {
    using namespace pyish;
    using clock = std::chrono::steady_clock;
    auto [ours, theirs] = multiprocessing::Pipe();
    const pid_t child = ::fork();  // no threads yet, and this is only a benchmark
    if (child == 0) {
        ours.close();
        std::vector<std::uint8_t> buf(4 << 20);
        try {
            for (;;) theirs.send_bytes(buf, 0, static_cast<std::int64_t>(theirs.recv_bytes_into(buf)));
        } catch (const EOFError&) {
        }
        ::_exit(0);
    }
    theirs.close();
    for (const std::size_t size : {16, 1024, 16384, 65536, 1 << 20}) {
        const std::vector<std::uint8_t> data(size, 'x');
        std::vector<double> times;
        const auto end = clock::now() + std::chrono::seconds(1);
        for (auto start = clock::now(); start < end; start = clock::now()) {
            ours.send_bytes(data);
            if (ours.recv_bytes().size() != size) return 1;
            times.push_back(std::chrono::duration<double, std::micro>(clock::now() - start).count());
        }
        std::sort(times.begin(), times.end());
        std::printf("round trip %8zu bytes: median %7.1f us, 99%% %7.1f us\n", size, times[times.size() / 2],
            times[times.size() * 99 / 100]);
    }
    ours.close();
    ::waitpid(child, nullptr, 0);
    return 0;
}
