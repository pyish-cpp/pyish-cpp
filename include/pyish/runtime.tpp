#pragma once

#include "pyish/detail/type_traits.h"
#include "pyish/exceptions.h"
#include "pyish/runtime.h"
#include <utility>

namespace pyish {

namespace runtime_detail {

template<typename T>
using remove_cvref_t = std::remove_cv_t<std::remove_reference_t<T>>;

template<typename T>
inline constexpr bool is_object_like_v =
    std::is_base_of_v<object<remove_cvref_t<T>>, remove_cvref_t<T>>;

template<typename T, typename = void>
struct has_runtime_getattr : std::false_type {};

template<typename T>
struct has_runtime_getattr<T, std::void_t<
    decltype(std::declval<const T&>().__getattr__(std::declval<const str&>()))
>> : std::true_type {};

template<typename T, typename = void>
struct has_runtime_setattr : std::false_type {};

template<typename T>
struct has_runtime_setattr<T, std::void_t<
    decltype(std::declval<T&>().__setattr__(std::declval<const str&>(), std::declval<const AnyObject&>()))
>> : std::true_type {};

template<typename T, typename = void>
struct has_runtime_delattr : std::false_type {};

template<typename T>
struct has_runtime_delattr<T, std::void_t<
    decltype(std::declval<T&>().__delattr__(std::declval<const str&>()))
>> : std::true_type {};

template<typename T>
struct callable_traits : callable_traits<decltype(&T::operator())> {};

template<typename Class, typename Return, typename Arg>
struct callable_traits<Return(Class::*)(Arg) const> {
    using arg_type = Arg;
};

template<typename Class, typename Return, typename Arg1, typename Arg2>
struct callable_traits<Return(Class::*)(Arg1, Arg2) const> {
    using arg_type = Arg1;
};

template<typename GetterFn>
using property_owner_t = remove_cvref_t<typename callable_traits<GetterFn>::arg_type>;

template<typename T, typename = void>
struct has_instance_dict : std::false_type {};

template<typename T>
struct has_instance_dict<T, std::enable_if_t<
    std::is_same_v<remove_cvref_t<decltype(std::declval<const T&>().__dict__)>, InstanceDict>
>> : std::true_type {};

template<typename T>
inline constexpr bool has_instance_dict_v = has_instance_dict<T>::value;

template<typename T>
inline const Dict* find_vars(const T& value) {
    if constexpr (has_instance_dict_v<T>) {
        return value.__dict__.find();
    } else {
        return nullptr;
    }
}

template<typename T>
inline std::string attribute_error_message(const T&, const str& name) {
    return "'" + detail::get_type_name(typeid(T)) + "' object has no attribute '" + name.utf8() + "'";
}

} // namespace runtime_detail

inline Type::Type()
    : index_(std::type_index(typeid(void))), name_("void") {}

inline Type::Type(std::type_index index, std::string name)
    : index_(index), name_(std::move(name)) {}

inline bool Type::is_subclass_of(const Type& other) const {
    return index_ == other.index_;
}

inline str Type::__repr__() const {
    return str("<class '") + str(name_) + str("'>");
}

inline str Type::__str__() const {
    return str(name_);
}

inline bool Type::__bool__() const {
    return true;
}

inline std::size_t Type::__hash__() const {
    return index_.hash_code();
}

inline bool Type::__eq__(const Type& other) const {
    return index_ == other.index_;
}

inline bool Type::__lt__(const Type& other) const {
    return name_ < other.name_;
}

inline Property::Property(Getter getter, Setter setter)
    : getter_(std::move(getter)), setter_(std::move(setter)) {}

template<typename GetterFn>
inline Property Property::make(GetterFn getter) {
    using Owner = runtime_detail::property_owner_t<GetterFn>;
    static_assert(runtime_detail::is_object_like_v<Owner>,
        "pyish::property getter must take an object-derived owner");
    return Property(
        [getter = std::move(getter)](const void* instance) -> AnyObject {
            return AnyObject(getter(*static_cast<const Owner*>(instance)));
        });
}

template<typename GetterFn, typename SetterFn>
inline Property Property::make(GetterFn getter, SetterFn setter) {
    using Owner = runtime_detail::property_owner_t<GetterFn>;
    static_assert(runtime_detail::is_object_like_v<Owner>,
        "pyish::property getter must take an object-derived owner");
    return Property(
        [getter = std::move(getter)](const void* instance) -> AnyObject {
            return AnyObject(getter(*static_cast<const Owner*>(instance)));
        },
        [setter = std::move(setter)](void* instance, const AnyObject& value) {
            setter(*static_cast<Owner*>(instance), value);
        });
}

inline AnyObject Property::__get__(const void* instance) const {
    if (!getter_) {
        throw AttributeError("unreadable attribute");
    }
    return getter_(instance);
}

inline void Property::__set__(void* instance, const AnyObject& value) const {
    if (!setter_) {
        throw AttributeError("can't set attribute");
    }
    setter_(instance, value);
}

inline bool Property::can_set() const noexcept {
    return static_cast<bool>(setter_);
}

inline str Property::__repr__() const {
    return str("<property>");
}

inline str Property::__str__() const {
    return str("<property>");
}

inline bool Property::__bool__() const {
    return true;
}

inline std::size_t Property::__hash__() const {
    return std::hash<const void*>{}(static_cast<const void*>(this));
}

inline bool Property::__eq__(const Property& other) const {
    return this == &other;
}

inline bool Property::__lt__(const Property& other) const {
    return this < &other;
}

inline StaticMethod::StaticMethod(AnyObject function)
    : function_(std::move(function)) {}

inline AnyObject StaticMethod::__get__() const {
    return function_;
}

inline str StaticMethod::__repr__() const {
    return str("<staticmethod>");
}

inline str StaticMethod::__str__() const {
    return str("<staticmethod>");
}

inline bool StaticMethod::__bool__() const {
    return true;
}

inline std::size_t StaticMethod::__hash__() const {
    return function_.hash();
}

inline bool StaticMethod::__eq__(const StaticMethod& other) const {
    return function_ == other.function_;
}

inline bool StaticMethod::__lt__(const StaticMethod& other) const {
    return function_ < other.function_;
}

inline ClassMethod::ClassMethod(AnyObject function)
    : function_(std::move(function)) {}

inline AnyObject ClassMethod::__get__() const {
    return function_;
}

inline str ClassMethod::__repr__() const {
    return str("<classmethod>");
}

inline str ClassMethod::__str__() const {
    return str("<classmethod>");
}

inline bool ClassMethod::__bool__() const {
    return true;
}

inline std::size_t ClassMethod::__hash__() const {
    return function_.hash();
}

inline bool ClassMethod::__eq__(const ClassMethod& other) const {
    return function_ == other.function_;
}

inline bool ClassMethod::__lt__(const ClassMethod& other) const {
    return function_ < other.function_;
}

template<typename T>
inline Dict vars(const T& value) {
    if constexpr (!runtime_detail::is_object_like_v<T>) {
        static_assert(runtime_detail::is_object_like_v<T>, "pyish::vars requires an object-derived type");
    } else {
        static_assert(runtime_detail::has_instance_dict_v<T>,
            "pyish::vars: this type has no attributes: declare a public member `pyish::InstanceDict __dict__;`");
        if (const Dict* found = runtime_detail::find_vars(value)) {
            return found->copy();
        }
        return Dict();
    }
}

template<typename T, typename Name>
inline AnyObject getattr(const T& value, Name&& name) {
    if constexpr (!runtime_detail::is_object_like_v<T>) {
        static_assert(runtime_detail::is_object_like_v<T>, "pyish::getattr requires an object-derived type");
    } else {
        const str attr_name(std::forward<Name>(name));
        if constexpr (runtime_detail::has_runtime_getattr<T>::value) {
            return value.__getattr__(attr_name);
        } else {
            if (const Dict* found = runtime_detail::find_vars(value)) {
                if (found->contains(attr_name)) {
                    const AnyObject& stored = found->at(attr_name);
                    if (stored.is<Property>()) {
                        return stored.as<Property>().__get__(static_cast<const void*>(&value));
                    }
                    if (stored.is<StaticMethod>()) {
                        return stored.as<StaticMethod>().__get__();
                    }
                    if (stored.is<ClassMethod>()) {
                        return stored.as<ClassMethod>().__get__();
                    }
                    return stored;
                }
            }
            throw AttributeError(runtime_detail::attribute_error_message(value, attr_name));
        }
    }
}

template<typename T, typename Name>
inline AnyObject getattr(const T& value, Name&& name, AnyObject default_value) {
    try {
        return getattr(value, std::forward<Name>(name));
    } catch (const AttributeError&) {
        return default_value;
    }
}

template<typename T, typename Name>
inline Bool hasattr(const T& value, Name&& name) {
    try {
        (void)getattr(value, std::forward<Name>(name));
        return Bool(true);
    } catch (const AttributeError&) {
        return Bool(false);
    }
}

template<typename T, typename Name>
inline void setattr(T& value, Name&& name, AnyObject attr) {
    if constexpr (!runtime_detail::is_object_like_v<T>) {
        static_assert(runtime_detail::is_object_like_v<T>, "pyish::setattr requires an object-derived type");
    } else {
        const str attr_name(std::forward<Name>(name));
        if constexpr (runtime_detail::has_runtime_setattr<T>::value) {
            value.__setattr__(attr_name, attr);
        } else if constexpr (!runtime_detail::has_instance_dict_v<T>) {
            static_assert(runtime_detail::has_instance_dict_v<T>,
                "pyish::setattr: this type has no attributes: declare a public member `pyish::InstanceDict __dict__;`");
        } else {
            Dict& attributes = value.__dict__.ensure();
            if (attributes.contains(attr_name)) {
                // Copy the property: its setter may replace attributes, including this one.
                const AnyObject stored = attributes.at(attr_name);
                if (stored.is<Property>()) {
                    stored.as<Property>().__set__(static_cast<void*>(&value), attr);
                    return;
                }
            }
            attributes.set(attr_name, std::move(attr));
        }
    }
}

template<typename T, typename Name>
inline void delattr(T& value, Name&& name) {
    if constexpr (!runtime_detail::is_object_like_v<T>) {
        static_assert(runtime_detail::is_object_like_v<T>, "pyish::delattr requires an object-derived type");
    } else {
        const str attr_name(std::forward<Name>(name));
        if constexpr (runtime_detail::has_runtime_delattr<T>::value) {
            value.__delattr__(attr_name);
        } else if constexpr (!runtime_detail::has_instance_dict_v<T>) {
            static_assert(runtime_detail::has_instance_dict_v<T>,
                "pyish::delattr: this type has no attributes: declare a public member `pyish::InstanceDict __dict__;`");
        } else {
            Dict* attributes = value.__dict__.find();
            if (attributes == nullptr || !attributes->erase(attr_name)) {
                throw AttributeError(runtime_detail::attribute_error_message(value, attr_name));
            }
        }
    }
}

template<typename T>
inline Type type_(const T& value) {
    using U = runtime_detail::remove_cvref_t<T>;
    if constexpr (std::is_same_v<U, AnyObject>) {
        return Type(value.type_index(), value.type_name());
    } else {
        static_assert(runtime_detail::is_object_like_v<U>, "pyish::type_ requires an object-derived type");
        return Type::of<U>();
    }
}

inline Bool issubclass(const Type& lhs, const Type& rhs) {
    return Bool(lhs.is_subclass_of(rhs));
}

template<typename T>
inline Bool isinstance(const T& value, const Type& typeinfo) {
    return Bool(type_(value).is_subclass_of(typeinfo));
}

template<typename T>
inline Bool callable(const T& value) {
    using U = runtime_detail::remove_cvref_t<T>;
    if constexpr (std::is_same_v<U, AnyObject>) {
        return Bool(value.callable());
    } else if constexpr (detail::has_call_v<U>) {
        return Bool(true);
    } else if constexpr (std::is_same_v<U, StaticMethod> || std::is_same_v<U, ClassMethod>) {
        return Bool(true);
    } else {
        return Bool(false);
    }
}

template<typename Getter>
inline Property property(Getter getter) {
    return Property::make(std::move(getter));
}

template<typename Getter, typename Setter>
inline Property property(Getter getter, Setter setter) {
    return Property::make(std::move(getter), std::move(setter));
}

} // namespace pyish
