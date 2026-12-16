// Runs pyish's float(str) for check_float_parse.py. Each input line is the text as the hex
// of its UTF-8. Each output line: the bits of the double in hex, "nan" with its sign, or
// "ValueError " and the hex of the message.
#include <pyish.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>

using namespace pyish;

namespace {

int nibble(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }

} // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::string line, out;
    char buf[24];
    while (std::getline(std::cin, line)) {
        std::string text;
        for (std::size_t i = 0; i + 1 < line.size(); i += 2)
            text.push_back(static_cast<char>(nibble(line[i]) << 4 | nibble(line[i + 1])));
        try {
            const double value = Float(str(text)).value();
            if (std::isnan(value)) {
                out += std::signbit(value) ? "nan-" : "nan+";
            } else {
                std::uint64_t bits;
                std::memcpy(&bits, &value, sizeof bits);
                std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(bits));
                out += buf;
            }
        } catch (const ValueError& e) {
            out += "ValueError ";
            for (const char* p = e.what(); *p; ++p) {
                std::snprintf(buf, sizeof buf, "%02x", static_cast<unsigned char>(*p));
                out += buf;
            }
        }
        out += '\n';
    }
    std::cout << out;
    return 0;
}
