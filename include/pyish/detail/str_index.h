#pragma once

#include <atomic>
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

// Decodes the non-ASCII sequence at s[i] (i < n, s[i] >= 0x80). Returns the index after it,
// with ok true and the code point in cp, or after the maximal subpart of an ill-formed
// sequence (the unit Unicode recommends replacing, and the range Python's decoder reports),
// with ok false.
inline std::size_t decode_utf8_one(const unsigned char* s, std::size_t n, std::size_t i,
    std::uint32_t& cp, bool& ok) noexcept {
    const unsigned char lead = s[i];
    std::size_t need;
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
        ok = false;
        return i + 1;
    }
    std::size_t j = i + 1;
    for (std::size_t k = 0; k < need; ++k, ++j) {
        const unsigned char lower = k == 0 ? lo : 0x80;
        const unsigned char upper = k == 0 ? hi : 0xBF;
        if (j >= n || s[j] < lower || s[j] > upper) {
            ok = false;
            return j;
        }
        cp = (cp << 6) | (s[j] & 0x3F);
    }
    ok = true;
    return j;
}

// Decodes UTF-8, calling sink(code_point) for each code point and bad(start, end) with the
// byte range of each maximal subpart of an ill-formed sequence.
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
        std::uint32_t cp = 0;
        bool ok;
        const std::size_t j = decode_utf8_one(s, n, i, cp, ok);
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
//
// Threads: the const methods fill the word in lazily, so it is atomic. The word only ever
// learns more (unknown, then ASCII or well-formed, then a table), and each step is a
// compare-and-swap from the value the thread saw: a thread that loses the race to publish
// a table frees its own and uses the winner's. A table is never freed while the str lives,
// so any number of threads may read one str at once, as with a const std::string. The
// non-const methods (assignment, mark_*) are writes and need the caller's synchronization.
class str_index {
public:
    str_index() noexcept = default;
    str_index(const str_index& other) noexcept : word_(other.copied_word()) {}
    str_index(str_index&& other) noexcept : word_(other.take()) {}

    str_index& operator=(const str_index& other) noexcept {
        if (this != &other) {
            const std::uintptr_t word = other.copied_word();
            reset();
            set(word);
        }
        return *this;
    }

    str_index& operator=(str_index&& other) noexcept {
        if (this != &other) {
            reset();
            set(other.take());
        }
        return *this;
    }

    ~str_index() { reset(); }

    // For a string the caller knows to be ASCII: skips the scan.
    void mark_ascii() noexcept {
        reset();
        set(ascii_tag);
    }

    // For text the caller knows is well-formed UTF-8 (e.g. a byte range of well-formed text).
    void mark_well_formed() noexcept {
        reset();
        set(well_formed_tag);
    }

    // A tag carries no data, so a relaxed load is enough to test for one.
    [[nodiscard]] bool known_ascii() const noexcept { return relaxed() == ascii_tag; }

    [[nodiscard]] bool is_ascii(std::string_view utf8) const {
        return ensure(utf8) == ascii_tag;
    }

    // Whether the bytes are well-formed UTF-8. Then a byte-level match of one well-formed
    // string in another falls on code point boundaries, so such work can copy byte ranges.
    // Validating is much cheaper than building the table, so an unknown string is only
    // validated here; a table is built only if the text is ill-formed.
    [[nodiscard]] bool is_well_formed(std::string_view utf8) const {
        std::uintptr_t word = acquired();
        if (word == 0) {
            bool ascii = false;
            if (find_invalid_utf8(utf8, ascii) == static_cast<std::size_t>(-1)) {
                // If another thread got there first, it knows at least as much.
                publish(word, ascii ? ascii_tag : well_formed_tag);
                return true;
            }
            word = ensure(utf8);
        }
        return word <= well_formed_tag || reinterpret_cast<const table*>(word)->well_formed;
    }

    [[nodiscard]] code_point_view view(std::string_view utf8) const {
        const std::uintptr_t word = ensure(utf8);
        if (word == ascii_tag) {
            return code_point_view(utf8.data(), utf8.size(), 1);
        }
        const table* t = reinterpret_cast<const table*>(word);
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

    static bool is_table(std::uintptr_t word) noexcept { return word > well_formed_tag; }

    std::uintptr_t relaxed() const noexcept { return word_.load(std::memory_order_relaxed); }
    // Acquire pairs with publish's release, so a table's contents are seen with its pointer.
    std::uintptr_t acquired() const noexcept { return word_.load(std::memory_order_acquire); }
    void set(std::uintptr_t word) noexcept { word_.store(word, std::memory_order_relaxed); }
    std::uintptr_t take() noexcept { return word_.exchange(0, std::memory_order_relaxed); }

    // Replaces expected with word unless another thread changed it first. Returns the word
    // now in place: word, or the other thread's (which never knows less than expected did).
    std::uintptr_t publish(std::uintptr_t expected, std::uintptr_t word) const noexcept {
        if (word_.compare_exchange_strong(expected, word, std::memory_order_acq_rel,
                                          std::memory_order_acquire)) {
            return word;
        }
        return expected;
    }

    [[nodiscard]] std::uintptr_t copied_word() const noexcept {
        const std::uintptr_t word = acquired();
        if (!is_table(word)) return word;
        return reinterpret_cast<const table*>(word)->well_formed ? well_formed_tag : 0;
    }

    template<typename Unit>
    static table* make_table(std::string_view utf8, std::size_t count) {
        void* block = ::operator new(sizeof(table) + count * sizeof(Unit));
        table* t = ::new (block) table{count, static_cast<std::uint8_t>(sizeof(Unit)), true};
        Unit* out = reinterpret_cast<Unit*>(t + 1);
        decode_utf8(utf8, [&](std::uint32_t cp) { *out++ = static_cast<Unit>(cp); });
        return t;
    }

    // Makes the word ASCII or a table, and returns it.
    std::uintptr_t ensure(std::string_view utf8) const {
        std::uintptr_t word = acquired();
        if (word == ascii_tag || is_table(word)) return word;
        if (detail::is_ascii(utf8)) {
            return publish(word, ascii_tag);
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
        const std::uintptr_t mine = reinterpret_cast<std::uintptr_t>(t);
        // The word can only have moved from unknown to well-formed meanwhile; retry then.
        for (;;) {
            const std::uintptr_t now = publish(word, mine);
            if (now == mine) return mine;
            if (is_table(now)) {
                ::operator delete(t);  // another thread published first: use its table
                return now;
            }
            word = now;
        }
    }

    void reset() noexcept {
        const std::uintptr_t word = take();
        if (is_table(word)) {
            ::operator delete(reinterpret_cast<table*>(word));
        }
    }

    mutable std::atomic<std::uintptr_t> word_{0};
};

} // namespace pyish::detail
