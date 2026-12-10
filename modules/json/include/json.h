#pragma once

#ifndef PYISH_MODULE_JSON_H
#define PYISH_MODULE_JSON_H

#include <pyish.h>
#include <functional>
#include <optional>
#include <string>
#include <variant>

namespace pyish::json {

class JSONError : public ValueError {
public:
    using ValueError::ValueError;
};

class JSONDecodeError : public JSONError {
public:
    using JSONError::JSONError;
};

std::string module_name();

AnyObject loads(const str& text);
AnyObject loads(const std::string& text);
AnyObject loads(const char* text);

// The separators between items and between a key and its value.
struct Separators {
    str item;
    str key;
};
// separators=(",", ":"), for the most compact output.
inline const Separators compact{str(","), str(":")};

// json.dumps's keyword arguments, in Python's order:  dumps(value, {.indent = 2, .sort_keys = true}).
struct DumpsOptions {
    bool skipkeys = false;      // leave out keys that are not str, int, float, bool or None
    bool ensure_ascii = true;   // write non-ASCII characters as \uXXXX escapes
    bool check_circular = true; // accepted: a pyish value cannot contain itself
    bool allow_nan = true;      // NaN and infinities as JavaScript's names; else ValueError
    std::optional<std::variant<int, str>> indent;  // spaces (or the string) per level, with newlines
    std::optional<Separators> separators;          // default (", ", ": "), or (",", ": ") with indent
    std::function<AnyObject(const AnyObject&)> default_;  // Python's default=, for other types
    bool sort_keys = false;
};

// Python's json.dumps: the same text, the same TypeErrors and ValueErrors. With the default
// options: {"a": 1, "b": [1, 2]}, non-ASCII escaped.
str dumps(const AnyObject& value, const DumpsOptions& options = {});

} // namespace pyish::json

#endif // PYISH_MODULE_JSON_H
