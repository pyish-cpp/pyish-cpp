// The examples in modules/urllib/README.md, kept true by scripts/check_examples.py.
#include <pyish.h>
#include <pyish/urllib/parse.h>

using namespace pyish;
namespace up = pyish::urllib::parse;

namespace {

void splitting() {
    // [example: splitting]
    auto parts = up::urlsplit("https://alice:s3cret@Example.COM:8443/docs/index.html?q=pyish#intro");
    print(parts.scheme, parts.netloc, parts.path, parts.query, parts.fragment);
    print(*parts.hostname(), *parts.port(), *parts.username(), *parts.password());

    auto [scheme, netloc, path, query, fragment] = up::urlsplit("http://example.com/a?b");
    print(scheme, netloc, path, query);
    print(up::urlunsplit({"https", "example.com", "/x", "y=1", ""}));
    print(up::urlparse("http://example.com/path;params?q").params);
    // [end]
}

void joining() {
    // [example: joining]
    str base("https://example.com/docs/guide/intro.html");
    print(up::urljoin(base, "setup.html"));
    print(up::urljoin(base, "../api/"));
    print(up::urljoin(base, "/about"));
    print(up::urljoin(base, "//cdn.example.com/x.js"));
    print(up::urljoin(base, "?page=2"));
    print(up::urldefrag("https://example.com/a#section-2").fragment);
    // [end]
}

void quoting() {
    // [example: quoting]
    print(up::quote("/path with spaces/café"));
    print(up::quote("a/b c", ""));          // safe="" quotes '/' too
    print(up::quote_plus("x=1 & y=2"));
    print(up::unquote("caf%C3%A9%20au%20lait"));
    print(up::unquote_plus("a+b%2Bc"));
    print(up::unquote("bad %E9 byte"));      // not UTF-8: replaced, as in Python
    // [end]
}

void queries() {
    // [example: queries]
    print(up::urlencode(Dict{{"q", "pyish & python"}, {"page", 2}, {"exact", true}}));
    print(up::urlencode(Dict{{"tag", List{"a", "b"}}}, {.doseq = true}));
    print(up::urlencode(List{Tuple{"path", "/a b"}}, {.safe = "/", .quote_via = &up::quote}));

    Dict params = up::parse_qs("tag=a&tag=b&q=x+y&empty=");
    print(params);
    print(up::parse_qs("empty=&q=1", {.keep_blank_values = true}));
    for (const auto& [name, value] : up::parse_qsl_pairs("a=1&b=%E2%9C%93")) print(name, value);
    // [end]
}

void errors() {
    // [example: errors]
    try {
        up::urlsplit("http://[::1/");
    } catch (const ValueError& e) {
        print("ValueError:", e.what());
    }
    try {
        up::urlsplit("http://example.com:http/").port();
    } catch (const ValueError& e) {
        print("ValueError:", e.what());
    }
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

} // namespace

int main() {
    section("splitting", splitting);
    section("joining", joining);
    section("quoting", quoting);
    section("queries", queries);
    section("errors", errors);
    return 0;
}
