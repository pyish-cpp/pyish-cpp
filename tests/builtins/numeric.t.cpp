// bool, int and float as Python's numbers: equal values are equal keys, hash alike and order
// by value across the types. Expected values from CPython 3.14.
#include <gtest/gtest.h>
#include <pyish/builtins/builtins.h>
#include <limits>
#include <string>

using namespace pyish;

TEST(NumericTest, IntHashIsPythons) {
    const struct { const char* value; long long hash; } cases[] = {
        {"0", 0LL}, {"1", 1LL}, {"-1", -2LL}, {"2", 2LL}, {"-2", -2LL},
        {"2305843009213693951", 0LL}, {"2305843009213693952", 1LL}, {"-2305843009213693952", -2LL},
        {"4611686018427387904", 2LL}, {"9223372036854775807", 3LL}, {"-9223372036854775808", -4LL},
        {"18446744073709551621", 13LL}, {"-1267650600228229401496703205383", -549755813895LL},
        {"1000000000000000000000000000000", 465258685558744706LL},
    };
    for (const auto& c : cases) {
        EXPECT_EQ(hash(Int(std::string(c.value))).to_int64(), c.hash) << c.value;
    }
    EXPECT_EQ(hash(Bool(true)).to_int64(), 1);
    EXPECT_EQ(hash(Bool(false)).to_int64(), 0);
}

TEST(NumericTest, FloatHashIsPythons) {
    const double inf = std::numeric_limits<double>::infinity();
    const struct { double value; long long hash; } cases[] = {
        {0.0, 0LL}, {-0.0, 0LL}, {1.0, 1LL}, {-1.0, -2LL}, {0.5, 1152921504606846976LL},
        {-2.5, -1152921504606846978LL}, {1e+300, 1224995262755759164LL}, {-1e-300, -482449582752280463LL},
        {2.305843009213694e+18, 1LL}, {1.2676506002282294e+30, 549755813888LL},
        {1.5e+17, 150000000000000000LL}, {inf, 314159LL}, {-inf, -314159LL},
        {3.141592653589793, 326490430436040707LL},
    };
    for (const auto& c : cases) {
        EXPECT_EQ(hash(Float(c.value)).to_int64(), c.hash) << c.value;
    }
}

TEST(NumericTest, EqualNumbersAreOneKey) {
    EXPECT_EQ(Dict({{1, "a"}, {1.0, "b"}, {true, "c"}}).repr().utf8(), "{1: \"c\"}");
    EXPECT_EQ(Set({1, 1.0, true, 2, 2.5}).repr().utf8(), "{1, 2, 2.5}");
    EXPECT_TRUE(AnyObject(1) == AnyObject(1.0));
    EXPECT_TRUE(AnyObject(true) == AnyObject(1));
    EXPECT_FALSE(AnyObject(1) == AnyObject("1"));
    EXPECT_FALSE(AnyObject(std::nan("")) == AnyObject(std::nan("")));
}

TEST(NumericTest, OrderAcrossTypes) {
    EXPECT_EQ(sorted(List{3, 2.5, true}).repr().utf8(), "[True, 2.5, 3]");
    EXPECT_EQ(min(List{3, 2.5}).repr().utf8(), "2.5");
    EXPECT_EQ(max(List{3, 2.5}).repr().utf8(), "3");

    // int vs float, exactly (no rounding of the int to a double).
    const struct { const char* i; double f; bool eq, lt, gt; } cases[] = {
        {"9007199254740993", 9007199254740992.0, false, false, true},
        {"9223372036854775808", 9.223372036854776e+18, true, false, false},
        {"18446744073709551617", 1.8446744073709552e+19, false, false, true},
        {"-1180591620717411303424", -1.1805916207174113e+21, true, false, false},
        {"3", 2.5, false, false, true},
        {"9007199254740993", 9007199254740994.0, false, true, false},
    };
    for (const auto& c : cases) {
        const AnyObject i(Int(std::string(c.i)));
        const AnyObject f(c.f);
        EXPECT_EQ(i == f, c.eq) << c.i;
        EXPECT_EQ(i < f, c.lt) << c.i;
        EXPECT_EQ(f < i, c.gt) << c.i;
        EXPECT_EQ(f == i, c.eq) << c.i;
    }
    const AnyObject nan(std::nan(""));
    EXPECT_FALSE(AnyObject(1) < nan);
    EXPECT_FALSE(nan < AnyObject(1));
}
