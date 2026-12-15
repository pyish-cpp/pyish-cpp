// Runs pyish's zlib.crc32 for check_zlib.py. Each input line: "<value> <hex of the data>"
// (the hex may be empty). Each output line: crc32(data, value), then the same from the
// portable implementation, from the Bytes overload, and from the data cut in two at a third of
// its length with the first part's result as the second's running value.
#include <pyish/zlib.h>

#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

using namespace pyish;

namespace {

int nibble(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }

} // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::string line, out;
    while (std::getline(std::cin, line)) {
        const std::size_t space = line.find(' ');
        const std::uint32_t value = static_cast<std::uint32_t>(std::stoul(line.substr(0, space)));
        std::string data;
        for (std::size_t i = space + 1; i + 1 < line.size(); i += 2)
            data.push_back(static_cast<char>(nibble(line[i]) << 4 | nibble(line[i + 1])));
        const std::size_t cut = data.size() / 3;
        const std::string_view view(data);
        out += std::to_string(zlib::crc32(view, value)) + " " +
               std::to_string(zlib::detail::crc32_portable(data.data(), data.size(), value)) + " " +
               std::to_string(zlib::crc32(Bytes(data), value)) + " " +
               std::to_string(zlib::crc32(view.substr(cut), zlib::crc32(view.substr(0, cut), value))) + "\n";
        if (out.size() > (1 << 20)) {
            std::cout << out;
            out.clear();
        }
    }
    std::cout << out;
}
