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

TEST(UnicodedataTest, NumericValues) {
    EXPECT_EQ(ud::decimal(str("7")), 7);
    EXPECT_EQ(ud::decimal(str("\xD9\xA3")), 3);            // ARABIC-INDIC DIGIT THREE
    EXPECT_EQ(ud::decimal(str("\xF0\x9D\x9F\x99")), 1);    // MATHEMATICAL DOUBLE-STRUCK DIGIT ONE
    EXPECT_EQ(ud::decimal(str("\xC2\xB2"), -1), -1);       // SUPERSCRIPT TWO: a digit, not a decimal
    EXPECT_EQ(ud::digit(str("\xC2\xB2")), 2);
    EXPECT_EQ(ud::numeric(str("\xC2\xBD")), 0.5);          // VULGAR FRACTION ONE HALF
    EXPECT_EQ(ud::numeric(str("\xE2\x85\xAB")), 12.0);     // ROMAN NUMERAL TWELVE
    EXPECT_EQ(ud::numeric(str("\xE0\xBC\xB3")), -0.5);     // TIBETAN DIGIT HALF ZERO
    EXPECT_EQ(ud::numeric(str("x"), 1.5), 1.5);
    EXPECT_EQ(ud::digit(str("\xC2\xBD"), 9), 9);
    try {
        ud::decimal(str("x"));
        FAIL();
    } catch (const ValueError& e) {
        EXPECT_STREQ(e.what(), "not a decimal");
    }
    EXPECT_THROW(ud::digit(str("x")), ValueError);
    EXPECT_THROW(ud::numeric(str("x")), ValueError);
    try {
        ud::decimal(str("12"));
        FAIL();
    } catch (const TypeError& e) {
        EXPECT_STREQ(e.what(), "decimal(): argument 1 must be a unicode character, not a string of length 2");
    }
}

TEST(UnicodedataTest, Category) {
    EXPECT_EQ(ud::category(str("A")), str("Lu"));
    EXPECT_EQ(ud::category(str("a")), str("Ll"));
    EXPECT_EQ(ud::category(str("5")), str("Nd"));
    EXPECT_EQ(ud::category(str(" ")), str("Zs"));
    EXPECT_EQ(ud::category(str("\xCD\xB8")), str("Cn"));    // U+0378, unassigned
    EXPECT_THROW(ud::category(str("")), TypeError);
}

TEST(UnicodedataTest, ByCodePoint) {
    EXPECT_EQ(ud::decimal(U'7', -1), 7);
    EXPECT_EQ(ud::decimal(U'\u0663', -1), 3);
    EXPECT_EQ(ud::decimal(U'x', -1), -1);
    EXPECT_EQ(ud::digit(U'\u00b2', -1), 2);
    EXPECT_EQ(ud::numeric(U'\u00bd', -1.0), 0.5);
    EXPECT_EQ(ud::category(U'A'), "Lu");
    EXPECT_EQ(ud::category(U'\xd800'), "Cs");
    EXPECT_EQ(ud::category(char32_t(0x110000)), "Cn");
    EXPECT_EQ(ud::decimal(char32_t(0x110000), -1), -1);
    EXPECT_EQ(ud::numeric(char32_t(0xFFFFFFFF), -1.0), -1.0);
}

} // namespace
} // namespace pyish
