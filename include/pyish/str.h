#pragma once

#define PYISH_STR_H

#include "pyish/exceptions.h"
#include "pyish/detail/str_index.h"
#include "pyish/detail/unicode.h"
#include <string>
#include <vector>
#include <initializer_list>
#include <optional>
#include <unordered_map>
#include <stdexcept>
#include <cstddef>
#include <iterator>
#include <type_traits>
#include <utility>

namespace pyish {

using code_point = uint32_t;
class AnyIterator;
class AnyObject;
class List;
class Tuple;
namespace detail { struct str_access; }

class str : public object<str> {
public:
    static constexpr std::size_t npos = static_cast<std::size_t>(-1);

    // Constructors
    str() = default;

    // For literal strings: use std::string_view (no copies, no null checks)
    str(std::string_view utf8_str);
    str(const char* utf8_str, std::size_t length);

    // For explicit char* (if you really need it) — explicit to avoid accidents
    str(const char* utf8_str);

    // For std::string (copy)
    str(const std::string& utf8_str);

    // For std::string (move)
    str(std::string&& utf8_str) noexcept;

    // For code points
    explicit str(const std::vector<code_point>& code_points);


    // Core interface
    std::string utf8() const;
    const std::string& utf8_ref() const noexcept { return utf8_data_; }
    std::size_t length() const;
    code_point char_at(std::size_t index) const;
    explicit operator std::string() const;

    // Basic operations
    str operator+(const str& other) const;
    // Python's printf-style formatting: "%d rows" % n, "%s=%r" % Tuple{k, v},
    // "%(name)s" % dict. Compiled into libpyish (src/str_format.cpp).
    str operator%(const AnyObject& args) const;
    str operator%(const Tuple& args) const;
    str __mod__(const AnyObject& args) const;
    bool operator==(const str& other) const;
    bool operator!=(const str& other) const;
    bool operator<(const str& other) const;

    // Substring & slicing
    str substring(std::size_t start, std::size_t end) const;
    str slice(int start, int stop, int step = 1) const;
    str reverse() const;

    // Case transformations
    str upper() const;
    str lower() const;
    str casefold() const;
    str capitalize() const;
    str title() const;
    str swapcase() const;

    // Search
    std::size_t find(const str& sub, std::size_t start = 0, std::size_t end = npos) const;
    std::size_t rfind(const str& sub, std::size_t start = 0, std::size_t end = npos) const;
    std::size_t index(const str& sub, std::size_t start = 0, std::size_t end = npos) const;
    std::size_t rindex(const str& sub, std::size_t start = 0, std::size_t end = npos) const;
    std::size_t count(const str& sub, std::size_t start = 0, std::size_t end = npos) const;
    str replace(const str& old_sub, const str& new_sub, std::size_t max_repl = npos) const;
    std::vector<str> partition(const str& sep) const;
    std::vector<str> rpartition(const str& sep) const;
    str format(const std::vector<str>& args = {},
        const std::unordered_map<std::string, str>& kwargs = {}) const;

    template<typename... Args,
        typename = std::enable_if_t<(sizeof...(Args) > 0)>>
    str format(Args&&... args) const;

    str format_map(const std::unordered_map<std::string, str>& mapping) const;

    template<typename T>
    str format_map(const std::unordered_map<std::string, T>& mapping) const;

    // Split/Join
    std::vector<str> split(const str& sep = str(), std::size_t maxsplit = npos) const;
    std::vector<str> rsplit(const str& sep = str(), std::size_t maxsplit = npos) const;
    std::vector<str> splitlines(bool keepends = false) const;
    // Python's sep.join(parts): this str between the parts. Items of a List or Tuple must be
    // str (else TypeError, as Python's).
    str join(const std::vector<str>& parts) const;
    str join(std::initializer_list<str> parts) const { return join(std::vector<str>(parts)); }
    str join(const List& parts) const;
    str join(const Tuple& parts) const;

    // Whitespace
    // On an rvalue these strip in place instead of copying.
    str strip(const str& chars = str()) const&;
    str lstrip(const str& chars = str()) const&;
    str rstrip(const str& chars = str()) const&;
    str strip(const str& chars = str()) &&;
    str lstrip(const str& chars = str()) &&;
    str rstrip(const str& chars = str()) &&;

    // Alignment
    str center(std::size_t width, code_point fillchar = ' ') const;
    str ljust(std::size_t width, code_point fillchar = ' ') const;
    str rjust(std::size_t width, code_point fillchar = ' ') const;
    str zfill(std::size_t width) const;

    // String properties
    bool isalpha() const;
    bool isalnum() const;
    bool isdigit() const;
    bool isdecimal() const;
    bool isnumeric() const;
    bool islower() const;
    bool isupper() const;
    bool istitle() const;
    bool isspace() const;

    // The predicates for one code point, without a str: str::isalpha(U'é') is what
    // str("é").isalpha() is, for any code point (surrogates too; a value past U+10FFFF is no
    // character, so every answer is false). Nothing is allocated.
    static bool isalpha(char32_t cp) noexcept { return detail::unicode::has(cp, detail::unicode::alpha); }
    static bool isdecimal(char32_t cp) noexcept { return detail::unicode::has(cp, detail::unicode::decimal); }
    static bool isdigit(char32_t cp) noexcept { return detail::unicode::has(cp, detail::unicode::digit); }
    static bool isnumeric(char32_t cp) noexcept { return detail::unicode::has(cp, detail::unicode::numeric); }
    static bool isalnum(char32_t cp) noexcept {
        return detail::unicode::has(cp, detail::unicode::alpha | detail::unicode::decimal | detail::unicode::digit |
                                            detail::unicode::numeric);
    }
    static bool isspace(char32_t cp) noexcept { return detail::unicode::has(cp, detail::unicode::space); }
    static bool isprintable(char32_t cp) noexcept { return detail::unicode::has(cp, detail::unicode::printable); }
    // As Python: a character with the Uppercase property that is neither lowercase nor
    // titlecase, so false for titlecase letters (U+01C5) and for uncased ones.
    static bool isupper(char32_t cp) noexcept {
        namespace u = detail::unicode;
        return (u::lookup(cp).flags & (u::upper | u::lower | u::title)) == u::upper;
    }
    static bool islower(char32_t cp) noexcept {
        namespace u = detail::unicode;
        return (u::lookup(cp).flags & (u::upper | u::lower | u::title)) == u::lower;
    }
    // An uppercase or titlecase character: a one-character string is titlecased if it is either.
    static bool istitle(char32_t cp) noexcept {
        return detail::unicode::has(cp, detail::unicode::upper | detail::unicode::title);
    }
    bool isprintable() const;
    bool isidentifier() const;

    // Start/End
    bool startswith(const str& prefix, std::size_t start = 0, std::size_t end = npos) const;
    bool endswith(const str& suffix, std::size_t start = 0, std::size_t end = npos) const;
    str removeprefix(const str& prefix) const;
    str removesuffix(const str& suffix) const;

    // Translation
    str translate(const std::unordered_map<code_point, std::optional<code_point>>& table) const;
    static std::unordered_map<code_point, std::optional<code_point>> maketrans(
        const std::vector<std::pair<code_point, std::optional<code_point>>>& table);

    // Encoding (UTF-8 only for now)
    std::string encode(const std::string& encoding = "utf-8", const std::string& errors = "strict") const;
    // errors: "strict" (raise UnicodeDecodeError), "replace", "ignore" or "backslashreplace".
    static str decode(std::string_view bytes, std::string_view encoding = "utf-8", std::string_view errors = "strict");
    str expandtabs(std::size_t tabsize = 8) const;

    // ——— CRTP special methods (Python-style __*__ names) ———
    str __repr__() const;
    str __str__() const;
    bool __bool__() const;
    std::size_t __hash__() const;
    bool __eq__(const str& other) const;
    bool __ne__(const str& other) const;
    bool __lt__(const str& other) const;
    bool __le__(const str& other) const;
    bool __gt__(const str& other) const;
    bool __ge__(const str& other) const;
    AnyIterator __iter__() const;

    // for (const str& ch : s): each character as a one-character str, as in Python. Each
    // ill-formed byte sequence is one U+FFFD, as everywhere else in str.
    class const_iterator {
    public:
        using value_type = str;
        using reference = str;
        using difference_type = std::ptrdiff_t;
        using pointer = void;
        using iterator_category = std::input_iterator_tag;
        using iterator_concept = std::forward_iterator_tag;

        const_iterator() = default;
        const_iterator(const char* p, const char* end) noexcept : p_(p), end_(end) {}

        str operator*() const;
        const_iterator& operator++() noexcept;
        const_iterator operator++(int) noexcept {
            const_iterator old = *this;
            ++*this;
            return old;
        }
        friend bool operator==(const const_iterator& a, const const_iterator& b) noexcept {
            return a.p_ == b.p_;
        }

    private:
        const char* p_ = nullptr;
        const char* end_ = nullptr;
    };
    using iterator = const_iterator;
    const_iterator begin() const noexcept {
        return {utf8_data_.data(), utf8_data_.data() + utf8_data_.size()};
    }
    const_iterator end() const noexcept {
        const char* e = utf8_data_.data() + utf8_data_.size();
        return {e, e};
    }

private:
    friend struct detail::str_access;

    // UTF-8 is the canonical form; index_ is the code-point index, built on first use (see
    // detail/str_index.h). ASCII strings need no index: their bytes are their code points.
    std::string utf8_data_;
    detail::str_index index_;

    detail::code_point_view code_points() const { return index_.view(utf8_data_); }
    bool is_ascii() const { return index_.is_ascii(utf8_data_); }
    bool is_well_formed() const { return index_.is_well_formed(utf8_data_); }
    // A str from a byte range of this one (well-formed, so the range is too); ASCII if this is.
    str byte_range(std::size_t start, std::size_t end) const;
    // This str with a whole-string case mapping from detail/unicode.h applied.
    str map_case(std::string (*mapping)(std::string_view)) const;
    bool strip_bytes(const str& chars, bool strip_left, bool strip_right,
        std::size_t& left, std::size_t& right) const;
    str strip_copy(const str& chars, bool strip_left, bool strip_right) const;
    str strip_moved(const str& chars, bool strip_left, bool strip_right);
    // A str from bytes the caller knows are ASCII.
    static str from_ascii(std::string bytes);
};

namespace detail {
// format % mapping where lookup(context, key, value) fills value and returns true, or returns
// false for a missing key (KeyError): Python's "%(name)s" % record.__dict__ without building
// a dict. In libpyish (src/str_format.cpp).
using format_lookup = bool (*)(const void* context, std::string_view key, AnyObject& value);
str percent_format(std::string_view format, format_lookup lookup, const void* context);
// The Python name of a value's type ("int", "str", "NoneType", ...), for error messages.
std::string python_type_name(const AnyObject& value);
} // namespace detail

} // namespace pyish

#include "pyish/str.tpp"
