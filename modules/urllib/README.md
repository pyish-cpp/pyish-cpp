# urllib.parse

Python's `urllib.parse`: splitting and joining URLs, percent-encoding, and query strings, with
the results and errors of CPython 3.14.

```cpp
#include <pyish/urllib/parse.h>  // CMake: target_link_libraries(app PRIVATE pyish::urllib)
```

Everything is in `pyish::urllib::parse`. The code follows CPython's `Lib/urllib/parse.py`
step by step; `tests/check_parse.py` compares it with CPython on 55,000 cases.

## Splitting URLs

`urlsplit` gives a `SplitResult` (scheme, netloc, path, query, fragment); `urlparse` a
`ParseResult`, which also splits off the `;params` of the last path segment. Both have
Python's `hostname`, `port`, `username` and `password`, as `std::optional`s (`None` is
`std::nullopt`), and unpack like Python's named tuples.

<!-- example: examples/urllib_examples.cpp#splitting -->
```cpp
auto parts = up::urlsplit("https://alice:s3cret@Example.COM:8443/docs/index.html?q=pyish#intro");
print(parts.scheme, parts.netloc, parts.path, parts.query, parts.fragment);
print(*parts.hostname(), *parts.port(), *parts.username(), *parts.password());

auto [scheme, netloc, path, query, fragment] = up::urlsplit("http://example.com/a?b");
print(scheme, netloc, path, query);
print(up::urlunsplit({"https", "example.com", "/x", "y=1", ""}));
print(up::urlparse("http://example.com/path;params?q").params);
```

<!-- output: examples/urllib_examples.cpp#splitting -->
```text
https alice:s3cret@Example.COM:8443 /docs/index.html q=pyish intro
example.com 8443 alice s3cret
http example.com /a b
https://example.com/x?y=1
params
```

## Joining

`urljoin` resolves a reference against a base URL with RFC 3986's rules, as Python does
(including Python's handling of schemes that do not take relative references).

<!-- example: examples/urllib_examples.cpp#joining -->
```cpp
str base("https://example.com/docs/guide/intro.html");
print(up::urljoin(base, "setup.html"));
print(up::urljoin(base, "../api/"));
print(up::urljoin(base, "/about"));
print(up::urljoin(base, "//cdn.example.com/x.js"));
print(up::urljoin(base, "?page=2"));
print(up::urldefrag("https://example.com/a#section-2").fragment);
```

<!-- output: examples/urllib_examples.cpp#joining -->
```text
https://example.com/docs/guide/setup.html
https://example.com/docs/api/
https://example.com/about
https://cdn.example.com/x.js
https://example.com/docs/guide/intro.html?page=2
section-2
```

## Percent-encoding

`quote` keeps `A-Z a-z 0-9 _ . - ~` and the characters of `safe` (`"/"` by default) and writes
everything else as `%XX` of its UTF-8 bytes; `quote_plus` also writes spaces as `+`.
`unquote` decodes `%XX` escapes and replaces invalid UTF-8 with U+FFFD, as Python's default
`errors="replace"` does. All of them take `Bytes` too.

<!-- example: examples/urllib_examples.cpp#quoting -->
```cpp
print(up::quote("/path with spaces/café"));
print(up::quote("a/b c", ""));          // safe="" quotes '/' too
print(up::quote_plus("x=1 & y=2"));
print(up::unquote("caf%C3%A9%20au%20lait"));
print(up::unquote_plus("a+b%2Bc"));
print(up::unquote("bad %E9 byte"));      // not UTF-8: replaced, as in Python
```

<!-- output: examples/urllib_examples.cpp#quoting -->
```text
/path%20with%20spaces/caf%C3%A9
a%2Fb%20c
x%3D1+%26+y%3D2
café au lait
a b+c
bad � byte
```

## Query strings

`urlencode` takes a `Dict`, a `List` of pairs, or a `std::vector` of `str` pairs, and Python's
keyword arguments as designated initializers (`doseq`, `safe`, `encoding`, `errors`,
`quote_via`). Values that are not `str` or `Bytes` are written as `str(value)`. `parse_qs`
gives a `Dict` of lists and `parse_qsl` a `List` of pairs; `parse_qsl_pairs` gives the same
pairs as a `std::vector`, for C++ loops.

<!-- example: examples/urllib_examples.cpp#queries -->
```cpp
print(up::urlencode(Dict{{"q", "pyish & python"}, {"page", 2}, {"exact", true}}));
print(up::urlencode(Dict{{"tag", List{"a", "b"}}}, {.doseq = true}));
print(up::urlencode(List{Tuple{"path", "/a b"}}, {.safe = "/", .quote_via = &up::quote}));

Dict params = up::parse_qs("tag=a&tag=b&q=x+y&empty=");
print(params);
print(up::parse_qs("empty=&q=1", {.keep_blank_values = true}));
for (const auto& [name, value] : up::parse_qsl_pairs("a=1&b=%E2%9C%93")) print(name, value);
```

<!-- output: examples/urllib_examples.cpp#queries -->
```text
q=pyish+%26+python&page=2&exact=True
tag=a&tag=b
path=/a%20b
{"tag": ["a", "b"], "q": ["x y"]}
{"empty": [""], "q": ["1"]}
a 1
b ✓
```

## Errors

Invalid URLs raise `ValueError` with Python's messages.

<!-- example: examples/urllib_examples.cpp#errors -->
```cpp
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
```

<!-- output: examples/urllib_examples.cpp#errors -->
```text
ValueError: Invalid IPv6 URL
ValueError: Port could not be cast to integer value as 'http'
```

## Differences from Python

- The result types print with pyish's `repr`, which quotes with double quotes (see
  [docs/str.md](../../docs/str.md)).
- `encoding` and `errors` accept what pyish's codecs do: UTF-8, ASCII and Latin-1. Others raise
  `LookupError`.
- The `bytes` forms of `urlsplit`, `urljoin` and `parse_qs` (`SplitResultBytes`, ...) are not
  provided: give `str`.
