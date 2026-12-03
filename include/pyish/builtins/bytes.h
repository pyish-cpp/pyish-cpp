#pragma once

#include "pyish/builtins/int.h"
#include "pyish/builtins/slice.h"
#include "pyish/object.h"
#include "pyish/str.h"
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace pyish {

class AnyIterator;

class Bytes : public object<Bytes> {
public:
    using size_type = std::size_t;

    Bytes() = default;
    explicit Bytes(std::vector<std::uint8_t> bytes);
    Bytes(std::initializer_list<int> bytes);
    explicit Bytes(std::string bytes);

    size_type size() const noexcept { return bytes_.size(); }
    const std::vector<std::uint8_t>& data() const noexcept { return bytes_; }

    Int __getitem__(const Int& index) const;
    Bytes __getitem__(const Slice& slice) const;
    // As Python's bytes.decode: see str::decode for the error handlers.
    str decode(std::string_view encoding = "utf-8", std::string_view errors = "strict") const;

    std::string to_string() const;
    explicit operator std::string() const { return to_string(); }

    Bytes operator+(const Bytes& other) const;

    bool operator==(const Bytes& other) const;
    bool operator!=(const Bytes& other) const { return !(*this == other); }
    bool operator<(const Bytes& other) const;

    bool __bool__() const;
    std::size_t __hash__() const;
    str __repr__() const;
    str __str__() const;
    bool __eq__(const Bytes& other) const;
    bool __lt__(const Bytes& other) const;
    AnyIterator __iter__() const;

private:
    Int value_at_(size_type index) const;
    std::vector<std::uint8_t> bytes_;
};

class ByteArray : public object<ByteArray> {
public:
    using size_type = std::size_t;

    ByteArray() = default;
    explicit ByteArray(std::vector<std::uint8_t> bytes);
    ByteArray(std::initializer_list<int> bytes);
    explicit ByteArray(std::string bytes);
    explicit ByteArray(const Bytes& bytes);

    size_type size() const noexcept { return bytes_.size(); }
    const std::vector<std::uint8_t>& data() const noexcept { return bytes_; }

    Int __getitem__(const Int& index) const;
    Bytes __getitem__(const Slice& slice) const;
    void __setitem__(const Int& index, const Int& value);
    void __setitem__(const Slice& slice, const Bytes& value);
    void __delitem__(const Int& index);
    void __delitem__(const Slice& slice);
    void append(const Int& value);
    void extend(const Bytes& value);
    void insert(const Int& index, const Int& value);
    Int pop();
    Int pop(const Int& index);
    // As Python's bytes.decode: see str::decode for the error handlers.
    str decode(std::string_view encoding = "utf-8", std::string_view errors = "strict") const;
    void clear() noexcept { bytes_.clear(); }

    std::string to_string() const;
    explicit operator std::string() const { return to_string(); }

    ByteArray operator+(const ByteArray& other) const;

    bool operator==(const ByteArray& other) const;
    bool operator!=(const ByteArray& other) const { return !(*this == other); }
    bool operator<(const ByteArray& other) const;

    bool __bool__() const;
    std::size_t __hash__() const;
    str __repr__() const;
    str __str__() const;
    bool __eq__(const ByteArray& other) const;
    bool __lt__(const ByteArray& other) const;
    AnyIterator __iter__() const;

private:
    static std::uint8_t checked_byte_(const Int& value);
    Int value_at_(size_type index) const;
    std::vector<std::uint8_t> bytes_;
};

} // namespace pyish

#include "pyish/builtins/impl/bytes.tpp"
