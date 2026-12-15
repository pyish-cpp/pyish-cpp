#pragma once

// Python's zlib, the checksum part:
//
//     zlib::crc32(data);            // the CRC-32 of the bytes, as Python's zlib.crc32(data)
//     zlib::crc32(more, running);   // continued: crc32(a + b) == crc32(b, crc32(a))
//
// The result is Python's: an unsigned 32-bit value (the CRC-32 of zlib, gzip, PNG and zip;
// binascii.crc32 gives the same). data is bytes: a Bytes, a ByteArray, or a std::string_view of
// them, which is also what str::encode returns, so Python's zlib.crc32(s.encode()) is
// zlib::crc32(s.encode()). A str is not bytes, in Python (TypeError) or here (it does not
// compile).

#include <pyish/builtins/builtins.h>

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace pyish::zlib {

namespace detail {
std::uint32_t crc32_of(const void* data, std::size_t size, std::uint32_t value) noexcept;
// The implementation for processors without CRC instructions, for the tests: the same result.
std::uint32_t crc32_portable(const void* data, std::size_t size, std::uint32_t value = 0) noexcept;
} // namespace detail

// There is no (pointer, size) form: crc32("text", running) would be taken for it.
inline std::uint32_t crc32(std::string_view data, std::uint32_t value = 0) noexcept {
    return detail::crc32_of(data.data(), data.size(), value);
}
inline std::uint32_t crc32(const Bytes& data, std::uint32_t value = 0) noexcept {
    return detail::crc32_of(data.data().data(), data.size(), value);
}
inline std::uint32_t crc32(const ByteArray& data, std::uint32_t value = 0) noexcept {
    return detail::crc32_of(data.data().data(), data.size(), value);
}

} // namespace pyish::zlib
