// The examples in modules/zlib/README.md, kept true by scripts/check_examples.py.
#include <pyish.h>
#include <pyish/zlib.h>

using namespace pyish;

namespace {

void checksum() {
    // [example: checksum]
    print(zlib::crc32("hello world"));
    print(zlib::crc32(Bytes{0x00, 0xff, 0x10}));

    // Python: zlib.crc32(shape.encode()) % 1000
    str shape("dd/dd/dddd");
    print(zlib::crc32(shape.encode()) % 1000);
    // [end]
}

void running() {
    // [example: running]
    std::uint32_t crc = zlib::crc32("hello");
    crc = zlib::crc32(" world", crc);
    print(crc, crc == zlib::crc32("hello world"));
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

} // namespace

int main() {
    section("checksum", checksum);
    section("running", running);
    return 0;
}
