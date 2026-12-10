// Runs pyish's unicodedata for check_unicodedata.py. Each input line is code points in hex
// ("0041 0301"), or "ALL" for every code point but the surrogates, one per line. Each output
// line: the four forms (NFC, NFD, NFKC, NFKD) as hex, the four is_normalized answers, and, for
// one code point, combining() and decomposition().
#include <pyish/unicodedata.h>

#include <pyish/detail/unicode.h>

#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace pyish;
namespace ud = pyish::unicodedata;

namespace {

std::string hex_of(const std::string& utf8) {
    std::string out;
    const str s(utf8);
    char buf[16];
    for (std::size_t i = 0, n = s.length(); i < n; ++i) {
        std::snprintf(buf, sizeof buf, "%s%04X", i ? " " : "", s.char_at(i));
        out += buf;
    }
    return out;
}

void run(const std::vector<std::uint32_t>& cps, std::string& out) {
    std::string utf8;
    for (std::uint32_t c : cps) pyish::detail::append_utf8(c, utf8);
    const str s(utf8);
    out += hex_of(ud::normalize(ud::Form::NFC, s).utf8_ref()) + "|" + hex_of(ud::normalize(ud::Form::NFD, s).utf8_ref()) + "|" +
        hex_of(ud::normalize(ud::Form::NFKC, s).utf8_ref()) + "|" + hex_of(ud::normalize(ud::Form::NFKD, s).utf8_ref()) + "|";
    for (ud::Form f : {ud::Form::NFC, ud::Form::NFD, ud::Form::NFKC, ud::Form::NFKD}) out += ud::is_normalized(f, s) ? '1' : '0';
    if (cps.size() == 1) out += "|" + std::to_string(ud::combining(s)) + "|" + ud::decomposition(s).utf8();
    out += '\n';
}

} // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::string line, out;
    while (std::getline(std::cin, line)) {
        if (line == "ALL") {
            for (std::uint32_t c = 0; c < 0x110000; ++c) {
                if (c >= 0xD800 && c < 0xE000) continue;
                run({c}, out);
                if (out.size() > (1 << 20)) {
                    std::cout << out;
                    out.clear();
                }
            }
            continue;
        }
        std::vector<std::uint32_t> cps;
        std::istringstream words(line);
        std::string w;
        while (words >> w) cps.push_back(static_cast<std::uint32_t>(std::stoul(w, nullptr, 16)));
        run(cps, out);
    }
    std::cout << out;
}
