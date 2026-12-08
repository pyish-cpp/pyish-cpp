#include "pyish.h"
#include <gtest/gtest.h>

namespace pyish {

TEST(BuiltinsBuiltinTest, ReprAndAscii) {
    EXPECT_EQ(repr(None), str("None"));
    EXPECT_EQ(repr(str("hello")), str("\"hello\""));
    EXPECT_EQ(ascii(str("hi\n\x7f")).utf8(), "\"hi\\n\\x7f\"");
}

TEST(BuiltinsBuiltinTest, BoolLenHashAndId) {
    Tuple tuple{Int(1), str("x")};
    str text("abc");

    EXPECT_EQ(bool_(None).to_string(), "False");
    EXPECT_EQ(bool_(text).to_string(), "True");
    EXPECT_EQ(len(text).to_string(), "3");
    EXPECT_EQ(len(tuple).to_string(), "2");
    EXPECT_EQ(hash(Bool(true)).to_string(), Int(static_cast<long long>(Bool(true).__hash__())).to_string());
    EXPECT_TRUE(id(text).to_int64() != 0);
}

TEST(BuiltinsBuiltinTest, NumericHelpers) {
    EXPECT_EQ(abs(Int(-7)).to_string(), "7");
    EXPECT_EQ(abs(Float(-2.5)).to_string(), "2.5");
    EXPECT_EQ(chr(65).utf8(), "A");
    EXPECT_EQ(ord(str("A")).to_string(), "65");

    auto int_divmod = divmod(Int(10), Int(3));
    EXPECT_EQ(int_divmod.first.to_string(), "3");
    EXPECT_EQ(int_divmod.second.to_string(), "1");

    auto float_divmod = divmod(Float(7.5), Float(2.0));
    EXPECT_EQ(float_divmod.first.to_string(), "3.0");
    EXPECT_EQ(float_divmod.second.to_string(), "1.5");

    EXPECT_EQ(pow(Int(2), 10).to_string(), "1024");
    EXPECT_EQ(pow(Float(2.0), Float(3.0)).to_string(), "8.0");
    EXPECT_EQ(hex(Int(26)).utf8(), "0x1a");
    EXPECT_EQ(oct(Int(8)).utf8(), "0o10");
    EXPECT_EQ(bin(Int(5)).utf8(), "0b101");
}

TEST(BuiltinsBuiltinTest, SequenceHelpers) {
    EXPECT_EQ(all(std::vector<Bool>{Bool(true), Bool(true)}).to_string(), "True");
    EXPECT_EQ(all(std::vector<Bool>{Bool(true), Bool(false)}).to_string(), "False");
    EXPECT_EQ(any(std::vector<Bool>{Bool(false), Bool(true)}).to_string(), "True");
    EXPECT_EQ(min(std::vector<Int>{Int(4), Int(2), Int(7)}).to_string(), "2");
    EXPECT_EQ(max(std::vector<Int>{Int(4), Int(2), Int(7)}).to_string(), "7");
    EXPECT_EQ(sum(std::vector<Int>{Int(1), Int(2), Int(3)}).to_string(), "6");

    List values{1, 2, 3};
    EXPECT_EQ(all(values).to_string(), "True");
    EXPECT_EQ(any(List{0, 0, 4}).to_string(), "True");
    EXPECT_EQ(min(values).as<Int>().to_string(), "1");
    EXPECT_EQ(max(values).as<Int>().to_string(), "3");
    EXPECT_EQ(sum(values).as<Int>().to_string(), "6");
}

TEST(BuiltinsBuiltinTest, IterAndNext) {
    List values{1, "x"};
    auto it = iter(values);
    EXPECT_EQ(next(it).as<Int>().to_string(), "1");
    EXPECT_EQ(next(it).as<str>().utf8(), "x");
    EXPECT_THROW((void)next(it), StopIteration);

    auto str_it = iter(str("ab"));
    EXPECT_EQ(next(str_it).as<str>().utf8(), "a");
    EXPECT_EQ(next(str_it).as<str>().utf8(), "b");
    EXPECT_THROW((void)next(str_it), StopIteration);
}

TEST(BuiltinsBuiltinTest, SequenceBuilderAndIteratorBuiltins) {
    List values{3, 1, 2};

    EXPECT_EQ(pyish::list(Tuple{1, "x"}).to_string(), "[1, \"x\"]");
    EXPECT_EQ(pyish::tuple_(values).to_string(), "(3, 1, 2)");
    EXPECT_EQ(sorted(values).to_string(), "[1, 2, 3]");

    auto rev = reversed(values);
    EXPECT_EQ(next(rev).as<Int>().to_string(), "2");
    EXPECT_EQ(next(rev).as<Int>().to_string(), "1");
    EXPECT_EQ(next(rev).as<Int>().to_string(), "3");
    EXPECT_THROW((void)next(rev), StopIteration);

    auto enum_it = enumerate(List{"a", "b"}, Int(5));
    EXPECT_EQ(next(enum_it).as<Tuple>().to_string(), "(5, \"a\")");
    EXPECT_EQ(next(enum_it).as<Tuple>().to_string(), "(6, \"b\")");
    EXPECT_THROW((void)next(enum_it), StopIteration);

    auto zip_it = zip(List{1, 2}, Tuple{"a", "b", "c"});
    EXPECT_EQ(next(zip_it).as<Tuple>().to_string(), "(1, \"a\")");
    EXPECT_EQ(next(zip_it).as<Tuple>().to_string(), "(2, \"b\")");
    EXPECT_THROW((void)next(zip_it), StopIteration);
}

TEST(BuiltinsBuiltinTest, UnsupportedBuiltinsThrow) {
    EXPECT_THROW((void)dir(None), Unsupported);
    EXPECT_THROW((void)format(None), Unsupported);
}

} // namespace pyish
