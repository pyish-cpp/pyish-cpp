#pragma once

// The tables scripts/gen_unicodedata_tables.py writes (src/unicodedata_tables.cpp).
#include <cstddef>
#include <cstdint>

namespace pyish::unicodedata::detail {

// flags: two bits of quick check each (0 yes, 1 maybe, 2 no): NFC, NFKC, NFD, NFKD.
struct record {
    std::uint8_t ccc;
    std::uint8_t flags;
    std::uint16_t decomposition;    // index into decompositions; 0 is none
    std::uint16_t compose_start;    // the compositions with this character first:
    std::uint8_t compose_count;     //   compositions[compose_start, + compose_count)
};

// Offsets and lengths in pool: the full canonical and full compatibility decompositions
// (length 0 when the code point is its own), and the decomposition() text.
struct decomposition {
    std::uint32_t canonical, canonical_length, compatibility, compatibility_length, text;
};

struct composition {
    std::uint32_t second;
    std::uint32_t composite;
};

// A character that is not a decimal digit, with its digit() or numeric() value.
struct digit_value {
    std::uint32_t cp;
    std::uint8_t value;
};
struct numeric_value {
    std::uint32_t cp;
    double value;
};

extern const std::uint32_t trivial_below[4];
extern const std::uint64_t trivial_blocks[4][136];
extern const std::uint16_t stage1[];
extern const std::uint16_t stage2[];
extern const record records[];
extern const decomposition decompositions[];
extern const std::uint32_t pool[];
extern const composition compositions[];
extern const char* const decomposition_texts[];
extern const char category_names[][3];
extern const std::uint16_t category_stage1[];
extern const std::uint8_t category_stage2[];
extern const std::size_t digit_count;
extern const digit_value digits[];      // by code point
extern const std::size_t numeric_count;
extern const numeric_value numerics[];  // by code point

// Every code point of cp's block of 128 has ccc 0 and quick check yes for the form.
inline bool in_trivial_block(int form, std::uint32_t cp) noexcept {
    const std::uint32_t block = cp >> 7;
    return (trivial_blocks[form][block >> 6] >> (block & 63)) & 1;
}

inline const record& lookup(std::uint32_t cp) noexcept {
    return records[stage2[(static_cast<std::uint32_t>(stage1[cp >> 7]) << 7) | (cp & 127)]];
}

// The index in category_names of cp's general category (cp < 0x110000).
inline unsigned category_index(std::uint32_t cp) noexcept {
    return category_stage2[(static_cast<std::uint32_t>(category_stage1[cp >> 7]) << 7) | (cp & 127)];
}

} // namespace pyish::unicodedata::detail
