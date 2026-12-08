#include "pyish/builtins/bool.h"
#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace pyish {

namespace {

inline std::string trim_bool_literal(std::string s) {
    const auto start = s.find_first_not_of(" \t\n\r");
    if (start == std::string::npos) {
        throw std::invalid_argument("empty bool literal");
    }
    const auto end = s.find_last_not_of(" \t\n\r");
    return s.substr(start, end - start + 1);
}

inline std::string lowercase_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

inline Bool::Bool(const std::string& s) {
    parse_(s);
}

inline void Bool::parse_(const std::string& s) {
    const std::string normalized = lowercase_ascii(trim_bool_literal(s));
    if (normalized == "true" || normalized == "1") {
        value_ = true;
        return;
    }
    if (normalized == "false" || normalized == "0") {
        value_ = false;
        return;
    }
    throw std::invalid_argument("invalid bool literal");
}

inline std::string Bool::to_string() const {
    return value_ ? "True" : "False";
}

inline bool Bool::operator==(const Bool& other) const {
    return value_ == other.value_;
}

inline bool Bool::operator<(const Bool& other) const {
    return value_ < other.value_;
}

inline bool Bool::__bool__() const {
    return value_;
}

inline std::size_t Bool::__hash__() const {
    return value_ ? 1 : 0;  // as the equal ints, 1 and 0
}

inline str Bool::__repr__() const {
    return str(to_string());
}

inline str Bool::__str__() const {
    return str(to_string());
}

} // namespace pyish
