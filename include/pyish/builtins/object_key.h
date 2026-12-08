#pragma once

#include "pyish/builtins/any_object.h"
#include "pyish/object.h"

namespace pyish {

class ObjectKey : public object<ObjectKey> {
public:
    ObjectKey() = default;
    explicit ObjectKey(AnyObject&& value);
    explicit ObjectKey(const AnyObject& value);

    ObjectKey(const NoneType& value);
    ObjectKey(const Bool& value);
    ObjectKey(const Int& value);
    ObjectKey(const Float& value);
    ObjectKey(const str& value);
    ObjectKey(str&& value);
    ObjectKey(bool value);
    ObjectKey(const char* value);
    ObjectKey(const char* value, std::size_t length);
    ObjectKey(const std::string& value);
    ObjectKey(std::string&& value);
    ObjectKey(std::string_view value);

    template<typename T,
        typename U = std::remove_cv_t<std::remove_reference_t<T>>,
        typename = std::enable_if_t<
            (std::is_integral_v<U> && !std::is_same_v<U, bool>) ||
            std::is_floating_point_v<U> ||
            (
                std::is_base_of_v<object<U>, U> &&
                !std::is_same_v<U, ObjectKey> &&
                !std::is_same_v<U, AnyObject> &&
                !std::is_same_v<U, NoneType> &&
                !std::is_same_v<U, Bool> &&
                !std::is_same_v<U, Int> &&
                !std::is_same_v<U, Float> &&
                !std::is_same_v<U, str>
            )
        >>
    ObjectKey(T&& value) : ObjectKey(AnyObject(std::forward<T>(value))) {}

    const AnyObject& value() const noexcept { return value_; }
    std::size_t hash_value() const noexcept { return hash_; }

    str __repr__() const;
    str __str__() const;
    bool __bool__() const;
    std::size_t __hash__() const;
    bool __eq__(const ObjectKey& other) const;
    bool __lt__(const ObjectKey& other) const;

private:
    AnyObject value_{};
    std::size_t hash_ = 0;
};

bool is_hashable(const AnyObject& value);

template<typename T,
    typename U = std::remove_cv_t<std::remove_reference_t<T>>,
    typename = std::enable_if_t<!std::is_same_v<U, AnyObject>>>
bool is_hashable(T&& value) {
    return is_hashable(AnyObject(std::forward<T>(value)));
}

} // namespace pyish

#include <pyish/builtins/impl/object_key.tpp>
