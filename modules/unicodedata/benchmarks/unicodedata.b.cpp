// Times pyish's unicodedata. python_unicodedata.py times the same in CPython. Best of 7 runs;
// throughput for the large texts, time per call for the short ones.
#include <pyish/unicodedata.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>

using namespace pyish;
namespace ud = pyish::unicodedata;

namespace {

using Clock = std::chrono::steady_clock;
volatile std::size_t sink;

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

std::string repeat(const std::string& unit, std::size_t bytes) {
    std::string out;
    while (out.size() < bytes) out += unit;
    return out;
}

void throughput(const char* name, const std::string& text, ud::Form form) {
    const double s = best(7, [&] { sink = ud::is_normalized(form, std::string_view(text)); });
    std::printf("  %-46s %8.2f GB/s\n", name, text.size() / s / 1e9);
}

void per_call(const char* name, int n, const str& text, ud::Form form) {
    const double s = best(7, [&] {
        for (int i = 0; i < n; ++i) sink = ud::normalize(form, text).utf8_ref().size();
    });
    std::printf("  %-46s %8.2f us\n", name, s / n * 1e6);
}

} // namespace

int main() {
    const std::size_t big = 64 << 20;  // 64 MiB
    const std::string ascii = repeat("The quick brown fox jumps over the lazy dog. ", big);
    const std::string french = repeat("Le cœur déçu mais l'âme plutôt naïve, Louÿs rêva de crapaüter en canoë. ", big);
    const std::string chinese = repeat("\xE4\xB8\xAD\xE6\x96\x87\xE6\xB5\x8B\xE8\xAF\x95\xE6\x96\x87\xE6\x9C\xAC\xEF\xBC\x8C", big);
    std::printf("unicodedata %s\n", std::string(ud::unidata_version).c_str());
    throughput("is_normalized NFC, ASCII, 64 MiB", ascii, ud::Form::NFC);
    throughput("is_normalized NFC, French (NFC), 64 MiB", french, ud::Form::NFC);
    throughput("is_normalized NFC, Chinese, 64 MiB", chinese, ud::Form::NFC);
    throughput("is_normalized NFD, French (NFC: no), 64 MiB", french, ud::Form::NFD);

    const str quote_nfc(repeat("Le cœur déçu mais l'âme plutôt naïve. ", 4096));
    const str quote_nfd = ud::normalize(ud::Form::NFD, quote_nfc);
    per_call("normalize NFC, 4 KiB already NFC", 2000, quote_nfc, ud::Form::NFC);
    per_call("normalize NFC, 4 KiB from NFD", 2000, quote_nfd, ud::Form::NFC);
    per_call("normalize NFD, 4 KiB", 2000, quote_nfc, ud::Form::NFD);
    per_call("normalize NFKC, 4 KiB from NFD", 2000, quote_nfd, ud::Form::NFKC);
}
