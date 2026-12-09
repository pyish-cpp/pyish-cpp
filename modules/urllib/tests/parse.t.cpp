// pyish's urllib.parse; tests/check_parse.py compares it with CPython in detail.
#include <pyish/urllib/parse.h>

#include <gtest/gtest.h>

namespace pyish {
namespace {

namespace up = urllib::parse;

TEST(UrllibParseTest, Split) {
    const auto parts = up::urlsplit("https://user:pw@Example.COM:8080/a/b?q=1#top");
    EXPECT_EQ(parts.scheme, str("https"));
    EXPECT_EQ(parts.netloc, str("user:pw@Example.COM:8080"));
    EXPECT_EQ(parts.path, str("/a/b"));
    EXPECT_EQ(parts.query, str("q=1"));
    EXPECT_EQ(parts.fragment, str("top"));
    EXPECT_EQ(parts.hostname(), str("example.com"));
    EXPECT_EQ(parts.port(), 8080);
    EXPECT_EQ(parts.username(), str("user"));
    EXPECT_EQ(parts.password(), str("pw"));
    const auto& [scheme, netloc, path, query, fragment] = parts;
    EXPECT_EQ(path, str("/a/b"));
    EXPECT_THROW(up::urlsplit("http://[::1/"), ValueError);
    EXPECT_THROW(up::urlsplit("http://h:x/").port(), ValueError);
    EXPECT_EQ(up::urlsplit("http://h/").port(), std::nullopt);
}

TEST(UrllibParseTest, Join) {
    EXPECT_EQ(up::urljoin("http://a/b/c/d;p?q", "../g"), str("http://a/b/g"));
    EXPECT_EQ(up::urljoin("http://a/b/c/d;p?q", "//g"), str("http://g"));
    EXPECT_EQ(up::urljoin("http://a/b/c/d;p?q", "?y"), str("http://a/b/c/d;p?y"));
    EXPECT_EQ(up::urlsplit("http://a/b").__repr__(),
              str(R"(SplitResult(scheme="http", netloc="a", path="/b", query="", fragment=""))"));
}

TEST(UrllibParseTest, Quoting) {
    EXPECT_EQ(up::quote("a b/é"), str("a%20b/%C3%A9"));
    EXPECT_EQ(up::quote_plus("a b/é"), str("a+b%2F%C3%A9"));
    EXPECT_EQ(up::unquote("a%20b%2F%C3%A9%zz"), str("a b/é%zz"));
    EXPECT_EQ(up::unquote_plus("a+b"), str("a b"));
    EXPECT_EQ(up::unquote("%C3"), str("\xEF\xBF\xBD"));
}

TEST(UrllibParseTest, Queries) {
    EXPECT_EQ(up::urlencode(Dict{{"q", "a b"}, {"n", 1}}), str("q=a+b&n=1"));
    const Dict qs = up::parse_qs("a=1&a=2&b=");
    ASSERT_EQ(qs.size(), 1u);
    EXPECT_EQ(qs.at("a").as<List>().size(), 2u);
    EXPECT_EQ(qs.at("a").as<List>().at(1).as<str>(), str("2"));
    const auto pairs = up::parse_qsl_pairs("a=1&b=", {.keep_blank_values = true});
    ASSERT_EQ(pairs.size(), 2u);
    EXPECT_EQ(pairs[1].first, str("b"));
    EXPECT_EQ(pairs[1].second, str(""));
    EXPECT_EQ(up::parse_qsl("a=1").size(), 1u);
    EXPECT_THROW(up::parse_qsl("a=1&b=2", {.max_num_fields = 1}), ValueError);
}

} // namespace
} // namespace pyish
