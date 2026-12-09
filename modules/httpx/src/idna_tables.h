#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace pyish::httpx::detail {

// [first, last) code point ranges, sorted.
struct code_range {
    std::uint32_t first, last;
};

extern const code_range idna_pvalid[];
extern const std::size_t idna_pvalid_size;
extern const code_range unicode_marks[];
extern const std::size_t unicode_marks_size;

inline bool in_ranges(const code_range* ranges, std::size_t n, std::uint32_t c) noexcept {
    const code_range* end = ranges + n;
    const code_range* it = std::upper_bound(ranges, end, c, [](std::uint32_t v, const code_range& r) { return v < r.first; });
    return it != ranges && c < (it - 1)->last;
}

} // namespace pyish::httpx::detail
