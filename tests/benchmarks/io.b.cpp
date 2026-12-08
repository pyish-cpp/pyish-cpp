// Times pyish's io on a generated 20 MB text file (ASCII, then mixed non-ASCII), in ms; the
// best of several runs. python_io.py does the same with CPython.
#include <pyish.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <unistd.h>

using namespace pyish;

namespace {

using Clock = std::chrono::steady_clock;
volatile std::size_t sink;

template<typename Fn>
void run(const char* name, Fn&& fn) {
    double best = 1e300;
    for (int r = 0; r < 5; ++r) {
        const auto start = Clock::now();
        sink = fn();
        best = std::min(best, std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    }
    std::printf("  %-26s %8.2f ms\n", name, best);
}

// Line i of the benchmark text; the same text as python_io.py makes.
std::string line_for(std::size_t i, bool ascii) {
    std::string line = ascii ? "line " : "lïne ";
    line += std::to_string(i);
    line += ascii ? " the quick brown fox jumps over the lazy dog\n" : " the quick brøwn fox — 日本語 over the lazy dog\n";
    return line;
}

void bench(const char* label, bool ascii, const std::string& path) {
    constexpr std::size_t lines = 400000;
    {
        auto f = open<Bytes>(path, "wb");
        std::string all;
        for (std::size_t i = 0; i < lines; ++i) all += line_for(i, ascii);
        f.write(Bytes(std::move(all)));
    }
    std::printf("%s (%zu MB)\n", label, static_cast<std::size_t>(std::filesystem::file_size(path) >> 20));
    run("for line in f", [&] {
        std::size_t n = 0;
        for (const str& line : open(path)) n += line.utf8_ref().size();
        return n;
    });
    run("read()", [&] { return open(path).read().utf8_ref().size(); });
    run("readlines()", [&] { return open(path).readlines().size(); });
    run("lines + split()", [&] {
        std::size_t n = 0;
        for (const str& line : open(path)) n += line.split().size();
        return n;
    });
    run("binary read()", [&] { return open<Bytes>(path).read().size(); });
    run("binary for line in f", [&] {
        std::size_t n = 0;
        for (const Bytes& line : open<Bytes>(path)) n += line.size();
        return n;
    });
    const std::string out = path + ".out";
    std::vector<str> text;
    for (std::size_t i = 0; i < lines; ++i) text.emplace_back(line_for(i, ascii));
    run("write(line) x 400k", [&] {
        auto f = open(out, "w");
        for (const str& line : text) f.write(line);
        return std::size_t{1};
    });
    run("print(i, word) x 400k", [&] {
        auto f = open(out, "w");
        for (std::size_t i = 0; i < lines; ++i) print(i, "word", kw::file = f);
        return std::size_t{1};
    });
    std::filesystem::remove(out);
}

} // namespace

int main() {
    const std::string path = (std::filesystem::temp_directory_path() / ("pyish_io_bench_" + std::to_string(::getpid()))).string();
    bench("ascii", true, path);
    bench("non-ascii", false, path);
    std::filesystem::remove(path);
    return 0;
}
