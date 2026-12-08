#include "pyish/builtins/int.h"
#include <gtest/gtest.h>
#include <limits>
#include <string>

using namespace pyish;

// ——— Small Int Tests ———
TEST(IntTest, SmallPositive) {
    Int a(42);
    EXPECT_EQ(a.to_string(), "42");
    EXPECT_EQ(a.__repr__(), str("42"));
    EXPECT_EQ(a.__str__(), str("42"));
    EXPECT_TRUE(a.__bool__());
    EXPECT_EQ(a.__hash__(), 42);
    EXPECT_EQ(a.__abs__(), a);
}

TEST(IntTest, SmallNegative) {
    Int a(-42);
    EXPECT_EQ(a.to_string(), "-42");
    EXPECT_EQ(a.__repr__(), str("-42"));
    EXPECT_EQ(a.__bool__(), true);
    EXPECT_EQ(a.__hash__(), static_cast<size_t>(-42));
    EXPECT_EQ(a.__abs__().to_string(), "42");
}

TEST(IntTest, Zero) {
    Int z;
    EXPECT_EQ(z.to_string(), "0");
    EXPECT_FALSE(z.__bool__());
    EXPECT_EQ(z.__hash__(), 0u);
    EXPECT_EQ(z.__abs__(), z);

    EXPECT_THROW(z / z, std::runtime_error);  // div by zero
    EXPECT_THROW(z % z, std::runtime_error);  // mod by zero
    EXPECT_FALSE(z.__floordiv__(z).has_value());
    EXPECT_FALSE(z.__mod__(z).has_value());
}

TEST(IntTest, SmallEdgeCases) {
    Int a(INT64_MAX);
    EXPECT_EQ(a.to_string(), std::to_string(INT64_MAX));
    EXPECT_EQ(a, a.__pos__());
    EXPECT_EQ(a.__neg__(), Int(-INT64_MAX));
    EXPECT_EQ(-a.__neg__(), a);
}

TEST(IntTest, SmallArithmetic) {
    Int a(10), b(3);
    EXPECT_EQ((a + b).to_string(), "13");
    EXPECT_EQ((a - b).to_string(), "7");
    EXPECT_EQ((a * b).to_string(), "30");
    EXPECT_EQ((a / b).to_string(), "3");   // floor division
    EXPECT_EQ((a % b).to_string(), "1");

    // Negative
    EXPECT_EQ((a + Int(-5)).to_string(), "5");
    EXPECT_EQ((Int(-10) + b).to_string(), "-7");
    EXPECT_EQ((a - Int(15)).to_string(), "-5");
    EXPECT_EQ((Int(-10) / Int(3)).to_string(), "-4");  // Python-style floor: -10/3 = -4, since -4*3 = -12, -10 - (-12) = 2
}

// ——— Large Integer Tests ———
TEST(IntTest, ParseLargePositive) {
    Int a("123456789012345678901234567890");
    EXPECT_EQ(a.to_string(), "123456789012345678901234567890");

    Int b("987654321098765432109876543210");
    EXPECT_EQ(b.to_string(), "987654321098765432109876543210");
}

TEST(IntTest, ParseLargeNegative) {
    Int a("-123456789012345678901234567890");
    EXPECT_EQ(a.to_string(), "-123456789012345678901234567890");
}

TEST(IntTest, LargeAddition) {
    Int a("123456789012345678901234567890");
    Int b("987654321098765432109876543210");
    Int c = a + b;
    EXPECT_EQ(c.to_string(), "1111111110111111111011111111100");
}

TEST(IntTest, LargeSubtraction) {
    Int a("999999999999999999999999999999");
    Int b("111111111111111111111111111111");
    Int c = a - b;
    EXPECT_EQ(c.to_string(), "888888888888888888888888888888");
}

TEST(IntTest, LargeMultiplication) {
    Int a("123456789");
    Int b("987654321");
    Int c = a * b;
    EXPECT_EQ(c.to_string(), "121932631112635269");  // known result
}

// ——— Mixed Small & Large ———
TEST(IntTest, MixedSignArithmetic) {
    Int large("9999999999999999999");
    Int small(5);
    EXPECT_EQ((large + small).to_string(), "10000000000000000004");
    EXPECT_EQ((large - small).to_string(), "9999999999999999994");
    EXPECT_EQ((small - large).to_string(), "-9999999999999999994");
}

// ——— Parsing Tests ———
TEST(IntTest, ParseHex) {
    EXPECT_EQ(Int("0x1A").to_string(), "26");
    EXPECT_EQ(Int("0xFF").to_string(), "255");
    EXPECT_EQ(Int("0x7FFFFFFFFFFFFFFF").to_string(), "9223372036854775807");
    EXPECT_EQ(Int("-0xFF").to_string(), "-255");
}

TEST(IntTest, ParseOctal) {
    EXPECT_EQ(Int("0o17").to_string(), "15");
    EXPECT_EQ(Int("0o777").to_string(), "511");
    EXPECT_EQ(Int("-0o777").to_string(), "-511");
}

TEST(IntTest, ParseBinary) {
    EXPECT_EQ(Int("0b1010").to_string(), "10");
    EXPECT_EQ(Int("0b11111111").to_string(), "255");
    EXPECT_EQ(Int("-0b1010").to_string(), "-10");
}

TEST(IntTest, ParseWithWhitespace) {
    EXPECT_EQ(Int("  42  ").to_string(), "42");
    EXPECT_EQ(Int(" \t 0xFF \n ").to_string(), "255");
}

TEST(IntTest, ParseEmptyOrInvalid) {
    EXPECT_THROW(Int(""), std::invalid_argument);
    EXPECT_THROW(Int("  "), std::invalid_argument);
    EXPECT_THROW(Int("xyz"), std::invalid_argument);
    EXPECT_THROW(Int("0xGHI"), std::invalid_argument);
    EXPECT_THROW(Int("-"), std::invalid_argument);
    EXPECT_THROW(Int("+0x"), std::invalid_argument);
}

// ——— Division & Modulo Tests ———
TEST(IntTest, DivisionSmall) {
    Int a(10), b(3);
    EXPECT_EQ((a / b).to_string(), "3");
    EXPECT_EQ((a % b).to_string(), "1");

    Int c(-10), d(3);
    EXPECT_EQ((c / d).to_string(), "-4");  // Python-style: -10 // 3 = -4
    EXPECT_EQ((c % d).to_string(), "2");   // -10 = (-4)*3 + 2

    Int e(10), f(-3);
    EXPECT_EQ((e / f).to_string(), "-4");
    EXPECT_EQ((e % f).to_string(), "-2");  // -3 * -4 = 12, 10 - 12 = -2

    Int g(-10), h(-3);
    EXPECT_EQ((g / h).to_string(), "3");   // -10 / -3 = 3
    EXPECT_EQ((g % h).to_string(), "-1");  // -3*3 = -9, -10 - (-9) = -1
}

// ——— Division & Modulo Tests (continued) ———
TEST(IntTest, DivisionLarge) {
    Int a("10000000000000000000000000000000");  // 1e31
    Int b("123456");                            // 6-digit divisor
    Int q = a / b;
    Int r = a % b;

    // Verify: a = b * q + r and 0 ≤ r < |b|
    EXPECT_EQ(a, b * q + r);
    EXPECT_TRUE(r >= 0);
    EXPECT_TRUE(r < b.__abs__());
}

TEST(IntTest, DivisionByZero) {
    Int zero(0);
    Int positive(42);
    EXPECT_FALSE(positive.__floordiv__(zero).has_value());
    EXPECT_FALSE(positive.__mod__(zero).has_value());

    EXPECT_THROW(positive / zero, std::runtime_error);
    EXPECT_THROW(positive % zero, std::runtime_error);
}

TEST(IntTest, DivisionIdentity) {
    Int a(42);
    Int one(1);
    EXPECT_EQ(a / one, a);
    EXPECT_EQ(a % one, Int(0));
}

// ——— Comparison Tests ———
TEST(IntTest, ComparisonsSmall) {
    EXPECT_TRUE(Int(5) < Int(10));
    EXPECT_TRUE(Int(-1) < Int(0));
    EXPECT_FALSE(Int(10) < Int(5));
    EXPECT_TRUE(Int(-5) < Int(-2));

    EXPECT_TRUE(Int(100) <= Int(100));
    EXPECT_TRUE(Int(101) >= Int(100));
    EXPECT_FALSE(Int(100) > Int(100));
}

TEST(IntTest, ComparisonsLarge) {
    Int a("9999999999999999999");
    Int b("10000000000000000000");
    EXPECT_TRUE(a < b);
    EXPECT_TRUE(b > a);
    EXPECT_FALSE(a == b);
    EXPECT_TRUE(a != b);
}

TEST(IntTest, ComparisonsMixedSign) {
    EXPECT_TRUE(Int(-1) < Int(0));
    EXPECT_TRUE(Int(-100) < Int(1));
    EXPECT_FALSE(Int(-1) > Int(0));
    EXPECT_TRUE(Int(-1) <= Int(0));
    EXPECT_TRUE(Int(0) >= Int(-1));
    EXPECT_FALSE(Int(-5) < Int(-5));
}

TEST(IntTest, Equality) {
    EXPECT_EQ(Int(42), Int(42));
    EXPECT_EQ(Int(-10), Int(-10));
    EXPECT_EQ(Int("1234567890"), Int("1234567890"));
    EXPECT_NE(Int(42), Int(43));
    EXPECT_NE(Int(0), Int(1));
}

// ——— Hash Tests ———
TEST(IntTest, HashConsistency) {
    EXPECT_EQ(Int(42).__hash__(), std::hash<int64_t>{}(42));
    EXPECT_EQ(Int(-42).__hash__(), std::hash<int64_t>{}(-42));
    EXPECT_EQ(Int(0).__hash__(), 0u);

    // Same string ⇒ same hash (not guaranteed, but likely)
    Int a("9999999999999999999");
    Int b("9999999999999999999");
    EXPECT_EQ(a.__hash__(), b.__hash__());
}

// ——— Abs & Negation Tests ———
TEST(IntTest, AbsSmall) {
    EXPECT_EQ(Int(42).__abs__(), Int(42));
    EXPECT_EQ(Int(-42).__abs__(), Int(42));
    EXPECT_EQ(Int(0).__abs__(), Int(0));
}

TEST(IntTest, AbsLarge) {
    Int a("-9999999999999999999");
    EXPECT_EQ(a.__abs__(), Int("9999999999999999999"));
}

TEST(IntTest, Negation) {
    EXPECT_EQ(-Int(42), Int(-42));
    EXPECT_EQ(-Int(-42), Int(42));
    EXPECT_EQ(-Int(0), Int(0));

    Int large("12345678901234567890");
    EXPECT_EQ(-large, Int("-12345678901234567890"));
    EXPECT_EQ(-(-large), large);
}

// ——— String Conversion & Formatting ———
TEST(IntTest, ToStringBasic) {
    EXPECT_EQ(Int(0).to_string(), "0");
    EXPECT_EQ(Int(1).to_string(), "1");
    EXPECT_EQ(Int(-1).to_string(), "-1");
}

TEST(IntTest, ToStringPaddedZeros) {
    EXPECT_EQ(Int("000123").to_string(), "123");
    EXPECT_EQ(Int("0").to_string(), "0");
    EXPECT_EQ(Int("00").to_string(), "0");
}

// ——— Free Operator Tests ———
TEST(IntTest, FreeOperators) {
    EXPECT_EQ(5 + Int(3), Int(8));
    EXPECT_EQ(5 - Int(3), Int(2));
    EXPECT_EQ(5 * Int(3), Int(15));
    EXPECT_EQ(10 / Int(3), Int(3));
    EXPECT_EQ(10 % Int(3), Int(1));

    EXPECT_EQ(Int(3) + 5, Int(8));
    EXPECT_EQ(Int(3) - 5, Int(-2));
}

// ——— Integer Overflow Guard (Small Range) ———
TEST(IntTest, SmallRangeEdge) {
    Int a(Int::MAX_SMALL);
    EXPECT_TRUE(a.is_small());

    Int b(Int::MAX_SMALL + 1);
    EXPECT_FALSE(b.is_small());

    Int c(Int::MIN_SMALL);
    EXPECT_TRUE(c.is_small());

    Int d(Int::MIN_SMALL - 1);
    EXPECT_FALSE(d.is_small());

    Int e(INT64_MAX);
    EXPECT_FALSE(e.is_small());
    EXPECT_EQ(e.to_string(), std::to_string(INT64_MAX));
}

TEST(IntTest, BorrowAcrossDigits) {
    Int a("4294967296");  // 2^32
    Int b(1);
    EXPECT_EQ((a - b).to_string(), "4294967295");
}

// ——— Performance & Large Cases ———
TEST(IntTest, LargeExponentiationBySquaring) {
    // 2^100 = 1267650600228229401496703205376
    Int base(2);
    Int result(1);
    int exp = 100;
    while (exp > 0) {
        if (exp & 1) result = result * base;
        base = base * base;
        exp >>= 1;
    }
    EXPECT_EQ(result.to_string(), "1267650600228229401496703205376");
}

// ——— Real-World Examples ———
TEST(IntTest, BigIntegerChecksum) {
    // Known product: 123456789 × 987654321 = 121932631112635269
    Int a("123456789");
    Int b("987654321");
    EXPECT_EQ((a * b).to_string(), "121932631112635269");
}

// ——— CRTP & Python-like Interface ———
TEST(IntTest, CRTPMethods) {
    Int a(42);
    EXPECT_EQ(a.__repr__(), str("42"));
    EXPECT_EQ(a.__str__(), str("42"));
}

// ——— Final Sanity Check ———
TEST(IntTest, RoundTripString) {
    std::vector<std::pair<std::string, std::string>> tests = {
        {"0", "0"},
        {"1", "1"},
        {"-1", "-1"},
        {"123", "123"},
        {"-456", "-456"},
        {"999999999999999999", "999999999999999999"},
        {"123456789012345678901234567890", "123456789012345678901234567890"},
        {"-987654321098765432109876543210", "-987654321098765432109876543210"},
        {"0x1A", "26"},
        {"0o77", "63"},
        {"0b1010", "10"}
    };
    for (const auto& [input, expected] : tests) {
        SCOPED_TRACE("Input: " + input);
        Int x(input);
        EXPECT_EQ(x.to_string(), expected);
    }
}

// Expected values computed with Python's arbitrary-precision int.
TEST(IntTest, DivisionByMultiDigitDivisorMatchesPython) {
    const Int a("340282366920938463463374607431768211457");  // 2**128 + 1
    const Int b("18446744073709551617");                     // 2**64 + 1
    EXPECT_EQ((a / b).to_string(), "18446744073709551615");
    EXPECT_EQ((a % b).to_string(), "2");
    EXPECT_EQ((-a / b).to_string(), "-18446744073709551616");
    EXPECT_EQ((-a % b).to_string(), "18446744073709551615");
    EXPECT_EQ((a / -b).to_string(), "-18446744073709551616");
    EXPECT_EQ((a % -b).to_string(), "-18446744073709551615");

    EXPECT_EQ((Int("4294967296") / Int("4294967296")).to_string(), "1");
    EXPECT_EQ((Int("123456789012345678901234567890") / Int("98765432109876543210")).to_string(), "1249999988");
    EXPECT_EQ((Int("123456789012345678901234567890") % Int("98765432109876543210")).to_string(), "60185185207253086410");

    // Exact division with mixed signs: no floor adjustment.
    EXPECT_EQ((Int("-18446744073709551616") / Int("4294967297")).to_string(), "-4294967296");
    EXPECT_EQ((Int("-18446744073709551616") % Int("4294967297")).to_string(), "4294967296");
}

TEST(IntTest, EqualValuesShareRepresentationAndHash) {
    // 2**63 - (2**63 - 2**40) == 2**40, reached through big-integer arithmetic.
    const Int computed = Int("9223372036854775808") - Int("9223370937343148032");
    const Int direct(1099511627776LL);
    EXPECT_EQ(computed, direct);
    EXPECT_TRUE(computed.is_small());
    EXPECT_EQ(computed.hash(), direct.hash());
    EXPECT_EQ(computed.to_int64(), 1099511627776LL);

    // The most negative small value is reachable from the big side too.
    const Int min_small = Int("-4611686018427387905") + Int(1);
    EXPECT_TRUE(min_small.is_small());
    EXPECT_EQ(min_small.to_int64(), Int::MIN_SMALL);
    EXPECT_FALSE((Int(Int::MAX_SMALL) + Int(1)).is_small());
}

// Small Ints stop at 2^62; every value that fits in int64 still converts.
TEST(IntTest, ToInt64CoversTheWholeRange) {
    const long long max = std::numeric_limits<long long>::max();
    const long long min = std::numeric_limits<long long>::min();
    for (long long v : {max, max - 1, min, min + 1, (1LL << 62), -(1LL << 62) - 1}) {
        EXPECT_EQ(Int(v).to_int64(), v);
    }
    EXPECT_THROW((void)(Int(max) + Int(1)).to_int64(), std::overflow_error);
    EXPECT_EQ((Int(min) + Int(0)).to_int64(), min);
    EXPECT_THROW((void)(Int(min) - Int(1)).to_int64(), std::overflow_error);
}
