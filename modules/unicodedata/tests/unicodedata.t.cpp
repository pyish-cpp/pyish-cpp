// pyish's unicodedata; tests/check_unicodedata.py compares it with CPython on every code point.
#include <pyish/unicodedata.h>

#include <gtest/gtest.h>

namespace pyish {
namespace {

namespace ud = unicodedata;

TEST(UnicodedataTest, Forms) {
    const str decomposed("e\xCC\x81");  // e + COMBINING ACUTE ACCENT
    EXPECT_EQ(ud::normalize("NFC", decomposed), str("\xC3\xA9"));
    EXPECT_EQ(ud::normalize("NFD", str("\xC3\xA9")), decomposed);
    EXPECT_EQ(ud::normalize("NFKC", str("\xEF\xAC\x81")), str("fi"));       // the fi ligature
    EXPECT_EQ(ud::normalize("NFKD", str("\xE2\x84\xAB")), str("A\xCC\x8A")); // ANGSTROM SIGN
    EXPECT_EQ(ud::normalize("NFC", str("\xE1\x84\x80\xE1\x85\xA1")), str("\xEA\xB0\x80"));  // Hangul L V -> GA
    EXPECT_THROW(ud::normalize("nfc", decomposed), ValueError);
    EXPECT_EQ(ud::unidata_version, "16.0.0");
}

TEST(UnicodedataTest, IsNormalized) {
    EXPECT_TRUE(ud::is_normalized("NFC", str("plain ASCII text, long enough to use the 8-byte path")));
    EXPECT_TRUE(ud::is_normalized("NFC", str("caf\xC3\xA9")));
    EXPECT_FALSE(ud::is_normalized("NFC", str("cafe\xCC\x81")));
    EXPECT_FALSE(ud::is_normalized("NFD", str("caf\xC3\xA9")));
    EXPECT_TRUE(ud::is_normalized(ud::Form::NFC, std::string_view("\xE4\xB8\xAD\xE6\x96\x87")));
    EXPECT_THROW(ud::is_normalized(ud::Form::NFC, std::string_view("\xC3")), ValueError);  // not UTF-8
}

TEST(UnicodedataTest, Properties) {
    EXPECT_EQ(ud::combining(str("\xCC\x81")), 230);
    EXPECT_EQ(ud::combining(str("a")), 0);
    EXPECT_EQ(ud::decomposition(str("\xC3\xA9")), str("0065 0301"));
    EXPECT_EQ(ud::decomposition(str("\xC2\xA0")), str("<noBreak> 0020"));
    EXPECT_EQ(ud::decomposition(str("a")), str(""));
    try {
        ud::combining(str("ab"));
        FAIL();
    } catch (const TypeError& e) {
        EXPECT_STREQ(e.what(), "combining(): argument must be a unicode character, not a string of length 2");
    }
}

} // namespace
} // namespace pyish
