// Case mapping of whole strings with the tables in unicode_tables.cpp, following CPython's
// Objects/unicodeobject.c (do_upper, do_lower, do_casefold, do_title, do_capitalize,
// do_swapcase). Input is well-formed UTF-8; str converts ill-formed text first.
#include "pyish/detail/unicode.h"

#include <algorithm>

namespace pyish::detail::unicode {

int decimal_value_non_ascii(char32_t cp) noexcept {
    if (!has(cp, decimal)) return -1;
    // The last run that starts at or before cp: a decimal digit is in it.
    const char32_t* zero = std::upper_bound(decimal_zeros, decimal_zeros + decimal_zero_count, cp) - 1;
    return static_cast<int>(cp - *zero);
}

namespace {

// The code point at byte i of well-formed UTF-8; advances i past it.
inline char32_t next(std::string_view s, std::size_t& i) noexcept {
    const auto* p = reinterpret_cast<const unsigned char*>(s.data()) + i;
    if (p[0] < 0x80) {
        i += 1;
        return p[0];
    }
    if (p[0] < 0xE0) {
        i += 2;
        return ((p[0] & 0x1Fu) << 6) | (p[1] & 0x3Fu);
    }
    if (p[0] < 0xF0) {
        i += 3;
        return ((p[0] & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
    }
    i += 4;
    return ((p[0] & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12) | ((p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
}

// The code point ending at byte i (exclusive) of well-formed UTF-8; moves i to its start.
inline char32_t previous(std::string_view s, std::size_t& i) noexcept {
    std::size_t start = i - 1;
    while (start > 0 && (static_cast<unsigned char>(s[start]) & 0xC0) == 0x80) --start;
    std::size_t j = start;
    const char32_t cp = next(s, j);
    i = start;
    return cp;
}

// Output written through a raw pointer into a buffer sized for the worst case: a full case
// mapping is at most three code points, so it never grows UTF-8 by more than 3x (e.g.
// U+0390, two bytes, uppercases to three two-byte code points).
class writer {
public:
    explicit writer(std::size_t input_bytes) : buffer_(3 * input_bytes + 8, '\0'), p_(buffer_.data()) {}

    void byte(char c) noexcept { *p_++ = c; }

    void put(char32_t cp) noexcept {
        if (cp < 0x80) {
            *p_++ = static_cast<char>(cp);
        } else if (cp < 0x800) {
            *p_++ = static_cast<char>(0xC0 | (cp >> 6));
            *p_++ = static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            *p_++ = static_cast<char>(0xE0 | (cp >> 12));
            *p_++ = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            *p_++ = static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            *p_++ = static_cast<char>(0xF0 | (cp >> 18));
            *p_++ = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            *p_++ = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            *p_++ = static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    void mapping(char32_t cp, std::int32_t field) noexcept {
        if ((field & 1) == 0) {
            put(static_cast<char32_t>(static_cast<std::int32_t>(cp) + (field >> 1)));
            return;
        }
        const char32_t* mapped = extended + (field >> 3);
        const int length = ((field >> 1) & 3) + 1;
        for (int k = 0; k < length; ++k) {
            put(mapped[k]);
        }
    }

    std::string finish() {
        buffer_.resize(static_cast<std::size_t>(p_ - buffer_.data()));
        return std::move(buffer_);
    }

private:
    std::string buffer_;
    char* p_;
};

inline char ascii_upper(unsigned char c) noexcept { return static_cast<char>(c >= 'a' && c <= 'z' ? c - 32 : c); }
inline char ascii_lower(unsigned char c) noexcept { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); }
inline bool ascii_letter(unsigned char c) noexcept { return (c | 32) >= 'a' && (c | 32) <= 'z'; }

// Python's final sigma rule for a capital sigma occupying bytes [start, end): it lowercases
// to U+03C2 when a cased letter precedes it and none follows, skipping case-ignorables.
inline bool is_final_sigma(std::string_view s, std::size_t start, std::size_t end) noexcept {
    std::size_t i = start;
    char32_t c = 0;
    bool found = false;
    while (i > 0) {
        c = previous(s, i);
        if (!has(c, case_ignorable)) {
            found = true;
            break;
        }
    }
    if (!found || !has(c, cased)) return false;
    for (std::size_t j = end; j < s.size();) {
        c = next(s, j);
        if (!has(c, case_ignorable)) return !has(c, cased);
    }
    return true;
}

// Writes the lowercase of the non-ASCII code point at bytes [start, end), applying final sigma.
inline void lower_at(std::string_view s, std::size_t start, std::size_t end, char32_t cp,
    const record& r, writer& out) noexcept {
    if (cp == 0x3A3) {
        out.put(is_final_sigma(s, start, end) ? 0x3C2 : 0x3C3);
    } else {
        out.mapping(cp, r.lower);
    }
}

inline unsigned char byte_at(std::string_view s, std::size_t i) noexcept {
    return static_cast<unsigned char>(s[i]);
}

} // namespace

std::string to_upper(std::string_view s) {
    writer out(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char b = byte_at(s, i);
        if (b < 0x80) {
            out.byte(ascii_upper(b));
            ++i;
            continue;
        }
        const char32_t cp = next(s, i);
        out.mapping(cp, lookup(cp).upper);
    }
    return out.finish();
}

std::string to_lower(std::string_view s) {
    writer out(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char b = byte_at(s, i);
        if (b < 0x80) {
            out.byte(ascii_lower(b));
            ++i;
            continue;
        }
        const std::size_t start = i;
        const char32_t cp = next(s, i);
        lower_at(s, start, i, cp, lookup(cp), out);
    }
    return out.finish();
}

std::string to_casefold(std::string_view s) {
    writer out(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char b = byte_at(s, i);
        if (b < 0x80) {
            out.byte(ascii_lower(b));
            ++i;
            continue;
        }
        const char32_t cp = next(s, i);
        out.mapping(cp, lookup(cp).fold);
    }
    return out.finish();
}

// A cased character after a cased character is lowercased; any other is titlecased.
std::string to_title(std::string_view s) {
    writer out(s.size());
    bool previous_is_cased = false;
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char b = byte_at(s, i);
        if (b < 0x80) {
            out.byte(previous_is_cased ? ascii_lower(b) : ascii_upper(b));
            previous_is_cased = ascii_letter(b);
            ++i;
            continue;
        }
        const std::size_t start = i;
        const char32_t cp = next(s, i);
        const record& r = lookup(cp);
        if (previous_is_cased) {
            lower_at(s, start, i, cp, r, out);
        } else {
            out.mapping(cp, r.title);
        }
        previous_is_cased = (r.flags & cased) != 0;
    }
    return out.finish();
}

std::string to_capitalized(std::string_view s) {
    writer out(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char b = byte_at(s, i);
        if (b < 0x80) {
            out.byte(i == 0 ? ascii_upper(b) : ascii_lower(b));
            ++i;
            continue;
        }
        const std::size_t start = i;
        const char32_t cp = next(s, i);
        const record& r = lookup(cp);
        if (start == 0) {
            out.mapping(cp, r.title);
        } else {
            lower_at(s, start, i, cp, r, out);
        }
    }
    return out.finish();
}

std::string to_swapcase(std::string_view s) {
    writer out(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char b = byte_at(s, i);
        if (b < 0x80) {
            out.byte(ascii_letter(b) ? static_cast<char>(b ^ 32) : static_cast<char>(b));
            ++i;
            continue;
        }
        const std::size_t start = i;
        const char32_t cp = next(s, i);
        const record& r = lookup(cp);
        if (r.flags & upper) {
            lower_at(s, start, i, cp, r, out);
        } else if (r.flags & lower) {
            out.mapping(cp, r.upper);
        } else {
            out.put(cp);
        }
    }
    return out.finish();
}

} // namespace pyish::detail::unicode
