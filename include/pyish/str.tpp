#pragma once

#if !defined(PYISH_STR_H)
#  error "str.tpp must be included AFTER str.h"
#endif

#include "pyish/str.h"
#include <algorithm>
#include <bit>
#include <cctype>
#include <cstring>
#include <sstream>
#include <stdexcept>
#include "pyish/detail/unicode.h"

namespace pyish {

namespace {

inline bool is_splitline_break(code_point cp) {
    return cp == '\n' || cp == '\r' || cp == '\v' || cp == '\f' ||
        cp == 0x1C || cp == 0x1D || cp == 0x1E || cp == 0x85 ||
        cp == 0x2028 || cp == 0x2029;
}

inline std::size_t splitline_break_length(const detail::code_point_view& cps, std::size_t index) {
    if (index >= cps.size()) {
        return 0;
    }
    if (cps[index] == '\r' && index + 1 < cps.size() && cps[index + 1] == '\n') {
        return 2;
    }
    return is_splitline_break(cps[index]) ? 1u : 0u;
}

inline bool is_identifier_start(code_point cp) {
    return cp == '_' || detail::unicode::has(cp, detail::unicode::xid_start);
}

inline bool is_identifier_continue(code_point cp) {
    return detail::unicode::has(cp, detail::unicode::xid_continue);
}

// The predicates as Python defines them (see detail/unicode.h for each property).
inline bool py_isupper(code_point cp) { return detail::unicode::has(cp, detail::unicode::upper); }
inline bool py_islower(code_point cp) { return detail::unicode::has(cp, detail::unicode::lower); }
inline bool py_istitle(code_point cp) { return detail::unicode::has(cp, detail::unicode::title); }
inline bool py_isspace(code_point cp) { return detail::unicode::has(cp, detail::unicode::space); }
inline bool is_printable(code_point cp) { return detail::unicode::has(cp, detail::unicode::printable); }

using detail::append_utf8;

// Python's whitespace (str.split, str.strip, str.isspace) restricted to ASCII: \t \n \v \f \r,
// 0x1C-0x1F and the space.
inline bool is_ascii_space(unsigned char c) {
    return c <= ' ' && ((0x1F0003E00ULL >> c) & 1) != 0;
}

// UTF-8 for code points [start, end) of cps.
inline std::string encode_range(const detail::code_point_view& cps, std::size_t start, std::size_t end) {
    std::string out;
    out.reserve(end - start);
    for (std::size_t i = start; i < end; ++i) {
        append_utf8(cps[i], out);
    }
    return out;
}

// The byte offset n code points after byte pos (a character boundary) of well-formed UTF-8,
// or s.size() if there are fewer. Counts lead (non-continuation) bytes eight at a time.
inline std::size_t advance_utf8(std::string_view s, std::size_t pos, std::size_t n) {
    const auto* p = reinterpret_cast<const unsigned char*>(s.data());
    const std::size_t size = s.size();
    while (pos + 8 <= size) {
        std::uint64_t word;
        std::memcpy(&word, p + pos, 8);
        // A continuation byte is 10xxxxxx: bit 7 set and bit 6 clear.
        const std::uint64_t continuations = word & ~(word << 1) & 0x8080808080808080ULL;
        const auto leads = static_cast<std::size_t>(8 - std::popcount(continuations));
        if (leads > n) break;
        n -= leads;
        pos += 8;
    }
    for (; pos < size; ++pos) {
        if ((p[pos] & 0xC0) != 0x80) {
            if (n == 0) return pos;
            --n;
        }
    }
    return size;
}

// The byte length of the whitespace character starting at byte i of s, or 0 if none does.
// Each non-ASCII whitespace character is matched by its exact UTF-8, which starts with a lead
// byte (C2, E1, E2 or E3) that no other character's encoding contains. So a match at any
// byte, even in ill-formed text, is exactly where decoding would find that character.
inline std::size_t space_length(std::string_view s, std::size_t i) noexcept {
    const auto* p = reinterpret_cast<const unsigned char*>(s.data()) + i;
    if (p[0] < 0x80) return is_ascii_space(p[0]) ? 1 : 0;
    const std::size_t avail = s.size() - i;
    switch (p[0]) {
    case 0xC2:  // U+0085, U+00A0
        return avail >= 2 && (p[1] == 0x85 || p[1] == 0xA0) ? 2 : 0;
    case 0xE1:  // U+1680
        return avail >= 3 && p[1] == 0x9A && p[2] == 0x80 ? 3 : 0;
    case 0xE2:  // U+2000-U+200A, U+2028, U+2029, U+202F, U+205F
        if (avail < 3) return 0;
        if (p[1] == 0x80) {
            return (p[2] >= 0x80 && p[2] <= 0x8A) || p[2] == 0xA8 || p[2] == 0xA9 || p[2] == 0xAF ? 3 : 0;
        }
        return p[1] == 0x81 && p[2] == 0x9F ? 3 : 0;
    case 0xE3:  // U+3000
        return avail >= 3 && p[1] == 0x80 && p[2] == 0x80 ? 3 : 0;
    default:
        return 0;
    }
}

// Up to eight bytes from p as a word whose low byte is p[0]; missing bytes are zero.
inline std::uint64_t load_bytes(const char* p, std::size_t n) noexcept {
    std::uint64_t x = 0;
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(&x, p, n);
    } else {
        for (std::size_t k = 0; k < n; ++k) {
            x |= std::uint64_t{static_cast<unsigned char>(p[k])} << (8 * k);
        }
    }
    return x;
}

// Bit k set where byte k of the eight in x (as load_bytes reads them) is ASCII whitespace.
inline std::uint64_t ascii_space_bits(std::uint64_t x) noexcept {
    constexpr std::uint64_t ones = 0x0101010101010101ULL;
    constexpr std::uint64_t high = ones * 0x80;
    const std::uint64_t low = x & ~high;  // no carries between bytes below
    // The high bit of each byte of low + ones * (0x80 - n) says whether that byte is >= n.
    auto at_least = [&](unsigned n) { return low + ones * (0x80 - n); };
    const std::uint64_t spaces = ((at_least(9) & ~at_least(14)) | (at_least(28) & ~at_least(33))) & ~x & high;
    return ((spaces >> 7) * 0x0102040810204080ULL) >> 56;
}

// Bit k set where byte k of the eight in x equals c.
inline std::uint64_t byte_equal_bits(std::uint64_t x, unsigned char c) noexcept {
    constexpr std::uint64_t ones = 0x0101010101010101ULL;
    constexpr std::uint64_t low7 = ones * 0x7F;
    const std::uint64_t t = x ^ (ones * c);
    const std::uint64_t zero = ~(((t & low7) + low7) | t | low7);  // high bit where t's byte is 0
    return ((zero >> 7) * 0x0102040810204080ULL) >> 56;
}

// Bit k set where byte base + k of s is part of a whitespace character, for the up to 64
// bytes from base; bits past the end of s are set. carry holds the bits of a multi-byte
// space that started in the previous 64 and ends in these, and receives any that start here
// and end in the next.
inline std::uint64_t space_mask(std::string_view s, std::size_t base, std::uint64_t& carry) noexcept {
    const std::size_t n = std::min<std::size_t>(64, s.size() - base);
    std::uint64_t spaces = carry;
    std::uint64_t leads = 0;
    carry = 0;
    for (std::size_t w = 0; w < n; w += 8) {
        const std::uint64_t x = load_bytes(s.data() + base + w, std::min<std::size_t>(8, n - w));
        spaces |= ascii_space_bits(x) << w;
        if (x & 0x8080808080808080ULL) {
            // The lead bytes of non-ASCII whitespace (see space_length).
            leads |= (byte_equal_bits(x, 0xC2) | byte_equal_bits(x, 0xE1) |
                byte_equal_bits(x, 0xE2) | byte_equal_bits(x, 0xE3)) << w;
        }
    }
    for (; leads != 0; leads &= leads - 1) {
        const auto k = static_cast<std::size_t>(std::countr_zero(leads));
        if (const std::size_t len = space_length(s, base + k)) {
            const std::uint64_t bits = (std::uint64_t{1} << len) - 1;
            spaces |= bits << k;
            if (k + len > 64) carry = bits >> (64 - k);
        }
    }
    if (n < 64) spaces |= ~std::uint64_t{0} << n;
    return spaces;
}

// The byte length of the whitespace character ending at byte end (exclusive) of s, or 0.
inline std::size_t space_length_before(std::string_view s, std::size_t end) noexcept {
    const auto last = static_cast<unsigned char>(s[end - 1]);
    if (last < 0x80) return is_ascii_space(last) ? 1 : 0;
    const std::string_view head = s.substr(0, end);
    if (end >= 2 && space_length(head, end - 2) == 2) return 2;
    if (end >= 3 && space_length(head, end - 3) == 3) return 3;
    return 0;
}

inline bool is_decimal_digits(const std::string& text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](unsigned char ch) {
        return std::isdigit(ch) != 0;
    });
}

template<typename T>
using remove_cvref_t = std::remove_cv_t<std::remove_reference_t<T>>;

template<typename T>
inline constexpr bool is_object_like_v =
    std::is_base_of_v<object<remove_cvref_t<T>>, remove_cvref_t<T>>;

inline str format_value_to_str(const str& value) {
    return value;
}

inline str format_value_to_str(const char* value) {
    return str(value);
}

inline str format_value_to_str(const std::string& value) {
    return str(value);
}

inline str format_value_to_str(std::string_view value) {
    return str(value);
}

template<typename T>
inline str format_value_to_str(T&& value) {
    using U = remove_cvref_t<T>;
    if constexpr (is_object_like_v<U>) {
        return value.to_str();
    } else if constexpr (std::is_same_v<U, bool>) {
        return value ? str("True") : str("False");
    } else if constexpr (std::is_integral_v<U>) {
        return str(std::to_string(static_cast<long long>(value)));
    } else if constexpr (std::is_floating_point_v<U>) {
        std::ostringstream oss;
        oss << value;
        return str(oss.str());
    } else {
        static_assert(std::is_same_v<U, void>,
            "str::format only supports object-derived values and basic scalar/string types");
    }
}

inline std::string render_format_field(const std::string& field_name,
    const std::vector<str>& args,
    const std::unordered_map<std::string, str>& kwargs,
    std::size_t& next_auto_index,
    bool& used_auto,
    bool& used_manual,
    bool mapping_only) {
    if (field_name.empty()) {
        if (mapping_only) {
            throw ValueError("Format string contains positional fields");
        }
        if (used_manual) {
            throw ValueError("cannot switch from manual field specification to automatic field numbering");
        }
        used_auto = true;
        if (next_auto_index >= args.size()) {
            throw IndexError("Replacement index out of range");
        }
        return args[next_auto_index++].utf8();
    }

    if (field_name.find('!') != std::string::npos || field_name.find(':') != std::string::npos) {
        throw NotImplementedError("format conversions and format specifiers are not supported");
    }

    if (is_decimal_digits(field_name)) {
        if (mapping_only) {
            throw ValueError("Format string contains positional fields");
        }
        if (used_auto) {
            throw ValueError("cannot switch from automatic field numbering to manual field specification");
        }
        used_manual = true;
        const std::size_t index = static_cast<std::size_t>(std::stoull(field_name));
        if (index >= args.size()) {
            throw IndexError("Replacement index out of range");
        }
        return args[index].utf8();
    }

    used_manual = true;
    auto it = kwargs.find(field_name);
    if (it == kwargs.end()) {
        throw KeyError(field_name);
    }
    return it->second.utf8();
}

inline std::string format_impl(const std::string& pattern,
    const std::vector<str>& args,
    const std::unordered_map<std::string, str>& kwargs,
    bool mapping_only) {
    std::string result;
    result.reserve(pattern.size());

    std::size_t next_auto_index = 0;
    bool used_auto = false;
    bool used_manual = false;

    for (std::size_t i = 0; i < pattern.size(); ++i) {
        const char ch = pattern[i];
        if (ch == '{') {
            if (i + 1 < pattern.size() && pattern[i + 1] == '{') {
                result.push_back('{');
                ++i;
                continue;
            }

            const std::size_t close = pattern.find('}', i + 1);
            if (close == std::string::npos) {
                throw ValueError("Single '{' encountered in format string");
            }

            const std::string field_name = pattern.substr(i + 1, close - (i + 1));
            result += render_format_field(field_name, args, kwargs, next_auto_index, used_auto, used_manual, mapping_only);
            i = close;
            continue;
        }

        if (ch == '}') {
            if (i + 1 < pattern.size() && pattern[i + 1] == '}') {
                result.push_back('}');
                ++i;
                continue;
            }
            throw ValueError("Single '}' encountered in format string");
        }

        result.push_back(ch);
    }

    return result;
}

} // namespace

// ===== Constructors ====
inline str::str(std::string_view utf8_str) : utf8_data_(utf8_str) {}

inline str::str(const char* utf8_str, std::size_t length)
    : utf8_data_(utf8_str ? std::string(utf8_str, length) : std::string()) {}

inline str::str(const char* utf8_str) {
    utf8_data_ = utf8_str ? utf8_str : "";
}

inline str::str(const std::string& utf8_str) : utf8_data_(utf8_str) {}

inline str::str(std::string&& utf8_str) noexcept : utf8_data_(std::move(utf8_str)) {}

// A surrogate cannot be encoded in UTF-8, so it becomes U+FFFD.
inline str::str(const std::vector<code_point>& code_points) {
    utf8_data_.reserve(code_points.size());
    bool ascii = true;
    for (code_point cp : code_points) {
        if (cp > 0x10FFFF) {
            throw UnicodeError("Invalid code point: " + std::to_string(cp));
        }
        if (cp >= 0xD800 && cp <= 0xDFFF) {
            cp = 0xFFFD;
        }
        ascii = ascii && cp < 0x80;
        append_utf8(cp, utf8_data_);
    }
    if (ascii) {
        index_.mark_ascii();
    }
}

inline str str::from_ascii(std::string bytes) {
    str result(std::move(bytes));
    result.index_.mark_ascii();
    return result;
}

// ===== Core Interface =====
inline std::string str::utf8() const {
    return utf8_data_;
}

inline std::size_t str::length() const {
    return code_points().size();
}

inline code_point str::char_at(std::size_t index) const {
    const auto cps = code_points();
    if (index >= cps.size()) {
        throw std::out_of_range("str index out of range");
    }
    return cps[index];
}

inline str::operator std::string() const {
    return utf8_data_;
}

// ===== Basic Operations =====
inline str str::__mod__(const AnyObject& args) const { return *this % args; }

inline str str::operator+(const str& other) const {
    if (index_.known_ascii() && other.index_.known_ascii()) {
        return from_ascii(utf8_data_ + other.utf8_data_);
    }
    return str(utf8_data_ + other.utf8_data_);
}

inline bool str::operator==(const str& other) const {
    return utf8_data_ == other.utf8_data_;
}

inline bool str::operator!=(const str& other) const {
    return utf8_data_ != other.utf8_data_;
}

inline bool str::operator<(const str& other) const {
    return utf8_data_ < other.utf8_data_;
}

// ===== Substring & Slicing =====
inline str str::byte_range(std::size_t start, std::size_t end) const {
    str result(std::string_view(utf8_data_).substr(start, end - start));
    if (index_.known_ascii()) {
        result.index_.mark_ascii();
    } else {
        result.index_.mark_well_formed();
    }
    return result;
}

inline str str::substring(std::size_t start, std::size_t end) const {
    if (start >= end) return str();
    // Well-formed text is sliced by bytes, without building the code-point table.
    if (is_well_formed()) {
        if (index_.known_ascii()) {
            const std::size_t size = utf8_data_.size();
            return start >= size ? str() : from_ascii(utf8_data_.substr(start, end - start));
        }
        const std::size_t first = advance_utf8(utf8_data_, 0, start);
        return byte_range(first, advance_utf8(utf8_data_, first, end - start));
    }
    const auto cps = code_points();
    if (start > cps.size()) start = cps.size();
    if (end > cps.size()) end = cps.size();
    if (start >= end) return str();
    return str(encode_range(cps, start, end));
}

inline str str::slice(int start, int stop, int step) const {
    if (step == 0) throw ValueError("slice step cannot be zero");
    if (step == 1 && start >= 0 && stop >= 0) {
        return substring(static_cast<std::size_t>(start), static_cast<std::size_t>(stop));
    }
    const auto cps = code_points();
    const int len = static_cast<int>(cps.size());
    if (step == 1) {
        if (start < 0) start = std::max(start + len, 0);
        if (stop < 0) stop = std::max(stop + len, 0);
        return substring(static_cast<std::size_t>(start), static_cast<std::size_t>(stop));
    }

    const bool ascii = is_ascii();
    std::string result;
    auto append = [&](int i) {
        if (ascii) {
            result += utf8_data_[static_cast<std::size_t>(i)];
        } else {
            append_utf8(cps[static_cast<std::size_t>(i)], result);
        }
    };
    if (step > 0) {
        if (start < 0) start += len;
        if (stop < 0) stop += len;

        if (start < 0) start = 0;
        if (start > len) start = len;
        if (stop < 0) stop = 0;
        if (stop > len) stop = len;

        for (int i = start; i < stop; i += step) {
            append(i);
        }
    } else {
        if (start < 0) start += len;
        if (stop < 0) stop += len;

        if (start >= len) start = len - 1;
        if (start < 0) start = len - 1;
        if (stop >= len) stop = len - 1;
        if (stop < -1) stop = -1;

        for (int i = start; i > stop; i += step) {
            append(i);
        }
    }

    return ascii ? from_ascii(std::move(result)) : str(std::move(result));
}

inline str str::reverse() const {
    if (is_ascii()) {
        return from_ascii(std::string(utf8_data_.rbegin(), utf8_data_.rend()));
    }
    const auto cps = code_points();
    std::string result;
    result.reserve(utf8_data_.size());
    for (std::size_t i = cps.size(); i-- > 0;) {
        append_utf8(cps[i], result);
    }
    return str(std::move(result));
}

// ===== Case Transformations =====
// The mappings themselves are compiled into the library (src/unicode.cpp). Ill-formed text is
// first read as code points (bad sequences as U+FFFD), as everywhere else. ASCII text maps to
// ASCII text.
inline str str::map_case(std::string (*mapping)(std::string_view)) const {
    if (is_well_formed()) {
        std::string result = mapping(utf8_data_);
        return is_ascii() ? from_ascii(std::move(result)) : str(std::move(result));
    }
    std::string clean;
    clean.reserve(utf8_data_.size());
    detail::decode_utf8(utf8_data_, [&](code_point cp) { append_utf8(cp, clean); });
    return str(mapping(clean));
}

inline str str::upper() const {
    if (is_ascii()) {
        std::string result = utf8_data_;
        for (char& c : result) {
            if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
        }
        return from_ascii(std::move(result));
    }
    return map_case(detail::unicode::to_upper);
}

inline str str::lower() const {
    if (is_ascii()) {
        std::string result = utf8_data_;
        for (char& c : result) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        }
        return from_ascii(std::move(result));
    }
    return map_case(detail::unicode::to_lower);
}

inline str str::casefold() const {
    return is_ascii() ? lower() : map_case(detail::unicode::to_casefold);
}

inline str str::capitalize() const {
    return map_case(detail::unicode::to_capitalized);
}

// Python's rule, not Unicode word boundaries: a cased character that follows a cased
// character is lowercased, any other is titlecased (so "3rd" -> "3Rd", "they're" -> "They'Re").
inline str str::title() const {
    return map_case(detail::unicode::to_title);
}

inline str str::swapcase() const {
    return map_case(detail::unicode::to_swapcase);
}

// ===== Search =====
// As in Python, only end is clamped: a start past the end finds nothing, not even "".
// In an ASCII string, code point indices are byte offsets, so the search runs on bytes.
inline std::size_t str::find(const str& sub, std::size_t start, std::size_t end) const {
    const auto main_cps = code_points();
    if (end > main_cps.size()) end = main_cps.size();
    if (start > end) return npos;

    if (is_ascii()) {
        return std::string_view(utf8_data_.data(), end).find(sub.utf8_data_, start);
    }

    const auto sub_cps = sub.code_points();
    if (sub_cps.empty()) return start;
    if (sub_cps.size() > end - start) return npos;

    return main_cps.visit([&](auto* hay, std::size_t) {
        return sub_cps.visit([&](auto* needle, std::size_t needle_size) {
            const auto* found = std::search(hay + start, hay + end, needle, needle + needle_size,
                [](auto a, auto b) { return static_cast<code_point>(a) == static_cast<code_point>(b); });
            return found == hay + end ? npos : static_cast<std::size_t>(found - hay);
        });
    });
}

inline std::size_t str::rfind(const str& sub, std::size_t start, std::size_t end) const {
    const auto main_cps = code_points();
    if (end > main_cps.size()) end = main_cps.size();
    if (start > end) return npos;

    if (is_ascii()) {
        const std::size_t pos = std::string_view(utf8_data_.data(), end).rfind(sub.utf8_data_);
        return pos == npos || pos < start ? npos : pos;
    }

    const auto sub_cps = sub.code_points();
    if (sub_cps.empty()) return end;
    if (sub_cps.size() > end - start) return npos;

    return main_cps.visit([&](auto* hay, std::size_t) {
        return sub_cps.visit([&](auto* needle, std::size_t needle_size) {
            const auto* found = std::find_end(hay + start, hay + end, needle, needle + needle_size,
                [](auto a, auto b) { return static_cast<code_point>(a) == static_cast<code_point>(b); });
            return found == hay + end ? npos : static_cast<std::size_t>(found - hay);
        });
    });
}

inline std::size_t str::index(const str& sub, std::size_t start, std::size_t end) const {
    const std::size_t position = find(sub, start, end);
    if (position == npos) {
        throw ValueError("substring not found");
    }
    return position;
}

inline std::size_t str::rindex(const str& sub, std::size_t start, std::size_t end) const {
    const std::size_t position = rfind(sub, start, end);
    if (position == npos) {
        throw ValueError("substring not found");
    }
    return position;
}

inline std::size_t str::count(const str& sub, std::size_t start, std::size_t end) const {
    const std::size_t len = length();
    if (end > len) end = len;
    if (start > end) return 0;

    // Python counts an empty substring at every position, including the end.
    const std::size_t sub_len = sub.length();
    if (sub_len == 0) return end - start + 1;

    std::size_t count = 0;
    for (std::size_t pos = find(sub, start, end); pos != npos; pos = find(sub, pos + sub_len, end)) {
        ++count;
    }
    return count;
}

inline str str::replace(const str& old_sub, const str& new_sub, std::size_t max_repl) const {
    // Well-formed text: a byte match is a code point match. As CPython does, count the
    // matches first, then build the result at its exact size.
    if (!old_sub.utf8_data_.empty() && is_well_formed() && old_sub.is_well_formed()) {
        const std::string_view text(utf8_data_);
        const std::string_view old_bytes(old_sub.utf8_data_);
        const std::string_view new_bytes(new_sub.utf8_data_);
        const char* data = text.data();
        const std::size_t size = text.size();
        auto next_match = [&](std::size_t from) -> std::size_t {
            if (old_bytes.size() == 1) {
                const void* hit = from < size ? std::memchr(data + from, old_bytes[0], size - from) : nullptr;
                return hit ? static_cast<std::size_t>(static_cast<const char*>(hit) - data) : npos;
            }
            return text.find(old_bytes, from);
        };
        std::size_t count = 0;
        bool every_match = false;
        if (old_bytes.size() == 1) {
            // A plain loop vectorizes; a memchr call per match costs more on short text.
            const auto total = static_cast<std::size_t>(std::count(text.begin(), text.end(), old_bytes[0]));
            count = std::min(total, max_repl);
            every_match = count == total;
        } else {
            for (std::size_t pos = next_match(0); pos != npos && count < max_repl;
                 pos = next_match(pos + old_bytes.size())) {
                ++count;
            }
        }
        if (count == 0) return *this;

        std::string result;
        if (every_match && new_bytes.size() == 1) {
            // Every occurrence of one byte becomes another: one branch-free pass.
            result.resize(size);
            const char from = old_bytes[0];
            const char to = new_bytes[0];
            char* out = result.data();
            for (std::size_t i = 0; i < size; ++i) {
                out[i] = data[i] == from ? to : data[i];
            }
        } else if (old_bytes.size() == new_bytes.size()) {
            result = utf8_data_;
            std::size_t pos = 0;
            for (std::size_t k = 0; k < count; ++k, pos += old_bytes.size()) {
                pos = next_match(pos);
                std::memcpy(result.data() + pos, new_bytes.data(), new_bytes.size());
            }
        } else {
            result.resize(size - count * old_bytes.size() + count * new_bytes.size());
            char* out = result.data();
            std::size_t from = 0;
            for (std::size_t k = 0; k < count; ++k) {
                const std::size_t pos = next_match(from);
                std::memcpy(out, data + from, pos - from);
                out += pos - from;
                std::memcpy(out, new_bytes.data(), new_bytes.size());
                out += new_bytes.size();
                from = pos + old_bytes.size();
            }
            std::memcpy(out, data + from, size - from);
        }
        if (index_.known_ascii() && new_sub.index_.known_ascii()) {
            return from_ascii(std::move(result));
        }
        str replaced(std::move(result));
        if (new_sub.is_well_formed()) replaced.index_.mark_well_formed();
        return replaced;
    }

    std::string result;
    std::size_t repl_count = 0;

    // Bytes suffice for ASCII text, and for any well-formed text unless old_sub is empty
    // (then new_sub goes between code points, not bytes).
    const bool ascii = is_ascii();
    if (ascii || (!old_sub.utf8_data_.empty() && is_well_formed() && old_sub.is_well_formed())) {
        const std::string& text = utf8_data_;
        const std::string& old_bytes = old_sub.utf8_data_;
        const std::string& new_bytes = new_sub.utf8_data_;
        result.reserve(new_bytes.size() > old_bytes.size() ? text.size() + text.size() / 2 : text.size());
        if (old_bytes.empty()) {
            // Python inserts new_sub before every character and at the end.
            for (std::size_t i = 0; i <= text.size(); ++i) {
                if (repl_count < max_repl) {
                    result += new_bytes;
                    ++repl_count;
                }
                if (i < text.size()) result += text[i];
            }
        } else {
            std::size_t from = 0;
            while (repl_count < max_repl) {
                const std::size_t pos = text.find(old_bytes, from);
                if (pos == std::string::npos) break;
                result.append(text, from, pos - from);
                result += new_bytes;
                from = pos + old_bytes.size();
                ++repl_count;
            }
            result.append(text, from, std::string::npos);
        }
        if (ascii && (repl_count == 0 || new_sub.is_ascii())) {
            return from_ascii(std::move(result));
        }
        return str(std::move(result));
    }

    const auto main_cps = code_points();
    const std::string& new_bytes = new_sub.utf8_data_;

    if (old_sub.utf8_data_.empty()) {
        for (std::size_t i = 0; i <= main_cps.size(); ++i) {
            if (repl_count < max_repl) {
                result += new_bytes;
                ++repl_count;
            }
            if (i < main_cps.size()) append_utf8(main_cps[i], result);
        }
        return str(std::move(result));
    }

    const std::size_t old_len = old_sub.length();
    std::size_t from = 0;
    while (repl_count < max_repl) {
        const std::size_t pos = find(old_sub, from);
        if (pos == npos) break;
        result += encode_range(main_cps, from, pos);
        result += new_bytes;
        from = pos + old_len;
        ++repl_count;
    }
    result += encode_range(main_cps, from, main_cps.size());
    return str(std::move(result));
}

inline std::vector<str> str::partition(const str& sep) const {
    if (!sep.__bool__()) {
        throw ValueError("empty separator");
    }

    const std::size_t pos = find(sep);
    if (pos == npos) {
        return {*this, str(), str()};
    }

    return {
        substring(0, pos),
        sep,
        substring(pos + sep.length(), length())
    };
}

inline std::vector<str> str::rpartition(const str& sep) const {
    if (!sep.__bool__()) {
        throw ValueError("empty separator");
    }

    const std::size_t pos = rfind(sep);
    if (pos == npos) {
        return {str(), str(), *this};
    }

    return {
        substring(0, pos),
        sep,
        substring(pos + sep.length(), length())
    };
}

inline str str::format(const std::vector<str>& args,
    const std::unordered_map<std::string, str>& kwargs) const {
    return str(format_impl(utf8_data_, args, kwargs, false));
}

template<typename... Args, typename>
inline str str::format(Args&&... args) const {
    return format(std::vector<str>{format_value_to_str(std::forward<Args>(args))...}, {});
}

inline str str::format_map(const std::unordered_map<std::string, str>& mapping) const {
    return str(format_impl(utf8_data_, {}, mapping, true));
}

template<typename T>
inline str str::format_map(const std::unordered_map<std::string, T>& mapping) const {
    std::unordered_map<std::string, str> rendered;
    rendered.reserve(mapping.size());
    for (const auto& [key, value] : mapping) {
        rendered.emplace(key, format_value_to_str(value));
    }
    return format_map(rendered);
}

// ===== Split/Join =====
inline std::vector<str> str::split(const str& sep, std::size_t maxsplit) const {
    std::vector<str> result;

    // The byte ranges of the pieces wait on the stack, so that result is allocated once at its
    // exact size (in batches past 32 pieces) instead of growing piece by piece.
    constexpr std::size_t batch = 32;
    struct range { std::size_t start, end; };
    range ranges[batch];  // left uninitialized: only the first pending are read
    std::size_t pending = 0;
    auto flush = [&] {
        if (result.capacity() < result.size() + pending) {
            result.reserve(std::max(result.size() + pending, 2 * result.capacity()));
        }
        const bool ascii = index_.known_ascii();
        const std::string_view text(utf8_data_);
        for (std::size_t k = 0; k < pending; ++k) {
            str& piece = result.emplace_back(text.substr(ranges[k].start, ranges[k].end - ranges[k].start));
            if (ascii) {
                piece.index_.mark_ascii();
            } else {
                piece.index_.mark_well_formed();
            }
        }
        pending = 0;
    };
    auto add = [&](std::size_t start, std::size_t end) {
        if (pending == batch) flush();
        ranges[pending++] = {start, end};
    };

    if (sep.utf8_data_.empty() && is_well_formed()) {
        // Whitespace is found 64 bytes at a time as a bit mask (see space_mask); each change
        // between whitespace and not is a word boundary, so the boundaries come from the mask
        // with no branch per byte.
        const std::string_view text(utf8_data_);
        const std::size_t size = text.size();
        std::size_t splits = 0;
        std::size_t start = 0;
        bool in_word = false;
        bool previous_space = true;
        std::uint64_t carry = 0;
        for (std::size_t base = 0; base < size; base += 64) {
            const std::uint64_t spaces = space_mask(text, base, carry);
            std::uint64_t boundaries = spaces ^ ((spaces << 1) | (previous_space ? 1u : 0u));
            previous_space = (spaces >> 63) != 0;
            for (; boundaries != 0; boundaries &= boundaries - 1) {
                const std::size_t pos = base + static_cast<std::size_t>(std::countr_zero(boundaries));
                if (pos >= size) break;
                if (!in_word) {
                    if (splits == maxsplit) {
                        add(pos, size);
                        flush();
                        return result;
                    }
                    start = pos;
                } else {
                    add(start, pos);
                    ++splits;
                }
                in_word = !in_word;
            }
        }
        if (in_word) add(start, size);
        flush();
        return result;
    }

    if (!sep.utf8_data_.empty() && is_well_formed() && sep.is_well_formed()) {
        const std::string& text = utf8_data_;
        std::size_t start = 0;
        for (std::size_t splits = 0; maxsplit == npos || splits < maxsplit; ++splits) {
            const std::size_t pos = text.find(sep.utf8_data_, start);
            if (pos == std::string::npos) break;
            add(start, pos);
            start = pos + sep.utf8_data_.size();
        }
        add(start, text.size());
        flush();
        return result;
    }

    const auto main_cps = code_points();
    if (sep.utf8_data_.empty()) {
        std::size_t i = 0;
        std::size_t splits = 0;
        while (i < main_cps.size()) {
            while (i < main_cps.size() && py_isspace(main_cps[i])) ++i;
            if (i >= main_cps.size()) break;

            const std::size_t start = i;
            if (maxsplit != npos && splits == maxsplit) {
                result.push_back(substring(start, main_cps.size()));
                return result;
            }

            while (i < main_cps.size() && !py_isspace(main_cps[i])) ++i;
            result.push_back(substring(start, i));
            ++splits;
        }
        return result;
    }

    const std::size_t sep_len = sep.length();
    std::size_t splits = 0;
    std::size_t start = 0;
    while (maxsplit == npos || splits < maxsplit) {
        const std::size_t pos = find(sep, start);
        if (pos == npos) break;

        result.push_back(substring(start, pos));
        start = pos + sep_len;
        ++splits;
    }
    result.push_back(substring(start, main_cps.size()));
    return result;
}

inline std::vector<str> str::rsplit(const str& sep, std::size_t maxsplit) const {
    if (maxsplit == npos) {
        return split(sep, maxsplit);
    }

    const auto main_cps = code_points();
    std::vector<str> reversed_parts;

    if (sep.utf8_data_.empty()) {
        std::size_t right = main_cps.size();
        while (right > 0 && py_isspace(main_cps[right - 1])) {
            --right;
        }

        for (std::size_t splits = 0; right > 0 && splits < maxsplit; ++splits) {
            const std::size_t end = right;
            while (right > 0 && !py_isspace(main_cps[right - 1])) {
                --right;
            }
            reversed_parts.push_back(substring(right, end));

            while (right > 0 && py_isspace(main_cps[right - 1])) {
                --right;
            }
        }

        // Python keeps the leading whitespace of the remaining part.
        if (right > 0) {
            reversed_parts.push_back(substring(0, right));
        }

        std::reverse(reversed_parts.begin(), reversed_parts.end());
        return reversed_parts;
    }

    if (is_well_formed() && sep.is_well_formed()) {
        const std::string& text = utf8_data_;
        std::size_t end = text.size();
        for (std::size_t splits = 0; splits < maxsplit && end >= sep.utf8_data_.size(); ++splits) {
            const std::size_t pos = text.rfind(sep.utf8_data_, end - sep.utf8_data_.size());
            if (pos == std::string::npos) break;
            reversed_parts.push_back(byte_range(pos + sep.utf8_data_.size(), end));
            end = pos;
        }
        reversed_parts.push_back(byte_range(0, end));
        std::reverse(reversed_parts.begin(), reversed_parts.end());
        return reversed_parts;
    }

    const std::size_t sep_len = sep.length();
    std::size_t end = main_cps.size();
    for (std::size_t splits = 0; splits < maxsplit; ++splits) {
        const std::size_t pos = rfind(sep, 0, end);
        if (pos == npos) {
            break;
        }
        reversed_parts.push_back(substring(pos + sep_len, end));
        end = pos;
    }

    reversed_parts.push_back(substring(0, end));
    std::reverse(reversed_parts.begin(), reversed_parts.end());
    return reversed_parts;
}

inline std::vector<str> str::splitlines(bool keepends) const {
    const auto cps = code_points();
    std::vector<str> result;

    std::size_t start = 0;
    std::size_t i = 0;
    while (i < cps.size()) {
        const std::size_t break_len = splitline_break_length(cps, i);
        if (break_len == 0) {
            ++i;
            continue;
        }

        const std::size_t line_end = keepends ? i + break_len : i;
        result.push_back(substring(start, line_end));
        i += break_len;
        start = i;
    }

    if (start < cps.size()) {
        result.push_back(substring(start, cps.size()));
    }

    return result;
}

inline str str::join(const std::vector<str>& parts) const {
    const str& sep = *this;
    std::size_t size = parts.empty() ? 0 : sep.utf8_data_.size() * (parts.size() - 1);
    bool ascii = sep.index_.known_ascii() || sep.utf8_data_.empty();
    for (const auto& part : parts) {
        size += part.utf8_data_.size();
        ascii = ascii && part.index_.known_ascii();
    }
    std::string result;
    result.reserve(size);
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) result += sep.utf8_data_;
        result += parts[i].utf8_data_;
    }
    return ascii ? from_ascii(std::move(result)) : str(std::move(result));
}

// ===== Stripping =====
namespace {

// The [left, right) code point range that remains after stripping chars (whitespace when
// chars is empty) from the sides selected.
inline std::pair<std::size_t, std::size_t> strip_range(const detail::code_point_view& cps,
    const detail::code_point_view& chars, bool strip_left, bool strip_right) {
    auto stripped = [&](code_point cp) {
        if (chars.empty()) return py_isspace(cp);
        for (code_point c : chars) {
            if (c == cp) return true;
        }
        return false;
    };
    std::size_t left = 0;
    std::size_t right = cps.size();
    if (strip_left) {
        while (left < right && stripped(cps[left])) ++left;
    }
    if (strip_right) {
        while (right > left && stripped(cps[right - 1])) --right;
    }
    return {left, right};
}

} // namespace

// Strips by bytes when the text is well-formed and chars is whitespace (matched as in
// space_length) or ASCII (an ASCII byte is always a whole character). Returns false when the
// code points are needed instead.
inline bool str::strip_bytes(const str& chars, bool strip_left, bool strip_right,
    std::size_t& left, std::size_t& right) const {
    if (!is_well_formed()) return false;
    const std::string_view text(utf8_data_);
    left = 0;
    right = text.size();
    if (chars.utf8_data_.empty()) {
        if (strip_left) {
            while (left < right) {
                const std::size_t len = space_length(text, left);
                if (len == 0) break;
                left += len;
            }
        }
        if (strip_right) {
            while (right > left) {
                const std::size_t len = space_length_before(text, right);
                if (len == 0) break;
                right -= len;
            }
        }
        return true;
    }
    if (!chars.is_well_formed() || !chars.index_.known_ascii()) return false;
    std::uint64_t set[2] = {0, 0};
    for (const char c : chars.utf8_data_) {
        set[static_cast<unsigned char>(c) >> 6] |= std::uint64_t{1} << (c & 63);
    }
    auto in_set = [&](std::size_t i) {
        const auto c = static_cast<unsigned char>(text[i]);
        return c < 0x80 && ((set[c >> 6] >> (c & 63)) & 1) != 0;
    };
    if (strip_left) {
        while (left < right && in_set(left)) ++left;
    }
    if (strip_right) {
        while (right > left && in_set(right - 1)) --right;
    }
    return true;
}

inline str str::strip_copy(const str& chars, bool strip_left, bool strip_right) const {
    std::size_t left = 0;
    std::size_t right = 0;
    if (strip_bytes(chars, strip_left, strip_right, left, right)) {
        return left == 0 && right == utf8_data_.size() ? *this : byte_range(left, right);
    }
    const auto cps = code_points();
    const auto [first, last] = strip_range(cps, chars.code_points(), strip_left, strip_right);
    return first == 0 && last == cps.size() ? *this : substring(first, last);
}

// Strips this (an rvalue) in place: no allocation, as Python's strip returns the same object
// when there is nothing to strip.
inline str str::strip_moved(const str& chars, bool strip_left, bool strip_right) {
    std::size_t left = 0;
    std::size_t right = 0;
    if (!strip_bytes(chars, strip_left, strip_right, left, right)) {
        return strip_copy(chars, strip_left, strip_right);
    }
    if (left != 0 || right != utf8_data_.size()) {
        utf8_data_.erase(right);
        utf8_data_.erase(0, left);
        if (!index_.known_ascii()) index_.mark_well_formed();
    }
    return std::move(*this);
}

inline str str::strip(const str& chars) const& { return strip_copy(chars, true, true); }
inline str str::lstrip(const str& chars) const& { return strip_copy(chars, true, false); }
inline str str::rstrip(const str& chars) const& { return strip_copy(chars, false, true); }
inline str str::strip(const str& chars) && { return strip_moved(chars, true, true); }
inline str str::lstrip(const str& chars) && { return strip_moved(chars, true, false); }
inline str str::rstrip(const str& chars) && { return strip_moved(chars, false, true); }

// ===== Alignment =====
namespace {

inline std::string fill_text(std::size_t count, code_point fillchar) {
    if (fillchar == 0 || fillchar > 0x10FFFF) throw UnicodeError("Invalid fill character");
    std::string one;
    append_utf8(fillchar, one);
    std::string out;
    out.reserve(count * one.size());
    for (std::size_t i = 0; i < count; ++i) out += one;
    return out;
}

} // namespace

inline str str::center(std::size_t width, code_point fillchar) const {
    if (fillchar == 0 || fillchar > 0x10FFFF) throw UnicodeError("Invalid fill character");
    const std::size_t len = length();
    if (len >= width) return *this;

    // Python's rule: an odd pad puts the extra fill on the left when width is odd.
    const std::size_t pad = width - len;
    const std::size_t left = pad / 2 + (pad & width & 1);
    std::string result = fill_text(left, fillchar) + utf8_data_ + fill_text(pad - left, fillchar);
    return is_ascii() && fillchar < 0x80 ? from_ascii(std::move(result)) : str(std::move(result));
}

inline str str::ljust(std::size_t width, code_point fillchar) const {
    if (fillchar == 0 || fillchar > 0x10FFFF) throw UnicodeError("Invalid fill character");
    const std::size_t len = length();
    if (len >= width) return *this;

    std::string result = utf8_data_ + fill_text(width - len, fillchar);
    return is_ascii() && fillchar < 0x80 ? from_ascii(std::move(result)) : str(std::move(result));
}

inline str str::rjust(std::size_t width, code_point fillchar) const {
    if (fillchar == 0 || fillchar > 0x10FFFF) throw UnicodeError("Invalid fill character");
    const std::size_t len = length();
    if (len >= width) return *this;

    std::string result = fill_text(width - len, fillchar) + utf8_data_;
    return is_ascii() && fillchar < 0x80 ? from_ascii(std::move(result)) : str(std::move(result));
}

inline str str::zfill(std::size_t width) const {
    const std::size_t len = length();
    if (len >= width) return *this;

    const std::string zeros(width - len, '0');
    std::string result;
    if (!utf8_data_.empty() && (utf8_data_[0] == '+' || utf8_data_[0] == '-')) {
        result = utf8_data_[0] + zeros + utf8_data_.substr(1);
    } else {
        result = zeros + utf8_data_;
    }
    return is_ascii() ? from_ascii(std::move(result)) : str(std::move(result));
}

// ===== String Properties =====
inline bool str::isalpha() const {
    const auto cps = code_points();
    if (cps.empty()) return false;
    for (code_point cp : cps) {
        if (!detail::unicode::has(cp, detail::unicode::alpha)) return false;
    }
    return true;
}

inline bool str::isalnum() const {
    const auto cps = code_points();
    if (cps.empty()) return false;
    // Python: each character is alphabetic or has a numeric value (decimal, digit or numeric).
    for (code_point cp : cps) {
        if (!detail::unicode::has(cp, detail::unicode::alpha | detail::unicode::decimal | detail::unicode::digit | detail::unicode::numeric)) return false;
    }
    return true;
}

inline bool str::isdigit() const {
    const auto cps = code_points();
    if (cps.empty()) return false;
    for (code_point cp : cps) {
        if (!detail::unicode::has(cp, detail::unicode::digit)) return false;
    }
    return true;
}

inline bool str::isdecimal() const {
    const auto cps = code_points();
    if (cps.empty()) return false;
    for (code_point cp : cps) {
        if (!detail::unicode::has(cp, detail::unicode::decimal)) return false;
    }
    return true;
}

inline bool str::isnumeric() const {
    const auto cps = code_points();
    if (cps.empty()) return false;
    for (code_point cp : cps) {
        if (!detail::unicode::has(cp, detail::unicode::numeric)) return false;
    }
    return true;
}

inline bool str::islower() const {
    bool has_cased = false;
    for (code_point cp : code_points()) {
        if (py_isupper(cp) || py_istitle(cp)) return false;
        if (py_islower(cp)) has_cased = true;
    }
    return has_cased;
}

inline bool str::isupper() const {
    bool has_cased = false;
    for (code_point cp : code_points()) {
        if (py_islower(cp) || py_istitle(cp)) return false;
        if (py_isupper(cp)) has_cased = true;
    }
    return has_cased;
}

inline bool str::istitle() const {
    // Python: uppercase/titlecase only after an uncased character, lowercase only after a
    // cased one, and at least one cased character.
    bool cased = false;
    bool previous_is_cased = false;
    for (code_point cp : code_points()) {
        if (py_isupper(cp) || py_istitle(cp)) {
            if (previous_is_cased) return false;
            previous_is_cased = cased = true;
        } else if (py_islower(cp)) {
            if (!previous_is_cased) return false;
            previous_is_cased = cased = true;
        } else {
            previous_is_cased = false;
        }
    }
    return cased;
}

inline bool str::isspace() const {
    const auto cps = code_points();
    if (cps.empty()) return false;
    for (code_point cp : cps) {
        if (!py_isspace(cp)) return false;
    }
    return true;
}

inline bool str::isprintable() const {
    for (code_point cp : code_points()) {
        if (!is_printable(cp)) return false;
    }
    return true;
}

inline bool str::isidentifier() const {
    const auto cps = code_points();
    if (cps.empty() || !is_identifier_start(cps[0])) {
        return false;
    }
    for (std::size_t i = 1; i < cps.size(); ++i) {
        if (!is_identifier_continue(cps[i])) {
            return false;
        }
    }
    return true;
}

// ===== Start/End =====
inline bool str::startswith(const str& prefix, std::size_t start, std::size_t end) const {
    const auto main_cps = code_points();
    const auto prefix_cps = prefix.code_points();

    if (end > main_cps.size()) end = main_cps.size();
    if (start > end || prefix_cps.size() > end - start) return false;

    for (std::size_t i = 0; i < prefix_cps.size(); ++i) {
        if (main_cps[start + i] != prefix_cps[i]) return false;
    }
    return true;
}

inline bool str::endswith(const str& suffix, std::size_t start, std::size_t end) const {
    const auto main_cps = code_points();
    const auto suffix_cps = suffix.code_points();

    if (end > main_cps.size()) end = main_cps.size();
    if (start > end || suffix_cps.size() > end - start) return false;

    const std::size_t pos = end - suffix_cps.size();
    for (std::size_t i = 0; i < suffix_cps.size(); ++i) {
        if (main_cps[pos + i] != suffix_cps[i]) return false;
    }
    return true;
}

inline str str::removeprefix(const str& prefix) const {
    if (prefix.__bool__() && startswith(prefix)) {
        return substring(prefix.length(), length());
    }
    return *this;
}

inline str str::removesuffix(const str& suffix) const {
    if (suffix.__bool__() && endswith(suffix)) {
        return substring(0, length() - suffix.length());
    }
    return *this;
}

// ===== Translation =====
inline str str::translate(const std::unordered_map<code_point, std::optional<code_point>>& table) const {
    std::vector<code_point> result;
    result.reserve(utf8_data_.size());

    for (code_point cp : code_points()) {
        auto it = table.find(cp);
        if (it == table.end()) {
            result.push_back(cp);
        } else if (it->second) {
            result.push_back(*it->second);
        }
        // else: mapped to None, so the character is deleted
    }

    return str(result);
}

inline std::unordered_map<code_point, std::optional<code_point>> str::maketrans(
    const std::vector<std::pair<code_point, std::optional<code_point>>>& table) {
    std::unordered_map<code_point, std::optional<code_point>> result;
    for (const auto& [from, to] : table) {
        result[from] = to;
    }
    return result;
}

// ===== Encoding =====
namespace detail {

// For pyish code that builds strs from bytes it has already checked (e.g. io's line reader),
// so they never check again.
struct str_access {
    static str from_ascii(std::string bytes) { return str::from_ascii(std::move(bytes)); }
    static str from_well_formed(std::string bytes) {
        str result(std::move(bytes));
        result.index_.mark_well_formed();
        return result;
    }
    static bool known_ascii(const str& s) noexcept { return s.index_.known_ascii(); }
    // Rewrites s in place (reusing its buffer): bytes() forgets what was known about the old
    // text; then mark() records what the caller knows of the new.
    static std::string& bytes(str& s) noexcept {
        s.index_ = str_index();
        return s.utf8_data_;
    }
    static void mark(str& s, bool ascii) noexcept {
        if (ascii) {
            s.index_.mark_ascii();
        } else {
            s.index_.mark_well_formed();
        }
    }
    static bool is_well_formed(const str& s) { return s.is_well_formed(); }
};

} // namespace detail

inline str str::const_iterator::operator*() const {
    const auto* s = reinterpret_cast<const unsigned char*>(p_);
    if (*s < 0x80) {
        return detail::str_access::from_ascii(std::string(1, static_cast<char>(*s)));
    }
    std::uint32_t cp = 0;
    bool ok;
    const std::size_t len = detail::decode_utf8_one(s, static_cast<std::size_t>(end_ - p_), 0, cp, ok);
    return detail::str_access::from_well_formed(ok ? std::string(p_, len) : std::string("\xEF\xBF\xBD"));
}

inline str::const_iterator& str::const_iterator::operator++() noexcept {
    const auto* s = reinterpret_cast<const unsigned char*>(p_);
    if (*s < 0x80) {
        ++p_;
    } else {
        std::uint32_t cp = 0;
        bool ok;
        p_ += detail::decode_utf8_one(s, static_cast<std::size_t>(end_ - p_), 0, cp, ok);
    }
    return *this;
}

namespace detail {

// The number of code points in well-formed UTF-8: its non-continuation bytes, eight at a time.
inline std::size_t count_code_points(std::string_view utf8) noexcept {
    const char* p = utf8.data();
    std::size_t n = utf8.size();
    std::size_t continuations = 0;
    for (; n >= 8; p += 8, n -= 8) {
        std::uint64_t word;
        std::memcpy(&word, p, 8);
        continuations += static_cast<std::size_t>(std::popcount(word & ~(word << 1) & 0x8080808080808080ULL));
    }
    for (; n > 0; ++p, --n) {
        continuations += (static_cast<unsigned char>(*p) & 0xC0) == 0x80;
    }
    return utf8.size() - continuations;
}

// The codec an encoding name selects, by Python's spelling rules (case, '-', '_' and spaces do
// not matter) and its usual aliases; nullopt for a codec pyish lacks.
inline std::optional<codec> lookup_codec(std::string_view encoding) {
    std::string name;
    for (char c : encoding) {
        if (c == '-' || c == '_' || c == ' ') continue;
        name += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (name == "utf8" || name == "u8" || name == "utf" || name == "cp65001") return codec::utf8;
    if (name == "ascii" || name == "usascii" || name == "us" || name == "646" || name == "csascii" ||
        name == "cp367" || name == "ibm367" || name == "iso646us") {
        return codec::ascii;
    }
    if (name == "latin1" || name == "latin" || name == "l1" || name == "iso88591" || name == "8859" ||
        name == "cp819" || name == "ibm819" || name == "isoir100" || name == "csisolatin1") {
        return codec::latin1;
    }
    return std::nullopt;
}

inline codec require_codec(std::string_view encoding) {
    if (const auto found = lookup_codec(encoding)) return *found;
    throw LookupError("unknown encoding: " + std::string(encoding));
}

inline const char* codec_name(codec c) {
    return c == codec::utf8 ? "utf-8" : c == codec::ascii ? "ascii" : "latin-1";
}

[[noreturn]] inline void unknown_error_handler(std::string_view errors) {
    throw LookupError("unknown error handler name '" + std::string(errors) + "'");
}

inline void append_hex(std::string& out, std::uint32_t value, int digits) {
    static const char hex[] = "0123456789abcdef";
    for (int shift = 4 * (digits - 1); shift >= 0; shift -= 4) {
        out += hex[(value >> shift) & 15];
    }
}

// Python's escape for a code point in backslashreplace output and in error messages.
inline void append_escape(std::string& out, std::uint32_t cp) {
    if (cp <= 0xFF) {
        out += "\\x";
        append_hex(out, cp, 2);
    } else if (cp <= 0xFFFF) {
        out += "\\u";
        append_hex(out, cp, 4);
    } else {
        out += "\\U";
        append_hex(out, cp, 8);
    }
}

} // namespace detail

// As Python's str.encode, returning the bytes. Ill-formed UTF-8 in this str reads as U+FFFD
// (as everywhere in pyish), so it encodes as U+FFFD. errors applies to characters the codec
// cannot encode: strict, ignore, replace ('?'), backslashreplace or xmlcharrefreplace.
inline std::string str::encode(const std::string& encoding, const std::string& errors) const {
    const detail::codec c = detail::require_codec(encoding);
    if (is_well_formed() && (c == detail::codec::utf8 || is_ascii())) {
        return utf8_data_;
    }
    const auto cps = code_points();
    if (c == detail::codec::utf8) {
        return encode_range(cps, 0, cps.size());
    }
    const std::uint32_t limit = c == detail::codec::ascii ? 0x80 : 0x100;
    std::string out;
    out.reserve(cps.size());
    for (std::size_t i = 0; i < cps.size();) {
        const std::uint32_t cp = cps[i];
        if (cp < limit) {
            out += static_cast<char>(cp);
            ++i;
            continue;
        }
        // Python's handlers take the whole run of characters the codec cannot encode.
        std::size_t end = i + 1;
        while (end < cps.size() && cps[end] >= limit) ++end;
        if (errors == "strict") {
            std::string message = std::string("'") + detail::codec_name(c) + "' codec can't encode ";
            if (end - i == 1) {
                message += "character '";
                detail::append_escape(message, cp);
                message += "' in position " + std::to_string(i);
            } else {
                message += "characters in position " + std::to_string(i) + "-" + std::to_string(end - 1);
            }
            message += c == detail::codec::ascii ? ": ordinal not in range(128)" : ": ordinal not in range(256)";
            throw UnicodeEncodeError(message);
        }
        for (std::size_t k = i; k < end; ++k) {
            if (errors == "replace") {
                out += '?';
            } else if (errors == "backslashreplace") {
                detail::append_escape(out, cps[k]);
            } else if (errors == "xmlcharrefreplace") {
                out += "&#" + std::to_string(cps[k]) + ";";
            } else if (errors != "ignore") {
                detail::unknown_error_handler(errors);
            }
        }
        i = end;
    }
    return out;
}

// errors is "strict" (raise UnicodeDecodeError), "replace" (U+FFFD), "ignore" (drop) or
// "backslashreplace" (\xNN per byte), each applied to every maximal ill-formed subpart (for
// UTF-8) or byte (for ASCII), as in Python. As there, the handler name is only looked up when
// there is an error to handle. Well-formed input is validated, then copied: it is never
// decoded to code points.
inline str str::decode(std::string_view bytes, std::string_view encoding, std::string_view errors) {
    const detail::codec c = detail::require_codec(encoding);
    bool ascii = true;
    const std::size_t first_bad = c == detail::codec::utf8 ? detail::find_invalid_utf8(bytes, ascii)
        : detail::is_ascii(bytes) ? npos
        : 0;
    if (first_bad == npos) {
        return ascii ? from_ascii(std::string(bytes)) : str(std::string(bytes));
    }

    if (c == detail::codec::latin1) {
        std::string result;
        result.reserve(bytes.size() + bytes.size() / 2);
        for (const char b : bytes) append_utf8(static_cast<unsigned char>(b), result);
        return str(std::move(result));
    }

    std::string result;
    std::size_t copied = 0;
    auto bad = [&](std::size_t start, std::size_t end) {
        result.append(bytes, copied, start - copied);
        copied = end;
        const auto lead = static_cast<unsigned char>(bytes[start]);
        if (errors == "strict") {
            const char* reason = c == detail::codec::ascii ? "ordinal not in range(128)"
                : lead < 0xC2 || lead > 0xF4 ? "invalid start byte"
                : end == bytes.size() ? "unexpected end of data"
                : "invalid continuation byte";
            std::string where;
            if (end - start == 1) {
                where = "byte 0x";
                detail::append_hex(where, lead, 2);
                where += " in position " + std::to_string(start);
            } else {
                where = "bytes in position " + std::to_string(start) + "-" + std::to_string(end - 1);
            }
            throw UnicodeDecodeError(std::string("'") + detail::codec_name(c) + "' codec can't decode " +
                where + ": " + reason);
        } else if (errors == "replace") {
            append_utf8(0xFFFD, result);
        } else if (errors == "backslashreplace") {
            for (std::size_t k = start; k < end; ++k) {
                detail::append_escape(result, static_cast<unsigned char>(bytes[k]));
            }
        } else if (errors != "ignore") {
            detail::unknown_error_handler(errors);
        }
    };
    if (c == detail::codec::ascii) {
        for (std::size_t i = first_bad; i < bytes.size(); ++i) {
            if (static_cast<unsigned char>(bytes[i]) >= 0x80) bad(i, i + 1);
        }
    } else {
        copied = first_bad;
        result.assign(bytes.substr(0, first_bad));
        detail::decode_utf8_with(bytes.substr(first_bad),
            [](code_point) {},
            [&](std::size_t start, std::size_t end) { bad(start + first_bad, end + first_bad); });
    }
    result.append(bytes, copied, std::string_view::npos);
    return str(std::move(result));
}

inline str str::expandtabs(std::size_t tabsize) const {
    std::string result;
    std::size_t column = 0;

    for (code_point cp : code_points()) {
        if (cp == '\t') {
            const std::size_t spaces = tabsize == 0 ? 0 : (tabsize - (column % tabsize));
            result.append(spaces, ' ');
            column += spaces;
            continue;
        }

        append_utf8(cp, result);
        if (cp == '\n' || cp == '\r') {
            column = 0;
        } else {
            ++column;
        }
    }

    return str(std::move(result));
}

// ——— CRTP special methods (Python-style __*__) ———
// Python's escaping, but always in double quotes (a pyish convention: see the dict tests),
// so a double quote is escaped and a single quote is not.
inline str str::__repr__() const {
    static const char digits[] = "0123456789abcdef";
    std::string result = "\"";
    auto append_hex = [&](char prefix, code_point cp, int width) {
        result += '\\';
        result += prefix;
        for (int shift = (width - 1) * 4; shift >= 0; shift -= 4) {
            result += digits[(cp >> shift) & 0xF];
        }
    };
    for (code_point cp : code_points()) {
        if (cp == '"' || cp == '\\') {
            result += '\\';
            result += static_cast<char>(cp);
        } else if (cp == '\n') {
            result += "\\n";
        } else if (cp == '\r') {
            result += "\\r";
        } else if (cp == '\t') {
            result += "\\t";
        } else if (cp < ' ' || cp == 0x7F) {
            append_hex('x', cp, 2);
        } else if (cp < 0x7F || is_printable(cp)) {
            append_utf8(cp, result);
        } else if (cp <= 0xFF) {
            append_hex('x', cp, 2);
        } else if (cp <= 0xFFFF) {
            append_hex('u', cp, 4);
        } else {
            append_hex('U', cp, 8);
        }
    }
    result += '"';
    return str(std::move(result));
}

inline str str::__str__() const {
    return str(utf8_data_);
}

inline bool str::__bool__() const {
    return !utf8_data_.empty();
}

inline std::size_t str::__hash__() const {
    return std::hash<std::string>{}(utf8_data_);
}

inline bool str::__eq__(const str& other) const {
    return utf8_data_ == other.utf8_data_;
}

inline bool str::__ne__(const str& other) const {
    return utf8_data_ != other.utf8_data_;
}

inline bool str::__lt__(const str& other) const {
    return utf8_data_ < other.utf8_data_;
}

inline bool str::__le__(const str& other) const {
    return utf8_data_ <= other.utf8_data_;
}

inline bool str::__gt__(const str& other) const {
    return utf8_data_ > other.utf8_data_;
}

inline bool str::__ge__(const str& other) const {
    return utf8_data_ >= other.utf8_data_;
}

} // end namespace pyish
