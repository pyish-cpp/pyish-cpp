#pragma once

#include "pyish/builtins/any_object.h"
#include "pyish/builtins/dict.h"
#include "pyish/detail/box.h"
#include "pyish/object.h"
#include "pyish/str.h"
#include <functional>
#include <string>
#include <typeindex>
#include <type_traits>

namespace pyish {

// Per-object attribute storage for setattr, getattr, delattr and vars. A type opts in by
// declaring a public member `pyish::InstanceDict __dict__;`, as a Python class instance has
// a __dict__ and a builtin such as int does not. It is one null pointer until the first
// attribute is set. The attributes belong to the object: a copy gets its own copy of them,
// a move takes them along, and they are destroyed with the object.
class InstanceDict {
public:
    const Dict* find() const noexcept { return dict_.has_value() ? &*dict_ : nullptr; }
    Dict* find() noexcept { return dict_.has_value() ? &*dict_ : nullptr; }

    Dict& ensure() {
        if (!dict_.has_value()) {
            dict_ = Dict();
        }
        return *dict_;
    }

private:
    detail::deep_box<Dict> dict_;
};

class Type : public object<Type> {
public:
    Type();
    Type(std::type_index index, std::string name);

    template<typename T>
    static Type of() {
        using U = std::remove_cv_t<std::remove_reference_t<T>>;
        return Type(std::type_index(typeid(U)), detail::get_type_name(typeid(U)));
    }

    const std::string& name() const noexcept { return name_; }
    bool is_subclass_of(const Type& other) const;

    str __repr__() const;
    str __str__() const;
    bool __bool__() const;
    std::size_t __hash__() const;
    bool __eq__(const Type& other) const;
    bool __lt__(const Type& other) const;

private:
    std::type_index index_;
    std::string name_;
};

class Property : public object<Property> {
public:
    using Getter = std::function<AnyObject(const void*)>;
    using Setter = std::function<void(void*, const AnyObject&)>;

    Property() = default;
    Property(Getter getter, Setter setter = {});

    template<typename GetterFn>
    static Property make(GetterFn getter);

    template<typename GetterFn, typename SetterFn>
    static Property make(GetterFn getter, SetterFn setter);

    AnyObject __get__(const void* instance) const;
    void __set__(void* instance, const AnyObject& value) const;
    bool can_set() const noexcept;

    str __repr__() const;
    str __str__() const;
    bool __bool__() const;
    std::size_t __hash__() const;
    bool __eq__(const Property& other) const;
    bool __lt__(const Property& other) const;

private:
    Getter getter_{};
    Setter setter_{};
};

class StaticMethod : public object<StaticMethod> {
public:
    StaticMethod() = default;
    explicit StaticMethod(AnyObject function);

    AnyObject __get__() const;

    str __repr__() const;
    str __str__() const;
    bool __bool__() const;
    std::size_t __hash__() const;
    bool __eq__(const StaticMethod& other) const;
    bool __lt__(const StaticMethod& other) const;

private:
    AnyObject function_{};
};

class ClassMethod : public object<ClassMethod> {
public:
    ClassMethod() = default;
    explicit ClassMethod(AnyObject function);

    AnyObject __get__() const;

    str __repr__() const;
    str __str__() const;
    bool __bool__() const;
    std::size_t __hash__() const;
    bool __eq__(const ClassMethod& other) const;
    bool __lt__(const ClassMethod& other) const;

private:
    AnyObject function_{};
};

template<typename T>
Dict vars(const T& value);

template<typename T, typename Name>
AnyObject getattr(const T& value, Name&& name);

template<typename T, typename Name>
AnyObject getattr(const T& value, Name&& name, AnyObject default_value);

template<typename T, typename Name>
Bool hasattr(const T& value, Name&& name);

template<typename T, typename Name>
void setattr(T& value, Name&& name, AnyObject attr);

template<typename T, typename Name>
void delattr(T& value, Name&& name);

template<typename T>
Type type_(const T& value);

Bool issubclass(const Type& lhs, const Type& rhs);

template<typename T>
Bool isinstance(const T& value, const Type& typeinfo);

template<typename T>
Bool callable(const T& value);

template<typename Getter>
Property property(Getter getter);

template<typename Getter, typename Setter>
Property property(Getter getter, Setter setter);

inline StaticMethod staticmethod(AnyObject function) {
    return StaticMethod(std::move(function));
}

inline ClassMethod classmethod(AnyObject function) {
    return ClassMethod(std::move(function));
}

} // namespace pyish

#include "pyish/runtime.tpp"
