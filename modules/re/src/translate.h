#pragma once

// Python pattern syntax to PCRE2 (see translate.cpp).

#include <pyish/re.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace pyish::re::detail {

struct translation {
    std::string pcre;         // the PCRE2 pattern (ASCII; every other character escaped)
    bool extended_class = false;  // it nests classes (needs PCRE2_ALT_EXTENDED_CLASS)
    int flags = 0;            // Python's flags after the inline ones and fix_flags
    std::size_t groups = 0;   // capturing groups, not counting group 0
    std::vector<std::pair<str, std::size_t>> groupindex;  // in order of definition
    std::vector<str> group_names;           // by group number; empty for unnamed groups
    std::vector<std::uint32_t> close_rank;  // by group number: order of the closing ')'
};

// Parses a pattern with CPython's rules, raising PatternError (or OverflowError, ValueError)
// as Python would, and writes its PCRE2 equivalent. code_points is the pattern (a bytes
// pattern as Latin-1); pattern is the original object, for errors.
//
// past_end writes the variant for match() with pos past endpos, where sre fails every
// single-character repeat, backreference, $ and \Z (they compare against end - pos, which is
// negative there) but can still match empty.
translation translate(const std::vector<std::uint32_t>& code_points, bool is_bytes, int flags,
                      const AnyObject& pattern, bool past_end = false);

// Python's repr of a str, quoted as Python quotes it (for error messages).
std::string python_repr(const std::vector<std::uint32_t>& code_points, bool ascii_only = false);

// Flag values (re._constants).
inline constexpr int FLAG_IGNORECASE = 2;
inline constexpr int FLAG_LOCALE = 4;
inline constexpr int FLAG_MULTILINE = 8;
inline constexpr int FLAG_DOTALL = 16;
inline constexpr int FLAG_UNICODE = 32;
inline constexpr int FLAG_VERBOSE = 64;
inline constexpr int FLAG_DEBUG = 128;
inline constexpr int FLAG_ASCII = 256;

inline constexpr std::uint64_t MAXREPEAT = 4294967295u;
inline constexpr std::uint64_t MAXGROUPS = 1073741823u;

} // namespace pyish::re::detail
