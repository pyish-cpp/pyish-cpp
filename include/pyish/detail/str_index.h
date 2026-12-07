#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>

namespace pyish::detail {

// The codecs pyish implements (see str::encode and str::decode).
enum class codec { utf8, ascii, latin1 };

// Read-only view of a string's code points, stored one, two or four bytes each (the
// PEP 393 kinds: Latin-1, UCS-2, UCS-4). Indexing is O(1) whatever the width.
class code_point_view {
public:
    class iterator {
    public:
        iterator(const code_point_view* view, std::size_t index) noexcept : view_(view), index_(index) {}
        std::uint32_t operator*() const noexcept { return (*view_)[index_]; }
        iterator& operator++() noexcept { ++index_; return *this; }
        bool operator==(const iterator& other) const noexcept { return index_ == other.index_; }
        bool operator!=(const iterator& other) const noexcept { return index_ != other.index_; }

    private:
        const code_point_view* view_;
        std::size_t index_;
    };

    code_point_view() noexcept = default;
    code_point_view(const void* data, std::size_t size, std::uint8_t width) noexcept
        : data_(data), size_(size), width_(width) {}

    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }
    [[nodiscard]] std::uint8_t width() const noexcept { return width_; }

    std::uint32_t operator[](std::size_t i) const noexcept {
        switch (width_) {
        case 1: return static_cast<const std::uint8_t*>(data_)[i];
        case 2: return static_cast<const char16_t*>(data_)[i];
        default: return static_cast<const char32_t*>(data_)[i];
        }
    }

    // Calls f(data, size) with data typed by width (const uint8_t*, const char16_t* or
    // const char32_t*), so a loop over the code points is compiled once per width rather
    // than switching on every access.
    template<typename F>
    decltype(auto) visit(F&& f) const {
        switch (width_) {
        case 1: return f(static_cast<const std::uint8_t*>(data_), size_);
        case 2: return f(static_cast<const char16_t*>(data_), size_);
        default: return f(static_cast<const char32_t*>(data_), size_);
        }
    }

    [[nodiscard]] iterator begin() const noexcept { return iterator(this, 0); }
    [[nodiscard]] iterator end() const noexcept { return iterator(this, size_); }

private:
    const void* data_ = nullptr;
    std::size_t size_ = 0;
    std::uint8_t width_ = 1;
};

inline bool is_ascii(std::string_view bytes) noexcept {
    const char* p = bytes.data();
    std::size_t n = bytes.size();
    for (; n >= 8; p += 8, n -= 8) {
        std::uint64_t word;
        std::memcpy(&word, p, 8);
        if (word & 0x8080808080808080ULL) return false;
    }
    for (; n > 0; ++p, --n) {
        if (static_cast<unsigned char>(*p) & 0x80) return false;
    }
    return true;
}

// Decodes UTF-8, calling sink(code_point) for each code point and bad(start, end) with the
// byte range of each maximal subpart of an ill-formed sequence (the unit Unicode recommends
// replacing, and the range Python's decoder reports).
template<typename Sink, typename Bad>
inline void decode_utf8_with(std::string_view bytes, Sink&& sink, Bad&& bad) {
    const auto* s = reinterpret_cast<const unsigned char*>(bytes.data());
    const std::size_t n = bytes.size();
    std::size_t i = 0;
    while (i < n) {
        const unsigned char lead = s[i];
        if (lead < 0x80) {
            sink(static_cast<std::uint32_t>(lead));
            ++i;
            continue;
        }
        std::size_t need;
        std::uint32_t cp;
        unsigned char lo = 0x80;
        unsigned char hi = 0xBF;
        if (lead >= 0xC2 && lead <= 0xDF) {
            need = 1; cp = lead & 0x1F;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            need = 2; cp = lead & 0x0F;
            if (lead == 0xE0) lo = 0xA0;
            if (lead == 0xED) hi = 0x9F;  // no surrogates
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            need = 3; cp = lead & 0x07;
            if (lead == 0xF0) lo = 0x90;
            if (lead == 0xF4) hi = 0x8F;  // nothing past U+10FFFF
        } else {
            bad(i, i + 1);
            ++i;
            continue;
        }
        std::size_t j = i + 1;
        bool ok = true;
        for (std::size_t k = 0; k < need; ++k, ++j) {
            const unsigned char lower = k == 0 ? lo : 0x80;
            const unsigned char upper = k == 0 ? hi : 0xBF;
            if (j >= n || s[j] < lower || s[j] > upper) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (s[j] & 0x3F);
        }
        if (ok) {
            sink(cp);
        } else {
            bad(i, j);
        }
        i = j;
    }
}

// Decodes UTF-8 as ICU does: each maximal subpart of an ill-formed sequence becomes U+FFFD.
template<typename Sink>
inline void decode_utf8(std::string_view bytes, Sink&& sink) {
    decode_utf8_with(bytes, sink, [&](std::size_t, std::size_t) { sink(static_cast<std::uint32_t>(0xFFFD)); });
}

// The offset of the first ill-formed byte sequence, or npos if the bytes are well-formed
// UTF-8; ascii is set to whether every byte is ASCII. Skips ASCII eight bytes at a time.
inline std::size_t find_invalid_utf8(std::string_view bytes, bool& ascii) noexcept {
    constexpr std::size_t npos = static_cast<std::size_t>(-1);
    const auto* s = reinterpret_cast<const unsigned char*>(bytes.data());
    const std::size_t n = bytes.size();
    auto continuation = [&](std::size_t k) { return (s[k] & 0xC0) == 0x80; };
    ascii = true;
    std::size_t i = 0;
    while (i < n) {
        if (s[i] < 0x80) {
            while (i + 8 <= n) {
                std::uint64_t word;
                std::memcpy(&word, s + i, 8);
                if (word & 0x8080808080808080ULL) break;
                i += 8;
            }
            while (i < n && s[i] < 0x80) ++i;
            continue;
        }
        ascii = false;
        const unsigned char lead = s[i];
        if (lead >= 0xC2 && lead <= 0xDF) {
            if (i + 1 >= n || !continuation(i + 1)) return i;
            i += 2;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            if (i + 2 >= n) return i;
            const unsigned char b1 = s[i + 1];
            const bool b1_ok = lead == 0xE0 ? (b1 >= 0xA0 && b1 <= 0xBF)
                : lead == 0xED ? (b1 >= 0x80 && b1 <= 0x9F)
                : (b1 & 0xC0) == 0x80;
            if (!b1_ok || !continuation(i + 2)) return i;
            i += 3;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            if (i + 3 >= n) return i;
            const unsigned char b1 = s[i + 1];
            const bool b1_ok = lead == 0xF0 ? (b1 >= 0x90 && b1 <= 0xBF)
                : lead == 0xF4 ? (b1 >= 0x80 && b1 <= 0x8F)
                : (b1 & 0xC0) == 0x80;
            if (!b1_ok || !continuation(i + 2) || !continuation(i + 3)) return i;
            i += 4;
        } else {
            return i;
        }
    }
    return npos;
}

inline void append_utf8(std::uint32_t cp, std::string& out) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// The code-point index of a UTF-8 string, built on first use. One word: unknown, ASCII
// (the UTF-8 bytes are the code points, so nothing is stored), well-formed (validated, or
// derived from well-formed text, but no table yet), or a pointer to a table of code points
// at the narrowest width that holds them all. Byte-level work only needs to know the text is
// well-formed, so it never pays for a table. Copying keeps what is known about the text and
// drops a table (rebuilt on demand); moving takes the table along.
class str_index {
public:
    str_index() noexcept = default;
    str_index(const str_index& other) noexcept : word_(other.copied_word()) {}
    str_index(str_index&& other) noexcept : word_(std::exchange(other.word_, 0)) {}

    str_index& operator=(const str_index& other) noexcept {
        if (this != &other) {
            const std::uintptr_t word = other.copied_word();
            reset();
            word_ = word;
        }
        return *this;
    }

    str_index& operator=(str_index&& other) noexcept {
        if (this != &other) {
            reset();
            word_ = std::exchange(other.word_, 0);
        }
        return *this;
    }

    ~str_index() { reset(); }

    // For a string the caller knows to be ASCII: skips the scan.
    void mark_ascii() noexcept {
        reset();
        word_ = ascii_tag;
    }

    // For text the caller knows is well-formed UTF-8 (e.g. a byte range of well-formed text).
    void mark_well_formed() noexcept {
        reset();
        word_ = well_formed_tag;
    }

    [[nodiscard]] bool known_ascii() const noexcept { return word_ == ascii_tag; }

    [[nodiscard]] bool is_ascii(std::string_view utf8) const {
        ensure(utf8);
        return word_ == ascii_tag;
    }

    // Whether the bytes are well-formed UTF-8. Then a byte-level match of one well-formed
    // string in another falls on code point boundaries, so such work can copy byte ranges.
    // Validating is much cheaper than building the table, so an unknown string is only
    // validated here; a table is built only if the text is ill-formed.
    [[nodiscard]] bool is_well_formed(std::string_view utf8) const {
        if (word_ == 0) {
            bool ascii = false;
            if (find_invalid_utf8(utf8, ascii) == static_cast<std::size_t>(-1)) {
                word_ = ascii ? ascii_tag : well_formed_tag;
                return true;
            }
            ensure(utf8);
        }
        return word_ <= well_formed_tag || reinterpret_cast<const table*>(word_)->well_formed;
    }

    [[nodiscard]] code_point_view view(std::string_view utf8) const {
        ensure(utf8);
        if (word_ == ascii_tag) {
            return code_point_view(utf8.data(), utf8.size(), 1);
        }
        const table* t = reinterpret_cast<const table*>(word_);
        return code_point_view(t + 1, t->size, t->width);
    }

private:
    // A header followed, in the same allocation, by size code points of width bytes each.
    struct table {
        std::size_t size;
        std::uint8_t width;
        bool well_formed;
    };
    static_assert(sizeof(table) % alignof(char32_t) == 0);

    static constexpr std::uintptr_t ascii_tag = 1;
    static constexpr std::uintptr_t well_formed_tag = 2;  // tables are at least 4-aligned

    [[nodiscard]] bool has_table() const noexcept { return word_ > well_formed_tag; }

    [[nodiscard]] std::uintptr_t copied_word() const noexcept {
        if (!has_table()) return word_;
        return reinterpret_cast<const table*>(word_)->well_formed ? well_formed_tag : 0;
    }

    template<typename Unit>
    static table* make_table(std::string_view utf8, std::size_t count) {
        void* block = ::operator new(sizeof(table) + count * sizeof(Unit));
        table* t = ::new (block) table{count, static_cast<std::uint8_t>(sizeof(Unit)), true};
        Unit* out = reinterpret_cast<Unit*>(t + 1);
        decode_utf8(utf8, [&](std::uint32_t cp) { *out++ = static_cast<Unit>(cp); });
        return t;
    }

    void ensure(std::string_view utf8) const {
        if (word_ == ascii_tag || has_table()) return;
        if (detail::is_ascii(utf8)) {
            word_ = ascii_tag;
            return;
        }
        std::size_t count = 0;
        std::uint32_t max_cp = 0;
        bool well_formed = true;
        decode_utf8_with(utf8,
            [&](std::uint32_t cp) {
                ++count;
                max_cp = cp > max_cp ? cp : max_cp;
            },
            [&](std::size_t, std::size_t) {
                ++count;
                max_cp = max_cp > 0xFFFD ? max_cp : 0xFFFD;
                well_formed = false;
            });
        table* t = max_cp <= 0xFF ? make_table<std::uint8_t>(utf8, count)
            : max_cp <= 0xFFFF ? make_table<char16_t>(utf8, count)
            : make_table<char32_t>(utf8, count);
        t->well_formed = well_formed;
        word_ = reinterpret_cast<std::uintptr_t>(t);
    }

    void reset() noexcept {
        if (has_table()) {
            ::operator delete(reinterpret_cast<table*>(word_));
        }
        word_ = 0;
    }

    mutable std::uintptr_t word_ = 0;
};

} // namespace pyish::detail
