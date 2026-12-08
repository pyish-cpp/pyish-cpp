// Times common pyish::str operations on an ASCII and a non-ASCII sentence, in ns per call.
// Build in Release (the default). Each row is the best of several runs, to damp noise.
//
// "fresh" rows construct a new str each call, so they include building its code-point
// index (free for ASCII); the others reuse one str whose index is already built.
#include <pyish.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>

using pyish::str;

namespace {

using Clock = std::chrono::steady_clock;

volatile std::size_t sink;  // keeps results observable so the work is not optimized away

template<typename Fn>
void run(const char* name, int iterations, Fn&& fn) {
    constexpr int runs = 5;
    double best = 1e300;
    for (int r = 0; r < runs; ++r) {
        std::size_t total = 0;
        const auto start = Clock::now();
        for (int i = 0; i < iterations; ++i) {
            total += fn();
        }
        const auto end = Clock::now();
        sink = total;
        best = std::min(best, std::chrono::duration<double, std::nano>(end - start).count() / iterations);
    }
    std::printf("  %-28s %9.1f ns\n", name, best);
}

void bench(const char* label, const std::string& text) {
    std::printf("%s (%zu bytes)\n", label, text.size());
    const str s(text);
    (void)s.length();  // build the index once for the rows that reuse s

    run("len (fresh)", 200000, [&] { return str(text).length(); });
    run("char_at (fresh)", 200000, [&] { return static_cast<std::size_t>(str(text).char_at(30)); });
    run("find (fresh)", 200000, [&] { return str(text).find(str("here")); });
    run("startswith (fresh)", 200000, [&] { return static_cast<std::size_t>(str(text).startswith(str("The"))); });
    run("isalpha (fresh)", 200000, [&] { return static_cast<std::size_t>(str(text).isalpha()); });
    run("strip (fresh)", 100000, [&] { return str(text).strip().utf8_ref().size(); });
    run("split()", 100000, [&] { return s.split().size(); });
    run("split(',')", 100000, [&] { return s.split(str(",")).size(); });
    run("replace", 100000, [&] { return s.replace(str("e"), str("E")).utf8_ref().size(); });
    run("upper", 100000, [&] { return s.upper().utf8_ref().size(); });
    run("lower", 100000, [&] { return s.lower().utf8_ref().size(); });
    run("casefold", 100000, [&] { return s.casefold().utf8_ref().size(); });
    run("title", 100000, [&] { return s.title().utf8_ref().size(); });
    run("capitalize", 100000, [&] { return s.capitalize().utf8_ref().size(); });
    run("swapcase", 100000, [&] { return s.swapcase().utf8_ref().size(); });
    run("isupper", 200000, [&] { return static_cast<std::size_t>(s.isupper()); });
    run("isspace", 200000, [&] { return static_cast<std::size_t>(s.isspace()); });
    run("isidentifier", 200000, [&] { return static_cast<std::size_t>(s.isidentifier()); });
    run("%-format", 100000, [&] {
        return (str("%s: %d rows in %.2f s (%x)") % pyish::Tuple{s, 12345, 0.123456, 255}).utf8_ref().size();
    });
    run("slice [5:40]", 100000, [&] { return s.slice(5, 40).utf8_ref().size(); });
    run("split + strip + upper", 50000, [&] {
        std::size_t n = 0;
        for (const auto& word : s.split()) {
            n += word.strip().upper().length();
        }
        return n;
    });
}

} // namespace

int main() {
    bench("ascii", "The quick brown fox jumps over the lazy dog, again and again; 12345 words here.");
    bench("non-ascii", "Ünïcödé text — with ß and 日本語 mixed into a fairly ordinary sentence here.");
    return 0;
}
