#include "pyish.h"
#include <gtest/gtest.h>

#include <atomic>
#include <thread>
#include <vector>

using namespace pyish;

TEST(StrTest, ConstructorsAndCoreAccess) {
    str empty;
    str ascii("hello");
    str unicode("Hello, 世界!");
    str from_code_points(std::vector<code_point>{'A', 0x4E16, 0x754C});

    EXPECT_EQ(empty.utf8(), "");
    EXPECT_EQ(ascii.utf8(), "hello");
    EXPECT_EQ(unicode.length(), 10u);
    EXPECT_EQ(unicode.char_at(7), 0x4E16u);
    EXPECT_EQ(from_code_points.utf8(), "A世界");
    EXPECT_THROW((void)unicode.char_at(99), std::out_of_range);
    EXPECT_THROW((void)str(std::vector<code_point>{0x110000}), UnicodeError);
}

TEST(StrTest, OperatorsAndDunders) {
    str a("abc");
    str b("abc");
    str c("abd");

    EXPECT_EQ((a + str("!")).utf8(), "abc!");
    EXPECT_TRUE(a == b);
    EXPECT_FALSE(a != b);
    EXPECT_TRUE(a < c);
    EXPECT_TRUE(a.__eq__(b));
    EXPECT_TRUE(a.__lt__(c));
    EXPECT_EQ(a.__str__(), a);
    EXPECT_EQ(a.__repr__(), str("\"abc\""));
    EXPECT_TRUE(a.__bool__());
    EXPECT_FALSE(str("").__bool__());
    EXPECT_EQ(a.__hash__(), std::hash<std::string>{}("abc"));
    EXPECT_EQ(static_cast<std::string>(a), "abc");
}

TEST(StrTest, SubstringAndSlice) {
    str s("abcdef");

    EXPECT_EQ(s.substring(1, 4).utf8(), "bcd");
    EXPECT_EQ(s.substring(4, 99).utf8(), "ef");
    EXPECT_EQ(s.substring(4, 2).utf8(), "");

    EXPECT_EQ(s.slice(1, 5).utf8(), "bcde");
    EXPECT_EQ(s.slice(-4, -1).utf8(), "cde");
    EXPECT_EQ(s.slice(5, -7, -1).utf8(), "fedcba");
    EXPECT_EQ(s.slice(4, 1, -2).utf8(), "ec");
    EXPECT_EQ(s.slice(1, 4, -1).utf8(), "");
    EXPECT_THROW((void)s.slice(0, 5, 0), ValueError);
}

TEST(StrTest, ReverseAndCaseMethods) {
    str hello("Hello, 世界!");
    EXPECT_EQ(hello.reverse().utf8(), "!界世 ,olleH");
    EXPECT_EQ(hello.upper().utf8(), "HELLO, 世界!");
    EXPECT_EQ(hello.lower().utf8(), "hello, 世界!");
    EXPECT_EQ(str("Straße").casefold().utf8(), "strasse");
    EXPECT_EQ(str("hELLO").capitalize().utf8(), "Hello");
    EXPECT_EQ(str("hello world").title().utf8(), "Hello World");
    EXPECT_EQ(str("Hello WORLD!").swapcase().utf8(), "hELLO world!");
}

TEST(StrTest, FindRfindAndCountRespectBounds) {
    str s("banana");

    EXPECT_EQ(s.find("ana"), 1u);
    EXPECT_EQ(s.find("ana", 2), 3u);
    EXPECT_EQ(s.find("ana", 0, 2), str::npos);
    EXPECT_EQ(s.find("", 2), 2u);
    EXPECT_EQ(s.find("longer"), str::npos);

    EXPECT_EQ(s.rfind("ana"), 3u);
    EXPECT_EQ(s.rfind("ana", 0, 4), 1u);
    EXPECT_EQ(s.rfind("ana", 4, 6), str::npos);
    EXPECT_EQ(s.rfind("", 1, 4), 4u);
    EXPECT_EQ(s.index("ana"), 1u);
    EXPECT_EQ(s.rindex("ana"), 3u);
    EXPECT_THROW((void)s.index("xyz"), ValueError);
    EXPECT_THROW((void)s.rindex("xyz"), ValueError);

    EXPECT_EQ(s.count("an"), 2u);
    EXPECT_EQ(s.count("ana"), 1u);
    EXPECT_EQ(s.count("ana", 2), 1u);
    EXPECT_EQ(s.count("longer"), 0u);
}

TEST(StrTest, ReplaceSplitAndJoin) {
    str s("a,b,");
    EXPECT_EQ(s.replace(",", ";").utf8(), "a;b;");
    EXPECT_EQ(str("aaaa").replace("aa", "b", 1).utf8(), "baa");
    EXPECT_EQ(str("hello").replace("", "x").utf8(), "xhxexlxlxox");  // as in Python

    auto partitioned = str("key=value").partition("=");
    ASSERT_EQ(partitioned.size(), 3u);
    EXPECT_EQ(partitioned[0].utf8(), "key");
    EXPECT_EQ(partitioned[1].utf8(), "=");
    EXPECT_EQ(partitioned[2].utf8(), "value");

    auto missing_partition = str("hello").partition(":");
    ASSERT_EQ(missing_partition.size(), 3u);
    EXPECT_EQ(missing_partition[0].utf8(), "hello");
    EXPECT_EQ(missing_partition[1].utf8(), "");
    EXPECT_EQ(missing_partition[2].utf8(), "");

    auto rpartitioned = str("a:b:c").rpartition(":");
    ASSERT_EQ(rpartitioned.size(), 3u);
    EXPECT_EQ(rpartitioned[0].utf8(), "a:b");
    EXPECT_EQ(rpartitioned[1].utf8(), ":");
    EXPECT_EQ(rpartitioned[2].utf8(), "c");

    auto missing_rpartition = str("hello").rpartition(":");
    ASSERT_EQ(missing_rpartition.size(), 3u);
    EXPECT_EQ(missing_rpartition[0].utf8(), "");
    EXPECT_EQ(missing_rpartition[1].utf8(), "");
    EXPECT_EQ(missing_rpartition[2].utf8(), "hello");

    auto explicit_split = s.split(",");
    ASSERT_EQ(explicit_split.size(), 3u);
    EXPECT_EQ(explicit_split[0].utf8(), "a");
    EXPECT_EQ(explicit_split[1].utf8(), "b");
    EXPECT_EQ(explicit_split[2].utf8(), "");

    auto limited_split = str("a b  c").split(str(), 1);
    ASSERT_EQ(limited_split.size(), 2u);
    EXPECT_EQ(limited_split[0].utf8(), "a");
    EXPECT_EQ(limited_split[1].utf8(), "b  c");

    auto words = str("  a  b c  ").split();
    ASSERT_EQ(words.size(), 3u);
    EXPECT_EQ(words[0].utf8(), "a");
    EXPECT_EQ(words[1].utf8(), "b");
    EXPECT_EQ(words[2].utf8(), "c");

    auto rwords = str("  a  b c  ").rsplit(str(), 1);
    ASSERT_EQ(rwords.size(), 2u);
    EXPECT_EQ(rwords[0].utf8(), "  a  b");
    EXPECT_EQ(rwords[1].utf8(), "c");

    auto explicit_rsplit = str("a,b,c").rsplit(",", 1);
    ASSERT_EQ(explicit_rsplit.size(), 2u);
    EXPECT_EQ(explicit_rsplit[0].utf8(), "a,b");
    EXPECT_EQ(explicit_rsplit[1].utf8(), "c");

    auto lines = str("a\nb\r\nc").splitlines();
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_EQ(lines[0].utf8(), "a");
    EXPECT_EQ(lines[1].utf8(), "b");
    EXPECT_EQ(lines[2].utf8(), "c");

    auto kept = str("a\nb\r\n").splitlines(true);
    ASSERT_EQ(kept.size(), 2u);
    EXPECT_EQ(kept[0].utf8(), "a\n");
    EXPECT_EQ(kept[1].utf8(), "b\r\n");

    EXPECT_THROW((void)str("abc").partition(""), ValueError);
    EXPECT_THROW((void)str("abc").rpartition(""), ValueError);

    EXPECT_EQ(str("-").join({"a", "b", "c"}).utf8(), "a-b-c");
    EXPECT_EQ(str(", ").join(std::vector<str>{"x"}).utf8(), "x");
    EXPECT_EQ(str("").join(List{"a", "b"}).utf8(), "ab");
    EXPECT_EQ(str("/").join(Tuple{"usr", "lib"}).utf8(), "usr/lib");
    try {
        (void)str("-").join(List{"a", 1});
        FAIL() << "joined an int";
    } catch (const TypeError& e) {
        EXPECT_EQ(std::string(e.what()), "sequence item 1: expected str instance, int found");
    }
}

TEST(StrTest, FormatAndFormatMap) {
    const std::unordered_map<std::string, std::string> named_values{
        {"name", "x"},
        {"value", "42"}
    };
    const std::unordered_map<std::string, int> map_only_positional{{"x", 1}};

    EXPECT_EQ(str("Hello, {}!").format(str("world")).utf8(), "Hello, world!");
    EXPECT_EQ(str("{0} + {1} = {2}").format(1, 2, 3).utf8(), "1 + 2 = 3");
    EXPECT_EQ(
        str("{greeting}, {name}!").format(
            std::vector<str>{},
            {{"greeting", str("Hello")}, {"name", str("world")}}
        ).utf8(),
        "Hello, world!");
    EXPECT_EQ(
        str("{name}: {value}").format_map(named_values).utf8(),
        "x: 42");
    EXPECT_EQ(str("{{}}").format().utf8(), "{}");

    EXPECT_THROW((void)str("{").format(), ValueError);
    EXPECT_THROW((void)str("}").format(), ValueError);
    EXPECT_THROW((void)str("{1}").format(0), IndexError);
    EXPECT_THROW((void)str("{missing}").format(), KeyError);
    EXPECT_THROW((void)str("{} {0}").format(1, 2), ValueError);
    EXPECT_THROW((void)str("{0} {}").format(1, 2), ValueError);
    EXPECT_THROW((void)str("{:>5}").format(1), NotImplementedError);
    EXPECT_THROW((void)str("{}").format_map(map_only_positional), ValueError);
}

TEST(StrTest, StripAlignmentAndZfill) {
    EXPECT_EQ(str("  abc  ").strip().utf8(), "abc");
    EXPECT_EQ(str("xxabcxx").strip("x").utf8(), "abc");
    EXPECT_EQ(str("  abc").lstrip().utf8(), "abc");
    EXPECT_EQ(str("abc  ").rstrip().utf8(), "abc");

    EXPECT_EQ(str("abc").center(7, '-').utf8(), "--abc--");
    EXPECT_EQ(str("abc").ljust(5, '.').utf8(), "abc..");
    EXPECT_EQ(str("abc").rjust(5, '.').utf8(), "..abc");
    EXPECT_EQ(str("42").zfill(5).utf8(), "00042");
    EXPECT_EQ(str("-42").zfill(5).utf8(), "-0042");
    EXPECT_EQ(str("a\tbc").expandtabs(4).utf8(), "a   bc");
}

TEST(StrTest, PropertiesMatchPythonLikeSemantics) {
    EXPECT_TRUE(str("abc").isalpha());
    EXPECT_FALSE(str("abc1").isalpha());
    EXPECT_TRUE(str("abc123").isalnum());
    EXPECT_TRUE(str("123").isdigit());
    EXPECT_TRUE(str("123").isdecimal());
    EXPECT_FALSE(str("IV").isdecimal());
    EXPECT_TRUE(str("123").isnumeric());
    EXPECT_TRUE(str("abc").isidentifier());
    EXPECT_TRUE(str("_x2").isidentifier());
    EXPECT_FALSE(str("2abc").isidentifier());
    EXPECT_TRUE(str("abc!").islower());
    EXPECT_FALSE(str("abc!").isupper());
    EXPECT_TRUE(str("ABC1").isupper());
    EXPECT_FALSE(str("ABC1").islower());
    EXPECT_TRUE(str("Hello World").istitle());
    EXPECT_FALSE(str("Hello world").istitle());
    EXPECT_TRUE(str(" \t").isspace());
    EXPECT_TRUE(str("abc").isprintable());
    EXPECT_FALSE(str("a\n").isprintable());
}

TEST(StrTest, StartswithEndswithAndTranslate) {
    str s("Hello, world");
    EXPECT_TRUE(s.startswith("Hello"));
    EXPECT_TRUE(s.startswith("lo", 3, 5));
    EXPECT_FALSE(s.startswith("Hello", 1));

    EXPECT_TRUE(s.endswith("world"));
    EXPECT_TRUE(s.endswith("lo", 0, 5));
    EXPECT_FALSE(s.endswith("Hello", 2, 5));
    EXPECT_EQ(s.removeprefix("Hello").utf8(), ", world");
    EXPECT_EQ(s.removeprefix("world").utf8(), "Hello, world");
    EXPECT_EQ(s.removesuffix("world").utf8(), "Hello, ");
    EXPECT_EQ(s.removesuffix("Hello").utf8(), "Hello, world");

    auto table = str::maketrans({
        {static_cast<code_point>('H'), code_point('J')},
        {static_cast<code_point>('o'), std::nullopt}
    });
    EXPECT_EQ(s.translate(table).utf8(), "Jell, wrld");
}

TEST(StrTest, EncodeDecode) {
    str hello("Hello, 世界!");
    EXPECT_EQ(hello.encode(), std::string("Hello, 世界!"));
    EXPECT_THROW((void)hello.encode("utf-16"), LookupError);
    EXPECT_EQ(str::decode("Hello, 世界!").utf8(), "Hello, 世界!");
}

TEST(StrTest, ReplaceAndCountEdgeCasesMatchPython) {
    // A partial occurrence at the end is not a match.
    EXPECT_EQ(str("a").replace("ab", "<>"), str("a"));
    EXPECT_EQ(str("abcab").replace("abc", "X"), str("Xab"));
    EXPECT_EQ(str("+42").replace("ab", "#"), str("+42"));

    // An empty pattern matches before every character and at the end.
    EXPECT_EQ(str("abc").replace("", "-"), str("-a-b-c-"));
    EXPECT_EQ(str("abc").replace("", "-", 2), str("-a-bc"));
    EXPECT_EQ(str("").replace("", "x"), str("x"));
    EXPECT_EQ(str("abc").count(""), 4u);
    EXPECT_EQ(str("").count(""), 1u);
    EXPECT_EQ(str("abc").count("", 1), 3u);
    EXPECT_EQ(str("abc").count("", 4), 0u);
}

TEST(StrTest, IsAlphaAcceptsEveryLetterCategory) {
    EXPECT_TRUE(str("ABC").isalpha());
    EXPECT_TRUE(str("Hello").isalpha());
    EXPECT_TRUE(str("\xC4\xB0stanbul").isalpha());  // İstanbul (uppercase dotted I)
    EXPECT_TRUE(str("\xC7\x85").isalpha());          // ǅ (titlecase)
    EXPECT_FALSE(str("Hello World").isalpha());
}

TEST(StrTest, PredicatesByCodePoint) {
    // tests/differential/check_unicode.py compares these with Python on every code point.
    EXPECT_TRUE(str::isalpha(U'a'));
    EXPECT_TRUE(str::isalpha(U'\u00e9'));
    EXPECT_FALSE(str::isalpha(U'1'));
    EXPECT_TRUE(str::isdecimal(U'\u0663'));   // ARABIC-INDIC DIGIT THREE
    EXPECT_TRUE(str::isdigit(U'\u00b2'));     // SUPERSCRIPT TWO: a digit, not a decimal
    EXPECT_FALSE(str::isdecimal(U'\u00b2'));
    EXPECT_TRUE(str::isnumeric(U'\u00bd'));   // VULGAR FRACTION ONE HALF
    EXPECT_FALSE(str::isdigit(U'\u00bd'));
    EXPECT_TRUE(str::isalnum(U'\u00bd'));
    EXPECT_TRUE(str::isspace(U'\u3000'));
    EXPECT_TRUE(str::isspace(U'\x1f'));
    EXPECT_FALSE(str::isspace(U'\u200b'));    // ZERO WIDTH SPACE is not whitespace
    EXPECT_TRUE(str::isupper(U'A'));
    EXPECT_FALSE(str::isupper(U'a'));
    EXPECT_FALSE(str::isupper(U'\u01c5'));    // titlecase
    EXPECT_FALSE(str::islower(U'\u01c5'));
    EXPECT_TRUE(str::istitle(U'\u01c5'));
    EXPECT_FALSE(str::isupper(U'\u4e2d'));    // uncased
    EXPECT_TRUE(str::islower(U'\u00df'));
    EXPECT_TRUE(str::isprintable(U' '));
    EXPECT_FALSE(str::isprintable(U'\n'));
    for (char32_t none : {char32_t(0x110000), char32_t(0xFFFFFFFF)}) {
        EXPECT_FALSE(str::isalpha(none) || str::isspace(none) || str::isupper(none) || str::isprintable(none));
    }
    // The same answer as the method of the one-character string.
    for (char32_t cp : {U'A', U'z', U'5', U' ', U'\u00c9', U'\u01c5', U'\u0663', U'\U0001d7d9'}) {
        const str one(std::vector<code_point>{cp});
        EXPECT_EQ(str::isalpha(cp), one.isalpha());
        EXPECT_EQ(str::isupper(cp), one.isupper());
        EXPECT_EQ(str::islower(cp), one.islower());
        EXPECT_EQ(str::isdigit(cp), one.isdigit());
        EXPECT_EQ(str::isspace(cp), one.isspace());
    }
}

TEST(StrTest, StorageWidths) {
    // ASCII, Latin-1, BMP and astral strings are indexed at 1, 1, 2 and 4 bytes per code point.
    const str ascii("hello");
    const str latin1("caf\u00e9 \u00df");
    const str bmp("\u65e5\u672c\u8a9e x");
    const str astral("a\U0001F600b");

    EXPECT_EQ(ascii.length(), 5u);
    EXPECT_EQ(latin1.length(), 6u);
    EXPECT_EQ(latin1.char_at(3), 0xE9u);
    EXPECT_EQ(bmp.length(), 5u);
    EXPECT_EQ(bmp.char_at(1), 0x672Cu);
    EXPECT_EQ(astral.length(), 3u);
    EXPECT_EQ(astral.char_at(1), 0x1F600u);
    EXPECT_EQ(astral.slice(1, 2).utf8(), "\U0001F600");
    EXPECT_EQ(astral.reverse().utf8(), "b\U0001F600a");
    EXPECT_EQ(bmp.find(str("x")), 4u);
    EXPECT_EQ(latin1.upper().utf8(), "CAF\u00c9 SS");
}

TEST(StrTest, IllFormedUtf8ReadsAsReplacementCharacters) {
    // Each maximal ill-formed subpart reads as one U+FFFD, as with ICU and Python's "replace".
    const str truncated(std::string("a\xE2\x82z", 4));  // a 3-byte sequence cut short
    EXPECT_EQ(truncated.length(), 3u);
    EXPECT_EQ(truncated.char_at(1), 0xFFFDu);

    const str surrogate(std::string("\xED\xA0\x80", 3));  // an encoded surrogate: 3 subparts
    EXPECT_EQ(surrogate.length(), 3u);

    EXPECT_EQ(str(std::vector<code_point>{'a', 0xD800, 'b'}).utf8(), "a\uFFFDb");

    // Ill-formed text takes the code point paths, so results read the bad bytes as U+FFFD,
    // while well-formed non-ASCII text is split and replaced as bytes.
    const str bad(std::string("x\xFF y,\xC3\xA9", 7));
    const auto words = bad.split();
    ASSERT_EQ(words.size(), 2u);
    EXPECT_EQ(words[0].utf8(), "x\uFFFD");
    EXPECT_EQ(bad.split(str(",")).at(1).utf8(), "\u00e9");
    EXPECT_EQ(bad.replace(str("y"), str("Y")).utf8(), "x\uFFFD Y,\u00e9");
    EXPECT_EQ(bad.upper().utf8(), "X\uFFFD Y,\u00c9");
    EXPECT_EQ(str("caf\u00e9 \u00e9t\u00e9").split().at(1).utf8(), "\u00e9t\u00e9");
    EXPECT_EQ(str("\u00e9\u00e9\u00e9").rsplit(str("\u00e9"), 1).at(0).utf8(), "\u00e9\u00e9");
    EXPECT_THROW(str(std::vector<code_point>{0x110000}), UnicodeError);
}

TEST(StrTest, DecodeErrorHandlers) {
    const std::string bytes("ok\xFF\xE2\x82!", 6);
    EXPECT_THROW(str::decode(bytes), UnicodeDecodeError);
    EXPECT_EQ(str::decode(bytes, "utf-8", "replace").utf8(), "ok\uFFFD\uFFFD!");
    EXPECT_EQ(str::decode(bytes, "utf-8", "ignore").utf8(), "ok!");
    EXPECT_EQ(str::decode("plain ascii").length(), 11u);
    // As in Python, an unknown handler is only an error when there is an error to handle.
    EXPECT_EQ(str::decode("\u00e9", "utf-8", "bogus").utf8(), "\u00e9");
    EXPECT_THROW(str::decode(bytes, "utf-8", "bogus"), LookupError);
    EXPECT_THROW(str::decode("x", "latin-9"), LookupError);
    EXPECT_EQ(str::decode("x", "UTF_8").utf8(), "x");
    EXPECT_EQ(str::decode(bytes, "utf-8", "backslashreplace").utf8(), "ok\\xff\\xe2\\x82!");
    try {
        (void)str::decode(bytes);
        FAIL() << "expected UnicodeDecodeError";
    } catch (const UnicodeDecodeError& error) {
        EXPECT_STREQ(error.what(), "'utf-8' codec can't decode byte 0xff in position 2: invalid start byte");
    }
}

TEST(StrTest, CopiesAndMovesKeepTheirOwnIndex) {
    str original("\u65e5\u672c\u8a9e");
    EXPECT_EQ(original.length(), 3u);  // builds the index

    str copy = original;
    EXPECT_EQ(copy.length(), 3u);
    EXPECT_EQ(copy.char_at(2), 0x8A9Eu);

    str moved = std::move(copy);
    EXPECT_EQ(moved.char_at(0), 0x65E5u);

    str assigned("ascii");
    EXPECT_EQ(assigned.length(), 5u);
    assigned = original;
    EXPECT_EQ(assigned.length(), 3u);
    assigned = str("back to ascii");
    EXPECT_EQ(assigned.length(), 13u);
    EXPECT_EQ(original.char_at(1), 0x672Cu);
}

TEST(StrTest, PiecesOfWellFormedTextIndexLazily) {
    // Pieces of non-ASCII text are known to be well-formed but may themselves be ASCII.
    const str text("über ascii 日本　tail end");
    const auto words = text.split();
    ASSERT_EQ(words.size(), 5u);
    EXPECT_EQ(words[1].utf8(), "ascii");
    EXPECT_EQ(words[1].length(), 5u);
    EXPECT_EQ(words[1].upper().utf8(), "ASCII");
    EXPECT_EQ(words[2].length(), 2u);
    EXPECT_EQ(words[2].char_at(1), 0x672Cu);
    EXPECT_EQ(words[3].utf8(), "tail");
    EXPECT_EQ(text.slice(1, 4).utf8(), "ber");
    EXPECT_EQ(text.slice(1, 4).length(), 3u);

    // A copy keeps "well-formed" but not the table; both still index correctly.
    const str copy = words[2];
    EXPECT_EQ(copy.char_at(0), 0x65E5u);
    str assigned("x");
    assigned = copy;
    assigned = assigned;
    EXPECT_EQ(assigned.length(), 2u);
}

TEST(StrTest, StripOnTemporariesWorksInPlace) {
    EXPECT_EQ(str("　 hi  ").strip().utf8(), "hi");
    EXPECT_EQ(str("　 hi  ").lstrip().utf8(), "hi  ");
    EXPECT_EQ(str("　 hi  ").rstrip().utf8(), "　 hi");
    EXPECT_EQ(str("xxhixx").strip(str("x")).utf8(), "hi");
    EXPECT_EQ(str("éhié").strip(str("é")).utf8(), "hi");  // non-ASCII chars
    const str stripped = str("  日本  ").strip();
    EXPECT_EQ(stripped.length(), 2u);
    EXPECT_EQ(stripped.char_at(1), 0x672Cu);

    // Ill-formed text strips by code points, its bad bytes reading as U+FFFD.
    const str ill(std::string(" \xFF ", 3));
    EXPECT_EQ(ill.strip().utf8(), "�");
    EXPECT_EQ(str(std::string(" \xFF ", 3)).strip().utf8(), "�");
}

TEST(StrTest, PercentFormatting) {
    EXPECT_EQ((str("%d rows") % 5).utf8(), "5 rows");
    EXPECT_EQ((str("%s=%r, %.2f") % Tuple{"key", Int(7), 3.14159}).utf8(), "key=7, 3.14");
    Dict values;
    values.set(str("name"), AnyObject(str("pyish")));
    EXPECT_EQ((str("hello %(name)s") % values).utf8(), "hello pyish");
    EXPECT_EQ((str("%5.1f%%") % 2.25).utf8(), "  2.2%");
    EXPECT_EQ(str("%x").__mod__(Int(255)).utf8(), "ff");
    EXPECT_THROW((void)(str("%s %s") % 1), TypeError);
    EXPECT_THROW((void)(str("%(missing)s") % values), KeyError);
}

// The code-point index is built lazily inside const methods. Threads that read one str at
// once race to build it; exactly one table is kept and every reader sees it whole. Run the
// suite under -fsanitize=thread to check the race itself.
TEST(StrTest, ThreadsMayReadOneStrAtOnce) {
    const std::vector<str> texts = {
        str("caf\u00e9 na\u00efve \u00fcber"),         // Latin-1 table
        str("Hello, \u4e16\u754c! \u0391\u03b2\u03b3"),  // UCS-2 table
        str("emoji \U0001F600 and \U0001F680"),           // UCS-4 table
        str("plain ascii text"),
    };
    for (int round = 0; round < 200; ++round) {
        std::vector<str> fresh(texts.begin(), texts.end());  // copies start without a table
        std::atomic<bool> go{false};
        std::atomic<int> wrong{0};
        std::vector<std::thread> threads;
        for (int t = 0; t < 8; ++t) {
            threads.emplace_back([&, t] {
                while (!go.load()) {}
                for (std::size_t i = 0; i < fresh.size(); ++i) {
                    const str& s = fresh[(i + t) % fresh.size()];
                    const str& ref = texts[(i + t) % fresh.size()];
                    if (s.length() != ref.length()) ++wrong;
                    if (s.char_at(s.length() - 1) != ref.char_at(ref.length() - 1)) ++wrong;
                    if (s.find(ref) != 0) ++wrong;  // checks the text is well-formed
                    if (str(s) != ref) ++wrong;  // copying reads the word too
                }
            });
        }
        go = true;
        for (auto& thread : threads) thread.join();
        EXPECT_EQ(wrong.load(), 0) << "round " << round;
    }
}
