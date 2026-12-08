#pragma once

// Python's re module, matching with PCRE2.
//
// Patterns are parsed with the rules of CPython's re/_parser.py (the same syntax and the same
// errors) and translated into a PCRE2 pattern that spells out Python's meaning: \d, \s, \w
// and \b with Python's Unicode tables, IGNORECASE with Python's case equivalences, \Z as the
// end of the string, and so on. PCRE2 (with its JIT compiler) only does the matching. The
// rest of the module (sub templates, split, findall, the rules for empty matches, positions
// in code points) follows CPython's _sre. Everything heavy is in the pyish-re library.
//
// A Match refers to the string it searched, as a std::string_view does: keep a named string
// alive while you use its Match. A Match of a temporary string owns it.

#include <pyish/builtins/builtins.h>

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace pyish::re {

// ——— Flags ———

class RegexFlag : public object<RegexFlag> {
public:
    constexpr RegexFlag() noexcept = default;
    constexpr RegexFlag(int value) noexcept : value_(value) {}  // NOLINT: flags=0 reads as in Python

    constexpr int value() const noexcept { return value_; }

    friend constexpr RegexFlag operator|(RegexFlag a, RegexFlag b) noexcept { return a.value_ | b.value_; }
    friend constexpr RegexFlag operator&(RegexFlag a, RegexFlag b) noexcept { return a.value_ & b.value_; }
    friend constexpr RegexFlag operator^(RegexFlag a, RegexFlag b) noexcept { return a.value_ ^ b.value_; }
    constexpr RegexFlag operator~() const noexcept { return ~value_ & 0x1FF; }
    RegexFlag& operator|=(RegexFlag other) noexcept { value_ |= other.value_; return *this; }
    RegexFlag& operator&=(RegexFlag other) noexcept { value_ &= other.value_; return *this; }
    constexpr explicit operator bool() const noexcept { return value_ != 0; }
    friend constexpr bool operator==(RegexFlag a, RegexFlag b) noexcept { return a.value_ == b.value_; }
    friend constexpr bool operator!=(RegexFlag a, RegexFlag b) noexcept { return a.value_ != b.value_; }

    str __repr__() const;  // re.IGNORECASE|re.MULTILINE
    str __str__() const;
    bool __bool__() const noexcept { return value_ != 0; }
    std::size_t __hash__() const noexcept { return static_cast<std::size_t>(value_); }
    bool __eq__(const RegexFlag& other) const noexcept { return value_ == other.value_; }

private:
    int value_ = 0;
};

inline constexpr RegexFlag NOFLAG{0};
inline constexpr RegexFlag IGNORECASE{2};
inline constexpr RegexFlag I = IGNORECASE;
inline constexpr RegexFlag LOCALE{4};
inline constexpr RegexFlag L = LOCALE;
inline constexpr RegexFlag MULTILINE{8};
inline constexpr RegexFlag M = MULTILINE;
inline constexpr RegexFlag DOTALL{16};
inline constexpr RegexFlag S = DOTALL;
inline constexpr RegexFlag UNICODE{32};
inline constexpr RegexFlag U = UNICODE;
inline constexpr RegexFlag VERBOSE{64};
inline constexpr RegexFlag X = VERBOSE;
inline constexpr RegexFlag DEBUG{128};
inline constexpr RegexFlag ASCII{256};
inline constexpr RegexFlag A = ASCII;

// ——— Errors ———

// re.PatternError (re.error): an invalid pattern or template. what() is Python's str(error):
// "missing ), unterminated subpattern at position 2".
class PatternError : public Exception {
public:
    PatternError(std::string msg, AnyObject pattern = None, std::ptrdiff_t pos = -1);

    const str& msg() const noexcept { return msg_; }
    const AnyObject& pattern() const noexcept { return pattern_; }
    AnyObject pos() const;     // None when not known
    AnyObject lineno() const;  // None when pos is not known
    AnyObject colno() const;

private:
    str msg_;
    AnyObject pattern_;
    std::ptrdiff_t pos_;
    std::ptrdiff_t lineno_ = -1;
    std::ptrdiff_t colno_ = -1;
};
using error = PatternError;

// ——— Pattern and Match ———

class Pattern;
class Match;

namespace detail {

struct compiled;  // the parsed pattern and its PCRE2 code (src/re.cpp)

// The text a Match refers to: the bytes of a str or Bytes, and that object (borrowed, or
// owned when the caller passed a temporary).
struct subject {
    const char* data = nullptr;
    std::size_t size = 0;
    bool is_bytes = false;
    bool ascii = false;        // a str known to be ASCII: byte offsets are code point offsets
    bool well_formed = true;   // a str whose bytes are valid UTF-8 (pyish strs nearly always are)
    const str* text = nullptr;
    const Bytes* bytes = nullptr;
    std::shared_ptr<const void> owner;

    static subject borrow(const str& s);
    static subject borrow(const Bytes& b);
    static subject own(str&& s);
    static subject own(Bytes&& b);
};

// Group offsets in bytes, start and end per group, -1 for a group that did not take part.
// Up to four groups (with group 0) are stored in place.
class offsets {
public:
    offsets() noexcept = default;
    explicit offsets(std::size_t count);
    offsets(const offsets& other);
    offsets(offsets&& other) noexcept;
    offsets& operator=(const offsets& other);
    offsets& operator=(offsets&& other) noexcept;
    ~offsets() { if (data_ != inline_) delete[] data_; }

    std::ptrdiff_t* data() noexcept { return data_; }
    const std::ptrdiff_t* data() const noexcept { return data_; }
    std::size_t size() const noexcept { return size_; }

private:
    static constexpr std::size_t inline_size = 8;
    std::ptrdiff_t inline_[inline_size];
    std::ptrdiff_t* data_ = inline_;
    std::size_t size_ = 0;
};

// A replacement function for sub(): called with each Match, returns the text (str, Bytes or
// None for nothing).
struct repl_function {
    const void* object;
    AnyObject (*call)(const void* object, const Match& match);
};

template<typename F>
repl_function make_repl(const F& fn) {
    return {static_cast<const void*>(&fn), [](const void* object, const Match& match) -> AnyObject {
        return AnyObject((*static_cast<const F*>(object))(match));
    }};
}

enum class run_mode : std::uint8_t { search, match, fullmatch };

} // namespace detail

// re.Match: what search(), match(), fullmatch() and finditer() return. A failed search
// returns an empty Match, which is falsy and prints as None, so `if (auto m = re::search(...))`
// reads as Python's `if m := re.search(...)`.
class Match : public object<Match> {
public:
    Match() noexcept = default;

    explicit operator bool() const noexcept { return re_ != nullptr; }
    bool __bool__() const noexcept { return re_ != nullptr; }

    // m.group(), m.group(1), m.group("name"): str (or Bytes), or None for a group that did not
    // take part. Several groups give a Tuple, as in Python.
    AnyObject group() const { return group(0); }
    AnyObject group(std::ptrdiff_t index) const;
    AnyObject group(const str& name) const;
    template<std::size_t N>
    AnyObject group(const char (&name)[N]) const { return group(str(name)); }
    AnyObject group(const Int& index) const;
    AnyObject group(const AnyObject& key) const;
    template<typename A, typename B, typename... Rest>
    Tuple group(const A& a, const B& b, const Rest&... rest) const {
        return Tuple(std::vector<AnyObject>{group(a), group(b), group(rest)...});
    }
    AnyObject operator[](std::ptrdiff_t index) const { return group(index); }
    AnyObject operator[](const str& name) const { return group(name); }
    template<std::size_t N>
    AnyObject operator[](const char (&name)[N]) const { return group(str(name)); }
    AnyObject __getitem__(const AnyObject& key) const { return group(key); }

    Tuple groups(const AnyObject& default_value = None) const;
    Dict groupdict(const AnyObject& default_value = None) const;

    // Positions are in code points for str, as in Python; -1 for a group that did not take part.
    std::ptrdiff_t start(std::ptrdiff_t index = 0) const;
    std::ptrdiff_t start(const str& name) const;
    std::ptrdiff_t end(std::ptrdiff_t index = 0) const;
    std::ptrdiff_t end(const str& name) const;
    Tuple span(std::ptrdiff_t index = 0) const;
    Tuple span(const str& name) const;

    std::ptrdiff_t pos() const;
    std::ptrdiff_t endpos() const;
    AnyObject lastindex() const;  // Int or None
    AnyObject lastgroup() const;  // str or None
    Pattern re() const;
    AnyObject string() const;

    // The template with \1, \g<name> and escapes filled in, as sub() would.
    AnyObject expand(const str& templ) const;
    AnyObject expand(const Bytes& templ) const;

    str __repr__() const;
    str __str__() const { return __repr__(); }

    // The byte range of a group in string(): for code that works with UTF-8 directly.
    std::ptrdiff_t byte_start(std::ptrdiff_t index = 0) const;
    std::ptrdiff_t byte_end(std::ptrdiff_t index = 0) const;

private:
    friend class Pattern;
    friend struct detail::compiled;
    friend class MatchIterator;

    void require_() const;
    std::ptrdiff_t index_of_(const AnyObject& key) const;
    std::ptrdiff_t index_of_(const str& name) const;
    std::ptrdiff_t code_points_to_(std::ptrdiff_t byte) const;
    AnyObject slice_(std::ptrdiff_t start, std::ptrdiff_t end) const;

    std::shared_ptr<const detail::compiled> re_;
    detail::subject subject_;
    detail::offsets offsets_;
    std::ptrdiff_t pos_ = 0;     // code points
    std::ptrdiff_t endpos_ = 0;
    std::ptrdiff_t pos_byte_ = 0;
    std::ptrdiff_t endpos_byte_ = 0;
    // A known (byte, code point) pair at or before the match, so positions cost only the
    // text between it and the match.
    std::ptrdiff_t mark_byte_ = 0;
    std::ptrdiff_t mark_cp_ = 0;
};

// The iterator finditer() returns: works in a range-for loop, and has Python's __next__().
class MatchIterator {
public:
    using value_type = Match;
    using difference_type = std::ptrdiff_t;
    using iterator_category = std::input_iterator_tag;
    using reference = const Match&;
    using pointer = const Match*;

    MatchIterator() noexcept = default;

    const Match& operator*() const noexcept { return current_; }
    const Match* operator->() const noexcept { return &current_; }
    MatchIterator& operator++() { advance_(); return *this; }
    friend bool operator==(const MatchIterator& a, const MatchIterator& b) noexcept {
        return a.done_ == b.done_;
    }
    friend bool operator!=(const MatchIterator& a, const MatchIterator& b) noexcept { return !(a == b); }

    MatchIterator begin() const { return *this; }
    MatchIterator end() const noexcept { return {}; }

    Match __next__();  // raises StopIteration at the end
    MatchIterator& __iter__() noexcept { return *this; }

private:
    friend class Pattern;
    void advance_();

    std::shared_ptr<const detail::compiled> re_;
    detail::subject subject_;
    std::ptrdiff_t next_byte_ = 0;    // where the next search starts
    std::ptrdiff_t endpos_byte_ = 0;
    std::ptrdiff_t pos_ = 0;
    std::ptrdiff_t endpos_ = 0;
    std::ptrdiff_t pos_byte_ = 0;
    bool must_advance_ = false;       // the last match was empty: the next must not be, there
    bool started_ = false;
    bool done_ = true;
    Match current_;
};

inline constexpr std::ptrdiff_t maxsize = PTRDIFF_MAX;

// re.Pattern: a compiled pattern. Copying shares the compiled code; patterns may be used from
// any number of threads at once.
class Pattern : public object<Pattern> {
public:
    Pattern() = default;

    Match search(const str& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    Match search(str&& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    Match search(const char* string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const { return search(str(string), pos, endpos); }
    Match search(const Bytes& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    Match search(Bytes&& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    Match match(const str& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    Match match(str&& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    Match match(const char* string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const { return match(str(string), pos, endpos); }
    Match match(const Bytes& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    Match match(Bytes&& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    Match fullmatch(const str& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    Match fullmatch(str&& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    Match fullmatch(const char* string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const { return fullmatch(str(string), pos, endpos); }
    Match fullmatch(const Bytes& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    Match fullmatch(Bytes&& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;

    List split(const str& string, std::ptrdiff_t maxsplit = 0) const;
    List split(const Bytes& string, std::ptrdiff_t maxsplit = 0) const;
    List findall(const str& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    List findall(const Bytes& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    MatchIterator finditer(const str& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    MatchIterator finditer(str&& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    MatchIterator finditer(const Bytes& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;
    MatchIterator finditer(Bytes&& string, std::ptrdiff_t pos = 0, std::ptrdiff_t endpos = maxsize) const;

    // repl is a template (\1, \g<name>, escapes) or a function of the Match.
    str sub(const str& repl, const str& string, std::ptrdiff_t count = 0) const;
    Bytes sub(const Bytes& repl, const Bytes& string, std::ptrdiff_t count = 0) const;
    template<typename F, typename = std::enable_if_t<std::is_invocable_v<const F&, const Match&>>>
    str sub(const F& repl, const str& string, std::ptrdiff_t count = 0) const {
        return subn_function_(detail::make_repl(repl), string, count).first.template as<str>();
    }
    template<typename F, typename = std::enable_if_t<std::is_invocable_v<const F&, const Match&>>>
    Bytes sub(const F& repl, const Bytes& string, std::ptrdiff_t count = 0) const {
        return subn_function_(detail::make_repl(repl), string, count).first.template as<Bytes>();
    }
    Tuple subn(const str& repl, const str& string, std::ptrdiff_t count = 0) const;
    Tuple subn(const Bytes& repl, const Bytes& string, std::ptrdiff_t count = 0) const;
    template<typename F, typename = std::enable_if_t<std::is_invocable_v<const F&, const Match&>>>
    Tuple subn(const F& repl, const str& string, std::ptrdiff_t count = 0) const {
        auto [text, n] = subn_function_(detail::make_repl(repl), string, count);
        return Tuple{std::move(text), n};
    }
    template<typename F, typename = std::enable_if_t<std::is_invocable_v<const F&, const Match&>>>
    Tuple subn(const F& repl, const Bytes& string, std::ptrdiff_t count = 0) const {
        auto [text, n] = subn_function_(detail::make_repl(repl), string, count);
        return Tuple{std::move(text), n};
    }

    AnyObject pattern() const;  // the str or Bytes it was compiled from
    int flags() const;  // an int, as Python's Pattern.flags
    std::size_t groups() const;
    Dict groupindex() const;

    str __repr__() const;
    str __str__() const { return __repr__(); }
    bool __eq__(const Pattern& other) const;
    std::size_t __hash__() const;

private:
    friend class Match;
    friend class MatchIterator;
    friend Pattern compile_(const AnyObject&, RegexFlag);
    friend Pattern compile(const str&, RegexFlag);
    friend Pattern compile(const Bytes&, RegexFlag);
    friend Pattern compile(std::string_view, RegexFlag);
    explicit Pattern(std::shared_ptr<const detail::compiled> impl) : impl_(std::move(impl)) {}

    Match run_(detail::subject subject, std::ptrdiff_t pos, std::ptrdiff_t endpos, detail::run_mode mode) const;
    MatchIterator iter_(detail::subject subject, std::ptrdiff_t pos, std::ptrdiff_t endpos) const;
    std::pair<AnyObject, std::ptrdiff_t> subn_template_(const AnyObject& repl, const detail::subject& subject, std::ptrdiff_t count) const;
    std::pair<AnyObject, std::ptrdiff_t> subn_function_(detail::repl_function repl, const str& string, std::ptrdiff_t count) const;
    std::pair<AnyObject, std::ptrdiff_t> subn_function_(detail::repl_function repl, const Bytes& string, std::ptrdiff_t count) const;
    std::pair<AnyObject, std::ptrdiff_t> subn_(const detail::subject& subject, std::ptrdiff_t count,
                                               const AnyObject* templ, const detail::repl_function* fn) const;

    std::shared_ptr<const detail::compiled> impl_;
};

// ——— Module functions ———
// Compiled patterns are cached (per thread), as re caches them, so calling these in a loop
// compiles each pattern once.

Pattern compile(const str& pattern, RegexFlag flags = 0);
Pattern compile(const Bytes& pattern, RegexFlag flags = 0);
Pattern compile(std::string_view pattern, RegexFlag flags = 0);
inline Pattern compile(const char* pattern, RegexFlag flags = 0) { return compile(std::string_view(pattern), flags); }
inline Pattern compile(const std::string& pattern, RegexFlag flags = 0) { return compile(std::string_view(pattern), flags); }
// A compiled pattern passes through; flags are refused, as in Python.
Pattern compile(const Pattern& pattern, RegexFlag flags = 0);

void purge();

str escape(const str& pattern);
Bytes escape(const Bytes& pattern);

// The pattern argument of the functions below: a str, Bytes, string literal or Pattern.
class pattern_arg {
public:
    pattern_arg(const str& p) : str_(&p) {}
    pattern_arg(const Bytes& p) : bytes_(&p) {}
    pattern_arg(const char* p) : view_(p), is_view_(true) {}
    pattern_arg(std::string_view p) : view_(p), is_view_(true) {}
    pattern_arg(const std::string& p) : view_(p), is_view_(true) {}
    pattern_arg(const Pattern& p) : pattern_(&p) {}

    Pattern get(RegexFlag flags) const;

private:
    const str* str_ = nullptr;
    const Bytes* bytes_ = nullptr;
    const Pattern* pattern_ = nullptr;
    std::string_view view_;
    bool is_view_ = false;
};

template<typename S>
Match search(const pattern_arg& pattern, S&& string, RegexFlag flags = 0) {
    return pattern.get(flags).search(std::forward<S>(string));
}
template<typename S>
Match match(const pattern_arg& pattern, S&& string, RegexFlag flags = 0) {
    return pattern.get(flags).match(std::forward<S>(string));
}
template<typename S>
Match fullmatch(const pattern_arg& pattern, S&& string, RegexFlag flags = 0) {
    return pattern.get(flags).fullmatch(std::forward<S>(string));
}
template<typename S>
MatchIterator finditer(const pattern_arg& pattern, S&& string, RegexFlag flags = 0) {
    return pattern.get(flags).finditer(std::forward<S>(string));
}

List split(const pattern_arg& pattern, const str& string, std::ptrdiff_t maxsplit = 0, RegexFlag flags = 0);
List split(const pattern_arg& pattern, const Bytes& string, std::ptrdiff_t maxsplit = 0, RegexFlag flags = 0);
List findall(const pattern_arg& pattern, const str& string, RegexFlag flags = 0);
List findall(const pattern_arg& pattern, const Bytes& string, RegexFlag flags = 0);

str sub(const pattern_arg& pattern, const str& repl, const str& string, std::ptrdiff_t count = 0, RegexFlag flags = 0);
Bytes sub(const pattern_arg& pattern, const Bytes& repl, const Bytes& string, std::ptrdiff_t count = 0, RegexFlag flags = 0);
inline str sub(const pattern_arg& pattern, const char* repl, const str& string, std::ptrdiff_t count = 0, RegexFlag flags = 0) {
    return sub(pattern, str(repl), string, count, flags);
}
template<typename F, typename S, typename = std::enable_if_t<std::is_invocable_v<const F&, const Match&>>>
auto sub(const pattern_arg& pattern, const F& repl, const S& string, std::ptrdiff_t count = 0, RegexFlag flags = 0) {
    return pattern.get(flags).sub(repl, string, count);
}
Tuple subn(const pattern_arg& pattern, const str& repl, const str& string, std::ptrdiff_t count = 0, RegexFlag flags = 0);
Tuple subn(const pattern_arg& pattern, const Bytes& repl, const Bytes& string, std::ptrdiff_t count = 0, RegexFlag flags = 0);
inline Tuple subn(const pattern_arg& pattern, const char* repl, const str& string, std::ptrdiff_t count = 0, RegexFlag flags = 0) {
    return subn(pattern, str(repl), string, count, flags);
}
template<typename F, typename S, typename = std::enable_if_t<std::is_invocable_v<const F&, const Match&>>>
Tuple subn(const pattern_arg& pattern, const F& repl, const S& string, std::ptrdiff_t count = 0, RegexFlag flags = 0) {
    return pattern.get(flags).subn(repl, string, count);
}

} // namespace pyish::re
