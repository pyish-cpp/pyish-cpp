#include "pyish/builtins/float.h"
#include <charconv>
#include <cmath>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace pyish {

namespace {

inline std::string trim_float_literal(std::string s) {
    const auto start = s.find_first_not_of(" \t\n\r");
    if (start == std::string::npos) {
        throw std::invalid_argument("empty float literal");
    }
    const auto end = s.find_last_not_of(" \t\n\r");
    return s.substr(start, end - start + 1);
}

// Python's repr(float): the fewest digits that read back as the same double, in exponent
// form when the decimal point would be more than 16 digits right of the first digit or 4 or
// more left of it ("1e+16", "1e-05"), else positional with at least ".0".
inline std::string format_float_value(double value) {
    if (std::isnan(value)) {
        return "nan";
    }
    if (std::isinf(value)) {
        return std::signbit(value) ? "-inf" : "inf";
    }

    char buffer[32];
    const auto written = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::scientific);
    std::string_view scientific(buffer, static_cast<std::size_t>(written.ptr - buffer));  // "-1.25e+16"
    std::string result;
    if (scientific.front() == '-') {
        result += '-';
        scientific.remove_prefix(1);
    }
    const std::size_t e = scientific.find('e');
    std::string digits(1, scientific[0]);
    if (e > 1) digits.append(scientific.substr(2, e - 2));
    int exponent = 0;
    std::from_chars(scientific.data() + e + (scientific[e + 1] == '+' ? 2 : 1), scientific.data() + scientific.size(), exponent);
    const int point = exponent + 1;  // digits are 0.d1d2... times 10**point

    if (point > 16 || point <= -4) {
        result += digits[0];
        if (digits.size() > 1) {
            result += '.';
            result.append(digits, 1, std::string::npos);
        }
        result += exponent < 0 ? "e-" : "e+";
        const int magnitude = exponent < 0 ? -exponent : exponent;
        if (magnitude < 10) result += '0';
        result += std::to_string(magnitude);
    } else if (point <= 0) {
        result += "0.";
        result.append(static_cast<std::size_t>(-point), '0');
        result += digits;
    } else if (static_cast<std::size_t>(point) >= digits.size()) {
        result += digits;
        result.append(static_cast<std::size_t>(point) - digits.size(), '0');
        result += ".0";
    } else {
        result.append(digits, 0, static_cast<std::size_t>(point));
        result += '.';
        result.append(digits, static_cast<std::size_t>(point), std::string::npos);
    }
    return result;
}

} // namespace

inline Float::Float(const std::string& s) {
    parse_(s);
}

inline void Float::parse_(const std::string& s) {
    std::string trimmed = trim_float_literal(s);
    size_t consumed = 0;
    value_ = std::stod(trimmed, &consumed);
    if (consumed != trimmed.size()) {
        throw std::invalid_argument("invalid float literal");
    }
}

inline std::string Float::to_string() const {
    return format_float_value(value_);
}

inline Float Float::operator+(const Float& other) const {
    return Float(value_ + other.value_);
}

inline Float Float::operator-(const Float& other) const {
    return Float(value_ - other.value_);
}

inline Float Float::operator*(const Float& other) const {
    return Float(value_ * other.value_);
}

inline Float Float::operator/(const Float& other) const {
    auto result = __truediv__(other);
    if (!result) {
        throw std::runtime_error("division by zero");
    }
    return *result;
}

inline Float Float::operator-() const {
    return Float(-value_);
}

inline bool Float::operator==(const Float& other) const {
    if (std::isnan(value_) || std::isnan(other.value_)) {
        return false;
    }
    return value_ == other.value_;
}

inline bool Float::operator<(const Float& other) const {
    if (std::isnan(value_) || std::isnan(other.value_)) {
        return false;
    }
    return value_ < other.value_;
}

inline bool Float::__bool__() const {
    return value_ != 0.0;
}

// Python's (_Py_HashDouble): the value modulo 2**61 - 1, so 1.0 hashes as 1 and True do;
// inf and -inf are +-314159. A NaN equals nothing, so any hash serves: 0.
inline std::size_t Float::__hash__() const {
    constexpr int bits = 61;
    constexpr uint64_t modulus = (uint64_t(1) << bits) - 1;
    const double v = value_;
    if (!std::isfinite(v)) {
        if (std::isinf(v)) return static_cast<std::size_t>(v > 0 ? int64_t(314159) : int64_t(-314159));
        return 0;
    }
    int e;
    double m = std::frexp(v, &e);
    int sign = 1;
    if (m < 0) {
        sign = -1;
        m = -m;
    }
    uint64_t x = 0;
    while (m != 0.0) {
        x = ((x << 28) & modulus) | x >> (bits - 28);
        m *= 268435456.0;  // 2**28
        e -= 28;
        const uint64_t y = static_cast<uint64_t>(m);
        m -= static_cast<double>(y);
        x += y;
        if (x >= modulus) x -= modulus;
    }
    e = e >= 0 ? e % bits : bits - 1 - ((-1 - e) % bits);
    x = ((x << e) & modulus) | x >> (bits - e);
    int64_t result = static_cast<int64_t>(x) * sign;
    if (result == -1) result = -2;
    return static_cast<std::size_t>(result);
}

inline Float Float::__abs__() const {
    return Float(std::fabs(value_));
}

inline std::optional<Float> Float::__truediv__(const Float& other) const {
    if (other.value_ == 0.0) {
        return std::nullopt;
    }
    return Float(value_ / other.value_);
}

inline str Float::__repr__() const {
    return str(to_string());
}

inline str Float::__str__() const {
    return str(to_string());
}

} // namespace pyish
