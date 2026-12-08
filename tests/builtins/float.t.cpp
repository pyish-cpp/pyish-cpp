#include "pyish/builtins/float.h"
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
    EXPECT_THROW(Float(""), std::invalid_argument);
    EXPECT_THROW(Float("   "), std::invalid_argument);
    EXPECT_THROW(Float("12.3x"), std::invalid_argument);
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
