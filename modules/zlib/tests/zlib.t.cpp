// pyish's zlib.crc32; tests/check_zlib.py compares it with CPython's on many more inputs.
#include <pyish/zlib.h>

#include <gtest/gtest.h>

#include <string>

namespace pyish {
namespace {

TEST(ZlibTest, Crc32KnownValues) {
    EXPECT_EQ(zlib::crc32(""), 0u);
    EXPECT_EQ(zlib::crc32("123456789"), 0xCBF43926u);  // the check value of CRC-32
    EXPECT_EQ(zlib::crc32("hello world"), 222957957u);
    EXPECT_EQ(zlib::crc32("a"), 3904355907u);          // above 2**31: unsigned, as Python 3's
}

TEST(ZlibTest, Crc32OfEncodedStr) {
    EXPECT_EQ(zlib::crc32(str("Xxxx").encode()), zlib::crc32("Xxxx"));
    EXPECT_EQ(zlib::crc32(str("\xC3\xA9").encode()), zlib::crc32(Bytes{0xC3, 0xA9}));
    EXPECT_EQ(zlib::crc32(str("\xC3\xA9").encode("latin-1")), zlib::crc32(Bytes{0xE9}));
}

TEST(ZlibTest, Crc32BytesTypes) {
    const Bytes data{0, 1, 2, 0, 255};
    const std::string same("\x00\x01\x02\x00\xff", 5);
    EXPECT_EQ(zlib::crc32(data), zlib::crc32(std::string_view(same)));
    EXPECT_EQ(zlib::crc32(ByteArray(data)), zlib::crc32(data));
}

TEST(ZlibTest, Crc32RunningValue) {
    EXPECT_EQ(zlib::crc32(" world", zlib::crc32("hello")), zlib::crc32("hello world"));
    EXPECT_EQ(zlib::crc32("", 12345u), 12345u);
    EXPECT_EQ(zlib::crc32("abc", 0), zlib::crc32("abc"));
}

TEST(ZlibTest, Crc32LongDataAndPortable) {
    std::string data;
    std::uint32_t seed = 1;
    for (int i = 0; i < 100000; ++i) {
        seed = seed * 1664525u + 1013904223u;
        data.push_back(static_cast<char>(seed >> 24));
    }
    for (std::size_t n : {0u, 1u, 7u, 8u, 9u, 767u, 768u, 769u, 12287u, 12288u, 12289u, 100000u}) {
        const std::string_view part(data.data(), n);
        std::uint32_t bytewise = 0;
        for (char c : part) bytewise = zlib::crc32(std::string_view(&c, 1), bytewise);
        EXPECT_EQ(zlib::crc32(part), bytewise) << n;
        EXPECT_EQ(zlib::detail::crc32_portable(part.data(), part.size()), bytewise) << n;
    }
}

} // namespace
} // namespace pyish
