#include "pyish/builtins/float.h"
#include <clocale>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

using namespace pyish;

TEST(FloatTest, DefaultAndBasicFormatting) {
    EXPECT_EQ(Float().to_string(), "0.0");
    EXPECT_EQ(Float(1.5).to_string(), "1.5");
    EXPECT_EQ(Float(2).to_string(), "2.0");
    EXPECT_EQ(Float(-0.25).__repr__(), str("-0.25"));
    EXPECT_EQ(Float(-0.25).__str__(), str("-0.25"));
}

TEST(FloatTest, ParseFromString) {
    EXPECT_DOUBLE_EQ(Float("3.5").value(), 3.5);
    EXPECT_DOUBLE_EQ(Float("  -2.25 ").value(), -2.25);
    EXPECT_EQ(Float("1e3").to_string(), "1000.0");
}

TEST(FloatTest, ParseInvalid) {
    EXPECT_THROW(Float(""), ValueError);
    EXPECT_THROW(Float("   "), ValueError);
    EXPECT_THROW(Float("0x10"), ValueError);  // no hex floats, as Python
    try {
        Float("12.3x");
        FAIL();
    } catch (const ValueError& e) {
        EXPECT_STREQ(e.what(), "could not convert string to float: '12.3x'");
    }
}

TEST(FloatTest, ParseAsPython) {
    EXPECT_EQ(Float(str("\xD9\xA1\xD9\xA2\xD9\xA3")).value(), 123.0);          // Arabic-Indic digits
    EXPECT_EQ(Float(str("\xEF\xBC\x91\xEF\xBC\x92.\xEF\xBC\x95")).value(), 12.5);  // fullwidth
    EXPECT_EQ(Float(str("\xE2\x80\x83 1_000.5 \xC2\xA0")).value(), 1000.5);     // EM SPACE, NO-BREAK SPACE
    EXPECT_EQ(Float("-InFiNiTy").value(), -std::numeric_limits<double>::infinity());
    EXPECT_TRUE(std::isnan(Float("NaN").value()));
    EXPECT_EQ(Float(std::string("1") + std::string(400, '0')).value(), std::numeric_limits<double>::infinity());
    EXPECT_EQ(Float("1e-400").value(), 0.0);
    EXPECT_EQ(Float(std::string_view("2.5e3")).value(), 2500.0);
    EXPECT_THROW(Float("1__0"), ValueError);
    EXPECT_THROW(Float("1_"), ValueError);
    EXPECT_THROW(Float(str("\xE2\x88\x92" "1")), ValueError);  // MINUS SIGN is not a sign
}

TEST(FloatTest, ParseIgnoresTheLocale) {
    const std::string before = std::setlocale(LC_NUMERIC, nullptr);
    for (const char* name : {"de_DE.UTF-8", "fr_FR.UTF-8", "de_DE"}) {
        if (!std::setlocale(LC_NUMERIC, name)) continue;
        EXPECT_EQ(Float("1.5").value(), 1.5) << name;
        EXPECT_THROW(Float("1,5"), ValueError) << name;
    }
    std::setlocale(LC_NUMERIC, before.c_str());
}

TEST(FloatTest, Arithmetic) {
    Float a(7.5), b(2.0);
    EXPECT_DOUBLE_EQ((a + b).value(), 9.5);
    EXPECT_DOUBLE_EQ((a - b).value(), 5.5);
    EXPECT_DOUBLE_EQ((a * b).value(), 15.0);
    EXPECT_DOUBLE_EQ((a / b).value(), 3.75);
    EXPECT_DOUBLE_EQ((2.5 + b).value(), 4.5);
    EXPECT_DOUBLE_EQ((5.0 - b).value(), 3.0);
}

TEST(FloatTest, DivisionByZero) {
    Float a(1.0), zero(0.0);
    EXPECT_FALSE(a.__truediv__(zero).has_value());
    EXPECT_THROW(a / zero, std::runtime_error);
}

TEST(FloatTest, ComparisonAndTruthiness) {
    EXPECT_TRUE(Float(1.0) == Float(1.0));
    EXPECT_FALSE(Float(1.0) == Float(2.0));
    EXPECT_TRUE(Float(1.0) < Float(2.0));
    EXPECT_FALSE(Float(2.0) < Float(1.0));
    EXPECT_TRUE(Float(0.5).__bool__());
    EXPECT_FALSE(Float(0.0).__bool__());
}

TEST(FloatTest, NanAndInfinity) {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    EXPECT_EQ(Float(inf).to_string(), "inf");
    EXPECT_EQ(Float(-inf).to_string(), "-inf");
    EXPECT_EQ(Float(nan).to_string(), "nan");
    EXPECT_FALSE(Float(nan) == Float(nan));
    EXPECT_FALSE(Float(nan) < Float(1.0));
}

TEST(FloatTest, AbsHashAndUnary) {
    Float a(-3.5);
    EXPECT_DOUBLE_EQ(a.__abs__().value(), 3.5);
    EXPECT_DOUBLE_EQ(a.__neg__().value(), 3.5);
    EXPECT_DOUBLE_EQ(a.__pos__().value(), -3.5);
    EXPECT_EQ(static_cast<long long>(Float(1.25).__hash__()), 576460752303423489LL);  // Python's hash(1.25)
}
