#include "pyish.h"
#include <gtest/gtest.h>

using namespace pyish;

TEST(ExceptionsTest, StandardNamesExist) {
    EXPECT_EQ(TypeError("bad").what(), std::string("bad"));
    EXPECT_EQ(ValueError().what(), std::string("ValueError"));
    EXPECT_EQ(IndexError().what(), std::string("IndexError"));
    EXPECT_EQ(UnicodeError("unicode").what(), std::string("unicode"));
}

TEST(ExceptionsTest, HierarchyMatchesPythonStyle) {
    EXPECT_THROW(throw ZeroDivisionError("div"), ArithmeticError);
    EXPECT_THROW(throw ZeroDivisionError("div"), Exception);
    EXPECT_THROW(throw IndexError("idx"), LookupError);
    EXPECT_THROW(throw ModuleNotFoundError("mod"), ImportError);
    EXPECT_THROW(throw UnicodeDecodeError("decode"), UnicodeError);
    EXPECT_THROW(throw ConnectionResetError("conn"), ConnectionError);
    EXPECT_THROW(throw RecursionError("deep"), RuntimeError);
}

TEST(ExceptionsTest, AliasesMatchOSError) {
    EXPECT_THROW(throw IOError("io"), OSError);
    EXPECT_THROW(throw EnvironmentError("env"), OSError);
}

TEST(ExceptionsTest, UnsupportedBuiltinUsesPythonStyleException) {
    EXPECT_THROW((void)eval("x"), NotImplementedError);
    EXPECT_THROW((void)eval("x"), Unsupported);
}
