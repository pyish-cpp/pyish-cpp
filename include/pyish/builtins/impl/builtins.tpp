#pragma once

#include "pyish/builtins/builtins.h"
#include "pyish/detail/iteration.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <sstream>

namespace pyish {

namespace detail {

template<typename T>
using remove_cvref_t = std::remove_cv_t<std::remove_reference_t<T>>;

template<typename T>
inline constexpr bool is_object_like_v =
    std::is_base_of_v<object<remove_cvref_t<T>>, remove_cvref_t<T>>;

template<typename T, typename = void>
struct has_length_method : std::false_type {};

template<typename T>
struct has_length_method<T, std::void_t<decltype(std::declval<const T&>().length())>> : std::true_type {};

template<typename T, typename = void>
struct has_size_method : std::false_type {};

template<typename T>
struct has_size_method<T, std::void_t<decltype(std::declval<const T&>().size())>> : std::true_type {};

template<typename T, typename = void>
struct has_abs_method : std::false_type {};

template<typename T>
struct has_abs_method<T, std::void_t<decltype(std::declval<const T&>().__abs__())>> : std::true_type {};

template<typename T, typename = void>
struct has_std_hash : std::false_type {};

template<typename T>
struct has_std_hash<T, std::void_t<decltype(std::hash<T>{}(std::declval<const T&>()))>> : std::true_type {};

template<typename T, typename = void>
struct has_less : std::false_type {};

template<typename T>
struct has_less<T, std::void_t<decltype(std::declval<const T&>() < std::declval<const T&>())>> : std::true_type {};

template<typename T, typename = void>
struct has_plus : std::false_type {};

template<typename T>
struct has_plus<T, std::void_t<decltype(std::declval<const T&>() + std::declval<const T&>())>> : std::true_type {};

template<typename T, typename = void>
struct has_iter_method : std::false_type {};

template<typename T>
struct has_iter_method<T, std::void_t<decltype(std::declval<const T&>().__iter__())>> : std::true_type {};

template<typename T, typename = void>
struct has_next_method : std::false_type {};

template<typename T>
struct has_next_method<T, std::void_t<decltype(std::declval<T&>().__next__())>> : std::true_type {};

template<typename T>
[[noreturn]] inline T unsupported_builtin(const char* name) {
    throw Unsupported(name);
}

template<typename T>
inline constexpr bool always_false_v = false;

inline std::string ascii_escape_byte(unsigned char c) {
    const char* hex = "0123456789abcdef";
    std::string out = "\\x";
    out.push_back(hex[(c >> 4) & 0xF]);
    out.push_back(hex[c & 0xF]);
    return out;
}

// Python's int view of an int or bool.
inline Int int_of(const AnyObject& v) {
    return v.is<Int>() ? v.as<Int>() : Int(v.as<Bool>().value() ? 1 : 0);
}

// Python's lhs + rhs for the built-in types: ints (exact), floats, str, list and tuple.
inline AnyObject add_objects(const AnyObject& lhs, const AnyObject& rhs) {
    const bool lhs_int = lhs.is<Int>() || lhs.is<Bool>();
    const bool rhs_int = rhs.is<Int>() || rhs.is<Bool>();
    if (lhs_int && rhs_int) {
        return AnyObject(int_of(lhs) + int_of(rhs));
    }
    if ((lhs_int || lhs.is<Float>()) && (rhs_int || rhs.is<Float>())) {
        const double left = lhs.is<Float>() ? lhs.as<Float>().value() : int_of(lhs).to_double();
        const double right = rhs.is<Float>() ? rhs.as<Float>().value() : int_of(rhs).to_double();
        return AnyObject(Float(left + right));
    }
    if (lhs.is<str>()) {
        if (rhs.is<str>()) {
            return AnyObject(lhs.as<str>() + rhs.as<str>());
        }
        throw TypeError("can only concatenate str (not \"" + python_type_name(rhs) + "\") to str");
    }
    if (lhs.is<List>()) {
        if (rhs.is<List>()) {
            return AnyObject(lhs.as<List>() + rhs.as<List>());
        }
        throw TypeError("can only concatenate list (not \"" + python_type_name(rhs) + "\") to list");
    }
    if (lhs.is<Tuple>()) {
        if (rhs.is<Tuple>()) {
            return AnyObject(lhs.as<Tuple>() + rhs.as<Tuple>());
        }
        throw TypeError("can only concatenate tuple (not \"" + python_type_name(rhs) + "\") to tuple");
    }
    throw TypeError("unsupported operand type(s) for +: '" + python_type_name(lhs) + "' and '" +
        python_type_name(rhs) + "'");
}

// Python's sum(), as CPython's builtin_sum_impl does it: ints add in an int64 until one
// overflows; then floats add with Neumaier's compensation (and ints that fit int64 add as
// doubles, uncompensated, as CPython does); anything else adds with +.
class py_sum {
public:
    explicit py_sum(AnyObject start) {
        if (start.is<str>()) {
            throw TypeError("sum() can't sum strings [use ''.join(seq) instead]");
        }
        if (start.is<Bytes>()) {
            throw TypeError("sum() can't sum bytes [use b''.join(seq) instead]");
        }
        if (start.is<ByteArray>()) {
            throw TypeError("sum() can't sum bytearray [use b''.join(seq) instead]");
        }
        if (start.is<Int>() && start.as<Int>().fits_int64(i_)) {
            mode_ = mode::integer;
        } else if (start.is<Float>()) {
            mode_ = mode::floating;
            f_ = start.as<Float>().value();
        } else {
            total_ = std::move(start);
        }
    }

    void add(const AnyObject& item) {
        if (mode_ == mode::integer) {
            std::int64_t b;
            std::int64_t sum;
            if (((item.is<Int>() && item.as<Int>().fits_int64(b)) ||
                 (item.is<Bool>() && ((b = item.as<Bool>().value() ? 1 : 0), true))) &&
                !__builtin_add_overflow(i_, b, &sum)) {
                i_ = sum;
                return;
            }
            total_ = add_objects(AnyObject(Int(i_)), item);
            if (total_.is<Float>()) {
                mode_ = mode::floating;
                f_ = total_.as<Float>().value();
            } else {
                mode_ = mode::generic;
            }
            return;
        }
        if (mode_ == mode::floating) {
            if (item.is<Float>()) {
                const double x = item.as<Float>().value();
                const double t = f_ + x;
                if (std::fabs(f_) >= std::fabs(x)) {
                    c_ += (f_ - t) + x;
                } else {
                    c_ += (x - t) + f_;
                }
                f_ = t;
                return;
            }
            std::int64_t value;
            if (item.is<Int>() && item.as<Int>().fits_int64(value)) {
                f_ += static_cast<double>(value);
                return;
            }
            if (item.is<Bool>()) {
                f_ += item.as<Bool>().value() ? 1.0 : 0.0;
                return;
            }
            total_ = add_objects(AnyObject(Float(compensated_())), item);
            mode_ = mode::generic;
            return;
        }
        total_ = add_objects(total_, item);
    }

    AnyObject result() && {
        switch (mode_) {
        case mode::integer: return AnyObject(Int(i_));
        case mode::floating: return AnyObject(Float(compensated_()));
        default: return std::move(total_);
        }
    }

private:
    enum class mode { integer, floating, generic };

    // Adding the compensation can't turn an infinite or overflowed sum into a NaN, nor lose
    // the sign of a negative zero.
    double compensated_() const noexcept {
        return (c_ != 0.0 && std::isfinite(c_)) ? f_ + c_ : f_;
    }

    mode mode_ = mode::generic;
    std::int64_t i_ = 0;
    double f_ = 0.0;
    double c_ = 0.0;
    AnyObject total_;
};

inline Int object_to_byte(const AnyObject& value) {
    if (value.is<Int>()) {
        return value.as<Int>();
    }
    if (value.is<Bool>()) {
        return Int(value.as<Bool>().value() ? 1 : 0);
    }
    throw TypeError("bytes-like iterable must yield integers");
}

inline std::vector<AnyObject> collect_iterable(const AnyIterator& iterator_source) {
    std::vector<AnyObject> values;
    AnyIterator iterator = iterator_source;
    while (true) {
        try {
            values.push_back(iterator.__next__());
        } catch (const StopIteration&) {
            break;
        }
    }
    return values;
}

// An item of a range-for loop as a Python object: dict items, which the loop sees as
// pairs of references, become (key, value) tuples.
template<typename T>
inline decltype(auto) loop_item_object(T&& item) {
    using U = remove_cvref_t<T>;
    if constexpr (std::is_same_v<U, AnyObject>) {
        return static_cast<const AnyObject&>(item);
    } else if constexpr (std::is_same_v<U, std::pair<const AnyObject&, const AnyObject&>>) {
        std::vector<AnyObject> pair;
        pair.reserve(2);
        pair.emplace_back(item.first);
        pair.emplace_back(item.second);
        return AnyObject(Tuple(std::move(pair)));
    } else {
        return AnyObject(std::forward<T>(item));
    }
}

// The items of anything range-for walks, or of any other iterable.
template<typename T>
inline std::vector<AnyObject> collect_items(const T& iterable) {
    if constexpr (has_begin_end_v<T>) {
        std::vector<AnyObject> values;
        if constexpr (has_size_method<remove_cvref_t<T>>::value) {
            values.reserve(iterable.size());
        }
        for (auto&& item : iterable) {
            values.push_back(loop_item_object(std::forward<decltype(item)>(item)));
        }
        return values;
    } else {
        return collect_iterable(iter(iterable));
    }
}

struct EnumerateIterator : iterator<EnumerateIterator> {
    AnyIterator iterator;
    long long index = 0;

    EnumerateIterator() = default;
    EnumerateIterator(AnyIterator iterator_value, long long start_index)
        : iterator(std::move(iterator_value)), index(start_index) {}

    AnyObject __next__() {
        return AnyObject(Tuple{Int(index++), iterator.__next__()});
    }

    str __repr__() const { return str("<enumerate object>"); }
    str __str__() const { return __repr__(); }
    bool __bool__() const { return true; }
};

struct VectorIterator : iterator<VectorIterator> {
    std::vector<AnyObject> values;
    std::size_t index = 0;
    std::string name = "iterator";

    VectorIterator() = default;
    VectorIterator(std::vector<AnyObject> values_value, std::size_t start_index, std::string name_value)
        : values(std::move(values_value)), index(start_index), name(std::move(name_value)) {}

    AnyObject __next__() {
        if (index >= values.size()) {
            throw StopIteration("iterator exhausted");
        }
        return values[index++];
    }

    str __repr__() const { return str("<" + name + " object>"); }
    str __str__() const { return __repr__(); }
    bool __bool__() const { return true; }
};

struct ZipIterator : iterator<ZipIterator> {
    std::vector<AnyIterator> iterators;

    ZipIterator() = default;
    explicit ZipIterator(std::vector<AnyIterator> iterator_values)
        : iterators(std::move(iterator_values)) {}

    AnyObject __next__() {
        std::vector<AnyObject> values;
        values.reserve(iterators.size());
        for (auto& iterator : iterators) {
            values.push_back(iterator.__next__());
        }
        return AnyObject(Tuple(std::move(values)));
    }

    str __repr__() const { return str("<zip object>"); }
    str __str__() const { return __repr__(); }
    bool __bool__() const { return true; }
};

} // namespace detail

inline Unsupported::Unsupported(const std::string& name)
    : NotImplementedError("Unsupported builtin: " + name) {}

inline str repr(const NoneType&) { return str("None"); }
inline str repr(const str& value) { return value.repr(); }
inline str repr(const Bool& value) { return value.repr(); }
inline str repr(const Int& value) { return value.repr(); }
inline str repr(const Float& value) { return value.repr(); }
inline str repr(const Dict& value) { return value.repr(); }
inline str repr(const List& value) { return value.repr(); }
inline str repr(const Tuple& value) { return value.repr(); }

template<typename T>
inline str repr(const T& value) {
    using U = detail::remove_cvref_t<T>;
    if constexpr (detail::is_object_like_v<U>) {
        return value.repr();
    } else {
        static_assert(detail::always_false_v<U>,
            "pyish::repr requires an object-derived type");
    }
}

template<typename T>
inline str ascii(const T& value) {
    std::string utf8 = repr(value).utf8();
    std::string out;
    out.reserve(utf8.size() + 8);
    for (unsigned char c : utf8) {
        if (c >= 0x20 && c <= 0x7e) {
            out.push_back(static_cast<char>(c));
        } else {
            out += detail::ascii_escape_byte(c);
        }
    }
    return str(out);
}

template<typename T>
inline auto abs(const T& value) {
    using U = detail::remove_cvref_t<T>;
    if constexpr (detail::has_abs_method<U>::value) {
        return value.__abs__();
    } else {
        static_assert(detail::always_false_v<U>,
            "pyish::abs requires an object type with __abs__");
    }
}

inline Bool bool_(const NoneType&) { return Bool(false); }

template<typename T>
inline Bool bool_(const T& value) {
    using U = detail::remove_cvref_t<T>;
    if constexpr (std::is_same_v<U, NoneType>) {
        return Bool(false);
    } else if constexpr (detail::is_object_like_v<U>) {
        return Bool(value.is_true());
    } else {
        static_assert(detail::always_false_v<U>,
            "pyish::bool_ requires an object-derived type");
    }
}

template<typename T>
inline Int len(const T& value) {
    using U = detail::remove_cvref_t<T>;
    if constexpr (detail::has_length_method<U>::value) {
        return Int(static_cast<long long>(value.length()));
    } else if constexpr (detail::has_size_method<U>::value) {
        return Int(static_cast<long long>(value.size()));
    } else {
        static_assert(detail::always_false_v<U>,
            "pyish::len requires a length() or size() method");
    }
}

template<typename T>
inline Int hash(const T& value) {
    using U = detail::remove_cvref_t<T>;
    if constexpr (detail::is_object_like_v<U>) {
        return Int(static_cast<long long>(value.hash()));
    } else {
        static_assert(detail::always_false_v<U>,
            "pyish::hash requires an object-derived type");
    }
}

template<typename T>
inline Int id(const T& value) {
    return Int(static_cast<long long>(reinterpret_cast<std::uintptr_t>(&value)));
}

inline str chr(int code) {
    if (code < 0 || code > 0x10FFFF) {
        throw ValueError("chr() arg not in range(0x110000)");
    }
    return str(std::vector<code_point>{static_cast<code_point>(code)});
}

inline str chr(const Int& value) {
    return chr(static_cast<int>(value.to_int64()));
}

inline Int ord(const str& value) {
    if (value.length() != 1) {
        throw TypeError("ord() expected a character");
    }
    return Int(static_cast<long long>(value.char_at(0)));
}

inline std::pair<Int, Int> divmod(const Int& lhs, const Int& rhs) {
    return {lhs / rhs, lhs % rhs};
}

inline std::pair<Float, Float> divmod(const Float& lhs, const Float& rhs) {
    Float quotient = Float(std::floor(lhs.value() / rhs.value()));
    Float remainder = lhs - (quotient * rhs);
    return {quotient, remainder};
}

inline Int pow(const Int& base, int exponent) {
    if (exponent < 0) {
        throw ValueError("pow() negative exponent unsupported for Int");
    }
    Int result(1);
    Int factor = base;
    int exp = exponent;
    while (exp > 0) {
        if (exp & 1) result = result * factor;
        factor = factor * factor;
        exp >>= 1;
    }
    return result;
}

inline Float pow(const Float& base, const Float& exponent) {
    return Float(std::pow(base.value(), exponent.value()));
}

template<typename T>
inline Bool all(const std::vector<T>& values) {
    for (const auto& value : values) {
        if (!bool_(value).__bool__()) return Bool(false);
    }
    return Bool(true);
}

template<typename T>
inline Bool all(const T& iterable) {
    using U = detail::remove_cvref_t<T>;
    if constexpr (detail::has_begin_end_v<U>) {
        for (auto&& item : iterable) {
            if (!bool_(detail::loop_item_object(item)).__bool__()) {
                return Bool(false);
            }
        }
        return Bool(true);
    } else if constexpr (detail::has_iter_method<U>::value) {
        auto it = iter(iterable);
        while (true) {
            try {
                if (!bool_(it.__next__()).__bool__()) {
                    return Bool(false);
                }
            } catch (const StopIteration&) {
                return Bool(true);
            }
        }
    } else {
        static_assert(detail::always_false_v<U>, "pyish::all requires an iterable");
    }
}

template<typename T>
inline Bool any(const std::vector<T>& values) {
    for (const auto& value : values) {
        if (bool_(value).__bool__()) return Bool(true);
    }
    return Bool(false);
}

template<typename T>
inline Bool any(const T& iterable) {
    using U = detail::remove_cvref_t<T>;
    if constexpr (detail::has_begin_end_v<U>) {
        for (auto&& item : iterable) {
            if (bool_(detail::loop_item_object(item)).__bool__()) {
                return Bool(true);
            }
        }
        return Bool(false);
    } else if constexpr (detail::has_iter_method<U>::value) {
        auto it = iter(iterable);
        while (true) {
            try {
                if (bool_(it.__next__()).__bool__()) {
                    return Bool(true);
                }
            } catch (const StopIteration&) {
                return Bool(false);
            }
        }
    } else {
        static_assert(detail::always_false_v<U>, "pyish::any requires an iterable");
    }
}

template<typename T>
inline T min(const std::vector<T>& values) {
    using U = detail::remove_cvref_t<T>;
    static_assert(detail::has_less<U>::value, "pyish::min requires operator<");
    if (values.empty()) {
        throw ValueError("min() arg is an empty sequence");
    }
    T best = values.front();
    for (std::size_t i = 1; i < values.size(); ++i) {
        if (values[i] < best) best = values[i];
    }
    return best;
}

template<typename T>
inline AnyObject min(const T& iterable) {
    using U = detail::remove_cvref_t<T>;
    if constexpr (detail::has_begin_end_v<U>) {
        auto it = iterable.begin();
        const auto last = iterable.end();
        if (it == last) {
            throw ValueError("min() arg is an empty sequence");
        }
        AnyObject best = detail::loop_item_object(*it);
        for (++it; it != last; ++it) {
            decltype(auto) candidate = detail::loop_item_object(*it);
            if (candidate < best) {
                best = candidate;
            }
        }
        return best;
    } else if constexpr (detail::has_iter_method<U>::value) {
        auto it = iter(iterable);
        AnyObject best;
        try {
            best = it.__next__();
        } catch (const StopIteration&) {
            throw ValueError("min() arg is an empty sequence");
        }
        while (true) {
            try {
                AnyObject candidate = it.__next__();
                if (candidate < best) {
                    best = std::move(candidate);
                }
            } catch (const StopIteration&) {
                return best;
            }
        }
    } else {
        static_assert(detail::always_false_v<U>, "pyish::min requires an iterable");
    }
}

template<typename T>
inline T max(const std::vector<T>& values) {
    using U = detail::remove_cvref_t<T>;
    static_assert(detail::has_less<U>::value, "pyish::max requires operator<");
    if (values.empty()) {
        throw ValueError("max() arg is an empty sequence");
    }
    T best = values.front();
    for (std::size_t i = 1; i < values.size(); ++i) {
        if (best < values[i]) best = values[i];
    }
    return best;
}

template<typename T>
inline AnyObject max(const T& iterable) {
    using U = detail::remove_cvref_t<T>;
    if constexpr (detail::has_begin_end_v<U>) {
        auto it = iterable.begin();
        const auto last = iterable.end();
        if (it == last) {
            throw ValueError("max() arg is an empty sequence");
        }
        AnyObject best = detail::loop_item_object(*it);
        for (++it; it != last; ++it) {
            decltype(auto) candidate = detail::loop_item_object(*it);
            if (best < candidate) {
                best = candidate;
            }
        }
        return best;
    } else if constexpr (detail::has_iter_method<U>::value) {
        auto it = iter(iterable);
        AnyObject best;
        try {
            best = it.__next__();
        } catch (const StopIteration&) {
            throw ValueError("max() arg is an empty sequence");
        }
        while (true) {
            try {
                AnyObject candidate = it.__next__();
                if (best < candidate) {
                    best = std::move(candidate);
                }
            } catch (const StopIteration&) {
                return best;
            }
        }
    } else {
        static_assert(detail::always_false_v<U>, "pyish::max requires an iterable");
    }
}

template<typename T>
inline T sum(const std::vector<T>& values, T start) {
    using U = detail::remove_cvref_t<T>;
    static_assert(detail::has_plus<U>::value, "pyish::sum requires operator+");
    T total = start;
    for (const auto& value : values) total = total + value;
    return total;
}

template<typename T>
inline AnyObject sum(const T& iterable, AnyObject start) {
    using U = detail::remove_cvref_t<T>;
    detail::py_sum total(std::move(start));
    if constexpr (detail::has_begin_end_v<U>) {
        for (auto&& item : iterable) {
            total.add(detail::loop_item_object(item));
        }
    } else if constexpr (detail::has_iter_method<U>::value) {
        auto it = iter(iterable);
        while (true) {
            AnyObject item;
            try {
                item = it.__next__();
            } catch (const StopIteration&) {
                break;
            }
            total.add(item);
        }
    } else {
        static_assert(detail::always_false_v<U>, "pyish::sum requires an iterable");
    }
    return std::move(total).result();
}

inline str hex(const Int& value) {
    if (!value.is_small()) {
        return detail::unsupported_builtin<str>("hex");
    }
    std::ostringstream oss;
    oss << std::hex << std::nouppercase;
    const auto v = value.to_int64();
    if (v < 0) {
        oss << "-0x" << std::hex << -v;
    } else {
        oss << "0x" << std::hex << v;
    }
    return str(oss.str());
}

inline str oct(const Int& value) {
    if (!value.is_small()) {
        return detail::unsupported_builtin<str>("oct");
    }
    std::ostringstream oss;
    const auto v = value.to_int64();
    if (v < 0) {
        oss << "-0o" << std::oct << -v;
    } else {
        oss << "0o" << std::oct << v;
    }
    return str(oss.str());
}

inline str bin(const Int& value) {
    if (!value.is_small()) {
        return detail::unsupported_builtin<str>("bin");
    }
    auto v = value.to_int64();
    const bool negative = v < 0;
    std::uint64_t mag = negative ? static_cast<std::uint64_t>(-(v + 1)) + 1 : static_cast<std::uint64_t>(v);
    std::string digits;
    do {
        digits.push_back((mag & 1ULL) ? '1' : '0');
        mag >>= 1;
    } while (mag != 0);
    std::reverse(digits.begin(), digits.end());
    return str((negative ? "-0b" : "0b") + digits);
}

namespace detail {

inline std::optional<long long> slice_index_from_object(const AnyObject& value, const char* label) {
    if (value.is<NoneType>()) {
        return std::nullopt;
    }
    if (value.is<Int>()) {
        return value.as<Int>().to_int64();
    }
    if (value.is<Bool>()) {
        return value.as<Bool>().value() ? 1LL : 0LL;
    }
    throw TypeError(std::string("slice indices must be integers or None: ") + label);
}

} // namespace detail

template<typename T, typename>
inline Range range(T stop) {
    return Range(static_cast<long long>(stop));
}

template<typename T, typename U, typename>
inline Range range(T start, U stop) {
    return Range(static_cast<long long>(start), static_cast<long long>(stop));
}

template<typename T, typename U, typename V, typename>
inline Range range(T start, U stop, V step) {
    return Range(static_cast<long long>(start), static_cast<long long>(stop), static_cast<long long>(step));
}

inline Range range(const Int& stop) {
    return Range(stop);
}

inline Range range(const Int& start, const Int& stop) {
    return Range(start, stop);
}

inline Range range(const Int& start, const Int& stop, const Int& step) {
    return Range(start, stop, step);
}

inline Slice slice(AnyObject stop) {
    return Slice(detail::slice_index_from_object(stop, "stop"));
}

inline Slice slice(AnyObject start, AnyObject stop) {
    return Slice(
        detail::slice_index_from_object(start, "start"),
        detail::slice_index_from_object(stop, "stop"));
}

inline Slice slice(AnyObject start, AnyObject stop, AnyObject step) {
    return Slice(
        detail::slice_index_from_object(start, "start"),
        detail::slice_index_from_object(stop, "stop"),
        detail::slice_index_from_object(step, "step"));
}

template<typename T>
inline AnyIterator iter(const T& value) {
    using U = detail::remove_cvref_t<T>;
    if constexpr (detail::has_iter_method<U>::value) {
        return AnyIterator(value.__iter__());
    } else {
        static_assert(detail::always_false_v<U>, "pyish::iter requires an iterable");
    }
}

template<typename T>
inline AnyObject next(T& value) {
    using U = detail::remove_cvref_t<T>;
    if constexpr (detail::has_next_method<U>::value) {
        return AnyObject(value.__next__());
    } else {
        static_assert(detail::always_false_v<U>, "pyish::next requires an iterator");
    }
}

template<typename T>
inline ByteArray bytearray(const T& iterable) {
    ByteArray result;
    if constexpr (detail::has_begin_end_v<T>) {
        for (auto&& item : iterable) {
            result.append(detail::object_to_byte(detail::loop_item_object(item)));
        }
        return result;
    } else {
        auto iterator = iter(iterable);
        while (true) {
            try {
                result.append(detail::object_to_byte(iterator.__next__()));
            } catch (const StopIteration&) {
                return result;
            }
        }
    }
}

template<typename T>
inline Bytes bytes(const T& iterable) {
    return Bytes(bytearray(iterable).data());
}

template<typename T>
inline AnyIterator enumerate(const T& iterable, Int start) {
    return AnyIterator(detail::EnumerateIterator{iter(iterable), start.to_int64()});
}

template<typename T>
inline List list(const T& iterable) {
    return List(detail::collect_items(iterable));
}

template<typename T>
inline AnyIterator reversed(const T& value) {
    auto collected = detail::collect_items(value);
    std::reverse(collected.begin(), collected.end());
    return AnyIterator(detail::VectorIterator{std::move(collected), 0, "reversed"});
}

template<typename T>
inline List sorted(const T& iterable) {
    List result = list(iterable);
    result.sort();
    return result;
}

template<typename T>
inline Tuple tuple_(const T& iterable) {
    return Tuple(detail::collect_items(iterable));
}

template<typename... Iterables>
inline AnyIterator zip(const Iterables&... iterables) {
    std::vector<AnyIterator> iterators;
    iterators.reserve(sizeof...(Iterables));
    (iterators.push_back(iter(iterables)), ...);
    return AnyIterator(detail::ZipIterator{std::move(iterators)});
}

#define PYISH_UNSUPPORTED_BUILTIN(name, label) \
template<typename... Args> \
inline auto name(Args&&...) { return detail::unsupported_builtin<void>(label); }

PYISH_UNSUPPORTED_BUILTIN(breakpoint, "breakpoint")
PYISH_UNSUPPORTED_BUILTIN(compile, "compile")
PYISH_UNSUPPORTED_BUILTIN(complex_, "complex")
PYISH_UNSUPPORTED_BUILTIN(dict, "dict")
PYISH_UNSUPPORTED_BUILTIN(dir, "dir")
PYISH_UNSUPPORTED_BUILTIN(eval, "eval")
PYISH_UNSUPPORTED_BUILTIN(exec, "exec")
PYISH_UNSUPPORTED_BUILTIN(filter, "filter")
PYISH_UNSUPPORTED_BUILTIN(format, "format")
PYISH_UNSUPPORTED_BUILTIN(globals, "globals")
PYISH_UNSUPPORTED_BUILTIN(help, "help")
PYISH_UNSUPPORTED_BUILTIN(int_, "int")
PYISH_UNSUPPORTED_BUILTIN(locals, "locals")
PYISH_UNSUPPORTED_BUILTIN(map, "map")
PYISH_UNSUPPORTED_BUILTIN(memoryview, "memoryview")
PYISH_UNSUPPORTED_BUILTIN(object_, "object")
PYISH_UNSUPPORTED_BUILTIN(round, "round")
PYISH_UNSUPPORTED_BUILTIN(super_, "super")
PYISH_UNSUPPORTED_BUILTIN(import_, "__import__")

#undef PYISH_UNSUPPORTED_BUILTIN

} // namespace pyish
