#pragma once

// Python's unicodedata, normalization part, with Python 3.14's data (Unicode 16.0.0):
//
//     unicodedata::normalize("NFC", s);       // NFC, NFD, NFKC or NFKD
//     unicodedata::is_normalized("NFC", s);   // without building the normalized string
//     unicodedata::unidata_version;           // "16.0.0"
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

} // namespace pyish::unicodedata
