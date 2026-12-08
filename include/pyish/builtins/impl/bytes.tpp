#include "pyish/builtins/bytes.h"
#include "pyish/exceptions.h"
#include <algorithm>
#include <functional>
#include <sstream>

namespace pyish {

namespace detail {

inline std::vector<std::uint8_t> checked_bytes(std::initializer_list<int> values) {
    std::vector<std::uint8_t> result;
    result.reserve(values.size());
    for (int value : values) {
        if (value < 0 || value > 255) {
            throw ValueError("byte must be in range(0, 256)");
        }
        result.push_back(static_cast<std::uint8_t>(value));
    }
    return result;
}

inline std::string bytes_repr(const std::vector<std::uint8_t>& bytes) {
    std::ostringstream oss;
    oss << "b'";
    for (std::uint8_t value : bytes) {
        switch (value) {
            case '\\': oss << "\\\\"; break;
            case '\'': oss << "\\'"; break;
            case '\n': oss << "\\n"; break;
            case '\r': oss << "\\r"; break;
            case '\t': oss << "\\t"; break;
            default:
                if (value >= 32 && value <= 126) {
                    oss << static_cast<char>(value);
                } else {
                    static const char* hex = "0123456789abcdef";
                    oss << "\\x" << hex[(value >> 4) & 0xF] << hex[value & 0xF];
                }
        }
    }
    oss << "'";
    return oss.str();
}

inline long long normalized_index(long long index, std::size_t size, const char* message) {
    long long result = index;
    const long long size_ll = static_cast<long long>(size);
    if (result < 0) {
        result += size_ll;
    }
    if (result < 0 || result >= size_ll) {
        throw IndexError(message);
    }
    return result;
}

} // namespace detail

inline Bytes::Bytes(std::vector<std::uint8_t> bytes)
    : bytes_(std::move(bytes)) {}

inline Bytes::Bytes(std::initializer_list<int> bytes)
    : bytes_(detail::checked_bytes(bytes)) {}

inline Bytes::Bytes(std::string bytes)
    : bytes_(bytes.begin(), bytes.end()) {}

inline Int Bytes::value_at_(size_type index) const {
    return Int(static_cast<long long>(bytes_[index]));
}

inline Int Bytes::__getitem__(const Int& index) const {
    const auto pos = static_cast<size_type>(detail::normalized_index(index.to_int64(), bytes_.size(), "bytes index out of range"));
    return value_at_(pos);
}

inline Bytes Bytes::__getitem__(const Slice& slice) const {
    const auto [start, stop, step] = slice.indices(static_cast<long long>(bytes_.size()));
    std::vector<std::uint8_t> result;
    if (step > 0) {
        for (long long i = start; i < stop; i += step) {
            result.push_back(bytes_[static_cast<size_type>(i)]);
        }
    } else {
        for (long long i = start; i > stop; i += step) {
            result.push_back(bytes_[static_cast<size_type>(i)]);
        }
    }
    return Bytes(std::move(result));
}

inline str Bytes::decode(std::string_view encoding, std::string_view errors) const {
    return str::decode(std::string_view(reinterpret_cast<const char*>(bytes_.data()), bytes_.size()), encoding, errors);
}

inline std::string Bytes::to_string() const {
    return detail::bytes_repr(bytes_);
}

inline Bytes Bytes::operator+(const Bytes& other) const {
    std::vector<std::uint8_t> result = bytes_;
    result.insert(result.end(), other.bytes_.begin(), other.bytes_.end());
    return Bytes(std::move(result));
}

inline bool Bytes::operator==(const Bytes& other) const {
    return bytes_ == other.bytes_;
}

inline bool Bytes::operator<(const Bytes& other) const {
    return bytes_ < other.bytes_;
}

inline bool Bytes::__bool__() const {
    return !bytes_.empty();
}

inline std::size_t Bytes::__hash__() const {
    return std::hash<std::string>{}(std::string(bytes_.begin(), bytes_.end()));
}

inline str Bytes::__repr__() const {
    return str(to_string());
}

inline str Bytes::__str__() const {
    return str(to_string());
}

inline bool Bytes::__eq__(const Bytes& other) const {
    return *this == other;
}

inline bool Bytes::__lt__(const Bytes& other) const {
    return *this < other;
}

inline ByteArray::ByteArray(std::vector<std::uint8_t> bytes)
    : bytes_(std::move(bytes)) {}

inline ByteArray::ByteArray(std::initializer_list<int> bytes)
    : bytes_(detail::checked_bytes(bytes)) {}

inline ByteArray::ByteArray(std::string bytes)
    : bytes_(bytes.begin(), bytes.end()) {}

inline ByteArray::ByteArray(const Bytes& bytes)
    : bytes_(bytes.data()) {}

inline std::uint8_t ByteArray::checked_byte_(const Int& value) {
    const auto raw = value.to_int64();
    if (raw < 0 || raw > 255) {
        throw ValueError("byte must be in range(0, 256)");
    }
    return static_cast<std::uint8_t>(raw);
}

inline Int ByteArray::value_at_(size_type index) const {
    return Int(static_cast<long long>(bytes_[index]));
}

inline Int ByteArray::__getitem__(const Int& index) const {
    const auto pos = static_cast<size_type>(detail::normalized_index(index.to_int64(), bytes_.size(), "bytearray index out of range"));
    return value_at_(pos);
}

inline Bytes ByteArray::__getitem__(const Slice& slice) const {
    const auto [start, stop, step] = slice.indices(static_cast<long long>(bytes_.size()));
    std::vector<std::uint8_t> result;
    if (step > 0) {
        for (long long i = start; i < stop; i += step) {
            result.push_back(bytes_[static_cast<size_type>(i)]);
        }
    } else {
        for (long long i = start; i > stop; i += step) {
            result.push_back(bytes_[static_cast<size_type>(i)]);
        }
    }
    return Bytes(std::move(result));
}

inline void ByteArray::__setitem__(const Int& index, const Int& value) {
    const auto pos = static_cast<size_type>(detail::normalized_index(index.to_int64(), bytes_.size(), "bytearray index out of range"));
    bytes_[pos] = checked_byte_(value);
}

inline void ByteArray::__setitem__(const Slice& slice, const Bytes& value) {
    const auto [start, stop, step] = slice.indices(static_cast<long long>(bytes_.size()));
    if (step == 1) {
        // An empty "backwards" slice like [3:1] still marks the insertion point at start.
        bytes_.erase(bytes_.begin() + static_cast<std::ptrdiff_t>(start),
            bytes_.begin() + static_cast<std::ptrdiff_t>(std::max(start, stop)));
        bytes_.insert(bytes_.begin() + static_cast<std::ptrdiff_t>(start),
            value.data().begin(), value.data().end());
        return;
    }
    std::vector<size_type> indices;
    if (step > 0) {
        for (long long i = start; i < stop; i += step) indices.push_back(static_cast<size_type>(i));
    } else {
        for (long long i = start; i > stop; i += step) indices.push_back(static_cast<size_type>(i));
    }
    if (indices.size() != value.size()) {
        throw ValueError("attempt to assign bytes of size " + std::to_string(value.size()) +
            " to extended slice of size " + std::to_string(indices.size()));
    }
    for (size_type i = 0; i < indices.size(); ++i) {
        bytes_[indices[i]] = value.data()[i];
    }
}

inline void ByteArray::__delitem__(const Int& index) {
    const auto pos = static_cast<size_type>(detail::normalized_index(index.to_int64(), bytes_.size(), "bytearray index out of range"));
    bytes_.erase(bytes_.begin() + static_cast<std::ptrdiff_t>(pos));
}

inline void ByteArray::__delitem__(const Slice& slice) {
    const auto [start, stop, step] = slice.indices(static_cast<long long>(bytes_.size()));
    if (step == 1) {
        if (stop > start) {
            bytes_.erase(bytes_.begin() + static_cast<std::ptrdiff_t>(start),
                bytes_.begin() + static_cast<std::ptrdiff_t>(stop));
        }
        return;
    }
    std::vector<size_type> indices;
    if (step > 0) {
        for (long long i = start; i < stop; i += step) indices.push_back(static_cast<size_type>(i));
    } else {
        for (long long i = start; i > stop; i += step) indices.push_back(static_cast<size_type>(i));
    }
    // Erase from the highest index down so earlier erasures don't shift later targets.
    std::sort(indices.begin(), indices.end(), std::greater<size_type>());
    for (size_type index : indices) {
        bytes_.erase(bytes_.begin() + static_cast<std::ptrdiff_t>(index));
    }
}

inline void ByteArray::append(const Int& value) {
    bytes_.push_back(checked_byte_(value));
}

inline void ByteArray::extend(const Bytes& value) {
    bytes_.insert(bytes_.end(), value.data().begin(), value.data().end());
}

inline void ByteArray::insert(const Int& index, const Int& value) {
    long long normalized = index.to_int64();
    const long long size = static_cast<long long>(bytes_.size());
    if (normalized < 0) {
        normalized += size;
        if (normalized < 0) {
            normalized = 0;
        }
    }
    if (normalized > size) {
        normalized = size;
    }
    bytes_.insert(bytes_.begin() + static_cast<std::ptrdiff_t>(normalized), checked_byte_(value));
}

inline Int ByteArray::pop() {
    return pop(Int(-1));
}

inline Int ByteArray::pop(const Int& index) {
    const auto pos = static_cast<size_type>(detail::normalized_index(index.to_int64(), bytes_.size(), "pop index out of range"));
    Int result = value_at_(pos);
    bytes_.erase(bytes_.begin() + static_cast<std::ptrdiff_t>(pos));
    return result;
}

inline str ByteArray::decode(std::string_view encoding, std::string_view errors) const {
    return str::decode(std::string_view(reinterpret_cast<const char*>(bytes_.data()), bytes_.size()), encoding, errors);
}

inline std::string ByteArray::to_string() const {
    return "bytearray(" + detail::bytes_repr(bytes_) + ")";
}

inline ByteArray ByteArray::operator+(const ByteArray& other) const {
    std::vector<std::uint8_t> result = bytes_;
    result.insert(result.end(), other.bytes_.begin(), other.bytes_.end());
    return ByteArray(std::move(result));
}

inline bool ByteArray::operator==(const ByteArray& other) const {
    return bytes_ == other.bytes_;
}

inline bool ByteArray::operator<(const ByteArray& other) const {
    return bytes_ < other.bytes_;
}

inline bool ByteArray::__bool__() const {
    return !bytes_.empty();
}

inline std::size_t ByteArray::__hash__() const {
    throw TypeError("unhashable type: 'bytearray'");
}

inline str ByteArray::__repr__() const {
    return str(to_string());
}

inline str ByteArray::__str__() const {
    return str(to_string());
}

inline bool ByteArray::__eq__(const ByteArray& other) const {
    return *this == other;
}

inline bool ByteArray::__lt__(const ByteArray& other) const {
    return *this < other;
}

} // namespace pyish
