#include "pyish/builtins/object_key.h"

namespace pyish {

inline ObjectKey::ObjectKey(AnyObject&& value)
    : value_(std::move(value)), hash_(value_.hash()) {}

inline ObjectKey::ObjectKey(const AnyObject& value)
    : value_(value), hash_(value_.hash()) {}

inline ObjectKey::ObjectKey(const NoneType& value)
    : ObjectKey(AnyObject(value)) {}

inline ObjectKey::ObjectKey(const Bool& value)
    : ObjectKey(AnyObject(value)) {}

inline ObjectKey::ObjectKey(const Int& value)
    : ObjectKey(AnyObject(value)) {}

inline ObjectKey::ObjectKey(const Float& value)
    : ObjectKey(AnyObject(value)) {}

inline ObjectKey::ObjectKey(const str& value)
    : ObjectKey(AnyObject(value)) {}

inline ObjectKey::ObjectKey(str&& value)
    : ObjectKey(AnyObject(std::move(value))) {}

inline ObjectKey::ObjectKey(bool value)
    : ObjectKey(AnyObject(value)) {}

inline ObjectKey::ObjectKey(const char* value)
    : ObjectKey(AnyObject(value)) {}

inline ObjectKey::ObjectKey(const char* value, std::size_t length)
    : ObjectKey(AnyObject(value, length)) {}

inline ObjectKey::ObjectKey(const std::string& value)
    : ObjectKey(AnyObject(value)) {}

inline ObjectKey::ObjectKey(std::string&& value)
    : ObjectKey(AnyObject(str(std::move(value)))) {}

inline ObjectKey::ObjectKey(std::string_view value)
    : ObjectKey(AnyObject(value)) {}

inline str ObjectKey::__repr__() const {
    return str("ObjectKey(") + value_.repr() + str(")");
}

inline str ObjectKey::__str__() const {
    return value_.to_str();
}

inline bool ObjectKey::__bool__() const {
    return value_.is_true();
}

inline std::size_t ObjectKey::__hash__() const {
    return hash_;
}

inline bool ObjectKey::__eq__(const ObjectKey& other) const {
    return value_ == other.value_;
}

inline bool ObjectKey::__lt__(const ObjectKey& other) const {
    if (hash_ != other.hash_) {
        return hash_ < other.hash_;
    }
    return value_ < other.value_;
}

inline bool is_hashable(const AnyObject& value) {
    try {
        (void)value.hash();
        return true;
    } catch (const TypeError&) {
        return false;
    }
}

} // namespace pyish
