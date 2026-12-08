// Python's printf-style formatting, str % args, following CPython's PyUnicode_Format: the same
// conversions, flags, argument rules and error messages. tests/differential/check_format.py
// compares it with CPython.
#include <pyish.h>

#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace pyish {

std::string detail::python_type_name(const AnyObject& value) {
    if (value.is<NoneType>()) return "NoneType";
    if (value.is<Bool>()) return "bool";
    if (value.is<Int>()) return "int";
    if (value.is<Float>()) return "float";
    if (value.is<str>()) return "str";
    if (value.is<List>()) return "list";
    if (value.is<Tuple>()) return "tuple";
    if (value.is<Dict>()) return "dict";
    if (value.is<Set>()) return "set";
    if (value.is<FrozenSet>()) return "frozenset";
    if (value.is<Bytes>()) return "bytes";
    if (value.is<ByteArray>()) return "bytearray";
    if (value.is<Range>()) return "range";
    return value.type_name();
}

namespace {

using detail::python_type_name;

enum flag : unsigned { left = 1, sign = 2, blank = 4, alternate = 8, zero = 16 };

// Int value of an int-like argument: int, bool, or (for d, i and u) a float, truncated.
Int integer_argument(const AnyObject& arg, char conversion) {
    if (arg.is<Int>()) return arg.as<Int>();
    if (arg.is<Bool>()) return Int(arg.as<Bool>().__bool__() ? 1 : 0);
    const bool real_ok = conversion != 'o' && conversion != 'x' && conversion != 'X';
    if (real_ok && arg.is<Float>()) {
        const double x = arg.as<Float>().value();
        if (std::isnan(x)) throw ValueError("cannot convert float NaN to integer");
        if (std::isinf(x)) throw OverflowError("cannot convert float infinity to integer");
        const double whole = std::trunc(x);
        if (std::fabs(whole) < 4e18) return Int(static_cast<long long>(whole));
        int exponent = 0;
        const double mantissa = std::frexp(std::fabs(whole), &exponent);  // whole = mantissa * 2**exponent
        const auto digits = static_cast<long long>(std::ldexp(mantissa, 53));
        Int result = Int(digits) * pow(Int(2), exponent - 53);
        return whole < 0 ? -result : result;
    }
    throw TypeError(std::string("%") + conversion + " format: " + (real_ok ? "a real number" : "an integer") +
        " is required, not " + python_type_name(arg));
}

// Python's float() of a real argument.
double real_argument(const AnyObject& arg) {
    if (arg.is<Float>()) return arg.as<Float>().value();
    if (arg.is<Bool>()) return arg.as<Bool>().__bool__() ? 1.0 : 0.0;
    if (arg.is<Int>()) {
        const Int& value = arg.as<Int>();
        if (value.is_small()) return static_cast<double>(value.to_int64());
        const double x = std::strtod(value.to_string().c_str(), nullptr);  // correctly rounded
        if (std::isinf(x)) throw OverflowError("int too large to convert to float");
        return x;
    }
    throw TypeError("must be real number, not " + python_type_name(arg));
}

// The magnitude of value in base 8 or 16 (digits only, no sign or prefix).
std::string in_base(const Int& value, unsigned base, bool upper) {
    const char* digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    auto small_digits = [&](unsigned long long v, std::size_t min_width) {
        std::string out;
        do {
            out += digits[v % base];
            v /= base;
        } while (v > 0);
        while (out.size() < min_width) out += '0';
        return out;  // reversed
    };
    if (value.is_small()) {
        const std::int64_t v = value.to_int64();
        char buffer[24];
        const auto written = std::to_chars(buffer, buffer + sizeof buffer, static_cast<unsigned long long>(v < 0 ? -v : v),
            static_cast<int>(base));
        std::string out(buffer, written.ptr);
        if (upper) {
            for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        return out;
    }
    Int magnitude = value.__abs__();
    std::string reversed;
    if (magnitude.is_small()) {
        reversed = small_digits(static_cast<unsigned long long>(magnitude.to_int64()), 1);
    } else {
        // 60 bits at a time: 15 hex digits or 20 octal ones.
        const Int chunk(1LL << 60);
        const std::size_t width = base == 16 ? 15 : 20;
        while (!magnitude.is_zero()) {
            const Int low = magnitude % chunk;
            magnitude = magnitude / chunk;
            reversed += small_digits(static_cast<unsigned long long>(low.to_int64()), magnitude.is_zero() ? 1 : width);
        }
    }
    return std::string(reversed.rbegin(), reversed.rend());
}

// The length of a str in characters, without building its code-point table.
std::size_t characters(const str& text) {
    if (detail::str_access::is_well_formed(text)) {
        return detail::str_access::known_ascii(text) ? text.utf8_ref().size() : detail::count_code_points(text.utf8_ref());
    }
    return text.length();
}

// The result being built: bytes written through a pointer into a buffer grown only when full,
// so the many small appends stay inline.
class output {
public:
    explicit output(std::size_t expected) : buffer_(expected, '\0') {}

    void append(std::string_view bytes) {
        char* at = room(bytes.size());
        if (!bytes.empty()) std::memcpy(at, bytes.data(), bytes.size());
    }
    void append(std::size_t count, char c) {
        char* at = room(count);
        if (count) std::memset(at, c, count);
    }
    void push(char c) { *room(1) = c; }

    std::string take() {
        buffer_.resize(size_);
        return std::move(buffer_);
    }

private:
    char* room(std::size_t n) {
        if (size_ + n > buffer_.size()) buffer_.resize(std::max(buffer_.size() * 2, size_ + n));
        char* at = buffer_.data() + size_;
        size_ += n;
        return at;
    }

    std::string buffer_;
    std::size_t size_ = 0;
};

// Appends body (with its sign, if any, split off as sign_char) padded as flags and width say.
// prefix ("0x" and the like) goes between the sign and the zeros. body_length is in
// characters; numeric bodies are ASCII.
void pad(output& out, char sign_char, std::string_view prefix, std::string_view body, std::size_t body_length,
    unsigned flags, std::size_t width, bool numeric) {
    const std::size_t length = (sign_char ? 1 : 0) + prefix.size() + body_length;
    const std::size_t fill = width > length ? width - length : 0;
    if (!(flags & left) && !(numeric && (flags & zero))) out.append(fill, ' ');
    if (sign_char) out.push(sign_char);
    out.append(prefix);
    if (!(flags & left) && numeric && (flags & zero)) out.append(fill, '0');
    out.append(body);
    if (flags & left) out.append(fill, ' ');
}

char sign_for(bool negative, unsigned flags) {
    if (negative) return '-';
    if (flags & sign) return '+';
    if (flags & blank) return ' ';
    return 0;
}

// The code point at byte i of well-formed UTF-8 (for messages about the format string).
std::uint32_t code_point_at(std::string_view s, std::size_t i) {
    std::uint32_t cp = 0;
    bool first = true;
    detail::decode_utf8_with(s.substr(i, 4),
        [&](std::uint32_t c) { if (first) cp = c; first = false; },
        [&](std::size_t, std::size_t) { if (first) cp = 0xFFFD; first = false; });
    return cp;
}

} // namespace

namespace {

// format % args, where args is a tuple (items) or any other one value (whole); or, with
// lookup, the mapping lookup reads (as for format % record.__dict__).
str percent_format(std::string_view format, const AnyObject* whole, const Tuple* items,
    detail::format_lookup lookup = nullptr, const void* context = nullptr) {
    static const AnyObject no_argument;
    const AnyObject& args = whole ? *whole : no_argument;
    const bool tuple = items != nullptr;
    // As CPython: any mapping-like argument (not a tuple or str) may serve %(key)s, and is
    // never "not all converted".
    const bool mapping = lookup || (!tuple && (args.is<Dict>() || args.is<List>() || args.is<Bytes>() ||
        args.is<ByteArray>() || args.is<Range>()));
    // CPython's argument cursor: a tuple's items in turn, else the one argument (-2: unused).
    std::ptrdiff_t arg_index = tuple ? 0 : -2;
    const std::ptrdiff_t arg_count = tuple ? static_cast<std::ptrdiff_t>(items->size()) : -1;
    const AnyObject* single = &args;
    auto next_arg = [&]() -> const AnyObject& {
        if (arg_count < 0) {
            if (arg_index == -2) {
                arg_index = -1;
                return *single;
            }
        } else if (arg_index < arg_count) {
            return items->at(static_cast<std::size_t>(arg_index++));
        }
        throw TypeError("not enough arguments for format string");
    };

    // Room for the format, the str arguments, and a number's worth for each other argument.
    std::size_t expected = format.size() + 24;
    if (items) {
        for (std::size_t k = 0; k < items->size(); ++k) {
            const AnyObject& item = items->at(k);
            expected += item.is<str>() ? item.as<str>().utf8_ref().size() : 24;
        }
    } else if (args.is<str>()) {
        expected += args.as<str>().utf8_ref().size();
    }
    output out(expected);
    AnyObject keyed;  // the value of a %(key) lookup
    std::size_t i = 0;
    while (i < format.size()) {
        const std::size_t percent = format.find('%', i);
        if (percent == std::string_view::npos) {
            out.append(format.substr(i));
            break;
        }
        out.append(format.substr(i, percent - i));
        i = percent + 1;
        if (i < format.size() && format[i] == '%') {
            out.push('%');
            ++i;
            continue;
        }

        // %(key)
        if (i < format.size() && format[i] == '(') {
            if (!mapping) throw TypeError("format requires a mapping");
            int depth = 1;
            const std::size_t key_start = ++i;
            while (i < format.size() && depth > 0) {
                if (format[i] == '(') ++depth;
                if (format[i] == ')') --depth;
                ++i;
            }
            if (depth > 0) throw ValueError("incomplete format key");
            const std::string_view key_bytes = format.substr(key_start, i - 1 - key_start);
            if (lookup) {
                if (!lookup(context, key_bytes, keyed)) throw KeyError("'" + std::string(key_bytes) + "'");
            } else {
                const str key(key_bytes);
                if (!args.is<Dict>()) {
                    const std::string kind = args.is<Bytes>() ? "byte" : python_type_name(args);
                    throw TypeError(kind + " indices must be integers or slices, not str");
                }
                const Dict& dict = args.as<Dict>();
                if (!dict.contains(key)) throw KeyError("'" + key.utf8() + "'");
                keyed = dict.at(key);
            }
            // As CPython: the value is the argument for this conversion only.
            single = &keyed;
            arg_index = -2;
        }

        unsigned flags = 0;
        for (; i < format.size(); ++i) {
            const char c = format[i];
            if (c == '-') flags |= left;
            else if (c == '+') flags |= sign;
            else if (c == ' ') flags |= blank;
            else if (c == '#') flags |= alternate;
            else if (c == '0') flags |= zero;
            else break;
        }
        auto star = [&]() -> long long {
            const AnyObject& value = next_arg();
            if (!value.is<Int>() && !value.is<Bool>()) throw TypeError("* wants int");
            const Int n = value.is<Bool>() ? Int(value.as<Bool>().__bool__() ? 1 : 0) : value.as<Int>();
            if (!n.is_small()) throw OverflowError("Python int too large to convert to C ssize_t");
            return n.to_int64();
        };
        std::size_t width = 0;
        if (i < format.size() && format[i] == '*') {
            long long w = star();
            if (w < 0) {
                flags |= left;
                w = -w;
            }
            width = static_cast<std::size_t>(w);
            ++i;
        } else {
            for (; i < format.size() && format[i] >= '0' && format[i] <= '9'; ++i) width = width * 10 + static_cast<std::size_t>(format[i] - '0');
        }
        std::optional<std::size_t> precision;
        if (i < format.size() && format[i] == '.') {
            ++i;
            if (i < format.size() && format[i] == '*') {
                const long long p = star();
                precision = static_cast<std::size_t>(p < 0 ? 0 : p);
                ++i;
            } else {
                std::size_t p = 0;
                for (; i < format.size() && format[i] >= '0' && format[i] <= '9'; ++i) p = p * 10 + static_cast<std::size_t>(format[i] - '0');
                precision = p;
            }
        }
        while (i < format.size() && (format[i] == 'h' || format[i] == 'l' || format[i] == 'L')) ++i;  // ignored, as in Python
        if (i >= format.size()) throw ValueError("incomplete format");

        const char conversion = format[i];
        const std::size_t conversion_at = i;
        ++i;
        const AnyObject& arg = next_arg();

        switch (conversion) {
        case 's':
        case 'r':
        case 'a': {
            // A str argument to %s is used as it is, not copied.
            str converted;
            const bool as_is = conversion == 's' && arg.is<str>();
            if (!as_is) converted = conversion == 's' ? arg.to_str() : conversion == 'r' ? arg.repr() : ascii(arg);
            const str* text = as_is ? &arg.as<str>() : &converted;
            std::size_t length = characters(*text);
            if (precision && length > *precision) {
                converted = text->slice(0, static_cast<int>(*precision));
                text = &converted;
                length = *precision;
            }
            pad(out, 0, "", text->utf8_ref(), length, flags & left, width, false);
            break;
        }
        case 'c': {
            std::string ch;
            if (arg.is<str>()) {
                const str& s = arg.as<str>();
                if (s.length() != 1) {
                    throw TypeError("%c requires an int or a unicode character, not a string of length " +
                        std::to_string(s.length()));
                }
                ch = s.utf8();
            } else if (arg.is<Int>() || arg.is<Bool>()) {
                const Int n = integer_argument(arg, 'c');
                if (!n.is_small() || n.to_int64() < 0 || n.to_int64() > 0x10FFFF) {
                    throw OverflowError("%c arg not in range(0x110000)");
                }
                ch = chr(static_cast<int>(n.to_int64())).utf8();
            } else {
                throw TypeError("%c requires an int or a unicode character, not " + python_type_name(arg));
            }
            pad(out, 0, "", ch, 1, flags & left, width, false);
            break;
        }
        case 'd':
        case 'i':
        case 'u':
        case 'o':
        case 'x':
        case 'X': {
            const Int value = integer_argument(arg, conversion);
            const bool negative = value < Int(0);
            std::string digits;
            std::string_view prefix;
            if (conversion == 'o') {
                digits = in_base(value, 8, false);
                if (flags & alternate) prefix = "0o";
            } else if (conversion == 'x' || conversion == 'X') {
                digits = in_base(value, 16, conversion == 'X');
                if (flags & alternate) prefix = conversion == 'x' ? "0x" : "0X";
            } else if (value.is_small()) {
                char buffer[24];
                const std::int64_t v = value.to_int64();
                const auto written = std::to_chars(buffer, buffer + sizeof buffer, v < 0 ? -v : v);
                digits.assign(buffer, written.ptr);
            } else {
                digits = value.__abs__().to_string();
            }
            if (precision && digits.size() < *precision) digits.insert(0, *precision - digits.size(), '0');
            pad(out, sign_for(negative, flags), prefix, digits, digits.size(), flags, width, true);
            break;
        }
        case 'e':
        case 'E':
        case 'f':
        case 'F':
        case 'g':
        case 'G': {
            const double value = real_argument(arg);
            const int digits = static_cast<int>(precision.value_or(6));
            const char sign_char = sign_for(std::signbit(value) && !std::isnan(value), flags);
            // std::to_chars gives what printf would (correctly rounded) much faster; printf
            // only for '#', which to_chars lacks, and for very long results.
            if (!(flags & alternate) && digits <= 100) {
                char fast[160];
                const char lower = static_cast<char>(conversion | 0x20);
                const auto style = lower == 'e' ? std::chars_format::scientific
                    : lower == 'f' ? std::chars_format::fixed : std::chars_format::general;
                // %g with precision 0 means 1, as in printf.
                const int digits_for = lower == 'g' && digits == 0 ? 1 : digits;
                const auto written = std::to_chars(fast, fast + sizeof fast, std::fabs(value), style, digits_for);
                if (written.ec == std::errc()) {
                    std::size_t n = static_cast<std::size_t>(written.ptr - fast);
                    if (conversion != lower) {
                        for (std::size_t k = 0; k < n; ++k) fast[k] = static_cast<char>(std::toupper(static_cast<unsigned char>(fast[k])));
                    }
                    pad(out, sign_char, "", std::string_view(fast, n), n, flags, width, true);
                    break;
                }
            }
            char spec[16];
            std::snprintf(spec, sizeof spec, "%%%s.*%c", (flags & alternate) ? "#" : "", conversion);
            char buffer[64];
            const int needed = std::snprintf(buffer, sizeof buffer, spec, digits, std::fabs(value));
            std::string large;
            std::string_view body(buffer, static_cast<std::size_t>(needed));
            if (static_cast<std::size_t>(needed) >= sizeof buffer) {  // e.g. "%.100f" or 1e300 in %f
                large.resize(static_cast<std::size_t>(needed) + 1);
                std::snprintf(large.data(), large.size(), spec, digits, std::fabs(value));
                body = std::string_view(large.data(), static_cast<std::size_t>(needed));
            }
            pad(out, sign_char, "", body, body.size(), flags, width, true);
            break;
        }
        default: {
            const std::uint32_t cp = code_point_at(format, conversion_at);
            // CPython shows a character outside printable ASCII as '?' here.
            const char shown = cp >= 31 && cp <= 126 ? static_cast<char>(cp) : '?';
            char hex[16];
            std::snprintf(hex, sizeof hex, "%x", cp);
            throw ValueError(std::string("unsupported format character '") + shown + "' (0x" + hex + ") at index " +
                std::to_string(detail::count_code_points(format.substr(0, conversion_at))));
        }
        }
    }
    // (A lone argument left unused is arg_index -2 against arg_count -1.)
    if (!mapping && arg_index < arg_count) throw TypeError("not all arguments converted during string formatting");
    return str(out.take());
}

} // namespace

str str::operator%(const AnyObject& args) const {
    if (args.is<Tuple>()) return percent_format(utf8_data_, nullptr, &args.as<Tuple>());
    return percent_format(utf8_data_, &args, nullptr);
}

str str::operator%(const Tuple& args) const { return percent_format(utf8_data_, nullptr, &args); }

namespace {

template<typename Sequence>
std::vector<str> str_items(const Sequence& parts) {
    std::vector<str> items;
    items.reserve(parts.size());
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const AnyObject& item = parts.at(i);
        if (!item.is<str>()) {
            throw TypeError("sequence item " + std::to_string(i) + ": expected str instance, " +
                python_type_name(item) + " found");
        }
        items.push_back(item.as<str>());
    }
    return items;
}

} // namespace

str str::join(const List& parts) const { return join(str_items(parts)); }
str str::join(const Tuple& parts) const { return join(str_items(parts)); }

str detail::percent_format(std::string_view format, format_lookup lookup, const void* context) {
    return pyish::percent_format(format, nullptr, nullptr, lookup, context);
}

} // namespace pyish
