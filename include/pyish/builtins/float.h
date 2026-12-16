#pragma once

#include "pyish/object.h"
#include "pyish/str.h"
#include <optional>
#include <string>
#include <string_view>

namespace pyish {

namespace detail {
// Python's float(text), of UTF-8: ValueError("could not convert string to float: ...") where
// Python raises it. Compiled into the library (src/float_parse.cpp).
double float_from_string(std::string_view utf8);
} // namespace detail

class Float : public object<Float> {
public:
    Float() = default;
    Float(float v) : value_(static_cast<double>(v)) {}
    Float(double v) : value_(v) {}
    Float(int v) : value_(static_cast<double>(v)) {}
    // Python's float(text): whitespace of any script around it, decimal digits of any script,
    // underscores between digits, "inf", "infinity" and "nan" in any case; inf when the number
    // is too large for a double. ValueError otherwise. The char forms are UTF-8.
    explicit Float(const str& s) : value_(detail::float_from_string(s.utf8_ref())) {}
    explicit Float(std::string_view s) : value_(detail::float_from_string(s)) {}
    explicit Float(const std::string& s) : value_(detail::float_from_string(s)) {}
    explicit Float(const char* s) : value_(detail::float_from_string(s)) {}

    double value() const noexcept { return value_; }

    std::string to_string() const;
    explicit operator std::string() const { return to_string(); }

    Float operator+(const Float& other) const;
    Float operator-(const Float& other) const;
    Float operator*(const Float& other) const;
    Float operator/(const Float& other) const;
    Float operator-() const;

    bool operator==(const Float& other) const;
    bool operator!=(const Float& other) const { return !(*this == other); }
    bool operator<(const Float& other) const;
    bool operator>(const Float& other) const { return other < *this; }
    bool operator<=(const Float& other) const { return !(*this > other); }
    bool operator>=(const Float& other) const { return !(*this < other); }

    bool __bool__() const;
    std::size_t __hash__() const;
    Float __abs__() const;
    Float __neg__() const { return -(*this); }
    Float __pos__() const { return *this; }
    std::optional<Float> __truediv__(const Float& other) const;

    str __repr__() const;
    str __str__() const;

private:
    double value_ = 0.0;
};

inline Float operator+(double left, const Float& right) { return Float(left) + right; }
inline Float operator-(double left, const Float& right) { return Float(left) - right; }
inline Float operator*(double left, const Float& right) { return Float(left) * right; }
inline Float operator/(double left, const Float& right) { return Float(left) / right; }

} // namespace pyish

#include <pyish/builtins/impl/float.tpp>
