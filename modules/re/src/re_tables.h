#pragma once

// Character data for re, generated from CPython by modules/re/scripts/gen_re_tables.py.

#include <cstddef>
#include <cstdint>

namespace pyish::re::detail {

struct code_range {
    std::uint32_t lo;
    std::uint32_t hi;  // inclusive
};

struct code_pair {
    std::uint32_t from;
    std::uint32_t to;
};

extern const char tables_unicode_version[];

// \d, \s and \w of a str pattern without the ASCII flag. Sorted, disjoint.
extern const code_range digit_ranges[];
extern const std::size_t digit_ranges_count;
extern const code_range space_ranges[];
extern const std::size_t space_ranges_count;
extern const code_range word_ranges[];
extern const std::size_t word_ranges_count;

// _sre.unicode_iscased.
extern const code_range cased_ranges[];
extern const std::size_t cased_ranges_count;

// Every code point whose simple lowercase (_sre.unicode_tolower) differs, sorted by from.
extern const code_pair lower_pairs[];
extern const std::size_t lower_pairs_count;

// Uppercase where it differs and is one character, sorted by from.
extern const code_pair upper_pairs[];
extern const std::size_t upper_pairs_count;

// re._casefix._EXTRA_CASES as (key, other) pairs, sorted by key.
extern const code_pair case_fixes[];
extern const std::size_t case_fixes_count;

} // namespace pyish::re::detail
