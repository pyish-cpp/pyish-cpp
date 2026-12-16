// unicodedata's normalization, as CPython's Modules/unicodedata.c: the quick check of UAX #15
// first (normalize returns the text as it is when the answer is yes), then decomposition,
// canonical ordering and, for NFC and NFKC, canonical composition, all on the UTF-8 bytes.
#include <pyish/unicodedata.h>

#include <pyish/detail/unicode.h>

#include "unicodedata_tables.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

namespace pyish::unicodedata {

namespace {

using detail::lookup;

constexpr std::uint32_t S_BASE = 0xAC00, L_BASE = 0x1100, V_BASE = 0x1161, T_BASE = 0x11A7;
constexpr std::uint32_t L_COUNT = 19, V_COUNT = 21, T_COUNT = 28, N_COUNT = V_COUNT * T_COUNT, S_COUNT = L_COUNT * N_COUNT;

enum quick : int { YES = 0, MAYBE = 1, NO = 2 };

int form_index(Form f) {
    return static_cast<int>(f);  // NFC 0, NFKC 1, NFD 2, NFKD 3: the order of the flags and trivial_below
}

bool composes(Form f) { return f == Form::NFC || f == Form::NFKC; }
bool compatibility(Form f) { return f == Form::NFKC || f == Form::NFKD; }

[[noreturn]] void invalid_utf8() {
    throw ValueError("unicodedata: the text is not valid UTF-8");
}

// The code point at p (advancing p); validates, as text given as a string_view may be anything.
inline std::uint32_t decode(const unsigned char*& p, const unsigned char* end) {
    const unsigned char b0 = *p;
    if (b0 < 0x80) {
        ++p;
        return b0;
    }
    const std::ptrdiff_t left = end - p;
    if (b0 >= 0xC2 && b0 <= 0xDF) {
        if (left < 2 || (p[1] & 0xC0) != 0x80) invalid_utf8();
        const std::uint32_t cp = ((b0 & 0x1Fu) << 6) | (p[1] & 0x3Fu);
        p += 2;
        return cp;
    }
    if (b0 >= 0xE0 && b0 <= 0xEF) {
        if (left < 3) invalid_utf8();
        const unsigned char lo = b0 == 0xE0 ? 0xA0 : 0x80, hi = b0 == 0xED ? 0x9F : 0xBF;
        if (p[1] < lo || p[1] > hi || (p[2] & 0xC0) != 0x80) invalid_utf8();
        const std::uint32_t cp = ((b0 & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
        p += 3;
        return cp;
    }
    if (b0 >= 0xF0 && b0 <= 0xF4) {
        if (left < 4) invalid_utf8();
        const unsigned char lo = b0 == 0xF0 ? 0x90 : 0x80, hi = b0 == 0xF4 ? 0x8F : 0xBF;
        if (p[1] < lo || p[1] > hi || (p[2] & 0xC0) != 0x80 || (p[3] & 0xC0) != 0x80) invalid_utf8();
        const std::uint32_t cp = ((b0 & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12) | ((p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
        p += 4;
        return cp;
    }
    invalid_utf8();
}

// UAX #15's quick check: yes (the text is in the form), no, or maybe.
quick quick_check(Form form, std::string_view text) {
    const int index = form_index(form);
    const int shift = 2 * index;
    const std::uint32_t trivial = detail::trivial_below[index];
    const std::uint64_t* blocks = detail::trivial_blocks[index];
    auto trivial_block = [blocks](std::uint32_t block) { return (blocks[block >> 6] >> (block & 63)) & 1; };
    const auto* p = reinterpret_cast<const unsigned char*>(text.data());
    const auto* end = p + text.size();
    int last_ccc = 0;
    quick result = YES;
    while (p < end) {
        // The common case, checked straight from the bytes: ASCII (8 bytes at a time), and 2-
        // and 3-byte characters in blocks where nothing changes. The block of a 2-byte
        // character is (b0 & 0x1F) >> 1, of a 3-byte one (b0 & 0x0F) << 5 | (b1 & 0x3F) >> 1.
        const auto* run = p;
        while (p < end) {
            const unsigned char b0 = *p;
            if (b0 < 0x80) {
                ++p;
                while (end - p >= 8) {
                    std::uint64_t word;
                    std::memcpy(&word, p, 8);
                    if (word & 0x8080808080808080ull) break;
                    p += 8;
                }
            } else if (b0 < 0xE0) {
                if (b0 < 0xC2 || end - p < 2 || (p[1] & 0xC0) != 0x80) break;
                const std::uint32_t cp = ((b0 & 0x1Fu) << 6) | (p[1] & 0x3Fu);
                if (cp >= trivial && !trivial_block((b0 & 0x1Fu) >> 1)) break;
                p += 2;
            } else if (b0 < 0xF0) {
                // A run of 3-byte characters (CJK text) in its own loop.
                const auto* q = p;
                while (end - q >= 3) {
                    const unsigned char c0 = q[0], c1 = q[1];
                    if ((c0 & 0xF0) != 0xE0 || (c1 & 0xC0) != 0x80 || (q[2] & 0xC0) != 0x80) break;
                    if ((c0 == 0xE0 && c1 < 0xA0) || (c0 == 0xED && c1 > 0x9F)) break;
                    if (!trivial_block(((c0 & 0x0Fu) << 5) | ((c1 & 0x3Fu) >> 1))) break;
                    q += 3;
                }
                if (q == p) break;
                p = q;
            } else {
                break;
            }
        }
        if (p != run) last_ccc = 0;
        if (p == end) break;
        // Anything else, one code point at a time (decode reports bad UTF-8).
        const std::uint32_t cp = decode(p, end);
        if (cp < trivial || detail::in_trivial_block(index, cp)) {
            last_ccc = 0;
            continue;
        }
        const detail::record& r = lookup(cp);
        if (r.ccc != 0 && last_ccc > r.ccc) return NO;
        const int q = (r.flags >> shift) & 3;
        if (q == NO) return NO;
        if (q == MAYBE) result = MAYBE;
        last_ccc = r.ccc;
    }
    return result;
}

void decompose(std::uint32_t cp, bool compat, std::vector<std::uint32_t>& out) {
    if (cp - S_BASE < S_COUNT) {
        const std::uint32_t s = cp - S_BASE;
        out.push_back(L_BASE + s / N_COUNT);
        out.push_back(V_BASE + (s % N_COUNT) / T_COUNT);
        if (s % T_COUNT) out.push_back(T_BASE + s % T_COUNT);
        return;
    }
    const detail::record& r = lookup(cp);
    if (r.decomposition) {
        const detail::decomposition& d = detail::decompositions[r.decomposition];
        if (compat && d.compatibility_length) {
            out.insert(out.end(), detail::pool + d.compatibility, detail::pool + d.compatibility + d.compatibility_length);
            return;
        }
        if (d.canonical_length) {
            out.insert(out.end(), detail::pool + d.canonical, detail::pool + d.canonical + d.canonical_length);
            return;
        }
    }
    out.push_back(cp);
}

// The primary composite of a and b, or 0.
std::uint32_t compose_pair(std::uint32_t a, std::uint32_t b) {
    if (a - L_BASE < L_COUNT && b - V_BASE < V_COUNT) {
        return S_BASE + ((a - L_BASE) * V_COUNT + (b - V_BASE)) * T_COUNT;
    }
    if (a - S_BASE < S_COUNT && (a - S_BASE) % T_COUNT == 0 && b - T_BASE - 1 < T_COUNT - 1) {
        return a + (b - T_BASE);
    }
    const detail::record& r = lookup(a);
    const detail::composition* c = detail::compositions + r.compose_start;
    for (const detail::composition* e = c + r.compose_count; c != e; ++c) {
        if (c->second == b) return c->composite;
    }
    return 0;
}

// Normalizes one segment: a code point that nothing before it can change, and the code points
// after it up to the next such one (composition and reordering never cross that boundary).
void normalize_segment(Form form, const std::vector<std::uint32_t>& segment, std::vector<std::uint32_t>& cps,
                       std::vector<std::uint8_t>& ccc, std::string& out) {
    cps.clear();
    const bool compat = compatibility(form);
    for (std::uint32_t cp : segment) decompose(cp, compat, cps);

    // Canonical ordering: each run of non-starters sorted by combining class, stably.
    ccc.resize(cps.size());
    for (std::size_t i = 0; i < cps.size(); ++i) ccc[i] = cps[i] < 0x300 ? 0 : lookup(cps[i]).ccc;
    for (std::size_t i = 1; i < cps.size(); ++i) {
        if (ccc[i] == 0) continue;
        for (std::size_t j = i; j > 0 && ccc[j - 1] > ccc[j]; --j) {
            std::swap(cps[j - 1], cps[j]);
            std::swap(ccc[j - 1], ccc[j]);
        }
    }

    std::size_t kept = cps.size();
    if (composes(form) && !cps.empty()) {
        // UAX #15's canonical composition.
        std::size_t starter = 0;
        kept = 1;
        int last_class = ccc[0] == 0 ? 0 : 256;
        for (std::size_t i = 1; i < cps.size(); ++i) {
            const std::uint32_t ch = cps[i];
            const int cls = ccc[i];
            const std::uint32_t composite = last_class == 256 ? 0 : compose_pair(cps[starter], ch);
            if (composite && (last_class < cls || last_class == 0)) {
                cps[starter] = composite;
                continue;
            }
            if (cls == 0) starter = kept;
            last_class = cls;
            cps[kept] = ch;
            ccc[kept] = ccc[i];
            ++kept;
        }
    }
    for (std::size_t i = 0; i < kept; ++i) pyish::detail::append_utf8(cps[i], out);
}

void normalize_into(Form form, std::string_view text, std::string& out) {
    const int index = form_index(form);
    const int shift = 2 * index;
    const std::uint32_t trivial = detail::trivial_below[index];
    // A code point nothing before it can change: ccc 0 and quick check yes.
    auto boundary = [&](std::uint32_t cp) {
        if (cp < trivial || detail::in_trivial_block(index, cp)) return true;
        const detail::record& r = lookup(cp);
        return r.ccc == 0 && ((r.flags >> shift) & 3) == YES;
    };
    out.reserve(out.size() + text.size() + text.size() / 4);
    std::vector<std::uint32_t> segment, cps;
    std::vector<std::uint8_t> ccc;
    const auto* p = reinterpret_cast<const unsigned char*>(text.data());
    const auto* end = p + text.size();
    while (p < end) {
        if (*p < 0x80) {
            // ASCII is copied, but for its last character, which may start a segment.
            const auto* q = p;
            while (end - q >= 8) {
                std::uint64_t word;
                std::memcpy(&word, q, 8);
                if (word & 0x8080808080808080ull) break;
                q += 8;
            }
            while (q < end && *q < 0x80) ++q;
            if (q == end) {
                out.append(reinterpret_cast<const char*>(p), static_cast<std::size_t>(q - p));
                break;
            }
            out.append(reinterpret_cast<const char*>(p), static_cast<std::size_t>(q - 1 - p));
            p = q - 1;
        }
        const auto* start = p;
        const std::uint32_t first = decode(p, end);
        segment.clear();
        segment.push_back(first);
        while (p < end && *p >= 0x80) {
            const auto* before = p;
            const std::uint32_t next = decode(p, end);
            if (boundary(next)) {
                p = before;
                break;
            }
            segment.push_back(next);
        }
        if (segment.size() == 1 && boundary(first)) {
            out.append(reinterpret_cast<const char*>(start), static_cast<std::size_t>(p - start));
        } else {
            normalize_segment(form, segment, cps, ccc, out);
        }
    }
}

std::uint32_t only_character(const str& chr, const char* function, const char* argument = "argument") {
    const std::size_t n = chr.length();
    if (n != 1) {
        throw TypeError(std::string(function) + "(): " + argument + " must be a unicode character, not a string of length " +
                        std::to_string(n));
    }
    return chr.char_at(0);
}

} // namespace

Form form_named(std::string_view name) {
    if (name == "NFC") return Form::NFC;
    if (name == "NFKC") return Form::NFKC;
    if (name == "NFD") return Form::NFD;
    if (name == "NFKD") return Form::NFKD;
    throw ValueError("invalid normalization form");
}

std::string normalize(Form form, std::string_view utf8) {
    if (quick_check(form, utf8) == YES) return std::string(utf8);
    std::string out;
    normalize_into(form, utf8, out);
    return out;
}

str normalize(Form form, const str& unistr) {
    const std::string& text = unistr.utf8_ref();
    if (quick_check(form, text) == YES) return unistr;
    std::string out;
    normalize_into(form, text, out);
    return str(std::move(out));
}

str normalize(const str& form, const str& unistr) {
    return normalize(form_named(form.utf8_ref()), unistr);
}

bool is_normalized(Form form, std::string_view utf8) {
    const quick q = quick_check(form, utf8);
    if (q != MAYBE) return q == YES;
    std::string out;
    normalize_into(form, utf8, out);
    return out == utf8;
}

bool is_normalized(Form form, const str& unistr) {
    return is_normalized(form, std::string_view(unistr.utf8_ref()));
}

bool is_normalized(const str& form, const str& unistr) {
    return is_normalized(form_named(form.utf8_ref()), unistr);
}

int combining(const str& chr) {
    const std::uint32_t cp = only_character(chr, "combining");
    return lookup(cp).ccc;
}

str decomposition(const str& chr) {
    const std::uint32_t cp = only_character(chr, "decomposition");
    if (cp - S_BASE < S_COUNT) {
        // As CPython: a Hangul syllable's jamo, by formula.
        std::vector<std::uint32_t> jamo;
        decompose(cp, false, jamo);
        std::string out;
        char buf[8];
        for (std::size_t i = 0; i < jamo.size(); ++i) {
            std::snprintf(buf, sizeof buf, "%s%04X", i ? " " : "", jamo[i]);
            out += buf;
        }
        return str(std::move(out));
    }
    const detail::record& r = lookup(cp);
    if (!r.decomposition) return str();
    return str(detail::decomposition_texts[detail::decompositions[r.decomposition].text]);
}

int digit(char32_t cp, int default_) noexcept {
    if (const int value = pyish::detail::unicode::decimal_value(cp); value >= 0) return value;
    const detail::digit_value* end = detail::digits + detail::digit_count;
    const detail::digit_value* at = std::lower_bound(
        detail::digits, end, cp, [](const detail::digit_value& d, char32_t c) { return d.cp < c; });
    return at != end && at->cp == cp ? at->value : default_;
}

double numeric(char32_t cp, double default_) noexcept {
    if (const int value = pyish::detail::unicode::decimal_value(cp); value >= 0) return value;
    const detail::numeric_value* end = detail::numerics + detail::numeric_count;
    const detail::numeric_value* at = std::lower_bound(
        detail::numerics, end, cp, [](const detail::numeric_value& d, char32_t c) { return d.cp < c; });
    return at != end && at->cp == cp ? at->value : default_;
}

std::string_view category(char32_t cp) noexcept {
    if (cp >= 0x110000) return "Cn";
    return std::string_view(detail::category_names[detail::category_index(cp)], 2);
}

int decimal(const str& chr, int default_) {
    return decimal(static_cast<char32_t>(only_character(chr, "decimal", "argument 1")), default_);
}

int decimal(const str& chr) {
    const int value = decimal(chr, -1);
    if (value < 0) throw ValueError("not a decimal");
    return value;
}

int digit(const str& chr, int default_) {
    return digit(static_cast<char32_t>(only_character(chr, "digit", "argument 1")), default_);
}

int digit(const str& chr) {
    const int value = digit(chr, -1);
    if (value < 0) throw ValueError("not a digit");
    return value;
}

double numeric(const str& chr, double default_) {
    return numeric(static_cast<char32_t>(only_character(chr, "numeric", "argument 1")), default_);
}

double numeric(const str& chr) {
    // No character's value is NaN, so NaN as the default tells "none" apart.
    const double value = numeric(chr, std::numeric_limits<double>::quiet_NaN());
    if (value != value) throw ValueError("not a numeric character");
    return value;
}

str category(const str& chr) {
    return str(category(static_cast<char32_t>(only_character(chr, "category"))));
}

} // namespace pyish::unicodedata
