#pragma once

// Python's unicodedata, normalization part, with Python 3.14's data (Unicode 16.0.0):
//
//     unicodedata::normalize("NFC", s);       // NFC, NFD, NFKC or NFKD
//     unicodedata::is_normalized("NFC", s);   // without building the normalized string
//     unicodedata::unidata_version;           // "16.0.0"
//
// and the properties of a character, each also by code point, without a str:
//
//     unicodedata::decimal("٣");              // 3: the value of a decimal digit of any script
//     unicodedata::digit("²"), unicodedata::numeric("½"), unicodedata::category("A")   // 2, 0.5, "Lu"
//     unicodedata::decimal(U'٣', -1);         // by code point: the default is required
//
// is_normalized and normalize first run the quick check of UAX #15, as CPython does: text
// that is ASCII, or plainly in the form already, is answered by a scan of its UTF-8 bytes (8 at
// a time while they are ASCII), and normalize returns it unchanged. The string_view forms take
// UTF-8 directly, for text that is not a str (ValueError if it is not valid UTF-8).

#include <pyish/builtins/builtins.h>

#include <string>
#include <string_view>

namespace pyish::unicodedata {

inline constexpr std::string_view unidata_version = "16.0.0";

enum class Form { NFC, NFKC, NFD, NFKD };

// "NFC", "NFD", "NFKC" or "NFKD"; ValueError("invalid normalization form") otherwise.
Form form_named(std::string_view name);

str normalize(const str& form, const str& unistr);
str normalize(Form form, const str& unistr);
std::string normalize(Form form, std::string_view utf8);

bool is_normalized(const str& form, const str& unistr);
bool is_normalized(Form form, const str& unistr);
bool is_normalized(Form form, std::string_view utf8);

// The canonical combining class of a one-character string (0 for most); TypeError otherwise.
int combining(const str& chr);
// The character's decomposition mapping as Python writes it ("0065 0301", "<compat> 0020 0301"),
// or "" if it has none.
str decomposition(const str& chr);

// The value of a decimal digit (0-9, of any script), of a digit (those and superscripts,
// circled digits, ...), and of any character with a numeric value (those and fractions,
// letter numerals, ...): ValueError("not a decimal"), ("not a digit") or ("not a numeric
// character") if chr has none, unless a default is given.
int decimal(const str& chr);
int decimal(const str& chr, int default_);
int digit(const str& chr);
int digit(const str& chr, int default_);
double numeric(const str& chr);
double numeric(const str& chr, double default_);
// The general category: "Lu", "Nd", "Zs", ...; "Cn" if the code point is unassigned.
str category(const str& chr);

// The same by code point, for text that is not a str: nothing is allocated. The default is
// what a character without the value gives; a value past U+10FFFF is such a character, and
// its category is "Cn".
inline int decimal(char32_t cp, int default_) noexcept {
    const int value = pyish::detail::unicode::decimal_value(cp);
    return value >= 0 ? value : default_;
}
int digit(char32_t cp, int default_) noexcept;
double numeric(char32_t cp, double default_) noexcept;
std::string_view category(char32_t cp) noexcept;

} // namespace pyish::unicodedata
