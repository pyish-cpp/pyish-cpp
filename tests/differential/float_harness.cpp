// Prints pyish's str() of each double in <inputs> (one 64-bit pattern in hex per line), for
// check_float.py to compare with Python's repr().
#include <pyish.h>

#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: float_harness <inputs>\n";
        return 2;
    }
    std::ifstream inputs(argv[1]);
    for (std::string line; std::getline(inputs, line);) {
        const std::uint64_t bits = std::stoull(line, nullptr, 16);
        double value;
        std::memcpy(&value, &bits, sizeof value);
        std::cout << pyish::Float(value).to_str().utf8() << '\n';
    }
    return 0;
}
