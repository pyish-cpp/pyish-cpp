#include "json.h"

#include "../third_party/yyjson/yyjson.h"

#include <algorithm>
#include <cxxabi.h>
#include <charconv>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace pyish::json {

namespace {

struct YyjsonDocDeleter {
    void operator()(yyjson_doc* doc) const noexcept {
        if (doc) {
            yyjson_doc_free(doc);
        }
    }
};

using DocPtr = std::unique_ptr<yyjson_doc, YyjsonDocDeleter>;

List list_from_yyjson(yyjson_val* value);
Dict dict_from_yyjson(yyjson_val* value);

// A number yyjson could not represent natively (read with YYJSON_READ_BIGNUM_AS_RAW).
// Like Python: integers stay exact, and out-of-range reals become +/-inf.
AnyObject number_from_raw(yyjson_val* value) {
    const std::string text(yyjson_get_raw(value), yyjson_get_len(value));
    if (text.find_first_of(".eE") != std::string::npos) {
        return AnyObject(Float(std::strtod(text.c_str(), nullptr)));
    }
    return AnyObject(Int(text));
}

// Converts one yyjson value and passes the result (None, Bool, Int, Float, str, List or
// Dict) to `emit`, so callers can construct it in place inside their container.
template<typename Emit>
void emit_value(yyjson_val* value, Emit&& emit) {
    switch (yyjson_get_type(value)) {
        case YYJSON_TYPE_NULL:
            emit(NoneType{});
            return;
        case YYJSON_TYPE_BOOL:
            emit(Bool(yyjson_get_bool(value)));
            return;
        case YYJSON_TYPE_NUM:
            if (yyjson_is_uint(value)) {
                const std::uint64_t raw = yyjson_get_uint(value);
                if (raw > static_cast<std::uint64_t>(std::numeric_limits<long long>::max())) {
                    emit(Int(std::to_string(raw)));
                } else {
                    emit(Int(static_cast<long long>(raw)));
                }
            } else if (yyjson_is_sint(value)) {
                emit(Int(static_cast<long long>(yyjson_get_sint(value))));
            } else {
                emit(Float(yyjson_get_real(value)));
            }
            return;
        case YYJSON_TYPE_RAW:
            emit(number_from_raw(value));
            return;
        case YYJSON_TYPE_STR:
            emit(str(yyjson_get_str(value), yyjson_get_len(value)));
            return;
        case YYJSON_TYPE_ARR:
            emit(list_from_yyjson(value));
            return;
        case YYJSON_TYPE_OBJ:
            emit(dict_from_yyjson(value));
            return;
        default:
            throw JSONDecodeError("unsupported yyjson value type");
    }
}

List list_from_yyjson(yyjson_val* value) {
    std::vector<AnyObject> items;
    items.reserve(yyjson_arr_size(value));
    size_t idx, max;
    yyjson_val* item;
    yyjson_arr_foreach(value, idx, max, item) {
        emit_value(item, [&](auto&& converted) { items.emplace_back(std::forward<decltype(converted)>(converted)); });
    }
    return List(std::move(items));
}

// Small objects are checked for duplicate keys pairwise; larger ones go through Dict::set.
constexpr std::size_t kPairwiseDuplicateCheckMax = 8;

bool has_duplicate_keys(const std::vector<Dict::storage_item>& entries) {
    for (std::size_t i = 1; i < entries.size(); ++i) {
        for (std::size_t j = 0; j < i; ++j) {
            if (entries[i].first.hash_value() == entries[j].first.hash_value() &&
                entries[i].first == entries[j].first) {
                return true;
            }
        }
    }
    return false;
}

Dict dict_from_yyjson(yyjson_val* value) {
    std::vector<Dict::storage_item> entries;
    entries.reserve(yyjson_obj_size(value));
    size_t idx, max;
    yyjson_val* key;
    yyjson_val* item;
    yyjson_obj_foreach(value, idx, max, key, item) {
        ObjectKey boxed_key(yyjson_get_str(key), yyjson_get_len(key));
        emit_value(item, [&](auto&& converted) {
            entries.emplace_back(std::move(boxed_key), std::forward<decltype(converted)>(converted));
        });
    }

    if (entries.size() <= kPairwiseDuplicateCheckMax && !has_duplicate_keys(entries)) {
        return Dict(std::move(entries), Dict::IndexMode::Lazy);
    }
    // Duplicate keys behave like Python's json: the key keeps its first position and
    // takes the last value.
    Dict dict;
    dict.reserve(entries.size());
    for (auto& entry : entries) {
        dict.set(entry.first, std::move(entry.second));
    }
    return dict;
}

AnyObject from_yyjson(yyjson_val* value) {
    AnyObject result;
    emit_value(value, [&](auto&& converted) { result = AnyObject(std::forward<decltype(converted)>(converted)); });
    return result;
}

// ——— Serialization ———
//
// Writes JSON text directly into a std::string instead of building a yyjson mutable
// document first. Output matches yyjson_mut_write with YYJSON_WRITE_NOFLAG: numbers go
// through yyjson's own formatter, and strings use the same escaping and UTF-8 checks.

constexpr char kHex[] = "0123456789abcdef";  // Python writes \u escapes in lowercase

// 0 = copy as-is, 1 = short escape (the char to put after '\'), 2 = \u00XX, 3 = non-ASCII.
struct EscapeTable {
    unsigned char kind[256]{};
    char short_form[256]{};

    constexpr EscapeTable() {
        for (int c = 0; c < 0x20; ++c) {
            kind[c] = 2;
        }
        for (int c = 0x80; c < 0x100; ++c) {
            kind[c] = 3;
        }
        const char pairs[][2] = {{'"', '"'}, {'\\', '\\'}, {'\b', 'b'}, {'\f', 'f'},
                                 {'\n', 'n'}, {'\r', 'r'}, {'\t', 't'}};
        for (const auto& pair : pairs) {
            kind[static_cast<unsigned char>(pair[0])] = 1;
            short_form[static_cast<unsigned char>(pair[0])] = pair[1];
        }
    }
};

constexpr EscapeTable kEscape{};

// Length of the valid UTF-8 sequence starting at p (whose first byte is >= 0x80),
// or 0 if it is invalid (overlong, surrogate, beyond U+10FFFF, or truncated).
std::size_t utf8_sequence_length(const unsigned char* p, const unsigned char* end) {
    const unsigned char b0 = p[0];
    const auto cont = [&](std::size_t i) { return p + i < end && (p[i] & 0xC0) == 0x80; };
    if (b0 >= 0xC2 && b0 <= 0xDF) {
        return cont(1) ? 2 : 0;
    }
    if (b0 >= 0xE0 && b0 <= 0xEF) {
        if (!cont(1) || !cont(2)) {
            return 0;
        }
        if (b0 == 0xE0 && p[1] < 0xA0) {
            return 0;  // overlong
        }
        if (b0 == 0xED && p[1] >= 0xA0) {
            return 0;  // UTF-16 surrogate
        }
        return 3;
    }
    if (b0 >= 0xF0 && b0 <= 0xF4) {
        if (!cont(1) || !cont(2) || !cont(3)) {
            return 0;
        }
        if (b0 == 0xF0 && p[1] < 0x90) {
            return 0;  // overlong
        }
        if (b0 == 0xF4 && p[1] >= 0x90) {
            return 0;  // above U+10FFFF
        }
        return 4;
    }
    return 0;
}

// Python's name for the type of a value json cannot write (its TypeError says it).
std::string python_type_name(const AnyObject& value) {
    if (value.is<Tuple>()) return "tuple";
    if (value.is<List>()) return "list";
    if (value.is<Dict>()) return "dict";
    if (value.is<Set>()) return "set";
    if (value.is<FrozenSet>()) return "frozenset";
    if (value.is<Bytes>()) return "bytes";
    if (value.is<ByteArray>()) return "bytearray";
    if (value.is<Range>()) return "range";
    if (value.is<Slice>()) return "slice";
    // Another type: its C++ name, without namespaces.
    std::string name = value.type_name();
    int status = 0;
    if (char* demangled = abi::__cxa_demangle(name.c_str(), nullptr, nullptr, &status)) {
        name = demangled;
        std::free(demangled);
    }
    const std::size_t colon = name.rfind("::");
    return colon == std::string::npos ? name : name.substr(colon + 2);
}

// Writes JSON as Python's json.dumps does (Lib/json/encoder.py), into a std::string.
class JsonWriter {
public:
    explicit JsonWriter(const DumpsOptions& options) : options_(options) {
        if (options.indent) {
            if (std::holds_alternative<int>(*options.indent)) {
                indent_ = std::string(static_cast<std::size_t>(std::max(0, std::get<int>(*options.indent))), ' ');
            } else {
                indent_ = std::get<str>(*options.indent).utf8_ref();
            }
        }
        if (options.separators) {
            item_separator_ = options.separators->item.utf8_ref();
            key_separator_ = options.separators->key.utf8_ref();
        } else {
            item_separator_ = indent_ ? "," : ", ";
            key_separator_ = ": ";
        }
    }

    std::string take() {
        out_.resize(len_);
        return std::move(out_);
    }

    void write(const AnyObject& value, int level) {
        if (value.is<str>()) {
            write_string(value.as<str>().utf8_ref());
        } else if (value.is<NoneType>()) {
            put("null", 4);
        } else if (value.is<Bool>()) {
            if (value.as<Bool>().value()) put("true", 4);
            else put("false", 5);
        } else if (value.is<Int>()) {
            write_int(value.as<Int>());
        } else if (value.is<Float>()) {
            write_float(value.as<Float>());
        } else if (value.is<List>()) {
            write_sequence(value.as<List>(), level);
        } else if (value.is<Tuple>()) {
            write_sequence(value.as<Tuple>(), level);
        } else if (value.is<Dict>()) {
            write_dict(value.as<Dict>(), level);
        } else if (options_.default_) {
            write(options_.default_(value), level);
        } else {
            throw TypeError("Object of type " + python_type_name(value) + " is not JSON serializable");
        }
    }

private:
    void write_int(const Int& integer) {
        if (!integer.is_small()) {
            const std::string digits = integer.to_string();
            put(digits.data(), digits.size());
            return;
        }
        char buf[24];
        const auto [end, ec] = std::to_chars(buf, buf + sizeof buf, integer.to_int64());
        (void)ec;
        put(buf, static_cast<std::size_t>(end - buf));
    }

    // Python's floatstr: repr, or JavaScript's names for the non-finite (ValueError without allow_nan).
    std::string float_text(const Float& number) const {
        const double real = number.value();
        if (std::isfinite(real)) return number.to_string();
        if (!options_.allow_nan) {
            throw ValueError("Out of range float values are not JSON compliant: " + number.to_string());
        }
        if (std::isnan(real)) return "NaN";
        return real > 0 ? "Infinity" : "-Infinity";
    }

    void write_float(const Float& number) {
        const double real = number.value();
        if (std::isfinite(real)) {
            len_ += pyish::detail::format_finite_float(real, reserve(32));
            return;
        }
        const std::string text = float_text(number);
        put(text.data(), text.size());
    }

    void newline(int level) {
        put('\n');
        for (int i = 0; i < level; ++i) put(indent_->data(), indent_->size());
    }

    template<typename Seq>
    void write_sequence(const Seq& seq, int level) {
        if (seq.size() == 0) {
            put("[]", 2);
            return;
        }
        put('[');
        if (indent_) newline(level + 1);
        for (std::size_t i = 0; i < seq.size(); ++i) {
            if (i != 0) {
                put(item_separator_.data(), item_separator_.size());
                if (indent_) newline(level + 1);
            }
            write(seq.at(i), level + 1);
        }
        if (indent_) newline(level);
        put(']');
    }

    // A key as Python writes it: str as it is; float, bool, None and int converted; others
    // skipped (skipkeys) or a TypeError. Returns false to skip.
    bool write_key(const AnyObject& key) {
        if (key.is<str>()) {
            write_string(key.as<str>().utf8_ref());
        } else if (key.is<Float>()) {
            write_string(float_text(key.as<Float>()));
        } else if (key.is<Bool>()) {
            write_string(key.as<Bool>().value() ? "true" : "false");
        } else if (key.is<NoneType>()) {
            write_string("null");
        } else if (key.is<Int>()) {
            write_string(key.as<Int>().to_string());
        } else if (options_.skipkeys) {
            return false;
        } else {
            throw TypeError("keys must be str, int, float, bool or None, not " + python_type_name(key));
        }
        return true;
    }

    void write_dict(const Dict& dict, int level) {
        if (dict.size() == 0) {
            put("{}", 2);
            return;
        }
        std::vector<std::size_t> order(dict.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        if (options_.sort_keys) {
            // As sorted(dict.items()): keys of types that do not compare raise TypeError.
            std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
                return dict.key_at(a).value().__lt__(dict.key_at(b).value());
            });
        }
        put('{');
        if (indent_) newline(level + 1);
        bool first = true;
        for (std::size_t i : order) {
            const std::size_t mark = len_;
            if (!first) {
                put(item_separator_.data(), item_separator_.size());
                if (indent_) newline(level + 1);
            }
            if (!write_key(dict.key_at(i).value())) {
                len_ = mark;  // skipkeys: undo the separator
                continue;
            }
            first = false;
            put(key_separator_.data(), key_separator_.size());
            write(dict.value_at(i), level + 1);
        }
        if (indent_) newline(level);
        put('}');
    }

    void write_escape(std::uint32_t unit) {
        const char escaped[6] = {'\\', 'u', kHex[(unit >> 12) & 0xF], kHex[(unit >> 8) & 0xF],
                                 kHex[(unit >> 4) & 0xF], kHex[unit & 0xF]};
        put(escaped, 6);
    }

    void write_string(const std::string& text) {
        const auto* p = reinterpret_cast<const unsigned char*>(text.data());
        const auto* end = p + text.size();
        put('"');
        while (p < end) {
            // A run of characters written as they are.
            const auto* run = p;
            if (options_.ensure_ascii) {
                while (p < end && *p >= 0x20 && *p < 0x7F && *p != '"' && *p != '\\') ++p;
            } else {
                while (p < end && kEscape.kind[*p] == 0) ++p;
                while (p < end && kEscape.kind[*p] == 3) {
                    const std::size_t n = utf8_sequence_length(p, end);
                    if (n == 0) throw JSONError("json.dumps failed: invalid utf-8 encoding in string");
                    p += n;
                    while (p < end && kEscape.kind[*p] == 0) ++p;
                }
            }
            if (p != run) put(reinterpret_cast<const char*>(run), static_cast<std::size_t>(p - run));
            if (p == end) break;
            const unsigned char c = *p;
            if (c < 0x80 && kEscape.kind[c] == 1) {
                put('\\');
                put(kEscape.short_form[c]);
                ++p;
            } else if (c < 0x80) {
                write_escape(c);  // other control characters, and DEL when ensure_ascii
                ++p;
            } else {
                // ensure_ascii: a non-ASCII character as \uXXXX (a surrogate pair above U+FFFF).
                const std::size_t n = utf8_sequence_length(p, end);
                if (n == 0) throw JSONError("json.dumps failed: invalid utf-8 encoding in string");
                std::uint32_t cp = n == 2 ? (c & 0x1Fu) : n == 3 ? (c & 0x0Fu) : (c & 0x07u);
                for (std::size_t k = 1; k < n; ++k) cp = (cp << 6) | (p[k] & 0x3Fu);
                if (cp >= 0x10000) {
                    cp -= 0x10000;
                    write_escape(0xD800 + (cp >> 10));
                    write_escape(0xDC00 + (cp & 0x3FF));
                } else {
                    write_escape(cp);
                }
                p += n;
            }
        }
        put('"');
    }

    // Returns a pointer to at least n writable bytes at the end of the output.
    char* reserve(std::size_t n) {
        if (len_ + n > out_.size()) {
            out_.resize(std::max(out_.size() * 2, len_ + n + 4096));
        }
        return out_.data() + len_;
    }

    void put(char c) {
        *reserve(1) = c;
        ++len_;
    }

    void put(const char* text, std::size_t n) {
        std::memcpy(reserve(n), text, n);
        len_ += n;
    }

    const DumpsOptions& options_;
    std::optional<std::string> indent_;
    std::string item_separator_;
    std::string key_separator_;
    // out_ is used as raw storage: bytes [0, len_) are the output so far.
    std::string out_;
    std::size_t len_ = 0;
};

} // namespace

std::string module_name() {
    return "json";
}

AnyObject loads(const str& text) {
    return loads(text.utf8_ref());
}

AnyObject loads(const std::string& text) {
    yyjson_read_err err{};
    DocPtr doc(yyjson_read_opts(const_cast<char*>(text.data()), text.size(), YYJSON_READ_BIGNUM_AS_RAW | YYJSON_READ_ALLOW_INF_AND_NAN, nullptr, &err));
    if (!doc) {
        throw JSONDecodeError(std::string("json.loads failed: ") + (err.msg ? err.msg : "unknown error"));
    }
    return from_yyjson(yyjson_doc_get_root(doc.get()));
}

AnyObject loads(const char* text) {
    return loads(std::string(text ? text : ""));
}

str dumps(const AnyObject& value, const DumpsOptions& options) {
    JsonWriter writer(options);
    writer.write(value, 0);
    return str(writer.take());
}

} // namespace pyish::json
