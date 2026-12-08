#include "pyish.h"
#include <gtest/gtest.h>

using namespace pyish;

TEST(SetTest, BasicMutationAndContainment) {
    Set values{1, "x", 1};
    EXPECT_EQ(values.size(), 2u);
    EXPECT_TRUE(values.contains(1));
    EXPECT_TRUE(values.__contains__("x"));
    EXPECT_EQ(values.to_string(), "{1, \"x\"}");

    values.add(true);  // True == 1: already there, as in Python
    EXPECT_EQ(values.to_string(), "{1, \"x\"}");
    EXPECT_TRUE(values.discard("x"));
    EXPECT_FALSE(values.contains("x"));
    EXPECT_FALSE(values.discard("x"));
    EXPECT_THROW(values.remove("x"), KeyError);
}

TEST(SetTest, PopCopyAndEquality) {
    Set left{1, 2};
    Set right{2, 1};
    EXPECT_TRUE(left == right);
    EXPECT_FALSE(left < right);
    EXPECT_THROW((void)left.hash(), TypeError);

    Set copy = left.copy();
    copy.add(3);
    EXPECT_FALSE(left == copy);

    AnyObject popped = copy.pop();
    EXPECT_EQ(popped.as<Int>().to_string(), "3");
}

TEST(SetTest, FreezeAndFrozenHash) {
    FrozenSet first = frozenset(Set{1, 2});
    FrozenSet second = frozenset(Set{2, 1});
    EXPECT_TRUE(first == second);
    EXPECT_EQ(first.hash(), second.hash());
    EXPECT_EQ(first.to_string(), "frozenset({1, 2})");
    EXPECT_TRUE(first.contains(2));
}

TEST(SetTest, AlgebraAndSubsetRelations) {
    Set left{1, 2, 3};
    Set right{3, 4};

    EXPECT_EQ(left.union_(right).to_string(), "{1, 2, 3, 4}");
    EXPECT_EQ(left.intersection(right).to_string(), "{3}");
    EXPECT_EQ(left.difference(right).to_string(), "{1, 2}");
    EXPECT_EQ(left.symmetric_difference(right).to_string(), "{1, 2, 4}");

    left.intersection_update(Set{2, 3, 5});
    EXPECT_EQ(left.to_string(), "{2, 3}");
    left.difference_update(Set{3});
    EXPECT_EQ(left.to_string(), "{2}");
    left.symmetric_difference_update(Set{2, 5});
    EXPECT_EQ(left.to_string(), "{5}");

    FrozenSet a{1, 2};
    FrozenSet b{1, 2, 3};
    EXPECT_TRUE(a < b);
    EXPECT_TRUE(a <= b);
    EXPECT_TRUE(b > a);
    EXPECT_TRUE(b >= a);
}
