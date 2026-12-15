// zlib.crc32: the CRC-32 of zlib (polynomial 0x04C11DB7, reflected: 0xEDB88320).
//
// With the CRC32 instructions of ARMv8 (which compute this polynomial), short data is 8 bytes
// an instruction. Long data, where there is also the carry-less multiplication (PMULL), is
// folded: eight 16-byte accumulators, each multiplied by x^(8 * 128) modulo the polynomial and
// added to the data 128 bytes on, so that the eight together stay congruent to all the data so
// far; at the end they are 128 bytes for the CRC instruction. Without PMULL, long data is cut
// into three equal blocks whose CRCs are computed side by side (the instruction takes 3 cycles,
// but a core can start one every cycle) and joined by multiplying by a power of x, which is 4
// table lookups for a fixed block length. Without the instructions: 8 bytes at a time through 8 tables ("slicing by 8"), which is built everywhere
// (detail::crc32_portable) so that the tests check it on every machine.
#include <pyish/zlib.h>

#include <array>
#include <bit>
#include <cstring>

#if defined(__ARM_FEATURE_CRC32)
#include <arm_acle.h>
#if defined(__ARM_FEATURE_AES) && !defined(PYISH_ZLIB_NO_PMULL)
#include <arm_neon.h>
#define PYISH_ZLIB_PMULL 1
#endif
#endif

namespace pyish::zlib {
namespace {

constexpr std::uint32_t kPoly = 0xEDB88320u;

#if defined(__ARM_FEATURE_CRC32)

// a * b modulo the polynomial, in the reflected representation (x^0 is the top bit).
constexpr std::uint32_t multiply(std::uint32_t a, std::uint32_t b) {
    std::uint32_t product = 0;
    for (std::uint32_t bit = 0x80000000u; bit; bit >>= 1) {
        if (a & bit) product ^= b;
        b = (b & 1) ? (b >> 1) ^ kPoly : b >> 1;
    }
    return product;
}

// x^bits modulo the polynomial.
constexpr std::uint32_t x_to(std::size_t bits) {
    std::uint32_t result = 0x80000000u;   // x^0
    std::uint32_t square = 0x40000000u;   // x^1
    for (; bits; bits >>= 1) {
        if (bits & 1) result = multiply(result, square);
        square = multiply(square, square);
    }
    return result;
}

inline std::uint64_t load64(const unsigned char* p) noexcept {
    std::uint64_t v;
    std::memcpy(&v, p, 8);
    return v;
}

#if defined(PYISH_ZLIB_PMULL)

constexpr std::size_t kFoldBytes = 128;  // eight accumulators of 16 bytes
// An accumulator is 16 bytes of data: its first 8 are 64 bits further from the end than its
// last 8. The carry-less product of two reflected values has 33 more factors of x than the
// product of the polynomials (a 64-bit lane by a 32-bit constant, in 128 bits), hence the -33.
constexpr std::uint64_t kFoldFirst = x_to(8 * kFoldBytes + 64 - 33);
constexpr std::uint64_t kFoldLast = x_to(8 * kFoldBytes - 33);

inline uint64x2_t fold(uint64x2_t acc, poly64x2_t k, const unsigned char* next) noexcept {
    const poly64x2_t a = vreinterpretq_p64_u64(acc);
    const uint64x2_t first = vreinterpretq_u64_p128(vmull_p64(vgetq_lane_p64(a, 0), vgetq_lane_p64(k, 0)));
    const uint64x2_t last = vreinterpretq_u64_p128(vmull_high_p64(a, k));
    return veorq_u64(veorq_u64(first, last), vreinterpretq_u64_u8(vld1q_u8(next)));
}

// n >= 2 * kFoldBytes. Returns the CRC of all but the last n % kFoldBytes bytes.
inline std::uint32_t fold_long(std::uint32_t crc, const unsigned char*& p, std::size_t& n) noexcept {
    uint64x2_t acc[8];
    for (int i = 0; i < 8; ++i) acc[i] = vreinterpretq_u64_u8(vld1q_u8(p + 16 * i));
    acc[0] = veorq_u64(acc[0], vsetq_lane_u64(crc, vdupq_n_u64(0), 0));
    const poly64x2_t k = vreinterpretq_p64_u64(vcombine_u64(vcreate_u64(kFoldFirst), vcreate_u64(kFoldLast)));
    p += kFoldBytes, n -= kFoldBytes;
    for (; n >= kFoldBytes; p += kFoldBytes, n -= kFoldBytes)
        for (int i = 0; i < 8; ++i) acc[i] = fold(acc[i], k, p + 16 * i);
    crc = 0;
    for (int i = 0; i < 8; ++i) {
        crc = __crc32d(crc, vgetq_lane_u64(acc[i], 0));
        crc = __crc32d(crc, vgetq_lane_u64(acc[i], 1));
    }
    return crc;
}

std::uint32_t update(std::uint32_t crc, const unsigned char* p, std::size_t n) noexcept {
    if (n >= 2 * kFoldBytes) crc = fold_long(crc, p, n);
#else

// Advances a CRC over `bytes` bytes of zeros: multiplication by x^(8 * bytes), which is linear,
// so it is the XOR of a table entry for each byte of the CRC.
struct Shift {
    std::array<std::array<std::uint32_t, 256>, 4> table{};
    constexpr explicit Shift(std::size_t bytes) {
        const std::uint32_t power = x_to(8 * bytes);
        for (std::uint32_t k = 0; k < 4; ++k)
            for (std::uint32_t v = 0; v < 256; ++v) table[k][v] = multiply(power, v << (8 * k));
    }
    std::uint32_t operator()(std::uint32_t crc) const noexcept {
        return table[0][crc & 0xff] ^ table[1][(crc >> 8) & 0xff] ^ table[2][(crc >> 16) & 0xff] ^ table[3][crc >> 24];
    }
};

constexpr std::size_t kLongBlock = 4096;   // three of these at a time while the data lasts,
constexpr std::size_t kShortBlock = 256;   // then three of these
constexpr Shift kLongShift(kLongBlock);
constexpr Shift kShortShift(kShortBlock);

// Three blocks of `block` bytes (a multiple of 8) at p, side by side.
inline std::uint32_t three_blocks(std::uint32_t crc, const unsigned char* p, std::size_t block, const Shift& shift) noexcept {
    std::uint32_t a = crc, b = 0, c = 0;
    const unsigned char* const end = p + block;
    for (; p != end; p += 8) {
        a = __crc32d(a, load64(p));
        b = __crc32d(b, load64(p + block));
        c = __crc32d(c, load64(p + 2 * block));
    }
    return shift(shift(a) ^ b) ^ c;
}

std::uint32_t update(std::uint32_t crc, const unsigned char* p, std::size_t n) noexcept {
    for (; n >= 3 * kLongBlock; p += 3 * kLongBlock, n -= 3 * kLongBlock) crc = three_blocks(crc, p, kLongBlock, kLongShift);
    for (; n >= 3 * kShortBlock; p += 3 * kShortBlock, n -= 3 * kShortBlock) crc = three_blocks(crc, p, kShortBlock, kShortShift);
#endif
    for (; n >= 8; p += 8, n -= 8) crc = __crc32d(crc, load64(p));
    if (n & 4) {
        std::uint32_t v;
        std::memcpy(&v, p, 4);
        crc = __crc32w(crc, v);
        p += 4;
    }
    if (n & 2) {
        std::uint16_t v;
        std::memcpy(&v, p, 2);
        crc = __crc32h(crc, v);
        p += 2;
    }
    if (n & 1) crc = __crc32b(crc, *p);
    return crc;
}

#endif

// kTables[0] is the byte-at-a-time table; kTables[k][v] is v followed by k zero bytes.
constexpr std::array<std::array<std::uint32_t, 256>, 8> make_tables() {
    std::array<std::array<std::uint32_t, 256>, 8> t{};
    for (std::uint32_t v = 0; v < 256; ++v) {
        std::uint32_t c = v;
        for (int bit = 0; bit < 8; ++bit) c = (c & 1) ? (c >> 1) ^ kPoly : c >> 1;
        t[0][v] = c;
    }
    for (std::uint32_t v = 0; v < 256; ++v)
        for (std::size_t k = 1; k < 8; ++k) t[k][v] = (t[k - 1][v] >> 8) ^ t[0][t[k - 1][v] & 0xff];
    return t;
}
constexpr auto kTables = make_tables();

std::uint32_t update_portable(std::uint32_t crc, const unsigned char* p, std::size_t n) noexcept {
    if constexpr (std::endian::native == std::endian::little) {
        for (; n >= 8; p += 8, n -= 8) {
            std::uint64_t v;
            std::memcpy(&v, p, 8);
            v ^= crc;
            crc = kTables[7][v & 0xff] ^ kTables[6][(v >> 8) & 0xff] ^ kTables[5][(v >> 16) & 0xff] ^
                  kTables[4][(v >> 24) & 0xff] ^ kTables[3][(v >> 32) & 0xff] ^ kTables[2][(v >> 40) & 0xff] ^
                  kTables[1][(v >> 48) & 0xff] ^ kTables[0][v >> 56];
        }
    }
    for (; n; ++p, --n) crc = (crc >> 8) ^ kTables[0][(crc ^ *p) & 0xff];
    return crc;
}

#if !defined(__ARM_FEATURE_CRC32)
inline std::uint32_t update(std::uint32_t crc, const unsigned char* p, std::size_t n) noexcept {
    return update_portable(crc, p, n);
}
#endif

} // namespace

namespace detail {

std::uint32_t crc32_of(const void* data, std::size_t size, std::uint32_t value) noexcept {
    return ~update(~value, static_cast<const unsigned char*>(data), size);
}

std::uint32_t crc32_portable(const void* data, std::size_t size, std::uint32_t value) noexcept {
    return ~update_portable(~value, static_cast<const unsigned char*>(data), size);
}

} // namespace detail

} // namespace pyish::zlib
