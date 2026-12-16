// float(str) as CPython: Objects/floatobject.c (float_from_string), with the steps of
// _PyUnicode_TransformDecimalAndSpaceToASCII, _Py_string_to_number_with_underscores and
// PyOS_string_to_double (overflow gives inf, as float() asks of it).
#include "pyish/builtins/float.h"

#include "pyish/detail/str_index.h"
#include "pyish/detail/unicode.h"
#include "pyish/exceptions.h"
#include "pyish/str.h"

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <locale.h>
#include <string>
#if defined(__APPLE__)
#include <xlocale.h>
#endif

namespace pyish::detail {

namespace {

// The text as Python's repr shows it in the message: single quotes unless it holds one and no
// double quote, and escapes for what is not printable.
std::string python_repr(std::string_view utf8) {
    const char quote = utf8.find('\'') != std::string_view::npos && utf8.find('"') == std::string_view::npos ? '"' : '\'';
    std::string out(1, quote);
    char buf[16];
    auto escaped = [&](std::uint32_t cp) {
        std::snprintf(buf, sizeof buf, cp <= 0xFF ? "\\x%02x" : cp <= 0xFFFF ? "\\u%04x" : "\\U%08x", cp);
        out += buf;
    };
    decode_utf8_with(
        utf8,
        [&](std::uint32_t cp) {
            if (cp == static_cast<std::uint32_t>(quote) || cp == '\\') {
                out += '\\';
                out += static_cast<char>(cp);
            } else if (cp == '\t') {
                out += "\\t";
            } else if (cp == '\n') {
                out += "\\n";
            } else if (cp == '\r') {
                out += "\\r";
            } else if (unicode::has(cp, unicode::printable)) {
                append_utf8(cp, out);
            } else {
                escaped(cp);
            }
        },
        [&](std::size_t start, std::size_t end) {
            for (std::size_t i = start; i < end; ++i) escaped(static_cast<unsigned char>(utf8[i]));
        });
    out += quote;
    return out;
}

[[noreturn]] void fail(std::string_view utf8) {
    throw ValueError("could not convert string to float: " + python_repr(utf8));
}

inline bool is_c_space(char c) noexcept { return c == ' ' || (c >= '\t' && c <= '\r'); }
inline bool is_digit(char c) noexcept { return c >= '0' && c <= '9'; }
inline char lowered(char c) noexcept { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; }

// strtod whatever the program's locale: the text is already known to be a decimal literal.
double c_strtod(const char* text) noexcept {
#if defined(_WIN32)
    static const _locale_t c_locale = _create_locale(LC_ALL, "C");
    return _strtod_l(text, nullptr, c_locale);
#else
    static const locale_t c_locale = newlocale(LC_ALL_MASK, "C", static_cast<locale_t>(nullptr));
    return strtod_l(text, nullptr, c_locale);
#endif
}

} // namespace

double float_from_string(std::string_view utf8) {
    // Characters below 127 as they are; other whitespace a space, other decimal digits their
    // ASCII digit; anything else is not a number. Text that is all below 127 is read in place.
    std::string_view text = utf8;
    std::string transformed;
    bool plain = true;
    for (const char c : utf8) plain &= static_cast<unsigned char>(c) < 127;
    if (!plain) {
        transformed.reserve(utf8.size());
        bool bad = false;
        decode_utf8_with(
            utf8,
            [&](std::uint32_t cp) {
                if (cp < 127) {
                    transformed.push_back(static_cast<char>(cp));
                } else if (unicode::has(cp, unicode::space)) {
                    transformed.push_back(' ');
                } else if (const int digit = unicode::decimal_value(cp); digit >= 0) {
                    transformed.push_back(static_cast<char>('0' + digit));
                } else {
                    bad = true;
                }
            },
            [&](std::size_t, std::size_t) { bad = true; });
        if (bad) fail(utf8);
        text = transformed;
    }

    std::size_t begin = 0, end = text.size();
    while (begin < end && is_c_space(text[begin])) ++begin;
    while (end > begin && is_c_space(text[end - 1])) --end;
    text = text.substr(begin, end - begin);

    // Underscores: only between two digits; then they are dropped.
    std::string without;
    if (text.find('_') != std::string_view::npos) {
        without.reserve(text.size());
        char previous = '\0';
        for (const char c : text) {
            if (c == '_') {
                if (!is_digit(previous)) fail(utf8);
            } else {
                if (previous == '_' && !is_digit(c)) fail(utf8);
                without.push_back(c);
            }
            previous = c;
        }
        if (previous == '_') fail(utf8);
        text = without;
    }
    begin = 0, end = text.size();

    std::size_t i = begin;
    bool negative = false;
    if (i < end && (text[i] == '+' || text[i] == '-')) negative = text[i++] == '-';
    // The digits as an integer (while they are few enough to be exact in a double) and the
    // power of ten that goes with it.
    const std::size_t digits_start = i;
    std::uint64_t mantissa = 0;
    std::size_t digit_count = 0, significant = 0;
    long power = 0;
    auto take_digits = [&](bool fraction) {
        for (; i < end && is_digit(text[i]); ++i, ++digit_count) {
            if (significant || text[i] != '0') ++significant;
            if (significant <= 15) {
                mantissa = mantissa * 10 + static_cast<unsigned>(text[i] - '0');
                power -= fraction;
            } else {
                power += !fraction;
            }
        }
    };
    take_digits(false);
    if (i < end && text[i] == '.') {
        ++i;
        take_digits(true);
    }
    if (digit_count > 0) {
        if (i < end && (text[i] == 'e' || text[i] == 'E')) {
            ++i;
            bool negative_exponent = false;
            if (i < end && (text[i] == '+' || text[i] == '-')) negative_exponent = text[i++] == '-';
            const std::size_t exponent_start = i;
            long exponent = 0;
            for (; i < end && is_digit(text[i]); ++i) {
                if (exponent < 100000) exponent = exponent * 10 + (text[i] - '0');
            }
            if (i == exponent_start) fail(utf8);
            power += negative_exponent ? -exponent : exponent;
        }
        if (i != end) fail(utf8);
#if FLT_EVAL_METHOD == 0
        // At most 15 digits and a power of ten that is itself a double: one multiplication or
        // division of two exact doubles, which rounds as the literal must.
        if (significant <= 15 && power >= -22 && power <= 22) {
            static const double powers[] = {1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
                                            1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
            const double magnitude = power < 0 ? static_cast<double>(mantissa) / powers[-power]
                                               : static_cast<double>(mantissa) * powers[power];
            return negative ? -magnitude : magnitude;
        }
#endif
        return c_strtod(std::string(text).c_str());
    }
    if (i != digits_start) fail(utf8);  // a point alone

    // inf, infinity or nan, in any case.
    std::string word;
    for (std::size_t k = i; k < end; ++k) word.push_back(lowered(text[k]));
    if (word == "inf" || word == "infinity") {
        return negative ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
    }
    if (word == "nan") return std::copysign(std::numeric_limits<double>::quiet_NaN(), negative ? -1.0 : 1.0);
    fail(utf8);
}

} // namespace pyish::detail
