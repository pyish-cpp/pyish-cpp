// Range-for over pyish containers, and the builtins that walk them.
#include <gtest/gtest.h>
#include <pyish/builtins/builtins.h>
#include <algorithm>
#include <string>
#include <vector>

using namespace pyish;

namespace {

std::string joined(const std::vector<std::string>& parts) {
    std::string out;
    for (const auto& p : parts) {
        if (!out.empty()) out += ",";
        out += p;
    }
    return out;
}

template<typename Range>
std::string reprs(const Range& range) {
    std::vector<std::string> parts;
    for (const auto& item : range) {
        parts.push_back(repr(AnyObject(item)).utf8());
    }
    return joined(parts);
}

} // namespace

TEST(IterationTest, ListYieldsItemsByReference) {
    List list{1, "two", 3.5};
    EXPECT_EQ(reprs(list), "1,\"two\",3.5");

    for (AnyObject& item : list) {
        item = AnyObject(Int(0));
    }
    EXPECT_EQ(list.repr().utf8(), "[0, 0, 0]");

    const List empty;
    int n = 0;
    for (const auto& item : empty) {
        (void)item;
        ++n;
    }
    EXPECT_EQ(n, 0);
}

// As Python's list iterator: the loop runs to the list's current length.
TEST(IterationTest, ListAppendedDuringLoopIsVisited) {
    List list{1, 2};
    std::vector<long long> seen;
    for (const AnyObject& item : list) {
        const long long v = item.as<Int>().to_int64();
        seen.push_back(v);
        if (v < 4) {
            list.append(AnyObject(Int(v + 2)));
        }
    }
    EXPECT_EQ(seen, (std::vector<long long>{1, 2, 3, 4, 5}));

    List shrinking{1, 2, 3, 4};
    int steps = 0;
    for (const AnyObject& item : shrinking) {
        (void)item;
        shrinking.pop();
        ++steps;
    }
    EXPECT_EQ(steps, 2);  // Python: for x in l: l.pop() runs twice for 4 items
}

TEST(IterationTest, ListWorksWithStandardAlgorithms) {
    const List list{3, 1, 2};
    EXPECT_EQ(std::count_if(list.begin(), list.end(),
        [](const AnyObject& v) { return v.as<Int>().to_int64() > 1; }), 2);
    EXPECT_NE(std::find(list.begin(), list.end(), AnyObject(Int(1))), list.end());
    EXPECT_EQ(std::find(list.begin(), list.end(), AnyObject(Int(9))), list.end());
}

TEST(IterationTest, Tuple) {
    const Tuple tuple{"a", None, true};
    EXPECT_EQ(reprs(tuple), "\"a\",None,True");
    EXPECT_EQ(std::distance(tuple.begin(), tuple.end()), 3);
}

TEST(IterationTest, DictYieldsKeys) {
    Dict d{{"x", 1}, {"y", 2}};
    EXPECT_EQ(reprs(d), "\"x\",\"y\"");
    EXPECT_EQ(reprs(d.keys()), "\"x\",\"y\"");
    EXPECT_EQ(reprs(d.values()), "1,2");

    std::vector<std::string> items;
    for (auto [key, value] : d.items()) {
        items.push_back(key.as<str>().utf8() + "=" + value.repr().utf8());
    }
    EXPECT_EQ(joined(items), "x=1,y=2");

    for (const auto& [key, value] : d.items()) {
        EXPECT_TRUE(key.is<str>());
        EXPECT_TRUE(value.is<Int>());
    }
}

TEST(IterationTest, DictChangedSizeRaises) {
    Dict d{{"a", 1}, {"b", 2}};
    try {
        for (const auto& key : d) {
            d.set(key.as<str>() + str("!"), 0);
        }
        FAIL() << "no RuntimeError";
    } catch (const RuntimeError& e) {
        EXPECT_STREQ(e.what(), "dictionary changed size during iteration");
    }

    Dict e{{"a", 1}, {"b", 2}, {"c", 3}};
    EXPECT_THROW({
        for (const auto& key : e.keys()) {
            e.erase(key);
        }
    }, RuntimeError);

    // Changing values keeps the size, which Python allows.
    Dict f{{"a", 1}, {"b", 2}};
    for (const auto& key : f) {
        f.set(key, 9);
    }
    EXPECT_EQ(f.repr().utf8(), "{\"a\": 9, \"b\": 9}");
}

// Python's views are live: they show the dict as it is now.
TEST(IterationTest, DictViewsSeeLaterChanges) {
    Dict d{{"a", 1}};
    auto keys = d.keys();
    auto values = d.values();
    auto items = d.items();
    d.set("b", 2);
    EXPECT_EQ(len(keys).to_int64(), 2);
    EXPECT_TRUE(keys.contains("b"));
    EXPECT_TRUE(values.contains(2));
    EXPECT_TRUE(items.contains(Tuple{"b", 2}));
    EXPECT_FALSE(items.contains(Tuple{"b", 3}));
    EXPECT_FALSE(items.contains(Tuple{"b"}));
    EXPECT_FALSE(items.contains(AnyObject(Int(1))));
    EXPECT_EQ(reprs(keys), "\"a\",\"b\"");
}

TEST(IterationTest, ViewOfTemporaryDictOwnsIt) {
    auto make = [] { return Dict{{"k", "v"}, {"n", 1}}; };
    auto keys = make().keys();
    auto items = make().items();
    EXPECT_EQ(reprs(keys), "\"k\",\"n\"");
    EXPECT_EQ(list(items).repr().utf8(), "[(\"k\", \"v\"), (\"n\", 1)]");
    auto copy = keys;
    EXPECT_EQ(reprs(copy), "\"k\",\"n\"");

    std::vector<std::string> seen;
    for (const auto& key : make().keys()) {
        seen.push_back(key.as<str>().utf8());
    }
    EXPECT_EQ(joined(seen), "k,n");

    const DictKeysView none;
    EXPECT_EQ(len(none).to_int64(), 0);
    EXPECT_EQ(none.begin(), none.end());
}

TEST(IterationTest, Set) {
    Set s{3, "x", 3, None};
    EXPECT_EQ(reprs(s), "3,\"x\",None");
    EXPECT_THROW({
        for (const auto& item : s) {
            (void)item;
            s.add(Int(99));
        }
    }, RuntimeError);

    const FrozenSet f{1, 2};
    EXPECT_EQ(reprs(f), "1,2");
}

TEST(IterationTest, Range) {
    std::vector<long long> seen;
    for (const Int& i : range(5)) {
        seen.push_back(i.to_int64());
    }
    EXPECT_EQ(seen, (std::vector<long long>{0, 1, 2, 3, 4}));

    seen.clear();
    for (const Int& i : range(10, 0, -3)) {
        seen.push_back(i.to_int64());
    }
    EXPECT_EQ(seen, (std::vector<long long>{10, 7, 4, 1}));

    EXPECT_EQ(reprs(range(0)), "");
    EXPECT_EQ(reprs(range(3, 1)), "");

    const long long max = std::numeric_limits<long long>::max();
    const long long min = std::numeric_limits<long long>::min();
    EXPECT_EQ(reprs(range(max - 2, max)), "9223372036854775805,9223372036854775806");
    EXPECT_EQ(reprs(range(min, max, max)), "-9223372036854775808,-1,9223372036854775806");
    EXPECT_EQ(reprs(range(max, min, min)), "9223372036854775807,-1");
    EXPECT_EQ(range(min, max).size(), 18446744073709551615ull);
    EXPECT_EQ(range(min, max, max).at(2).to_int64(), max - 1);
    EXPECT_TRUE(range(min, max, max).contains_value(-1));
    EXPECT_FALSE(range(min, max, max).contains_value(0));
    EXPECT_TRUE(range(max, min, min).contains_value(-1));
}

TEST(IterationTest, StrYieldsCharacters) {
    std::vector<std::string> chars;
    for (const str& ch : str("aé€😀b")) {
        chars.push_back(ch.utf8());
        EXPECT_EQ(ch.length(), 1u);
    }
    EXPECT_EQ(joined(chars), "a,é,€,😀,b");

    // Each maximal ill-formed subpart is one U+FFFD, as str's length and indexing count them.
    const str bad(std::string("a\xE2\x82" "b\xFF", 5));
    chars.clear();
    for (const str& ch : bad) {
        chars.push_back(ch.utf8());
    }
    EXPECT_EQ(joined(chars), "a,\xEF\xBF\xBD,b,\xEF\xBF\xBD");
    EXPECT_EQ(chars.size(), bad.length());

    const str empty;
    EXPECT_EQ(empty.begin(), empty.end());
}

TEST(IterationTest, BytesYieldInts) {
    const Bytes b(std::string("\x00\x7f\xff", 3));
    EXPECT_EQ(reprs(b), "0,127,255");
    ByteArray a(std::string("hi"));
    EXPECT_EQ(reprs(a), "104,105");
}

TEST(IterationTest, BuiltinsUseTheLoop) {
    const List nums{3, 1, 2};
    EXPECT_EQ(sum(nums).repr().utf8(), "6");
    EXPECT_EQ(min(nums).repr().utf8(), "1");
    EXPECT_EQ(max(nums).repr().utf8(), "3");
    EXPECT_TRUE(all(nums).__bool__());
    EXPECT_FALSE(any(List{0, "", None}).__bool__());
    EXPECT_EQ(sorted(nums).repr().utf8(), "[1, 2, 3]");
    EXPECT_EQ(list(reversed(nums)).repr().utf8(), "[2, 1, 3]");
    EXPECT_EQ(tuple_(str("ab")).repr().utf8(), "(\"a\", \"b\")");
    EXPECT_EQ(list(range(3)).repr().utf8(), "[0, 1, 2]");
    EXPECT_EQ(sum(range(101)).repr().utf8(), "5050");

    Dict d{{"a", 1}, {"b", 2}};
    EXPECT_EQ(list(d).repr().utf8(), "[\"a\", \"b\"]");
    EXPECT_EQ(list(d.items()).repr().utf8(), "[(\"a\", 1), (\"b\", 2)]");
    EXPECT_EQ(sum(d.values()).repr().utf8(), "3");
    EXPECT_EQ(max(d.items()).repr().utf8(), "(\"b\", 2)");
    EXPECT_EQ(bytes(List{104, 105}).repr().utf8(), "b'hi'");

    EXPECT_THROW(min(List{}), ValueError);
    EXPECT_THROW(max(Dict{}), ValueError);
}

// Expected values from CPython 3.14.
TEST(IterationTest, SumMatchesCPython) {
    auto r = [](const AnyObject& v) { return v.repr().utf8(); };
    List tenths;
    for (int i = 0; i < 10; ++i) tenths.append(AnyObject(0.1));
    EXPECT_EQ(r(sum(tenths)), "1.0");  // Neumaier compensation
    EXPECT_EQ(r(sum(List{1e100, 1.0, -1e100})), "1.0");
    const Int two62 = pow(Int(2), 62);
    EXPECT_EQ(r(sum(List{two62, two62, two62, two62})), "18446744073709551616");
    EXPECT_EQ(r(sum(List{1, 2.5, 0.1, 0.2})), "3.8");
    EXPECT_EQ(r(sum(List{0.1, pow(Int(2), 70), 0.2})), "1.1805916207174113e+21");
    EXPECT_EQ(r(sum(List{true, 2, 0.5})), "3.5");
    EXPECT_EQ(r(sum(List{-0.0}, AnyObject(-0.0))), "-0.0");
    EXPECT_EQ(r(sum(List{std::numeric_limits<double>::infinity(), 1.0})), "inf");
    EXPECT_EQ(r(sum(List{List{1}, List{2}}, AnyObject(List{}))), "[1, 2]");

    try {
        (void)sum(List{"a"}, AnyObject(str("")));
        FAIL();
    } catch (const TypeError& e) {
        EXPECT_STREQ(e.what(), "sum() can't sum strings [use ''.join(seq) instead]");
    }
    try {
        (void)sum(List{1, "a"});
        FAIL();
    } catch (const TypeError& e) {
        EXPECT_STREQ(e.what(), "unsupported operand type(s) for +: 'int' and 'str'");
    }
}

TEST(IterationTest, IntToDoubleRoundsAsPython) {
    const Int two = Int(2);
    EXPECT_EQ(Float(((pow(two, 64) + pow(two, 11)) + Int(1)).to_double()).repr().utf8(), "1.8446744073709556e+19");
    EXPECT_EQ(Float((pow(two, 64) + pow(two, 11)).to_double()).repr().utf8(), "1.8446744073709552e+19");
    EXPECT_EQ(Float((Int(0) - pow(two, 80) - Int(1)).to_double()).repr().utf8(), "-1.2089258196146292e+24");
    EXPECT_EQ(Float((pow(two, 1024) - pow(two, 970) - Int(1)).to_double()).repr().utf8(), "1.7976931348623157e+308");
    EXPECT_THROW((void)(pow(two, 1024) - pow(two, 970)).to_double(), OverflowError);
}
