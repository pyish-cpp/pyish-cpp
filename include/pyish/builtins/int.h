#pragma once

#include "pyish/object.h"
#include "pyish/str.h"
#include "pyish/detail/box.h"
#include <string>
#include <vector>
#include <optional>
#include <cstdint>
#include <stdexcept>

namespace pyish {

class Int : public object<Int> {
public:
    using Digit = uint32_t;
    static constexpr int DIGIT_BITS = 32;
    static constexpr int64_t MIN_SMALL = -(1LL << 62);
    static constexpr int64_t MAX_SMALL = (1LL << 62) - 1;

public:
    Int() = default;
    Int(int v) { init_from_int64_(v); }
    Int(long v) { init_from_int64_(static_cast<int64_t>(v)); }
    Int(long long v) { init_from_int64_(static_cast<int64_t>(v)); }

    // Parse from string (supports 0x, 0o, 0b prefixes and +/- signs)
    explicit Int(const std::string& s) { parse_(s); }

    // For internal use (big integer construction)
    Int(int sign, std::vector<Digit> digits)
        : big_(std::move(digits)), sign_(sign), is_small_(false) { normalize_(); }

    // Core interface
    std::string to_string() const;
    explicit operator std::string() const { return to_string(); }

    // Arithmetic
    Int operator+(const Int& other) const;
    Int operator-(const Int& other) const;
    Int operator*(const Int& other) const;
    Int operator/(const Int& other) const;
    Int operator%(const Int& other) const;

    // Unary
    Int operator-() const;

    // Comparison
    bool operator==(const Int& other) const;
    bool operator!=(const Int& other) const { return !(*this == other); }
    bool operator<(const Int& other) const;
    bool operator>(const Int& other) const { return other < *this; }
    bool operator<=(const Int& other) const { return !(*this > other); }
    bool operator>=(const Int& other) const { return !(*this < other); }

    // Python-like
    bool __bool__() const;
    std::size_t __hash__() const;
    Int __abs__() const;
    Int __neg__() const { return -(*this); }
    Int __pos__() const { return *this; }

    // Division helpers (returns nullopt on div by zero)
    std::optional<Int> __floordiv__(const Int& other) const;
    std::optional<Int> __mod__(const Int& other) const;

    // CRTP
    str __repr__() const;
    str __str__() const;

    static bool is_small(int64_t v) noexcept {
        return v >= MIN_SMALL && v <= MAX_SMALL;
    }

    // Helper (public for testing)
    bool is_zero() const;

    // Instance method to expose internal state
    bool is_small() const { return is_small_; }

    // The value as int64_t; throws std::overflow_error if it does not fit.
    int64_t to_int64() const {
        int64_t v;
        if (!fits_int64(v)) throw std::overflow_error("Int too large for int64");
        return v;
    }
    // Stores the value in out and returns true if it fits in int64_t.
    bool fits_int64(int64_t& out) const noexcept {
        if (is_small_) {
            out = small_value_;
            return true;
        }
        return big_fits_int64_(out);
    }
    // Python's float(i): correctly rounded (half to even); OverflowError("int too large to
    // convert to float") past the largest double.
    double to_double() const;


private:
    mutable int64_t small_value_ = 0;
    detail::deep_box<std::vector<Digit>> big_;  // set only when !is_small_
    int sign_ = 1;   // only used if !is_small_
    bool is_small_ = true;

    // Static helpers
    bool big_fits_int64_(int64_t& out) const noexcept;
    static std::vector<Digit> to_digits_(int64_t v);
    static std::vector<Digit> add_(const std::vector<Digit>& a, const std::vector<Digit>& b);
    static std::vector<Digit> sub_unsigned_(const std::vector<Digit>& a, const std::vector<Digit>& b);
    static std::vector<Digit> mul_(const std::vector<Digit>& a, const std::vector<Digit>& b);
    static std::pair<std::vector<Digit>, std::vector<Digit>> div_by_digit_(const std::vector<Digit>& a, const Digit& b);
    static std::pair<std::vector<Digit>, std::vector<Digit>> div_binary_(const std::vector<Digit>& a, const std::vector<Digit>& b);
    static std::pair<std::vector<Digit>, std::vector<Digit>> div_unsigned_(const std::vector<Digit>& a, const std::vector<Digit>& b);
    static bool lt_(const std::vector<Digit>& a, const std::vector<Digit>& b); // a < b (unsigned)
    static int64_t to_int64_(const std::vector<Digit>& v);

    // Private methods
    void parse_(const std::string& s);
    void normalize_();
    std::vector<Digit> as_digits_() const; // returns *magnitude* only
    int get_sign() const; // returns sign (-1, 0, or 1)
    void init_from_int64_(int64_t v);
};

// Free operators
inline Int operator+(int left, const Int& right) { return Int(left) + right; }
inline Int operator-(int left, const Int& right) { return Int(left) - right; }
inline Int operator*(int left, const Int& right) { return Int(left) * right; }
inline Int operator/(int left, const Int& right) { return Int(left) / right; }
inline Int operator%(int left, const Int& right) { return Int(left) % right; }

} // namespace pyish

#include <pyish/builtins/impl/int.tpp>
