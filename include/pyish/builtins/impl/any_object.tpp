#include "pyish/builtins/any_object.h"
#include <cmath>
#include <cstdint>

namespace pyish {

inline AnyObject::AnyObject(const NoneType& value)
    : value_(std::in_place_index<NoneIndex>, value) {}

inline AnyObject::AnyObject(NoneType&& value)
    : value_(std::in_place_index<NoneIndex>, std::move(value)) {}

inline AnyObject::AnyObject(const Bool& value)
    : value_(std::in_place_index<BoolIndex>, value) {}

inline AnyObject::AnyObject(Bool&& value)
    : value_(std::in_place_index<BoolIndex>, std::move(value)) {}

inline AnyObject::AnyObject(const Int& value)
    : value_(std::in_place_index<IntIndex>, value) {}

inline AnyObject::AnyObject(Int&& value)
    : value_(std::in_place_index<IntIndex>, std::move(value)) {}

inline AnyObject::AnyObject(const Float& value)
    : value_(std::in_place_index<FloatIndex>, value) {}

inline AnyObject::AnyObject(Float&& value)
    : value_(std::in_place_index<FloatIndex>, std::move(value)) {}

inline AnyObject::AnyObject(const str& value)
    : value_(std::in_place_index<StrIndex>, value) {}

inline AnyObject::AnyObject(str&& value)
    : value_(std::in_place_index<StrIndex>, std::move(value)) {}

inline AnyObject::AnyObject(bool value)
    : AnyObject(Bool(value)) {}

inline AnyObject::AnyObject(const char* value)
    : AnyObject(str(value)) {}

inline AnyObject::AnyObject(const char* value, std::size_t length)
    : AnyObject(str(value, length)) {}

inline AnyObject::AnyObject(const std::string& value)
    : AnyObject(str(value)) {}

inline AnyObject::AnyObject(std::string_view value)
    : AnyObject(str(value)) {}

inline const AnyObject::concept_t* AnyObject::heap_() const noexcept {
    const heap_ptr* p = std::get_if<HeapIndex>(&value_);
    return p ? p->get() : nullptr;
}

inline void AnyObject::throw_type_mismatch_() {
    throw TypeError("AnyObject: requested type does not match stored value");
}

template<typename T>
inline bool AnyObject::is() const {
    if constexpr (std::is_same_v<T, NoneType>) {
        return value_.index() == NoneIndex;
    } else if constexpr (std::is_same_v<T, Bool>) {
        return value_.index() == BoolIndex;
    } else if constexpr (std::is_same_v<T, Int>) {
        return value_.index() == IntIndex;
    } else if constexpr (std::is_same_v<T, Float>) {
        return value_.index() == FloatIndex;
    } else if constexpr (std::is_same_v<T, str>) {
        return value_.index() == StrIndex;
    } else if constexpr (heap_kind_of<T>() != HeapKind::Other) {
        const concept_t* h = heap_();
        return h && h->kind == heap_kind_of<T>();
    } else {
        return dynamic_cast<const model<T>*>(heap_()) != nullptr;
    }
}

template<typename T>
inline const T& AnyObject::as() const {
    if constexpr (std::is_same_v<T, NoneType>) {
        if (auto p = std::get_if<NoneIndex>(&value_)) return *p;
    } else if constexpr (std::is_same_v<T, Bool>) {
        if (auto p = std::get_if<BoolIndex>(&value_)) return *p;
    } else if constexpr (std::is_same_v<T, Int>) {
        if (auto p = std::get_if<IntIndex>(&value_)) return *p;
    } else if constexpr (std::is_same_v<T, Float>) {
        if (auto p = std::get_if<FloatIndex>(&value_)) return *p;
    } else if constexpr (std::is_same_v<T, str>) {
        if (auto p = std::get_if<StrIndex>(&value_)) return *p;
    } else if constexpr (heap_kind_of<T>() != HeapKind::Other) {
        const concept_t* h = heap_();
        if (h && h->kind == heap_kind_of<T>()) {
            return static_cast<const model<T>*>(h)->value;
        }
    } else {
        if (auto p = dynamic_cast<const model<T>*>(heap_())) return p->value;
    }
    throw_type_mismatch_();
}

inline str AnyObject::__repr__() const {
    switch (value_.index()) {
        case NoneIndex: return std::get<NoneIndex>(value_).repr();
        case BoolIndex: return std::get<BoolIndex>(value_).repr();
        case IntIndex: return std::get<IntIndex>(value_).repr();
        case FloatIndex: return std::get<FloatIndex>(value_).repr();
        case StrIndex: return std::get<StrIndex>(value_).repr();
        case HeapIndex: return heap_()->repr();
    }
    return str("<invalid AnyObject>");
}

inline str AnyObject::__str__() const {
    switch (value_.index()) {
        case NoneIndex: return std::get<NoneIndex>(value_).to_str();
        case BoolIndex: return std::get<BoolIndex>(value_).to_str();
        case IntIndex: return std::get<IntIndex>(value_).to_str();
        case FloatIndex: return std::get<FloatIndex>(value_).to_str();
        case StrIndex: return std::get<StrIndex>(value_).to_str();
        case HeapIndex: return heap_()->str_();
    }
    return str("<invalid AnyObject>");
}

inline bool AnyObject::__bool__() const {
    switch (value_.index()) {
        case NoneIndex: return std::get<NoneIndex>(value_).is_true();
        case BoolIndex: return std::get<BoolIndex>(value_).is_true();
        case IntIndex: return std::get<IntIndex>(value_).is_true();
        case FloatIndex: return std::get<FloatIndex>(value_).is_true();
        case StrIndex: return std::get<StrIndex>(value_).is_true();
        case HeapIndex: return heap_()->truthy();
    }
    return false;
}

namespace detail {

// An integral double as an exact Int: its 53-bit mantissa shifted by its exponent.
inline Int int_from_integral_double(double f) {
    int e;
    const double m = std::frexp(f, &e);  // f = m * 2**e, 0.5 <= |m| < 1
    Int result(static_cast<long long>(std::ldexp(m, 53)));
    e -= 53;
    for (; e >= 32; e -= 32) result = result * Int(1LL << 32);
    if (e > 0) result = result * Int(1LL << e);
    return result;
}

// Compares an int with a float exactly, as CPython's float_richcompare: -1, 0 or 1, or 2 if
// f is NaN (unordered).
inline int compare_int_float(const Int& i, double f) {
    if (std::isnan(f)) return 2;
    if (std::isinf(f)) return f > 0 ? -1 : 1;
    std::int64_t v;
    if (i.fits_int64(v)) {
        constexpr std::int64_t exact = std::int64_t(1) << 53;
        if (v > -exact && v < exact) {
            const double d = static_cast<double>(v);
            return d < f ? -1 : (d > f ? 1 : 0);
        }
        if (f >= 9223372036854775808.0) return -1;
        if (f < -9223372036854775808.0) return 1;
        const double whole = std::floor(f);
        const std::int64_t w = static_cast<std::int64_t>(whole);
        if (v != w) return v < w ? -1 : 1;
        return f > whole ? -1 : 0;
    }
    // |i| >= 2**63: past every double of smaller magnitude, and those beyond are integers.
    const bool i_negative = i < Int(0);
    if (std::fabs(f) < 9223372036854775808.0) return i_negative ? -1 : 1;
    const Int fi = int_from_integral_double(f);
    return i < fi ? -1 : (fi < i ? 1 : 0);
}

} // namespace detail

inline std::size_t AnyObject::__hash__() const {
    switch (value_.index()) {
        case NoneIndex: return std::get<NoneIndex>(value_).hash();
        case BoolIndex: return std::get<BoolIndex>(value_).hash();
        case IntIndex: return std::get<IntIndex>(value_).hash();
        case FloatIndex: return std::get<FloatIndex>(value_).hash();
        case StrIndex: return std::get<StrIndex>(value_).hash();
        case HeapIndex: return heap_()->hash();
    }
    return 0;
}

inline bool AnyObject::__eq__(const AnyObject& other) const {
    if (value_.index() != other.value_.index()) {
        // Numbers of different types compare by value, as in Python: 1 == 1.0 == True.
        if (is_number_(value_.index()) && is_number_(other.value_.index())) {
            return compare_numbers_(*this, other) == 0;
        }
        return false;
    }
    switch (value_.index()) {
        case NoneIndex: return true;
        case BoolIndex: return std::get<BoolIndex>(value_) == std::get<BoolIndex>(other.value_);
        case IntIndex: return std::get<IntIndex>(value_) == std::get<IntIndex>(other.value_);
        case FloatIndex: return std::get<FloatIndex>(value_) == std::get<FloatIndex>(other.value_);
        case StrIndex: return std::get<StrIndex>(value_) == std::get<StrIndex>(other.value_);
        case HeapIndex: {
            const concept_t* lhs = heap_();
            const concept_t* rhs = other.heap_();
            return lhs == rhs || lhs->equals(*rhs);
        }
    }
    return false;
}

inline bool AnyObject::__lt__(const AnyObject& other) const {
    if (value_.index() != other.value_.index()) {
        if (is_number_(value_.index()) && is_number_(other.value_.index())) {
            return compare_numbers_(*this, other) == -1;
        }
        throw_not_orderable_(*this, other);
    }
    switch (value_.index()) {
        case NoneIndex: return false;
        case BoolIndex: return std::get<BoolIndex>(value_) < std::get<BoolIndex>(other.value_);
        case IntIndex: return std::get<IntIndex>(value_) < std::get<IntIndex>(other.value_);
        case FloatIndex: return std::get<FloatIndex>(value_) < std::get<FloatIndex>(other.value_);
        case StrIndex: return std::get<StrIndex>(value_) < std::get<StrIndex>(other.value_);
        case HeapIndex: {
            const concept_t* lhs = heap_();
            const concept_t* rhs = other.heap_();
            if (lhs->type() != rhs->type()) throw_not_orderable_(*this, other);
            return lhs->less(*rhs);
        }
    }
    return false;
}

inline void AnyObject::throw_not_orderable_(const AnyObject& a, const AnyObject& b) {
    throw TypeError("'<' not supported between instances of '" + detail::python_type_name(a) +
        "' and '" + detail::python_type_name(b) + "'");
}

inline int AnyObject::compare_numbers_(const AnyObject& a, const AnyObject& b) {
    // An int view of a bool or int; floats compare with ints exactly.
    auto as_int = [](const AnyObject& v) -> Int {
        return v.value_.index() == BoolIndex ? Int(std::get<BoolIndex>(v.value_).value() ? 1 : 0)
                                             : std::get<IntIndex>(v.value_);
    };
    const bool a_float = a.value_.index() == FloatIndex;
    const bool b_float = b.value_.index() == FloatIndex;
    if (a_float && b_float) {
        const double x = std::get<FloatIndex>(a.value_).value();
        const double y = std::get<FloatIndex>(b.value_).value();
        if (std::isnan(x) || std::isnan(y)) return 2;
        return x < y ? -1 : (x > y ? 1 : 0);
    }
    if (a_float) {
        const int c = detail::compare_int_float(as_int(b), std::get<FloatIndex>(a.value_).value());
        return c == 2 ? 2 : -c;
    }
    if (b_float) {
        return detail::compare_int_float(as_int(a), std::get<FloatIndex>(b.value_).value());
    }
    const Int x = as_int(a);
    const Int y = as_int(b);
    return x < y ? -1 : (y < x ? 1 : 0);
}

inline std::type_index AnyObject::type_index() const {
    switch (value_.index()) {
        case NoneIndex: return std::type_index(typeid(NoneType));
        case BoolIndex: return std::type_index(typeid(Bool));
        case IntIndex: return std::type_index(typeid(Int));
        case FloatIndex: return std::type_index(typeid(Float));
        case StrIndex: return std::type_index(typeid(str));
        case HeapIndex: return heap_()->type();
    }
    return std::type_index(typeid(void));
}

inline std::string AnyObject::type_name() const {
    switch (value_.index()) {
        case NoneIndex: return detail::get_type_name(typeid(NoneType));
        case BoolIndex: return detail::get_type_name(typeid(Bool));
        case IntIndex: return detail::get_type_name(typeid(Int));
        case FloatIndex: return detail::get_type_name(typeid(Float));
        case StrIndex: return detail::get_type_name(typeid(str));
        case HeapIndex: return heap_()->type_name();
    }
    return "void";
}

inline bool AnyObject::callable() const {
    const concept_t* h = heap_();
    return h && h->callable();
}

} // namespace pyish
