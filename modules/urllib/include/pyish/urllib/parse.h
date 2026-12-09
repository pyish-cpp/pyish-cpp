#pragma once

// Python's urllib.parse: splitting and joining URLs, percent-encoding, and query strings,
// with CPython 3.14's rules (the same results and the same ValueErrors).
//
//     auto parts = urllib::parse::urlsplit("https://user@example.com:8080/a/b?q=1#top");
//     parts.hostname();   // "example.com"
//     parts.port();       // 8080
//     urllib::parse::urljoin("https://example.com/a/b", "../c");  // "https://example.com/c"
//     urllib::parse::urlencode(Dict{{"q", "a b"}, {"n", 1}});     // "q=a+b&n=1"
//
// Text is str (UTF-8). Encodings other than "utf-8", "ascii" and "latin-1" raise LookupError,
// as str::encode and Bytes::decode do.

#include <pyish/builtins/builtins.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pyish::urllib::parse {

// ——— Results ———

namespace detail {
std::optional<str> netloc_username(const str& netloc);
std::optional<str> netloc_password(const str& netloc);
std::optional<str> netloc_hostname(const str& netloc);
std::optional<int> netloc_port(const str& netloc);
} // namespace detail

// The hostname, port, username and password attributes of the result types, read from netloc.
template<typename Result>
class NetlocResult {
public:
    std::optional<str> username() const { return detail::netloc_username(netloc_()); }
    std::optional<str> password() const { return detail::netloc_password(netloc_()); }
    // Lowercased, without brackets around an IPv6 address; None when there is no host.
    std::optional<str> hostname() const { return detail::netloc_hostname(netloc_()); }
    // None when absent; ValueError when not a number or out of 0-65535, as Python.
    std::optional<int> port() const { return detail::netloc_port(netloc_()); }

private:
    const str& netloc_() const noexcept { return static_cast<const Result*>(this)->netloc; }
};

// urlsplit's result: a named 5-tuple (scheme, netloc, path, query, fragment).
class SplitResult : public object<SplitResult>, public NetlocResult<SplitResult> {
public:
    SplitResult() = default;
    SplitResult(str scheme, str netloc, str path, str query, str fragment)
        : scheme(std::move(scheme)), netloc(std::move(netloc)), path(std::move(path)),
          query(std::move(query)), fragment(std::move(fragment)) {}

    str scheme, netloc, path, query, fragment;

    str geturl() const;
    str __repr__() const;  // SplitResult(scheme='http', netloc='a', path='/', query='', fragment='')
    str __str__() const { return __repr__(); }
    bool __eq__(const SplitResult& other) const;
    std::size_t __hash__() const;
    bool operator==(const SplitResult& other) const { return __eq__(other); }

    // Tuple access, for structured bindings: auto [scheme, netloc, path, query, fragment] = ...
    template<std::size_t I> const str& get() const;
};

// urlparse's result: a named 6-tuple (scheme, netloc, path, params, query, fragment).
class ParseResult : public object<ParseResult>, public NetlocResult<ParseResult> {
public:
    ParseResult() = default;
    ParseResult(str scheme, str netloc, str path, str params, str query, str fragment)
        : scheme(std::move(scheme)), netloc(std::move(netloc)), path(std::move(path)),
          params(std::move(params)), query(std::move(query)), fragment(std::move(fragment)) {}

    str scheme, netloc, path, params, query, fragment;

    str geturl() const;
    str __repr__() const;
    str __str__() const { return __repr__(); }
    bool __eq__(const ParseResult& other) const;
    std::size_t __hash__() const;
    bool operator==(const ParseResult& other) const { return __eq__(other); }

    template<std::size_t I> const str& get() const;
};

// urldefrag's result: (url, fragment).
class DefragResult : public object<DefragResult> {
public:
    DefragResult() = default;
    DefragResult(str url, str fragment) : url(std::move(url)), fragment(std::move(fragment)) {}

    str url, fragment;

    str geturl() const;
    str __repr__() const;
    str __str__() const { return __repr__(); }
    bool __eq__(const DefragResult& other) const { return url == other.url && fragment == other.fragment; }
    std::size_t __hash__() const;
    bool operator==(const DefragResult& other) const { return __eq__(other); }

    template<std::size_t I> const str& get() const { return I == 0 ? url : fragment; }
};

// ——— URLs ———

SplitResult urlsplit(const str& url, const str& scheme = str(), bool allow_fragments = true);
ParseResult urlparse(const str& url, const str& scheme = str(), bool allow_fragments = true);
str urlunsplit(const SplitResult& parts);
str urlunparse(const ParseResult& parts);
str urljoin(const str& base, const str& url, bool allow_fragments = true);
DefragResult urldefrag(const str& url);

// ——— Percent-encoding ———

// Characters outside A-Z a-z 0-9 _ . - ~ and safe are written %XX, from their UTF-8 bytes.
str quote(const str& string, const str& safe = str("/"), std::string_view encoding = "utf-8",
          std::string_view errors = "strict");
str quote(const Bytes& string, const str& safe = str("/"));
// As quote, with spaces written as '+'. safe defaults to "".
str quote_plus(const str& string, const str& safe = str(), std::string_view encoding = "utf-8",
               std::string_view errors = "strict");
str quote_plus(const Bytes& string, const str& safe = str());
str quote_from_bytes(const Bytes& bytes, const str& safe = str("/"));

// %XX escapes become their bytes, decoded with encoding (invalid sequences become U+FFFD).
str unquote(const str& string, std::string_view encoding = "utf-8", std::string_view errors = "replace");
str unquote(const Bytes& string, std::string_view encoding = "utf-8", std::string_view errors = "replace");
// As unquote, with '+' read as a space.
str unquote_plus(const str& string, std::string_view encoding = "utf-8", std::string_view errors = "replace");
Bytes unquote_to_bytes(const str& string);
Bytes unquote_to_bytes(const Bytes& string);

// ——— Query strings ———

// urlencode's keyword arguments:  urlencode(query, {.doseq = true, .safe = "/"}).
// quote_via is quote_plus (the default) or quote.
struct UrlencodeOptions {
    bool doseq = false;
    str safe;
    std::string_view encoding = "utf-8";
    std::string_view errors = "strict";
    str (*quote_via)(const str&, const str&, std::string_view, std::string_view) = &quote_plus;
};

// A mapping (Dict) or a sequence of pairs (List of 2-tuples, or C++ pairs). Keys and values
// that are not str or Bytes are written as str(value); with doseq, a List or Tuple value
// gives one key=value pair per element.
str urlencode(const Dict& query, const UrlencodeOptions& options = {});
str urlencode(const List& query, const UrlencodeOptions& options = {});
str urlencode(const std::vector<std::pair<str, str>>& query, const UrlencodeOptions& options = {});

// parse_qs and parse_qsl's keyword arguments: parse_qs(text, {.keep_blank_values = true}).
struct ParseQsOptions {
    bool keep_blank_values = false;
    bool strict_parsing = false;
    std::string_view encoding = "utf-8";
    std::string_view errors = "replace";
    std::optional<std::size_t> max_num_fields;
    str separator = str("&");
};

// {name: [value, ...]} in order of first appearance.
Dict parse_qs(const str& qs, const ParseQsOptions& options = {});
// [(name, value), ...]
List parse_qsl(const str& qs, const ParseQsOptions& options = {});
// The same pairs, as C++ values.
std::vector<std::pair<str, str>> parse_qsl_pairs(const str& qs, const ParseQsOptions& options = {});

// ——— Shared with other modules (httpx) ———
namespace detail {

// Python's repr() of a str given as UTF-8 (pyish's str::__repr__ always uses double quotes).
std::string python_repr(std::string_view utf8);

// Python's ipaddress.IPv4Address / IPv6Address accept exactly these strings.
bool is_ipv4_address(std::string_view text) noexcept;
bool is_ipv6_address(std::string_view text) noexcept;  // a %scope suffix is allowed

// Appends the percent-encoding of bytes to out: bytes in A-Z a-z 0-9 _ . - ~ and in safe
// (a 128-entry table of ASCII bytes) are kept, the rest written %XX in upper case.
void percent_encode(std::string_view bytes, const bool (&safe)[128], std::string& out);

// The %XX escapes of text decoded to bytes; malformed escapes are kept as written.
std::string percent_decode(std::string_view text);

} // namespace detail

template<std::size_t I>
const str& SplitResult::get() const {
    static_assert(I < 5);
    if constexpr (I == 0) return scheme;
    else if constexpr (I == 1) return netloc;
    else if constexpr (I == 2) return path;
    else if constexpr (I == 3) return query;
    else return fragment;
}

template<std::size_t I>
const str& ParseResult::get() const {
    static_assert(I < 6);
    if constexpr (I == 0) return scheme;
    else if constexpr (I == 1) return netloc;
    else if constexpr (I == 2) return path;
    else if constexpr (I == 3) return params;
    else if constexpr (I == 4) return query;
    else return fragment;
}

} // namespace pyish::urllib::parse

template<> struct std::tuple_size<pyish::urllib::parse::SplitResult> : std::integral_constant<std::size_t, 5> {};
template<std::size_t I> struct std::tuple_element<I, pyish::urllib::parse::SplitResult> { using type = const pyish::str; };
template<> struct std::tuple_size<pyish::urllib::parse::ParseResult> : std::integral_constant<std::size_t, 6> {};
template<std::size_t I> struct std::tuple_element<I, pyish::urllib::parse::ParseResult> { using type = const pyish::str; };
template<> struct std::tuple_size<pyish::urllib::parse::DefragResult> : std::integral_constant<std::size_t, 2> {};
template<std::size_t I> struct std::tuple_element<I, pyish::urllib::parse::DefragResult> { using type = const pyish::str; };
