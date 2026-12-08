#pragma once

#include "pyish/builtins/bool.h"
#include "pyish/builtins/float.h"
#include "pyish/builtins/int.h"
#include "pyish/exceptions.h"
#include "pyish/none.h"
#include "pyish/object.h"
#include "pyish/str.h"
#include <memory>
#include <string>
#include <type_traits>
#include <typeindex>
#include <utility>
#include <variant>
#include <vector>
#include <cstdint>

namespace pyish {

class List;
class Tuple;
class Dict;

// A dynamically-typed Python value.
//
// Scalars (None, bool, int, float, str) are stored inline. Everything else lives in an
// immutable, reference-counted heap node, so copying an AnyObject that holds a List or
// Dict is a refcount bump rather than a deep copy. Nothing can mutate a value through an
// AnyObject (as<T>() is const), so sharing preserves value semantics.
class AnyObject : public object<AnyObject> {
public:
    AnyObject() noexcept = default;
    AnyObject(const AnyObject& other) = default;
    AnyObject(AnyObject&& other) noexcept = default;
    AnyObject& operator=(const AnyObject& other) = default;
    AnyObject& operator=(AnyObject&& other) noexcept = default;
    ~AnyObject() = default;

    AnyObject(const NoneType& value);
    AnyObject(NoneType&& value);
    AnyObject(const Bool& value);
    AnyObject(Bool&& value);
    AnyObject(const Int& value);
    AnyObject(Int&& value);
    AnyObject(const Float& value);
    AnyObject(Float&& value);
    AnyObject(const str& value);
    AnyObject(str&& value);

    AnyObject(bool value);

    template<typename T,
        typename U = std::remove_cv_t<std::remove_reference_t<T>>,
        typename = std::enable_if_t<
            std::is_integral_v<U> &&
            !std::is_same_v<U, bool>
        >>
    AnyObject(T value) : AnyObject(Int(static_cast<long long>(value))) {}

    template<typename T,
        typename U = std::remove_cv_t<std::remove_reference_t<T>>,
        typename = std::enable_if_t<std::is_floating_point_v<U>>,
        typename = void>
    AnyObject(T value) : AnyObject(Float(static_cast<double>(value))) {}

    AnyObject(const char* value);
    AnyObject(const char* value, std::size_t length);
    AnyObject(const std::string& value);
    AnyObject(std::string_view value);

    template<typename T,
        typename U = std::remove_cv_t<std::remove_reference_t<T>>,
        typename = std::enable_if_t<
            std::is_base_of_v<object<U>, U> &&
            !std::is_same_v<U, AnyObject> &&
            !std::is_same_v<U, NoneType> &&
            !std::is_same_v<U, Bool> &&
            !std::is_same_v<U, Int> &&
            !std::is_same_v<U, Float> &&
            !std::is_same_v<U, str>
        >,
        typename = void,
        typename = void>
    AnyObject(T&& value)
        : value_(std::in_place_index<HeapIndex>,
                 std::make_shared<const model<U>>(std::forward<T>(value))) {}

    template<typename T>
    bool is() const;

    template<typename T>
    const T& as() const;

    str __repr__() const;
    str __str__() const;
    bool __bool__() const;
    std::size_t __hash__() const;
    bool __eq__(const AnyObject& other) const;
    bool __lt__(const AnyObject& other) const;
    std::type_index type_index() const;
    std::string type_name() const;
    bool callable() const;

private:
    // Kinds of heap values that get a fast (non-RTTI) type check.
    enum class HeapKind : std::uint8_t {
        List,
        Tuple,
        Dict,
        Other,
    };

    template<typename T>
    static constexpr HeapKind heap_kind_of() noexcept {
        if constexpr (std::is_same_v<T, List>) {
            return HeapKind::List;
        } else if constexpr (std::is_same_v<T, Tuple>) {
            return HeapKind::Tuple;
        } else if constexpr (std::is_same_v<T, Dict>) {
            return HeapKind::Dict;
        } else {
            return HeapKind::Other;
        }
    }

    struct concept_t {
        explicit concept_t(HeapKind k) noexcept : kind(k) {}
        virtual ~concept_t() = default;
        virtual str repr() const = 0;
        virtual str str_() const = 0;
        virtual bool truthy() const = 0;
        virtual std::size_t hash() const = 0;
        virtual bool equals(const concept_t& other) const = 0;
        virtual bool less(const concept_t& other) const = 0;
        virtual std::type_index type() const = 0;
        virtual std::string type_name() const = 0;
        virtual bool callable() const = 0;

        const HeapKind kind;
    };

    template<typename T>
    struct model final : concept_t {
        T value;

        template<typename A>
        explicit model(A&& v) : concept_t(heap_kind_of<T>()), value(std::forward<A>(v)) {}

        str repr() const override { return value.repr(); }
        str str_() const override { return value.to_str(); }
        bool truthy() const override { return value.is_true(); }
        std::size_t hash() const override { return value.hash(); }

        bool equals(const concept_t& other) const override {
            if (auto rhs = dynamic_cast<const model<T>*>(&other)) {
                return value == rhs->value;
            }
            return false;
        }

        bool less(const concept_t& other) const override {
            if (auto rhs = dynamic_cast<const model<T>*>(&other)) {
                return value < rhs->value;
            }
            return type() < other.type();
        }

        std::type_index type() const override {
            return std::type_index(typeid(T));
        }

        std::string type_name() const override {
            return detail::get_type_name(typeid(T));
        }

        bool callable() const override {
            return detail::has_call_v<T>;
        }
    };

    using heap_ptr = std::shared_ptr<const concept_t>;

    // Variant indices; the order also defines cross-type ordering in __lt__.
    static constexpr std::size_t NoneIndex = 0;
    static constexpr std::size_t BoolIndex = 1;
    static constexpr std::size_t IntIndex = 2;
    static constexpr std::size_t FloatIndex = 3;
    static constexpr std::size_t StrIndex = 4;
    static constexpr std::size_t HeapIndex = 5;

    const concept_t* heap_() const noexcept;

    static constexpr bool is_number_(std::size_t index) noexcept {
        return index == BoolIndex || index == IntIndex || index == FloatIndex;
    }
    // -1, 0 or 1 as a is less than, equal to or greater than b; 2 if unordered (a NaN).
    static int compare_numbers_(const AnyObject& a, const AnyObject& b);
    // Python's TypeError for a < b between types that do not order (str and int, ...).
    [[noreturn]] static void throw_not_orderable_(const AnyObject& a, const AnyObject& b);

    [[noreturn]] static void throw_type_mismatch_();

    std::variant<NoneType, Bool, Int, Float, str, heap_ptr> value_;
};

namespace detail {

// An element of a List{...} or Tuple{...} literal: it refers to the argument as written, so the
// container builds each AnyObject straight from it (moving a temporary) instead of copying it
// out of an initializer_list<AnyObject>, whose elements are const. The arguments outlive the
// container's constructor, since they live to the end of the full expression.
class any_arg {
public:
    template<typename T,
        typename U = std::remove_cv_t<std::remove_reference_t<T>>,
        typename = std::enable_if_t<!std::is_same_v<U, any_arg> && std::is_convertible_v<T&&, AnyObject>>>
    any_arg(T&& value) noexcept
        : ptr_(const_cast<void*>(static_cast<const void*>(std::addressof(value)))),
          append_(&append_from<std::remove_reference_t<T>, std::is_rvalue_reference_v<T&&>>) {}

    // Appends the AnyObject for this argument to items, built in place.
    void append_to(std::vector<AnyObject>& items) const { append_(ptr_, items); }

private:
    template<typename V, bool Move>
    static void append_from(void* p, std::vector<AnyObject>& items) {
        if constexpr (Move && !std::is_const_v<V>) {
            items.emplace_back(std::move(*static_cast<V*>(p)));
        } else {
            items.emplace_back(*static_cast<const V*>(p));
        }
    }

    void* ptr_;
    void (*append_)(void*, std::vector<AnyObject>&);
};

} // namespace detail

} // namespace pyish

#include <pyish/builtins/impl/any_object.tpp>
