// Unit tests for the re module's C++ API. Matching semantics are checked against CPython by
// the differential test (check_re.py); these cover the API around them.
#include <pyish/re.h>
#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

using namespace pyish;

TEST(ReTest, SearchAndGroups) {
    auto m = re::search(R"((\w+)@(\w+))", str("mail bob@example now"));
    ASSERT_TRUE(m);
    EXPECT_EQ(m.group(1).as<str>(), str("bob"));
    EXPECT_EQ(m.group(0).as<str>(), str("bob@example"));
    EXPECT_EQ(m[2].as<str>(), str("example"));
    EXPECT_EQ(m.start(), 5);
    EXPECT_EQ(m.end(), 16);
    EXPECT_EQ(repr(m.span(1)), str("(5, 8)"));
    EXPECT_EQ(repr(m.group(1, 2)), str("(\"bob\", \"example\")"));
}

TEST(ReTest, NoMatchIsFalsyAndPrintsNone) {
    auto m = re::match("x", "abc");
    EXPECT_FALSE(m);
    EXPECT_EQ(repr(m), str("None"));
    EXPECT_THROW((void)m.group(), AttributeError);
}

TEST(ReTest, NamedGroupsAndGroupdict) {
    const re::Pattern p = re::compile(R"((?P<key>\w+)=(?P<value>\w+)?)");
    auto m = p.match(str("color="));
    ASSERT_TRUE(m);
    EXPECT_EQ(m.group("key").as<str>(), str("color"));
    EXPECT_TRUE(m.group("value").is<NoneType>());
    EXPECT_EQ(repr(m.groupdict()), str("{\"key\": \"color\", \"value\": None}"));
    EXPECT_EQ(repr(m.groupdict(str(""))), str("{\"key\": \"color\", \"value\": \"\"}"));
    EXPECT_EQ(repr(m.groups()), str("(\"color\", None)"));
    EXPECT_EQ(m.start("value"), -1);
    EXPECT_EQ(repr(m.lastgroup()), str("\"key\""));
    EXPECT_EQ(repr(m.lastindex()), str("1"));
    EXPECT_EQ(repr(p.groupindex()), str("{\"key\": 1, \"value\": 2}"));
    EXPECT_EQ(p.groups(), 2u);
    EXPECT_THROW((void)m.group(3), IndexError);
    EXPECT_THROW((void)m.group("nope"), IndexError);
}

TEST(ReTest, PositionsAreCodePoints) {
    auto m = re::search("b+", str("çaßbb"));
    ASSERT_TRUE(m);
    EXPECT_EQ(m.start(), 3);
    EXPECT_EQ(m.end(), 5);
    EXPECT_EQ(m.byte_start(), 5);  // ç and ß take two bytes each
    auto at = re::compile("b").search(str("ççb b"), 3);
    ASSERT_TRUE(at);
    EXPECT_EQ(at.start(), 4);
    EXPECT_EQ(at.pos(), 3);
    EXPECT_EQ(at.endpos(), 5);
}

TEST(ReTest, FindallFinditerSplitSub) {
    const str text("one two  three");
    EXPECT_EQ(repr(re::findall(R"(\w+)", text)), str("[\"one\", \"two\", \"three\"]"));
    EXPECT_EQ(repr(re::findall(R"((\w)(\w+))", text)),
              str("[(\"o\", \"ne\"), (\"t\", \"wo\"), (\"t\", \"hree\")]"));
    std::vector<std::ptrdiff_t> starts;
    for (const re::Match& m : re::finditer(R"(\w+)", text)) starts.push_back(m.start());
    EXPECT_EQ(starts, (std::vector<std::ptrdiff_t>{0, 4, 9}));
    EXPECT_EQ(repr(re::split(R"(\s+)", text)), str("[\"one\", \"two\", \"three\"]"));
    EXPECT_EQ(repr(re::split(R"((\s)+)", text, 1)), str("[\"one\", \" \", \"two  three\"]"));
    EXPECT_EQ(re::sub(R"(\s+)", "_", text), str("one_two_three"));
    EXPECT_EQ(re::sub(R"((\w+) (\w+))", R"(\2 \1)", text), str("two one  three"));
    EXPECT_EQ(repr(re::subn("o", "0", text)), str("(\"0ne tw0  three\", 2)"));
}

TEST(ReTest, FinditerHasPythonNext) {
    re::MatchIterator it = re::compile("a").finditer(str("aa"));
    EXPECT_EQ(it.__next__().start(), 0);
    EXPECT_EQ(it.__next__().start(), 1);
    EXPECT_THROW((void)it.__next__(), StopIteration);
}

TEST(ReTest, SubWithAFunction) {
    const str text("a1b22c333");
    EXPECT_EQ(re::sub(R"(\d+)", [](const re::Match& m) { return str(std::to_string(m.group().as<str>().utf8_ref().size())); },
                      text),
              str("a1b2c3"));
    // None means nothing, as in Python.
    EXPECT_EQ(re::sub(R"(\d)", [](const re::Match&) { return AnyObject(None); }, text), str("abc"));
    EXPECT_THROW((void)re::sub(R"(\d)", [](const re::Match&) { return AnyObject(5); }, text), TypeError);
}

TEST(ReTest, ExpandTemplates) {
    auto m = re::match(R"((?P<a>\w+) (\w+))", str("hello world"));
    EXPECT_EQ(m.expand(str(R"(\2-\g<a>-\g<0>\n)")).as<str>(), str("world-hello-hello world\n"));
    EXPECT_THROW((void)m.expand(str(R"(\q)")), re::error);
    EXPECT_THROW((void)m.expand(str(R"(\g<zz>)")), IndexError);
}

TEST(ReTest, Flags) {
    EXPECT_EQ(repr(re::I | re::M), str("re.IGNORECASE|re.MULTILINE"));
    EXPECT_EQ(repr(re::NOFLAG), str("re.NOFLAG"));
    EXPECT_EQ(repr(re::RegexFlag(2 | 512)), str("re.IGNORECASE|0x200"));
    EXPECT_EQ(re::compile("(?i)a").flags(), (re::I | re::U).value());
    EXPECT_EQ(re::compile("a", re::A).flags(), 256);
    EXPECT_TRUE(re::search("HELLO", "say hello", re::I));
    EXPECT_EQ(repr(re::findall("^\\w", str("a\nb"), re::M)), str("[\"a\", \"b\"]"));
}

TEST(ReTest, Reprs) {
    EXPECT_EQ(repr(re::compile("a+", re::I)), str("re.compile(\"a+\", re.IGNORECASE)"));
    EXPECT_EQ(repr(re::compile(Bytes(std::string("a")))), str("re.compile(b'a')"));
    EXPECT_EQ(repr(re::search("b+", "abbc")), str("<re.Match object; span=(1, 3), match=\"bb\">"));
}

TEST(ReTest, Errors) {
    try {
        (void)re::compile("a(b");
        FAIL();
    } catch (const re::error& e) {
        EXPECT_EQ(std::string(e.what()), "missing ), unterminated subpattern at position 1");
        EXPECT_EQ(e.msg(), str("missing ), unterminated subpattern"));
        EXPECT_EQ(repr(e.pos()), str("1"));
        EXPECT_EQ(repr(e.lineno()), str("1"));
        EXPECT_EQ(repr(e.colno()), str("2"));
    }
    try {
        (void)re::compile("a\n(b");
        FAIL();
    } catch (const re::PatternError& e) {
        EXPECT_EQ(std::string(e.what()), "missing ), unterminated subpattern at position 2 (line 2, column 1)");
    }
    try {
        (void)re::compile("(?<=a+)b");
        FAIL();
    } catch (const re::error& e) {
        EXPECT_EQ(std::string(e.what()), "look-behind requires fixed-width pattern");
        EXPECT_TRUE(e.pos().is<NoneType>());
    }
    EXPECT_THROW((void)re::compile("a{4294967295}"), OverflowError);
    EXPECT_THROW((void)re::compile("a", re::L), ValueError);
    EXPECT_THROW((void)re::compile(re::compile("a"), re::I), ValueError);
    EXPECT_THROW((void)re::compile(R"(\N{EM DASH})"), NotImplementedError);
}

TEST(ReTest, StrAndBytesDoNotMix) {
    EXPECT_THROW((void)re::compile("a").search(Bytes(std::string("a"))), TypeError);
    EXPECT_THROW((void)re::compile(Bytes(std::string("a"))).search(str("a")), TypeError);
    auto m = re::compile(Bytes(std::string(R"((\w+))"))).search(Bytes(std::string("  hi")));
    ASSERT_TRUE(m);
    EXPECT_EQ(repr(m.group(1)), str("b'hi'"));
}

TEST(ReTest, EscapeAndPurge) {
    EXPECT_EQ(re::escape(str("a.b*c d")), str("a\\.b\\*c\\ d"));
    EXPECT_EQ(re::escape(Bytes(std::string("1+1"))), Bytes(std::string("1\\+1")));
    re::purge();
    EXPECT_TRUE(re::search("a.c", "xabcx"));
}

TEST(ReTest, MatchOwnsATemporaryString) {
    auto make = [] { return str("temporary " + std::string(100, 'x') + " text"); };
    re::Match m = re::search(R"(x+)", make());
    ASSERT_TRUE(m);
    EXPECT_EQ(m.group().as<str>().utf8_ref().size(), 100u);
    EXPECT_EQ(m.string().as<str>().utf8_ref().size(), 115u);
}

TEST(ReTest, CountsOver65535) {
    // PCRE2 limits a count to 65535; larger ones are nested.
    const str many(std::string(70000, 'a'));
    EXPECT_TRUE(re::fullmatch("a{70000}", many));
    EXPECT_TRUE(re::fullmatch("a{69999,}", many));
    EXPECT_FALSE(re::fullmatch("a{70001,}", many));
    EXPECT_THROW((void)re::compile("a{1,70000}"), re::error);
}

TEST(ReTest, IllFormedStrStillMatches) {
    const str bad(std::string("a\xff" "bc"));  // the stray byte counts as one character
    auto m = re::search("b", bad);
    ASSERT_TRUE(m);
    EXPECT_EQ(m.start(), 2);
}

// Patterns build their PCRE2 codes (and JIT-compile them) on first use, from const methods:
// many threads using one pattern at once must agree. Run under -fsanitize=thread to check.
TEST(ReTest, ThreadsMayShareAPattern) {
    for (int round = 0; round < 20; ++round) {
        const re::Pattern p = re::compile(R"((?i)(\w+)\s+(?P<n>\d+))");
        std::atomic<bool> go{false};
        std::atomic<int> wrong{0};
        std::vector<std::thread> threads;
        for (int t = 0; t < 8; ++t) {
            threads.emplace_back([&, t] {
                while (!go.load()) {}
                const str text("item " + std::to_string(t) + ", Stück 42");
                for (int i = 0; i < 50; ++i) {
                    auto m = (i + t) % 3 == 0 ? p.search(text) : (i + t) % 3 == 1 ? p.match(text, 5) : p.fullmatch(text, 7);
                    if ((i + t) % 3 == 0 && (!m || m.group("n").as<str>() != str(std::to_string(t)))) ++wrong;
                    if (p.match(text, 7, 2)) ++wrong;  // pos past endpos
                    if (p.findall(text).size() != 2) ++wrong;
                }
            });
        }
        go = true;
        for (auto& thread : threads) thread.join();
        EXPECT_EQ(wrong.load(), 0) << "round " << round;
    }
}
