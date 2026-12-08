#pragma once

#include <pyish/builtins/any_object.h>
#include <pyish/builtins/any_iterator.h>
#include <pyish/builtins/bool.h>
#include <pyish/builtins/bytes.h>
#include <pyish/builtins/dict.h>
#include <pyish/builtins/float.h>
#include <pyish/builtins/int.h>
#include <pyish/builtins/list.h>
#include <pyish/builtins/range.h>
#include <pyish/builtins/set.h>
#include <pyish/builtins/slice.h>
#include <pyish/builtins/tuple.h>
#include <pyish/detail/type_traits.h>
#include <pyish/exceptions.h>
#include <pyish/none.h>
#include <pyish/object.h>
#include <pyish/runtime.h>
#include <pyish/str.h>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace pyish {

class Unsupported : public NotImplementedError {
public:
    explicit Unsupported(const std::string& name);
};

str repr(const NoneType& value);
str repr(const str& value);
str repr(const Bool& value);
str repr(const Int& value);
str repr(const Float& value);
str repr(const Dict& value);
str repr(const List& value);
str repr(const Tuple& value);

template<typename T>
str repr(const T& value);

template<typename T>
str ascii(const T& value);

template<typename T>
auto abs(const T& value);

Bool bool_(const NoneType&);

template<typename T>
Bool bool_(const T& value);

template<typename T>
Int len(const T& value);

template<typename T>
Int hash(const T& value);

template<typename T>
Int id(const T& value);

str chr(int code);
str chr(const Int& value);
Int ord(const str& value);

std::pair<Int, Int> divmod(const Int& lhs, const Int& rhs);
std::pair<Float, Float> divmod(const Float& lhs, const Float& rhs);

Int pow(const Int& base, int exponent);
Float pow(const Float& base, const Float& exponent);

template<typename T>
Bool all(const std::vector<T>& values);

template<typename T>
Bool all(const T& iterable);

template<typename T>
Bool any(const std::vector<T>& values);

template<typename T>
Bool any(const T& iterable);

template<typename T>
T min(const std::vector<T>& values);

template<typename T>
AnyObject min(const T& iterable);

template<typename T>
T max(const std::vector<T>& values);

template<typename T>
AnyObject max(const T& iterable);

template<typename T>
T sum(const std::vector<T>& values, T start = T{});

template<typename T>
AnyObject sum(const T& iterable, AnyObject start = AnyObject(Int(0)));

str hex(const Int& value);
str oct(const Int& value);
str bin(const Int& value);

template<typename T,
    typename = std::enable_if_t<std::is_integral_v<std::remove_cv_t<std::remove_reference_t<T>>>>>
Range range(T stop);

template<typename T, typename U,
    typename = std::enable_if_t<
        std::is_integral_v<std::remove_cv_t<std::remove_reference_t<T>>> &&
        std::is_integral_v<std::remove_cv_t<std::remove_reference_t<U>>>
    >>
Range range(T start, U stop);

template<typename T, typename U, typename V,
    typename = std::enable_if_t<
        std::is_integral_v<std::remove_cv_t<std::remove_reference_t<T>>> &&
        std::is_integral_v<std::remove_cv_t<std::remove_reference_t<U>>> &&
        std::is_integral_v<std::remove_cv_t<std::remove_reference_t<V>>>
    >>
Range range(T start, U stop, V step);

Range range(const Int& stop);
Range range(const Int& start, const Int& stop);
Range range(const Int& start, const Int& stop, const Int& step);

Slice slice(AnyObject stop);
Slice slice(AnyObject start, AnyObject stop);
Slice slice(AnyObject start, AnyObject stop, AnyObject step);

template<typename... Args>
auto breakpoint(Args&&...);
inline ByteArray bytearray() { return ByteArray(); }
inline ByteArray bytearray(const Bytes& value) { return ByteArray(value); }
inline ByteArray bytearray(std::string value) { return ByteArray(std::move(value)); }
template<typename T>
ByteArray bytearray(const T& iterable);
inline Bytes bytes() { return Bytes(); }
inline Bytes bytes(const ByteArray& value) { return Bytes(value.data()); }
inline Bytes bytes(std::string value) { return Bytes(std::move(value)); }
template<typename T>
Bytes bytes(const T& iterable);
template<typename... Args>
auto compile(Args&&...);
template<typename... Args>
auto complex_(Args&&...);
template<typename... Args>
auto dict(Args&&...);
template<typename... Args>
auto dir(Args&&...);
template<typename T>
AnyIterator enumerate(const T& iterable, Int start = Int(0));
template<typename... Args>
auto eval(Args&&...);
template<typename... Args>
auto exec(Args&&...);
template<typename... Args>
auto filter(Args&&...);
template<typename... Args>
auto format(Args&&...);
inline FrozenSet frozenset() { return FrozenSet(); }
inline FrozenSet frozenset(std::initializer_list<AnyObject> items) { return FrozenSet(items); }
inline FrozenSet frozenset(const Set& value) { return FrozenSet(value); }
template<typename... Args>
auto globals(Args&&...);
template<typename... Args>
auto help(Args&&...);
template<typename... Args>
auto int_(Args&&...);
template<typename T>
AnyIterator iter(const T& value);
inline List list() { return List(); }
inline List list(std::initializer_list<detail::any_arg> items) { return List(items); }
template<typename T>
List list(const T& iterable);
template<typename... Args>
auto locals(Args&&...);
template<typename... Args>
auto map(Args&&...);
template<typename... Args>
auto memoryview(Args&&...);
template<typename T>
AnyObject next(T& value);
template<typename... Args>
auto object_(Args&&...);
template<typename T>
AnyIterator reversed(const T& value);
template<typename... Args>
auto round(Args&&...);
inline Set set() { return Set(); }
inline Set set(std::initializer_list<AnyObject> items) { return Set(items); }
template<typename T>
List sorted(const T& iterable);
template<typename... Args>
auto super_(Args&&...);
inline Tuple tuple_() { return Tuple(); }
inline Tuple tuple_(std::initializer_list<detail::any_arg> items) { return Tuple(items); }
template<typename T>
Tuple tuple_(const T& iterable);
template<typename... Iterables>
AnyIterator zip(const Iterables&... iterables);
template<typename... Args>
auto import_(Args&&...);

} // namespace pyish

#include <pyish/builtins/impl/iter_bindings.tpp>
#include <pyish/builtins/impl/builtins.tpp>
