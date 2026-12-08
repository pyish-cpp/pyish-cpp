#include "json.h"

#include "../third_party/yyjson/yyjson.h"

#include <algorithm>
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

constexpr char kHex[] = "0123456789ABCDEF";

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

class JsonWriter {
public:
    std::string take() {
        out_.resize(len_);
        return std::move(out_);
    }

    void write(const AnyObject& value) {
        if (value.is<str>()) {
            write_string(value.as<str>().utf8_ref());
        } else if (value.is<Int>()) {
            const Int& integer = value.as<Int>();
            if (!integer.is_small()) {
                const std::string digits = integer.to_string();
                put(digits.data(), digits.size());
                return;
            }
            yyjson_mut_val num;
            yyjson_mut_set_sint(&num, integer.to_int64());
            write_number(num);
        } else if (value.is<Float>()) {
            const double real = value.as<Float>().value();
            if (!std::isfinite(real)) {
                // As Python's json.dumps (allow_nan=True): JavaScript's names.
                if (std::isnan(real)) put("NaN", 3);
                else if (real > 0) put("Infinity", 8);
                else put("-Infinity", 9);
                return;
            }
            yyjson_mut_val num;
            yyjson_mut_set_real(&num, real);
            write_number(num);
        } else if (value.is<Bool>()) {
            if (value.as<Bool>().value()) {
                put("true", 4);
            } else {
                put("false", 5);
            }
        } else if (value.is<NoneType>()) {
            put("null", 4);
        } else if (value.is<Dict>()) {
            const Dict& dict = value.as<Dict>();
            put('{');
            for (std::size_t i = 0; i < dict.size(); ++i) {
                const AnyObject& key = dict.key_at(i).value();
                if (!key.is<str>()) {
                    throw JSONError("json.dumps requires dict keys to be strings");
                }
                if (i != 0) {
                    put(',');
                }
                write_string(key.as<str>().utf8_ref());
                put(':');
                write(dict.value_at(i));
            }
            put('}');
        } else if (value.is<List>()) {
            write_sequence(value.as<List>());
        } else if (value.is<Tuple>()) {
            write_sequence(value.as<Tuple>());
        } else {
            throw JSONError("json.dumps encountered a non-JSON-serializable value");
        }
    }

private:
    template<typename Seq>
    void write_sequence(const Seq& seq) {
        put('[');
        for (std::size_t i = 0; i < seq.size(); ++i) {
            if (i != 0) {
                put(',');
            }
            write(seq.at(i));
        }
        put(']');
    }

    void write_number(const yyjson_mut_val& num) {
        char* buf = reserve(48);  // yyjson needs at most 40 bytes for a number
        char* end = yyjson_mut_write_number(&num, buf);
        if (!end) {
            throw JSONError("json.dumps failed: invalid number");
        }
        len_ += static_cast<std::size_t>(end - buf);
    }

    void write_string(const std::string& text) {
        const auto* p = reinterpret_cast<const unsigned char*>(text.data());
        const auto* end = p + text.size();
        // Worst case every byte becomes a 6-byte \u00XX escape, plus the quotes.
        char* out = reserve(text.size() * 6 + 2);
        char* const start = out;
        *out++ = '"';
        while (p < end) {
            const unsigned char c = *p;
            const unsigned char kind = kEscape.kind[c];
            if (kind == 0) {
                *out++ = static_cast<char>(c);
                ++p;
            } else if (kind == 3) {
                const std::size_t n = utf8_sequence_length(p, end);
                if (n == 0) {
                    throw JSONError("json.dumps failed: invalid utf-8 encoding in string");
                }
                std::memcpy(out, p, n);
                out += n;
                p += n;
            } else if (kind == 1) {
                *out++ = '\\';
                *out++ = kEscape.short_form[c];
                ++p;
            } else {
                const char escaped[6] = {'\\', 'u', '0', '0', kHex[c >> 4], kHex[c & 0xF]};
                std::memcpy(out, escaped, 6);
                out += 6;
                ++p;
            }
        }
        *out++ = '"';
        len_ += static_cast<std::size_t>(out - start);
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

str dumps(const AnyObject& value) {
    JsonWriter writer;
    writer.write(value);
    return str(writer.take());
}

} // namespace pyish::json
