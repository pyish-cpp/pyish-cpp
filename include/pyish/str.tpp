#pragma once

#if !defined(PYISH_STR_H)
#  error "str.tpp must be included AFTER str.h"
#endif

#include "pyish/str.h"
#include <algorithm>
#include <cctype>
#include <sstream>
#include <stdexcept>
#include <unicode/locid.h>
#include <unicode/ucasemap.h>
#include <unicode/uchar.h>
#include <unicode/unistr.h>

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
    return cp == '_' || u_hasBinaryProperty(cp, UCHAR_XID_START);
}

inline bool is_identifier_continue(code_point cp) {
    return cp == '_' || u_hasBinaryProperty(cp, UCHAR_XID_CONTINUE);
}

// Case predicates as Python defines them: the Uppercase and Lowercase properties (which
// include e.g. Roman numerals and U+00AA), and the Lt category for titlecase.
inline bool py_isupper(code_point cp) { return u_isUUppercase(static_cast<UChar32>(cp)); }
inline bool py_islower(code_point cp) { return u_isULowercase(static_cast<UChar32>(cp)); }
inline bool py_istitle(code_point cp) { return u_istitle(static_cast<UChar32>(cp)); }
inline bool py_iscased(code_point cp) { return u_hasBinaryProperty(static_cast<UChar32>(cp), UCHAR_CASED); }
inline bool py_iscase_ignorable(code_point cp) {
    return u_hasBinaryProperty(static_cast<UChar32>(cp), UCHAR_CASE_IGNORABLE);
}

// Python's definition: everything except the Other (C*) and Separator (Z*) categories, but
// the ASCII space is printable.
inline bool is_printable(code_point cp) {
    if (cp == ' ') return true;
    switch (u_charType(static_cast<UChar32>(cp))) {
    case U_CONTROL_CHAR: case U_FORMAT_CHAR: case U_SURROGATE: case U_PRIVATE_USE_CHAR:
    case U_UNASSIGNED: case U_SPACE_SEPARATOR: case U_LINE_SEPARATOR: case U_PARAGRAPH_SEPARATOR:
        return false;
    default:
        return true;
    }
}

using detail::append_utf8;

// Python's whitespace (str.split, str.strip, str.isspace) restricted to ASCII.
inline bool is_ascii_space(unsigned char c) {
    return c == ' ' || (c >= '\t' && c <= '\r') || (c >= 0x1C && c <= 0x1F);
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

// The byte offset n code points after byte pos, in well-formed UTF-8.
inline std::size_t advance_utf8(std::string_view s, std::size_t pos, std::size_t n) {
    for (; n > 0 && pos < s.size(); --n) {
        const unsigned char c = static_cast<unsigned char>(s[pos]);
        pos += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    }
    return pos;
}

// Whether the code point at byte i of well-formed UTF-8 is whitespace; sets len to its size.
inline bool space_at(std::string_view s, std::size_t i, std::size_t& len) {
    const auto* p = reinterpret_cast<const unsigned char*>(s.data()) + i;
    if (p[0] < 0x80) {
        len = 1;
        return is_ascii_space(p[0]);
    }
    code_point cp;
    if (p[0] < 0xE0) {
        len = 2; cp = ((p[0] & 0x1Fu) << 6) | (p[1] & 0x3Fu);
    } else if (p[0] < 0xF0) {
        len = 3; cp = ((p[0] & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
    } else {
        len = 4; cp = ((p[0] & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12) | ((p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
    }
    return u_isspace(static_cast<UChar32>(cp));
}

using utf8_case_function = int32_t (*)(const UCaseMap*, char*, int32_t, const char*, int32_t, UErrorCode*);

// Full case mapping of well-formed UTF-8 with the root locale, without converting to UTF-16.
inline std::string map_case_utf8(const std::string& text, utf8_case_function map) {
    struct case_map {
        UCaseMap* map = nullptr;
        case_map() {
            UErrorCode status = U_ZERO_ERROR;
            map = ucasemap_open("", 0, &status);
            if (U_FAILURE(status)) map = nullptr;
        }
        ~case_map() { ucasemap_close(map); }
    };
    static thread_local case_map root;
    if (root.map == nullptr) {
        throw UnicodeError("could not open the ICU case map");
    }
    std::string out(text.size() + text.size() / 2 + 8, '\0');
    UErrorCode status = U_ZERO_ERROR;
    int32_t n = map(root.map, out.data(), static_cast<int32_t>(out.size()),
        text.data(), static_cast<int32_t>(text.size()), &status);
    if (status == U_BUFFER_OVERFLOW_ERROR) {
        out.resize(static_cast<std::size_t>(n));
        status = U_ZERO_ERROR;
        n = map(root.map, out.data(), n, text.data(), static_cast<int32_t>(text.size()), &status);
    }
    if (U_FAILURE(status)) {
        throw UnicodeError("case mapping failed");
    }
    out.resize(static_cast<std::size_t>(n));
    return out;
}

enum class case_mapping { upper, lower, title };

// Appends the full (possibly multi-code-point) case mapping of one code point, without
// context: ß -> SS, ﬁ -> Fi, İ -> i̇.
inline void append_case_mapping(code_point cp, case_mapping mapping, std::vector<code_point>& out) {
    if (cp < 0x80) {
        if (mapping == case_mapping::lower) {
            out.push_back(cp >= 'A' && cp <= 'Z' ? cp + 32 : cp);
        } else {
            out.push_back(cp >= 'a' && cp <= 'z' ? cp - 32 : cp);
        }
        return;
    }
    icu::UnicodeString us(static_cast<UChar32>(cp));
    const icu::Locale& root = icu::Locale::getRoot();
    switch (mapping) {
    case case_mapping::upper: us.toUpper(root); break;
    case case_mapping::lower: us.toLower(root); break;
    case case_mapping::title:
        us.toTitle(nullptr, root, U_TITLECASE_NO_LOWERCASE | U_TITLECASE_NO_BREAK_ADJUSTMENT);
        break;
    }
    for (int32_t i = 0; i < us.length();) {
        const UChar32 mapped = us.char32At(i);
        out.push_back(static_cast<code_point>(mapped));
        i += U16_LENGTH(mapped);
    }
}

// Python's lowercasing of cps[i]: capital sigma becomes final sigma (U+03C2) when it ends a
// word, i.e. it follows a cased letter and no cased letter follows, skipping case-ignorables.
inline void append_lower_at(const detail::code_point_view& cps, std::size_t i, std::vector<code_point>& out) {
    if (cps[i] != 0x3A3) {
        append_case_mapping(cps[i], case_mapping::lower, out);
        return;
    }
    std::size_t j = i;
    while (j > 0 && py_iscase_ignorable(cps[j - 1])) --j;
    bool final_sigma = j > 0 && py_iscased(cps[j - 1]);
    if (final_sigma) {
        std::size_t k = i + 1;
        while (k < cps.size() && py_iscase_ignorable(cps[k])) ++k;
        final_sigma = k == cps.size() || !py_iscased(cps[k]);
    }
    out.push_back(final_sigma ? 0x3C2 : 0x3C3);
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
    if (index_.known_ascii()) {
        return from_ascii(utf8_data_.substr(start, end - start));
    }
    return str(utf8_data_.substr(start, end - start));
}

inline str str::substring(std::size_t start, std::size_t end) const {
    const auto cps = code_points();
    if (start > cps.size()) start = cps.size();
    if (end > cps.size()) end = cps.size();
    if (start >= end) return str();
    if (is_ascii()) {
        return from_ascii(utf8_data_.substr(start, end - start));
    }
    if (is_well_formed()) {
        const std::size_t first = advance_utf8(utf8_data_, 0, start);
        return byte_range(first, advance_utf8(utf8_data_, first, end - start));
    }
    return str(encode_range(cps, start, end));
}

inline str str::slice(int start, int stop, int step) const {
    const auto cps = code_points();
    const int len = static_cast<int>(cps.size());

    if (step == 0) throw ValueError("slice step cannot be zero");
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
inline str str::upper() const {
    if (is_ascii()) {
        std::string result = utf8_data_;
        for (char& c : result) {
            if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
        }
        return from_ascii(std::move(result));
    }
    if (is_well_formed()) {
        return str(map_case_utf8(utf8_data_, ucasemap_utf8ToUpper));
    }
    icu::UnicodeString us = icu::UnicodeString::fromUTF8(utf8_data_);
    us.toUpper(icu::Locale::getRoot());
    std::string result;
    us.toUTF8String(result);
    return str(std::move(result));
}

inline str str::lower() const {
    if (is_ascii()) {
        std::string result = utf8_data_;
        for (char& c : result) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        }
        return from_ascii(std::move(result));
    }
    if (is_well_formed()) {
        return str(map_case_utf8(utf8_data_, ucasemap_utf8ToLower));
    }
    icu::UnicodeString us = icu::UnicodeString::fromUTF8(utf8_data_);
    us.toLower(icu::Locale::getRoot());
    std::string result;
    us.toUTF8String(result);
    return str(std::move(result));
}

inline str str::casefold() const {
    if (is_ascii()) {
        return lower();
    }
    if (is_well_formed()) {
        return str(map_case_utf8(utf8_data_, [](const UCaseMap* map, char* dest, int32_t capacity,
            const char* src, int32_t length, UErrorCode* status) {
            return ucasemap_utf8FoldCase(map, dest, capacity, src, length, status);
        }));
    }
    icu::UnicodeString us = icu::UnicodeString::fromUTF8(utf8_data_);
    us.foldCase();
    std::string result;
    us.toUTF8String(result);
    return str(std::move(result));
}

inline str str::capitalize() const {
    const auto cps = code_points();
    if (cps.empty()) return str("");

    std::vector<code_point> result;
    result.reserve(cps.size());
    append_case_mapping(cps[0], case_mapping::title, result);
    for (std::size_t i = 1; i < cps.size(); ++i) {
        append_lower_at(cps, i, result);
    }
    return str(result);
}

// Python's rule, not Unicode word boundaries: a cased character that follows a cased
// character is lowercased, any other is titlecased (so "3rd" -> "3Rd", "they're" -> "They'Re").
inline str str::title() const {
    const auto cps = code_points();
    std::vector<code_point> result;
    result.reserve(cps.size());
    bool previous_is_cased = false;
    for (std::size_t i = 0; i < cps.size(); ++i) {
        if (previous_is_cased) {
            append_lower_at(cps, i, result);
        } else {
            append_case_mapping(cps[i], case_mapping::title, result);
        }
        previous_is_cased = py_iscased(cps[i]);
    }
    return str(result);
}

inline str str::swapcase() const {
    const auto cps = code_points();
    std::vector<code_point> result;
    result.reserve(cps.size());
    for (std::size_t i = 0; i < cps.size(); ++i) {
        if (py_isupper(cps[i])) {
            append_lower_at(cps, i, result);
        } else if (py_islower(cps[i])) {
            append_case_mapping(cps[i], case_mapping::upper, result);
        } else {
            result.push_back(cps[i]);
        }
    }
    return str(result);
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

    if (sep.utf8_data_.empty() && is_well_formed()) {
        const std::string_view text(utf8_data_);
        std::size_t i = 0;
        std::size_t len = 0;
        std::size_t splits = 0;
        while (i < text.size()) {
            while (i < text.size() && space_at(text, i, len)) i += len;
            if (i >= text.size()) break;

            const std::size_t start = i;
            if (maxsplit != npos && splits == maxsplit) {
                result.push_back(byte_range(start, text.size()));
                return result;
            }

            while (i < text.size() && !space_at(text, i, len)) i += len;
            result.push_back(byte_range(start, i));
            ++splits;
        }
        return result;
    }

    if (!sep.utf8_data_.empty() && is_well_formed() && sep.is_well_formed()) {
        const std::string& text = utf8_data_;
        std::size_t start = 0;
        for (std::size_t splits = 0; maxsplit == npos || splits < maxsplit; ++splits) {
            const std::size_t pos = text.find(sep.utf8_data_, start);
            if (pos == std::string::npos) break;
            result.push_back(byte_range(start, pos));
            start = pos + sep.utf8_data_.size();
        }
        result.push_back(byte_range(start, text.size()));
        return result;
    }

    const auto main_cps = code_points();
    if (sep.utf8_data_.empty()) {
        std::size_t i = 0;
        std::size_t splits = 0;
        while (i < main_cps.size()) {
            while (i < main_cps.size() && u_isspace(main_cps[i])) ++i;
            if (i >= main_cps.size()) break;

            const std::size_t start = i;
            if (maxsplit != npos && splits == maxsplit) {
                result.push_back(substring(start, main_cps.size()));
                return result;
            }

            while (i < main_cps.size() && !u_isspace(main_cps[i])) ++i;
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
        while (right > 0 && u_isspace(main_cps[right - 1])) {
            --right;
        }

        for (std::size_t splits = 0; right > 0 && splits < maxsplit; ++splits) {
            const std::size_t end = right;
            while (right > 0 && !u_isspace(main_cps[right - 1])) {
                --right;
            }
            reversed_parts.push_back(substring(right, end));

            while (right > 0 && u_isspace(main_cps[right - 1])) {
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

inline str str::join(const std::vector<str>& parts, const str& sep) {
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
        if (chars.empty()) return static_cast<bool>(u_isspace(cp));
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

inline str str::strip(const str& chars) const {
    const auto [left, right] = strip_range(code_points(), chars.code_points(), true, true);
    return left == 0 && right == length() ? *this : substring(left, right);
}

inline str str::lstrip(const str& chars) const {
    const auto [left, right] = strip_range(code_points(), chars.code_points(), true, false);
    return left == 0 ? *this : substring(left, right);
}

inline str str::rstrip(const str& chars) const {
    const auto [left, right] = strip_range(code_points(), chars.code_points(), false, true);
    return right == length() ? *this : substring(left, right);
}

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
        // Letter categories Lu, Ll, Lt, Lm, Lo are contiguous, starting at Lu.
        int8_t cat = u_charType(cp);
        if (cat < U_UPPERCASE_LETTER || cat > U_OTHER_LETTER) return false;
    }
    return true;
}

inline bool str::isalnum() const {
    const auto cps = code_points();
    if (cps.empty()) return false;
    // Python: each character is alphabetic or has a numeric value (decimal, digit or numeric).
    for (code_point cp : cps) {
        const int8_t cat = u_charType(cp);
        const bool alpha = cat >= U_UPPERCASE_LETTER && cat <= U_OTHER_LETTER;
        if (!alpha && u_getNumericValue(cp) == U_NO_NUMERIC_VALUE) return false;
    }
    return true;
}

inline bool str::isdigit() const {
    const auto cps = code_points();
    if (cps.empty()) return false;
    for (code_point cp : cps) {
        const int32_t type = u_getIntPropertyValue(cp, UCHAR_NUMERIC_TYPE);
        if (type != U_NT_DECIMAL && type != U_NT_DIGIT) return false;
    }
    return true;
}

inline bool str::isdecimal() const {
    const auto cps = code_points();
    if (cps.empty()) return false;
    for (code_point cp : cps) {
        if (u_charType(cp) != U_DECIMAL_DIGIT_NUMBER) return false;
    }
    return true;
}

inline bool str::isnumeric() const {
    const auto cps = code_points();
    if (cps.empty()) return false;
    for (code_point cp : cps) {
        if (u_getNumericValue(cp) == U_NO_NUMERIC_VALUE) return false;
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
        if (!u_isspace(cp)) return false;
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
inline std::string str::encode(const std::string& encoding, const std::string& errors) const {
    (void)errors;
    if (encoding != "utf-8") {
        throw UnicodeError("Unsupported encoding: " + encoding);
    }
    return utf8_data_;
}

namespace {

// Python's spelling rules for this codec's name: case and '-'/'_' do not matter.
inline bool is_utf8_name(std::string_view encoding) {
    std::string name;
    for (char c : encoding) {
        if (c == '-' || c == '_') continue;
        name += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return name == "utf8";
}

} // namespace

// errors is "strict" (raise UnicodeDecodeError), "replace" (U+FFFD), "ignore" (drop) or
// "backslashreplace" (\xNN per byte), each applied to every maximal ill-formed subpart, as in
// Python. As there, the handler name is only looked up when there is an error to handle.
// Well-formed input is validated, then copied: it is never decoded to code points.
inline str str::decode(std::string_view bytes, std::string_view encoding, std::string_view errors) {
    if (!is_utf8_name(encoding)) {
        throw LookupError("unknown encoding: " + std::string(encoding));
    }
    bool ascii = true;
    const std::size_t first_bad = detail::find_invalid_utf8(bytes, ascii);
    if (first_bad == npos) {
        return ascii ? from_ascii(std::string(bytes)) : str(std::string(bytes));
    }

    static const char digits[] = "0123456789abcdef";
    std::string result(bytes.substr(0, first_bad));
    std::size_t copied = first_bad;
    const std::string_view rest = bytes.substr(first_bad);
    detail::decode_utf8_with(rest,
        [](code_point) {},
        [&](std::size_t start, std::size_t end) {
            start += first_bad;
            end += first_bad;
            result.append(bytes, copied, start - copied);
            copied = end;
            if (errors == "strict") {
                const auto lead = static_cast<unsigned char>(bytes[start]);
                const char* reason = lead < 0xC2 || lead > 0xF4 ? "invalid start byte"
                    : end == bytes.size() ? "unexpected end of data"
                    : "invalid continuation byte";
                std::string where = end - start == 1
                    ? std::string("byte 0x") + digits[lead >> 4] + digits[lead & 15] + " in position " + std::to_string(start)
                    : "bytes in position " + std::to_string(start) + "-" + std::to_string(end - 1);
                throw UnicodeDecodeError("'utf-8' codec can't decode " + where + ": " + reason);
            } else if (errors == "replace") {
                append_utf8(0xFFFD, result);
            } else if (errors == "backslashreplace") {
                for (std::size_t k = start; k < end; ++k) {
                    const auto byte = static_cast<unsigned char>(bytes[k]);
                    result += "\\x";
                    result += digits[byte >> 4];
                    result += digits[byte & 15];
                }
            } else if (errors != "ignore") {
                throw LookupError("unknown error handler name '" + std::string(errors) + "'");
            }
        });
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
