// Python's pattern syntax, parsed with the rules of CPython's re/_parser.py, written out as a
// PCRE2 pattern with Python's meaning made explicit.
//
// The parser is a port of _parser.py: the same tokenizer, the same order of checks, and the
// same error messages and positions. It builds a small syntax tree, from which the emitter
// writes PCRE2 syntax:
//
// - Every character is written as itself (ASCII letters and digits) or as \x{...}, so no
//   PCRE2 syntax that Python lacks (or reads differently) can sneak through.
// - Character classes become explicit sets computed from Python's tables (re_tables.cpp):
//   \d, \s, \w and IGNORECASE (sre lowercases the subject character and checks the set; the
//   set holds the lowered members plus re._casefix's extra pairs). Where Python's case
//   equivalence is a plain ASCII pair, the literal is left to PCRE2's (?i), so caseless
//   literal searches keep PCRE2's fast paths.
// - \b and \B use Python's \w through lookarounds for Unicode patterns, PCRE2's own (ASCII)
//   \b otherwise; \Z is \z; ^ and $ follow MULTILINE per position in the pattern.
// - Python flags that only affect parsing (VERBOSE) never reach PCRE2.

#include "translate.h"
#include "re_tables.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>

namespace pyish::re::detail {

namespace {

using cp = std::uint32_t;
using u32 = std::u32string;

constexpr cp MAX_UNICODE = 0x10FFFF;

// ——— Text helpers ———

std::string to_utf8(const u32& s) {
    std::string out;
    for (char32_t c : s) pyish::detail::append_utf8(static_cast<std::uint32_t>(c), out);
    return out;
}

std::string hex(cp value) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%X", value);
    return buf;
}

bool is_printable(cp c) {
    if (c < 0x20 || c == 0x7F) return false;
    if (c < 0x7F) return true;
    std::string one;
    pyish::detail::append_utf8(c, one);
    return str(one).isprintable();
}

} // namespace

std::string python_repr(const std::vector<std::uint32_t>& s, bool ascii_only) {
    bool has_single = false, has_double = false;
    for (cp c : s) {
        has_single |= c == '\'';
        has_double |= c == '"';
    }
    const char quote = has_single && !has_double ? '"' : '\'';
    std::string out(1, quote);
    char buf[16];
    for (cp c : s) {
        if (c == static_cast<cp>(quote) || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c == '\t') {
            out += "\\t";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c < 0x80 ? !is_printable(c) : (ascii_only || !is_printable(c))) {
            if (c <= 0xFF) {
                std::snprintf(buf, sizeof buf, "\\x%02x", c);
            } else if (c <= 0xFFFF) {
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
            } else {
                std::snprintf(buf, sizeof buf, "\\U%08x", c);
            }
            out += buf;
        } else {
            pyish::detail::append_utf8(c, out);
        }
    }
    out += quote;
    return out;
}

namespace {

std::string repr(const u32& s) {
    return python_repr(std::vector<std::uint32_t>(s.begin(), s.end()));
}

std::string ascii_repr(const u32& s) {
    return python_repr(std::vector<std::uint32_t>(s.begin(), s.end()), true);
}

bool in(const char* chars, const u32& token) {
    if (token.size() != 1) return false;
    for (const char* p = chars; *p; ++p) {
        if (static_cast<char32_t>(static_cast<unsigned char>(*p)) == token[0]) return true;
    }
    return false;
}

bool is_digit(char32_t c) { return c >= '0' && c <= '9'; }
bool is_octdigit(char32_t c) { return c >= '0' && c <= '7'; }
bool is_hexdigit(char32_t c) {
    return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
bool is_ascii_letter(char32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// int(text, base) for a short run of digits, saturating far above any limit Python checks.
std::uint64_t to_int(const u32& digits, int base) {
    std::uint64_t value = 0;
    for (char32_t c : digits) {
        const int d = is_digit(c) ? c - '0' : (c >= 'a' ? c - 'a' + 10 : c - 'A' + 10);
        value = value > (UINT64_MAX >> 8) ? UINT64_MAX : value * base + d;
    }
    return value;
}

// ——— Code point sets ———

struct cpset {
    std::vector<code_range> r;  // sorted and disjoint once normalized

    void add(cp lo, cp hi) { r.push_back({lo, hi}); }
    void add(cp c) { r.push_back({c, c}); }
    void add(const cpset& other) { r.insert(r.end(), other.r.begin(), other.r.end()); }
    void add_table(const code_range* table, std::size_t count) { r.insert(r.end(), table, table + count); }

    cpset& normalize() {
        std::sort(r.begin(), r.end(), [](const code_range& a, const code_range& b) { return a.lo < b.lo; });
        std::size_t out = 0;
        for (std::size_t i = 0; i < r.size(); ++i) {
            if (out && r[i].lo <= static_cast<std::uint64_t>(r[out - 1].hi) + 1) {
                r[out - 1].hi = std::max(r[out - 1].hi, r[i].hi);
            } else {
                r[out++] = r[i];
            }
        }
        r.resize(out);
        return *this;
    }

    bool contains(cp c) const {
        auto it = std::upper_bound(r.begin(), r.end(), c, [](cp v, const code_range& x) { return v < x.lo; });
        return it != r.begin() && std::prev(it)->hi >= c;
    }

    cpset complement(cp max) const {
        cpset out;
        cp next = 0;
        for (const code_range& x : r) {
            if (x.lo > max) break;
            if (x.lo > next) out.add(next, x.lo - 1);
            if (x.hi >= max) return out;
            next = x.hi + 1;
        }
        out.add(next, max);
        return out;
    }

    bool empty() const { return r.empty(); }
    std::size_t count() const {
        std::size_t n = 0;
        for (const code_range& x : r) n += x.hi - x.lo + 1;
        return n;
    }
};

cpset intersect(const cpset& a, const cpset& b) {
    cpset out;
    std::size_t i = 0, j = 0;
    while (i < a.r.size() && j < b.r.size()) {
        const cp lo = std::max(a.r[i].lo, b.r[j].lo);
        const cp hi = std::min(a.r[i].hi, b.r[j].hi);
        if (lo <= hi) out.add(lo, hi);
        if (a.r[i].hi < b.r[j].hi) {
            ++i;
        } else {
            ++j;
        }
    }
    return out;
}

// ——— The syntax tree (the shapes of _parser.py's (op, av) pairs) ———

enum class op : std::uint8_t {
    literal, not_literal, any, in, at, branch, subpattern, atomic, repeat, groupref,
    groupref_exists, assert_, assert_not, failure,
};
enum class at_kind : std::uint8_t {
    beginning, beginning_string, boundary, non_boundary, end, end_string,
};
enum class category : std::uint8_t { digit, not_digit, space, not_space, word, not_word };
enum class repeat_kind : std::uint8_t { greedy, lazy, possessive };

struct set_item {
    enum kind_t : std::uint8_t { literal, range, cat } kind;
    cp lo = 0;
    cp hi = 0;
    category c = category::digit;
    bool operator==(const set_item& o) const {
        return kind == o.kind && lo == o.lo && hi == o.hi && (kind != cat || c == o.c);
    }
};

struct node;
using seq = std::vector<node>;

struct node {
    op o;
    cp c = 0;                          // literal, not_literal
    at_kind at = at_kind::beginning;   // at
    std::vector<set_item> items;       // in
    bool negate = false;               // in
    std::vector<seq> alts;             // branch
    std::ptrdiff_t group = -1;         // subpattern (-1: none), groupref, groupref_exists
    int add_flags = 0;                 // subpattern
    int del_flags = 0;
    std::uint64_t min = 0;             // repeat
    std::uint64_t max = 0;
    repeat_kind kind = repeat_kind::greedy;
    int dir = 1;                       // assertions: 1 ahead, -1 behind
    seq body;                          // subpattern, atomic, repeat, assertions, groupref_exists yes
    seq other;                         // groupref_exists no
    bool has_other = false;
};

node make(op o) { node n; n.o = o; return n; }

// ——— Widths (SubPattern.getwidth) ———

using wide = unsigned __int128;
constexpr wide MAXWIDTH = static_cast<wide>(1) << 64;

struct width {
    wide lo;
    wide hi;
};

wide clamp(wide v) { return v > MAXWIDTH ? MAXWIDTH : v; }

// ——— Parser state (_parser.State) ———

struct parse_state {
    int flags = 0;
    std::vector<std::pair<u32, std::size_t>> groupdict;
    std::vector<std::optional<width>> groupwidths{std::nullopt};
    std::optional<std::size_t> lookbehindgroups;
    std::vector<std::pair<std::uint64_t, std::size_t>> grouprefpos;
    std::vector<std::uint32_t> close_rank{0};
    std::uint32_t closes = 0;

    std::size_t groups() const { return groupwidths.size(); }

    std::optional<std::size_t> find_group(const u32& name) const {
        for (const auto& [n, gid] : groupdict) {
            if (n == name) return gid;
        }
        return std::nullopt;
    }

    bool checkgroup(std::size_t gid) const {
        return gid < groups() && groupwidths[gid].has_value();
    }
};

width getwidth(const seq& p, const parse_state& state);

width getwidth(const seq& p, const parse_state& state) {
    wide lo = 0, hi = 0;
    for (const node& n : p) {
        switch (n.o) {
        case op::branch: {
            wide i = MAXWIDTH, j = 0;
            for (const seq& alt : n.alts) {
                const width w = getwidth(alt, state);
                i = std::min(i, w.lo);
                j = std::max(j, w.hi);
            }
            lo = clamp(lo + i);
            hi = clamp(hi + j);
            break;
        }
        case op::atomic:
        case op::subpattern: {
            const width w = getwidth(n.body, state);
            lo = clamp(lo + w.lo);
            hi = clamp(hi + w.hi);
            break;
        }
        case op::repeat: {
            const width w = getwidth(n.body, state);
            lo = clamp(lo + w.lo * n.min);
            if (n.max == MAXREPEAT && w.hi) {
                hi = MAXWIDTH;
            } else {
                hi = clamp(hi + w.hi * n.max);
            }
            break;
        }
        case op::any:
        case op::in:
        case op::literal:
        case op::not_literal:
            lo = clamp(lo + 1);
            hi = clamp(hi + 1);
            break;
        case op::groupref: {
            const width w = *state.groupwidths[static_cast<std::size_t>(n.group)];
            lo = clamp(lo + w.lo);
            hi = clamp(hi + w.hi);
            break;
        }
        case op::groupref_exists: {
            width w = getwidth(n.body, state);
            if (n.has_other) {
                const width o = getwidth(n.other, state);
                w.lo = std::min(w.lo, o.lo);
                w.hi = std::max(w.hi, o.hi);
            } else {
                w.lo = 0;
            }
            lo = clamp(lo + w.lo);
            hi = clamp(hi + w.hi);
            break;
        }
        default:
            break;
        }
    }
    return {std::min(lo, MAXWIDTH), std::min(hi, MAXWIDTH)};
}

// ——— Tokenizer ———

class tokenizer {
public:
    tokenizer(const std::vector<cp>& pattern, bool istext, const AnyObject& original)
        : s_(pattern), istext_(istext), original_(original) {
        advance_();
    }

    const u32& next() const { return next_; }
    bool istext() const { return istext_; }

    bool match(char32_t c) {
        if (next_.size() == 1 && next_[0] == c) {
            advance_();
            return true;
        }
        return false;
    }
    u32 get() {
        u32 t = next_;
        advance_();
        return t;
    }
    u32 getwhile(int n, bool (*accept)(char32_t)) {
        u32 result;
        for (int i = 0; i < n; ++i) {
            if (next_.size() != 1 || !accept(next_[0])) break;
            result += next_;
            advance_();
        }
        return result;
    }
    u32 getuntil(char32_t terminator, const std::string& name) {
        u32 result;
        while (true) {
            u32 c = next_;
            advance_();
            if (c.empty()) {
                if (result.empty()) error("missing " + name);
                error("missing " + to_utf8(u32(1, terminator)) + ", unterminated name", result.size());
            }
            if (c.size() == 1 && c[0] == terminator) {
                if (result.empty()) error("missing " + name, 1);
                break;
            }
            result += c;
        }
        return result;
    }
    std::size_t tell() const { return index_ - next_.size(); }
    void seek(std::size_t index) {
        index_ = index;
        advance_();
    }

    [[noreturn]] void error(std::string msg, std::size_t offset = 0) const {
        if (!istext_) msg = backslashreplace(msg);
        throw PatternError(msg, original_, static_cast<std::ptrdiff_t>(tell() - offset));
    }

    void checkgroupname(const u32& name, std::size_t offset) const {
        if (!istext_) {
            bool ascii = true;
            for (char32_t c : name) ascii &= c < 0x80;
            if (!ascii) error("bad character in group name " + ascii_repr(name), name.size() + offset);
        }
        if (!str(to_utf8(name)).isidentifier()) {
            error("bad character in group name " + repr(name), name.size() + offset);
        }
    }

    static std::string backslashreplace(const std::string& msg) {
        std::string out;
        char buf[16];
        pyish::detail::decode_utf8(msg, [&](std::uint32_t c) {
            if (c < 0x80) {
                out += static_cast<char>(c);
            } else {
                if (c <= 0xFF) {
                    std::snprintf(buf, sizeof buf, "\\x%02x", c);
                } else if (c <= 0xFFFF) {
                    std::snprintf(buf, sizeof buf, "\\u%04x", c);
                } else {
                    std::snprintf(buf, sizeof buf, "\\U%08x", c);
                }
                out += buf;
            }
        });
        return out;
    }

private:
    void advance_() {
        std::size_t index = index_;
        if (index >= s_.size()) {
            next_.clear();
            return;
        }
        u32 c(1, static_cast<char32_t>(s_[index]));
        if (c[0] == '\\') {
            ++index;
            if (index >= s_.size()) {
                std::string msg = "bad escape (end of pattern)";
                throw PatternError(msg, original_, static_cast<std::ptrdiff_t>(s_.size()) - 1);
            }
            c += static_cast<char32_t>(s_[index]);
        }
        index_ = index + 1;
        next_ = std::move(c);
    }

    const std::vector<cp>& s_;
    bool istext_;
    const AnyObject& original_;
    std::size_t index_ = 0;
    u32 next_;
};

// ——— Escapes ———

// ESCAPES: \a \b \f \n \r \t \v \\ ; returns true and sets c for one of them.
bool simple_escape(const u32& escape, cp& c) {
    if (escape.size() != 2) return false;
    switch (escape[1]) {
    case 'a': c = 7; return true;
    case 'b': c = 8; return true;
    case 'f': c = 12; return true;
    case 'n': c = 10; return true;
    case 'r': c = 13; return true;
    case 't': c = 9; return true;
    case 'v': c = 11; return true;
    case '\\': c = '\\'; return true;
    default: return false;
    }
}

// The IN categories of CATEGORIES.
bool category_escape(const u32& escape, category& c) {
    if (escape.size() != 2) return false;
    switch (escape[1]) {
    case 'd': c = category::digit; return true;
    case 'D': c = category::not_digit; return true;
    case 's': c = category::space; return true;
    case 'S': c = category::not_space; return true;
    case 'w': c = category::word; return true;
    case 'W': c = category::not_word; return true;
    default: return false;
    }
}

bool at_escape(const u32& escape, at_kind& a) {
    if (escape.size() != 2) return false;
    switch (escape[1]) {
    case 'A': a = at_kind::beginning_string; return true;
    case 'b': a = at_kind::boundary; return true;
    case 'B': a = at_kind::non_boundary; return true;
    case 'z':
    case 'Z': a = at_kind::end_string; return true;
    default: return false;
    }
}

[[noreturn]] void named_escape_unsupported(tokenizer& source) {
    (void)source;
    throw NotImplementedError("re: \\N{...} escapes need Unicode character names, which pyish does not have yet");
}

// The \x, \u, \U, \N escapes shared by _class_escape and _escape. Returns false if escape is
// not one of them.
bool code_escape(tokenizer& source, u32& escape, cp& value) {
    const char32_t c = escape[1];
    if (c == 'x') {
        escape += source.getwhile(2, is_hexdigit);
        if (escape.size() != 4) source.error("incomplete escape " + to_utf8(escape), escape.size());
        value = static_cast<cp>(to_int(escape.substr(2), 16));
        return true;
    }
    if (c == 'u' && source.istext()) {
        escape += source.getwhile(4, is_hexdigit);
        if (escape.size() != 6) source.error("incomplete escape " + to_utf8(escape), escape.size());
        value = static_cast<cp>(to_int(escape.substr(2), 16));
        return true;
    }
    if (c == 'U' && source.istext()) {
        escape += source.getwhile(8, is_hexdigit);
        if (escape.size() != 10) source.error("incomplete escape " + to_utf8(escape), escape.size());
        const std::uint64_t v = to_int(escape.substr(2), 16);
        if (v > MAX_UNICODE) source.error("bad escape " + to_utf8(escape), escape.size());
        value = static_cast<cp>(v);
        return true;
    }
    if (c == 'N' && source.istext()) {
        if (!source.match('{')) source.error("missing {");
        (void)source.getuntil('}', "character name");
        named_escape_unsupported(source);
    }
    return false;
}

// _class_escape: a literal or a category.
set_item class_escape(tokenizer& source, u32 escape) {
    cp value;
    if (simple_escape(escape, value)) return {set_item::literal, value, value};
    category cat;
    if (category_escape(escape, cat)) {
        set_item item{set_item::cat};
        item.c = cat;
        return item;
    }
    if (escape.size() >= 2) {
        if (code_escape(source, escape, value)) return {set_item::literal, value, value};
        const char32_t c = escape[1];
        if (is_octdigit(c)) {
            escape += source.getwhile(2, is_octdigit);
            const std::uint64_t v = to_int(escape.substr(1), 8);
            if (v > 0377) {
                source.error("octal escape value " + to_utf8(escape) + " outside of range 0-0o377", escape.size());
            }
            return {set_item::literal, static_cast<cp>(v), static_cast<cp>(v)};
        }
        if (!is_digit(c) && escape.size() == 2) {
            if (is_ascii_letter(c)) source.error("bad escape " + to_utf8(escape), escape.size());
            return {set_item::literal, static_cast<cp>(c), static_cast<cp>(c)};
        }
    }
    source.error("bad escape " + to_utf8(escape), escape.size());
}

void checklookbehindgroup(const parse_state& state, std::size_t gid, tokenizer& source) {
    if (state.lookbehindgroups) {
        if (!state.checkgroup(gid)) source.error("cannot refer to an open group");
        if (gid >= *state.lookbehindgroups) {
            source.error("cannot refer to group defined in the same lookbehind subpattern");
        }
    }
}

// _escape: a node.
node escape_node(tokenizer& source, u32 escape, parse_state& state) {
    at_kind at;
    if (at_escape(escape, at)) {
        node n = make(op::at);
        n.at = at;
        return n;
    }
    category cat;
    if (category_escape(escape, cat)) {
        node n = make(op::in);
        set_item item{set_item::cat};
        item.c = cat;
        n.items.push_back(item);
        return n;
    }
    cp value;
    if (simple_escape(escape, value)) {
        node n = make(op::literal);
        n.c = value;
        return n;
    }
    if (escape.size() >= 2) {
        if (code_escape(source, escape, value)) {
            node n = make(op::literal);
            n.c = value;
            return n;
        }
        const char32_t c = escape[1];
        if (c == '0') {
            escape += source.getwhile(2, is_octdigit);
            node n = make(op::literal);
            n.c = static_cast<cp>(to_int(escape.substr(1), 8));
            return n;
        }
        if (is_digit(c)) {
            if (source.next().size() == 1 && is_digit(source.next()[0])) {
                escape += source.get();
                if (is_octdigit(escape[1]) && is_octdigit(escape[2]) && source.next().size() == 1 &&
                    is_octdigit(source.next()[0])) {
                    escape += source.get();
                    const std::uint64_t v = to_int(escape.substr(1), 8);
                    if (v > 0377) {
                        source.error("octal escape value " + to_utf8(escape) + " outside of range 0-0o377",
                                     escape.size());
                    }
                    node n = make(op::literal);
                    n.c = static_cast<cp>(v);
                    return n;
                }
            }
            const std::uint64_t group = to_int(escape.substr(1), 10);
            if (group < state.groups()) {
                if (!state.checkgroup(group)) source.error("cannot refer to an open group", escape.size());
                checklookbehindgroup(state, group, source);
                node n = make(op::groupref);
                n.group = static_cast<std::ptrdiff_t>(group);
                return n;
            }
            source.error("invalid group reference " + std::to_string(group), escape.size() - 1);
        }
        if (escape.size() == 2) {
            if (is_ascii_letter(c)) source.error("bad escape " + to_utf8(escape), escape.size());
            node n = make(op::literal);
            n.c = static_cast<cp>(c);
            return n;
        }
    }
    source.error("bad escape " + to_utf8(escape), escape.size());
}

// ——— Flags ———

constexpr int TYPE_FLAGS = FLAG_ASCII | FLAG_LOCALE | FLAG_UNICODE;
constexpr int GLOBAL_FLAGS = FLAG_DEBUG;

int flag_of(char32_t c) {
    switch (c) {
    case 'i': return FLAG_IGNORECASE;
    case 'L': return FLAG_LOCALE;
    case 'm': return FLAG_MULTILINE;
    case 's': return FLAG_DOTALL;
    case 'x': return FLAG_VERBOSE;
    case 'a': return FLAG_ASCII;
    case 'u': return FLAG_UNICODE;
    default: return 0;
    }
}

bool is_flag(const u32& t) { return t.size() == 1 && flag_of(t[0]) != 0; }

bool is_alpha_token(const u32& t) {
    return !t.empty() && str(to_utf8(t)).isalpha();
}

// _parse_flags: nullopt for global flags (already added to state.flags).
std::optional<std::pair<int, int>> parse_flags(tokenizer& source, parse_state& state, u32 ch) {
    int add_flags = 0, del_flags = 0;
    if (!(ch.size() == 1 && ch[0] == '-')) {
        while (true) {
            const int flag = flag_of(ch[0]);
            if (source.istext()) {
                if (ch[0] == 'L') source.error("bad inline flags: cannot use 'L' flag with a str pattern");
            } else {
                if (ch[0] == 'u') source.error("bad inline flags: cannot use 'u' flag with a bytes pattern");
            }
            add_flags |= flag;
            if ((flag & TYPE_FLAGS) && (add_flags & TYPE_FLAGS) != flag) {
                source.error("bad inline flags: flags 'a', 'u' and 'L' are incompatible");
            }
            ch = source.get();
            if (ch.empty()) source.error("missing -, : or )");
            if (in(")-:", ch)) break;
            if (!is_flag(ch)) {
                source.error(is_alpha_token(ch) ? "unknown flag" : "missing -, : or )", ch.size());
            }
        }
    }
    if (ch.size() == 1 && ch[0] == ')') {
        state.flags |= add_flags;
        return std::nullopt;
    }
    if (add_flags & GLOBAL_FLAGS) source.error("bad inline flags: cannot turn on global flag", 1);
    if (ch.size() == 1 && ch[0] == '-') {
        ch = source.get();
        if (ch.empty()) source.error("missing flag");
        if (!is_flag(ch)) source.error(is_alpha_token(ch) ? "unknown flag" : "missing flag", ch.size());
        while (true) {
            const int flag = flag_of(ch[0]);
            if (flag & TYPE_FLAGS) source.error("bad inline flags: cannot turn off flags 'a', 'u' and 'L'");
            del_flags |= flag;
            ch = source.get();
            if (ch.empty()) source.error("missing :");
            if (ch.size() == 1 && ch[0] == ':') break;
            if (!is_flag(ch)) source.error(is_alpha_token(ch) ? "unknown flag" : "missing :", ch.size());
        }
    }
    if (del_flags & GLOBAL_FLAGS) source.error("bad inline flags: cannot turn off global flag", 1);
    if (add_flags & del_flags) source.error("bad inline flags: flag turned on and off", 1);
    return std::make_pair(add_flags, del_flags);
}

// ——— _parse_sub and _parse ———

seq parse(tokenizer& source, parse_state& state, bool verbose, int nested, bool first = false);

seq parse_sub(tokenizer& source, parse_state& state, bool verbose, int nested) {
    std::vector<seq> items;
    while (true) {
        items.push_back(parse(source, state, verbose, nested + 1, !nested && items.empty()));
        if (!source.match('|')) break;
        if (!nested) verbose = state.flags & FLAG_VERBOSE;
    }
    if (items.size() == 1) return std::move(items[0]);
    seq subpattern;
    node branch = make(op::branch);
    branch.alts = std::move(items);
    subpattern.push_back(std::move(branch));
    return subpattern;
}

bool is_repeat_token(const u32& t) { return in("*+?{", t); }

seq parse(tokenizer& source, parse_state& state, bool verbose, int nested, bool first) {
    seq subpattern;

    while (true) {
        const u32 peek = source.next();
        if (peek.empty()) break;
        if (in("|)", peek)) break;
        u32 thisv = source.get();

        if (verbose) {
            if (in(" \t\n\r\v\f", thisv)) continue;
            if (thisv.size() == 1 && thisv[0] == '#') {
                while (true) {
                    thisv = source.get();
                    if (thisv.empty() || (thisv.size() == 1 && thisv[0] == '\n')) break;
                }
                continue;
            }
        }

        if (thisv[0] == '\\') {
            subpattern.push_back(escape_node(source, thisv, state));

        } else if (!in(".\\[{()*+?^$|", thisv)) {
            node n = make(op::literal);
            n.c = static_cast<cp>(thisv[0]);
            subpattern.push_back(std::move(n));

        } else if (thisv[0] == '[') {
            const std::size_t here = source.tell() - 1;
            std::vector<set_item> set;
            const bool negate = source.match('^');
            while (true) {
                thisv = source.get();
                if (thisv.empty()) source.error("unterminated character set", source.tell() - here);
                set_item code1;
                if (thisv.size() == 1 && thisv[0] == ']' && !set.empty()) {
                    break;
                } else if (thisv[0] == '\\') {
                    code1 = class_escape(source, thisv);
                } else {
                    code1 = {set_item::literal, static_cast<cp>(thisv[0]), static_cast<cp>(thisv[0])};
                }
                if (source.match('-')) {
                    u32 that = source.get();
                    if (that.empty()) source.error("unterminated character set", source.tell() - here);
                    if (that.size() == 1 && that[0] == ']') {
                        set.push_back(code1);
                        set.push_back({set_item::literal, '-', '-'});
                        break;
                    }
                    set_item code2;
                    if (that[0] == '\\') {
                        code2 = class_escape(source, that);
                    } else {
                        code2 = {set_item::literal, static_cast<cp>(that[0]), static_cast<cp>(that[0])};
                    }
                    if (code1.kind != set_item::literal || code2.kind != set_item::literal) {
                        source.error("bad character range " + to_utf8(thisv) + "-" + to_utf8(that),
                                     thisv.size() + 1 + that.size());
                    }
                    if (code2.lo < code1.lo) {
                        source.error("bad character range " + to_utf8(thisv) + "-" + to_utf8(that),
                                     thisv.size() + 1 + that.size());
                    }
                    set.push_back({set_item::range, code1.lo, code2.lo});
                } else {
                    set.push_back(code1);
                }
            }
            // _uniq
            std::vector<set_item> uniq;
            for (const set_item& item : set) {
                if (std::find(uniq.begin(), uniq.end(), item) == uniq.end()) uniq.push_back(item);
            }
            if (uniq.size() == 1 && uniq[0].kind == set_item::literal) {
                node n = make(negate ? op::not_literal : op::literal);
                n.c = uniq[0].lo;
                subpattern.push_back(std::move(n));
            } else {
                node n = make(op::in);
                n.items = std::move(uniq);
                n.negate = negate;
                subpattern.push_back(std::move(n));
            }

        } else if (is_repeat_token(thisv)) {
            const std::size_t here = source.tell();
            std::uint64_t min = 0, max = MAXREPEAT;
            const char32_t ch = thisv[0];
            if (ch == '?') {
                min = 0;
                max = 1;
            } else if (ch == '*') {
                min = 0;
                max = MAXREPEAT;
            } else if (ch == '+') {
                min = 1;
                max = MAXREPEAT;
            } else {  // '{'
                if (source.next().size() == 1 && source.next()[0] == '}') {
                    node n = make(op::literal);
                    n.c = '{';
                    subpattern.push_back(std::move(n));
                    continue;
                }
                u32 lo, hi;
                while (source.next().size() == 1 && is_digit(source.next()[0])) lo += source.get();
                if (source.match(',')) {
                    while (source.next().size() == 1 && is_digit(source.next()[0])) hi += source.get();
                } else {
                    hi = lo;
                }
                if (!source.match('}')) {
                    node n = make(op::literal);
                    n.c = '{';
                    subpattern.push_back(std::move(n));
                    source.seek(here);
                    continue;
                }
                if (!lo.empty()) {
                    min = to_int(lo, 10);
                    if (min >= MAXREPEAT) throw OverflowError("the repetition number is too large");
                }
                if (!hi.empty()) {
                    max = to_int(hi, 10);
                    if (max >= MAXREPEAT) throw OverflowError("the repetition number is too large");
                    if (max < min) source.error("min repeat greater than max repeat", source.tell() - here);
                }
            }
            if (subpattern.empty() || subpattern.back().o == op::at) {
                source.error("nothing to repeat", source.tell() - here + thisv.size());
            }
            if (subpattern.back().o == op::repeat) {
                source.error("multiple repeat", source.tell() - here + thisv.size());
            }
            seq item;
            node& last = subpattern.back();
            if (last.o == op::subpattern && last.group < 0 && !last.add_flags && !last.del_flags) {
                item = std::move(last.body);
            } else {
                item.push_back(std::move(last));
            }
            node rep = make(op::repeat);
            rep.min = min;
            rep.max = max;
            if (source.match('?')) {
                rep.kind = repeat_kind::lazy;
            } else if (source.match('+')) {
                rep.kind = repeat_kind::possessive;
            }
            rep.body = std::move(item);
            subpattern.back() = std::move(rep);

        } else if (thisv[0] == '.') {
            subpattern.push_back(make(op::any));

        } else if (thisv[0] == '(') {
            const std::size_t start = source.tell() - 1;
            bool capture = true;
            bool atomic = false;
            std::optional<u32> name;
            int add_flags = 0, del_flags = 0;
            if (source.match('?')) {
                u32 ch = source.get();
                if (ch.empty()) source.error("unexpected end of pattern");
                if (ch.size() == 1 && ch[0] == 'P') {
                    if (source.match('<')) {
                        name = source.getuntil('>', "group name");
                        source.checkgroupname(*name, 1);
                    } else if (source.match('=')) {
                        const u32 refname = source.getuntil(')', "group name");
                        source.checkgroupname(refname, 1);
                        const auto gid = state.find_group(refname);
                        if (!gid) source.error("unknown group name " + repr(refname), refname.size() + 1);
                        if (!state.checkgroup(*gid)) source.error("cannot refer to an open group", refname.size() + 1);
                        checklookbehindgroup(state, *gid, source);
                        node n = make(op::groupref);
                        n.group = static_cast<std::ptrdiff_t>(*gid);
                        subpattern.push_back(std::move(n));
                        continue;
                    } else {
                        ch = source.get();
                        if (ch.empty()) source.error("unexpected end of pattern");
                        source.error("unknown extension ?P" + to_utf8(ch), ch.size() + 2);
                    }
                } else if (ch.size() == 1 && ch[0] == ':') {
                    capture = false;
                } else if (ch.size() == 1 && ch[0] == '#') {
                    while (true) {
                        if (source.next().empty()) {
                            source.error("missing ), unterminated comment", source.tell() - start);
                        }
                        const u32 t = source.get();
                        if (t.size() == 1 && t[0] == ')') break;
                    }
                    continue;
                } else if (in("=!<", ch)) {
                    int dir = 1;
                    std::optional<std::size_t> lookbehindgroups;
                    if (ch[0] == '<') {
                        ch = source.get();
                        if (ch.empty()) source.error("unexpected end of pattern");
                        if (!in("=!", ch)) source.error("unknown extension ?<" + to_utf8(ch), ch.size() + 2);
                        dir = -1;
                        lookbehindgroups = state.lookbehindgroups;
                        if (!lookbehindgroups) state.lookbehindgroups = state.groups();
                    }
                    seq p = parse_sub(source, state, verbose, nested + 1);
                    if (dir < 0 && !lookbehindgroups) state.lookbehindgroups.reset();
                    if (!source.match(')')) {
                        source.error("missing ), unterminated subpattern", source.tell() - start);
                    }
                    if (ch[0] == '=') {
                        node n = make(op::assert_);
                        n.dir = dir;
                        n.body = std::move(p);
                        subpattern.push_back(std::move(n));
                    } else if (!p.empty()) {
                        node n = make(op::assert_not);
                        n.dir = dir;
                        n.body = std::move(p);
                        subpattern.push_back(std::move(n));
                    } else {
                        subpattern.push_back(make(op::failure));
                    }
                    continue;
                } else if (ch.size() == 1 && ch[0] == '(') {
                    const u32 condname = source.getuntil(')', "group name");
                    std::size_t condgroup;
                    bool decimal = !condname.empty();
                    for (char32_t c : condname) decimal &= is_digit(c);
                    if (!decimal) {
                        source.checkgroupname(condname, 1);
                        const auto gid = state.find_group(condname);
                        if (!gid) source.error("unknown group name " + repr(condname), condname.size() + 1);
                        condgroup = *gid;
                    } else {
                        const std::uint64_t g = to_int(condname, 10);
                        if (!g) source.error("bad group number", condname.size() + 1);
                        if (g >= MAXGROUPS) {
                            source.error("invalid group reference " + std::to_string(g), condname.size() + 1);
                        }
                        condgroup = static_cast<std::size_t>(g);
                        bool seen = false;
                        for (const auto& [gref, pos] : state.grouprefpos) seen |= gref == g;
                        if (!seen) state.grouprefpos.emplace_back(g, source.tell() - condname.size() - 1);
                    }
                    checklookbehindgroup(state, condgroup, source);
                    seq item_yes = parse(source, state, verbose, nested + 1);
                    seq item_no;
                    bool has_no = false;
                    if (source.match('|')) {
                        item_no = parse(source, state, verbose, nested + 1);
                        has_no = true;
                        if (source.next().size() == 1 && source.next()[0] == '|') {
                            source.error("conditional backref with more than two branches");
                        }
                    }
                    if (!source.match(')')) {
                        source.error("missing ), unterminated subpattern", source.tell() - start);
                    }
                    node n = make(op::groupref_exists);
                    n.group = static_cast<std::ptrdiff_t>(condgroup);
                    n.body = std::move(item_yes);
                    n.other = std::move(item_no);
                    n.has_other = has_no;
                    subpattern.push_back(std::move(n));
                    continue;
                } else if (ch.size() == 1 && ch[0] == '>') {
                    capture = false;
                    atomic = true;
                } else if (is_flag(ch) || (ch.size() == 1 && ch[0] == '-')) {
                    auto flags = parse_flags(source, state, ch);
                    if (!flags) {
                        if (!first || !subpattern.empty()) {
                            source.error("global flags not at the start of the expression", source.tell() - start);
                        }
                        verbose = state.flags & FLAG_VERBOSE;
                        continue;
                    }
                    add_flags = flags->first;
                    del_flags = flags->second;
                    capture = false;
                } else {
                    source.error("unknown extension ?" + to_utf8(ch), ch.size() + 1);
                }
            }

            std::ptrdiff_t group = -1;
            if (capture) {
                const std::size_t gid = state.groups();
                state.groupwidths.push_back(std::nullopt);
                state.close_rank.push_back(0);
                if (state.groups() > MAXGROUPS) source.error("too many groups", name ? name->size() + 1 : 0);
                if (name) {
                    if (const auto ogid = state.find_group(*name)) {
                        source.error("redefinition of group name " + repr(*name) + " as group " +
                                     std::to_string(gid) + "; was group " + std::to_string(*ogid),
                                     name->size() + 1);
                    }
                    state.groupdict.emplace_back(*name, gid);
                }
                group = static_cast<std::ptrdiff_t>(gid);
            }
            const bool sub_verbose = (verbose || (add_flags & FLAG_VERBOSE)) && !(del_flags & FLAG_VERBOSE);
            seq p = parse_sub(source, state, sub_verbose, nested + 1);
            if (!source.match(')')) {
                source.error("missing ), unterminated subpattern", source.tell() - start);
            }
            if (group >= 0) {
                state.groupwidths[static_cast<std::size_t>(group)] = getwidth(p, state);
                state.close_rank[static_cast<std::size_t>(group)] = ++state.closes;
            }
            if (atomic) {
                node n = make(op::atomic);
                n.body = std::move(p);
                subpattern.push_back(std::move(n));
            } else {
                node n = make(op::subpattern);
                n.group = group;
                n.add_flags = add_flags;
                n.del_flags = del_flags;
                n.body = std::move(p);
                subpattern.push_back(std::move(n));
            }

        } else if (thisv[0] == '^') {
            node n = make(op::at);
            n.at = at_kind::beginning;
            subpattern.push_back(std::move(n));

        } else if (thisv[0] == '$') {
            node n = make(op::at);
            n.at = at_kind::end;
            subpattern.push_back(std::move(n));
        }
    }

    // unpack non-capturing groups without flags
    seq out;
    out.reserve(subpattern.size());
    for (node& n : subpattern) {
        if (n.o == op::subpattern && n.group < 0 && !n.add_flags && !n.del_flags) {
            for (node& inner : n.body) out.push_back(std::move(inner));
        } else {
            out.push_back(std::move(n));
        }
    }
    return out;
}

int fix_flags(bool istext, int flags) {
    if (istext) {
        if (flags & FLAG_LOCALE) throw ValueError("cannot use LOCALE flag with a str pattern");
        if (!(flags & FLAG_ASCII)) {
            flags |= FLAG_UNICODE;
        } else if (flags & FLAG_UNICODE) {
            throw ValueError("ASCII and UNICODE flags are incompatible");
        }
    } else {
        if (flags & FLAG_UNICODE) throw ValueError("cannot use UNICODE flag with a bytes pattern");
        if ((flags & FLAG_LOCALE) && (flags & FLAG_ASCII)) {
            throw ValueError("ASCII and LOCALE flags are incompatible");
        }
    }
    return flags;
}

int combine_flags(int flags, int add_flags, int del_flags) {
    if (add_flags & TYPE_FLAGS) flags &= ~TYPE_FLAGS;
    return (flags | add_flags) & ~del_flags;
}

// ——— Python's case rules (sre with IGNORECASE) ———

const cpset& static_set(int which) {
    static const cpset sets[2] = {
        [] { cpset s; s.add_table(space_ranges, space_ranges_count); return s.normalize(); }(),
        [] { cpset s; s.add_table(cased_ranges, cased_ranges_count); return s.normalize(); }(),
    };
    return sets[which];
}

const cpset& unicode_space() { return static_set(0); }
const cpset& unicode_cased() { return static_set(1); }

// lower_pairs sorted by their lowercase, to find every character that lowercases to one.
const std::vector<code_pair>& by_lowercase() {
    static const std::vector<code_pair> pairs = [] {
        std::vector<code_pair> v(lower_pairs, lower_pairs + lower_pairs_count);
        std::sort(v.begin(), v.end(), [](const code_pair& a, const code_pair& b) {
            return a.to != b.to ? a.to < b.to : a.from < b.from;
        });
        return v;
    }();
    return pairs;
}

struct case_rules {
    bool unicode;

    static const code_pair* find(const code_pair* table, std::size_t count, cp c) {
        const code_pair* it = std::lower_bound(table, table + count, c,
                                               [](const code_pair& p, cp v) { return p.from < v; });
        return it != table + count && it->from == c ? it : nullptr;
    }

    cp lower(cp c) const {
        if (!unicode) return c >= 'A' && c <= 'Z' ? c + 32 : c;
        const code_pair* p = find(lower_pairs, lower_pairs_count, c);
        return p ? p->to : c;
    }

    bool iscased(cp c) const {
        if (!unicode) return is_ascii_letter(static_cast<char32_t>(c));
        return unicode_cased().contains(c);
    }

    bool any_cased(cp lo, cp hi) const {
        if (!unicode) return !(hi < 'A' || lo > 'z' || (lo > 'Z' && hi < 'a'));
        cpset r;
        r.add(lo, hi);
        return !intersect(r, unicode_cased()).empty();
    }

    template<typename Fn>
    void each_fix(cp c, Fn&& fn) const {
        if (!unicode) return;
        const code_pair* end = case_fixes + case_fixes_count;
        const code_pair* it = std::lower_bound(case_fixes, end, c,
                                               [](const code_pair& p, cp v) { return p.from < v; });
        for (; it != end && it->from == c; ++it) fn(it->to);
    }

    // (x, lower(x)) for each x in [lo, hi] whose lowercase differs.
    template<typename Fn>
    void each_lowered_in(cp lo, cp hi, Fn&& fn) const {
        if (!unicode) {
            for (cp c = std::max<cp>(lo, 'A'); c <= std::min<cp>(hi, 'Z'); ++c) fn(c, c + 32);
            return;
        }
        const code_pair* end = lower_pairs + lower_pairs_count;
        const code_pair* it = std::lower_bound(lower_pairs, end, lo,
                                               [](const code_pair& p, cp v) { return p.from < v; });
        for (; it != end && it->from <= hi; ++it) fn(it->from, it->to);
    }

    // (x, lower(x)) for each x != lower(x) whose lowercase is in [lo, hi].
    template<typename Fn>
    void each_lowering_to(cp lo, cp hi, Fn&& fn) const {
        if (!unicode) {
            for (cp c = std::max<cp>(lo, 'a'); c <= std::min<cp>(hi, 'z'); ++c) fn(c - 32, c);
            return;
        }
        const auto& v = by_lowercase();
        auto it = std::lower_bound(v.begin(), v.end(), lo, [](const code_pair& p, cp x) { return p.to < x; });
        for (; it != v.end() && it->to <= hi; ++it) fn(it->from, it->to);
    }

    // {x : lower(x) in a}, a normalized.
    cpset preimage(const cpset& a) const {
        cpset adds, removes;
        for (const code_range& r : a.r) {
            each_lowered_in(r.lo, r.hi, [&](cp x, cp lx) {
                if (!a.contains(lx)) removes.add(x);
            });
            each_lowering_to(r.lo, r.hi, [&](cp x, cp) {
                if (!a.contains(x)) adds.add(x);
            });
        }
        cpset out = a;
        if (!adds.empty()) {
            out.add(adds);
            out.normalize();
        }
        if (!removes.empty()) {
            removes.normalize();
            out = intersect(out, removes.complement(MAX_UNICODE));
        }
        return out;
    }

    // The characters a cased literal c matches: {x : lower(x) in {lower(c)} + fixes}.
    cpset literal_set(cp c) const {
        cpset keys;
        const cp lo = lower(c);
        keys.add(lo);
        each_fix(lo, [&](cp k) { keys.add(k); });
        cpset out;
        for (const code_range& k : keys.r) {
            if (lower(k.lo) == k.lo) out.add(k.lo);
            each_lowering_to(k.lo, k.lo, [&](cp x, cp) { out.add(x); });
        }
        return out.normalize();
    }
};

// ——— Emitting PCRE2 ———

// A character class: explicit characters, Python's Unicode \w and \d (written as PCRE2
// properties: Python's \w is exactly \p{L}, \p{N} and '_', its \d exactly \p{Nd}), and
// whether the whole is negated. \s is short enough to stay explicit.
struct class_spec {
    cpset chars;
    bool word = false;
    bool not_word = false;
    bool digit = false;
    bool not_digit = false;
    bool negate = false;
};

constexpr const char* word_props = "\\p{L}\\p{N}_";
constexpr const char* digit_props = "\\p{Nd}";

class emitter {
public:
    emitter(bool is_bytes, const parse_state& state, bool past_end)
        : is_bytes_(is_bytes), past_end_(past_end), state_(state) {}

    std::string run(const seq& p, int flags) {
        emit_seq(p, flags);
        flush();
        return std::move(out_);
    }

    bool extended_class() const { return extended_; }

private:
    cp universe_max() const { return is_bytes_ ? 0xFF : MAX_UNICODE; }

    static bool plain(cp c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }

    static void char_text(cp c, std::string& out) {
        if (plain(c)) {
            out += static_cast<char>(c);
        } else {
            out += "\\x{";
            out += hex(c);
            out += '}';
        }
    }

    static void range_text(const code_range& r, std::string& out) {
        char_text(r.lo, out);
        if (r.hi != r.lo) {
            if (r.hi != r.lo + 1) out += '-';
            char_text(r.hi, out);
        }
    }

    // The characters a str pattern can match (no surrogates in UTF-8), or all bytes.
    cpset universe() const {
        cpset u;
        if (is_bytes_) {
            u.add(0, 0xFF);
        } else {
            u.add(0, 0xD7FF);
            u.add(0xE000, MAX_UNICODE);
        }
        return u;
    }

    // A set of code points as one PCRE2 atom.
    std::string set_text(cpset s) const {
        s.normalize();
        const cpset u = universe();
        s = intersect(s, u);
        std::string out;
        if (s.empty()) {
            out = "[^";
            for (const code_range& r : u.r) range_text(r, out);
            out += ']';
            return out;
        }
        if (s.r.size() == u.r.size() && s.count() == u.count()) return "(?s:.)";
        if (s.r.size() == 1 && s.r[0].lo == s.r[0].hi) {
            char_text(s.r[0].lo, out);
            return out;
        }
        const cpset inverse = intersect(s.complement(universe_max()), u);
        if (inverse.r.size() < s.r.size()) {
            out = "[^";
            for (const code_range& r : inverse.r) range_text(r, out);
        } else {
            out = "[";
            for (const code_range& r : s.r) range_text(r, out);
        }
        out += ']';
        return out;
    }

    bool unicode(int flags) const { return !is_bytes_ && (flags & FLAG_UNICODE); }

    // \d, \s and \w of an ASCII (or bytes) pattern.
    cpset ascii_category(category c) const {
        cpset s;
        if (c == category::digit || c == category::not_digit) {
            s.add('0', '9');
        } else if (c == category::space || c == category::not_space) {
            s.add(9, 13);
            s.add(' ');
        } else {
            s.add('0', '9');
            s.add('A', 'Z');
            s.add('_');
            s.add('a', 'z');
        }
        s.normalize();
        const bool negated = c == category::not_digit || c == category::not_space || c == category::not_word;
        return negated ? s.complement(universe_max()) : s;
    }

    void add_category(class_spec& spec, category c, int flags) const {
        if (!unicode(flags)) {
            spec.chars.add(ascii_category(c));
            return;
        }
        switch (c) {
        case category::word: spec.word = true; break;
        case category::not_word: spec.not_word = true; break;
        case category::digit: spec.digit = true; break;
        case category::not_digit: spec.not_digit = true; break;
        case category::space: spec.chars.add(unicode_space()); break;
        case category::not_space: spec.chars.add(unicode_space().complement(MAX_UNICODE)); break;
        }
    }

    case_rules rules(int flags) const { return {unicode(flags)}; }

    // The characters an IN node matches, as sre decides it (_optimize_charset, then the
    // charset check on the lowercased subject character under IGNORECASE). Lowercasing never
    // moves a character into or out of \d, \s or \w (checked for every code point), so the
    // categories need no case handling.
    class_spec in_spec(const node& n, int flags) const {
        const bool ignore = flags & FLAG_IGNORECASE;
        const case_rules cr = rules(flags);
        class_spec spec;
        spec.negate = n.negate;
        cpset lowered;     // C' without categories
        cpset uni_ranges;  // RANGE_UNI_IGNORE ranges
        bool hascased = false;
        for (const set_item& item : n.items) {
            if (item.kind == set_item::cat) {
                add_category(spec, item.c, flags);
            } else if (!ignore) {
                spec.chars.add(item.lo, item.hi);
            } else if (item.kind == set_item::literal) {
                const cp lo = cr.lower(item.lo);
                lowered.add(lo);
                if (lo <= 0xFFFF) cr.each_fix(lo, [&](cp k) { lowered.add(k); });
                hascased |= cr.iscased(lo);
            } else {
                // BMP part: the lowercase of each member, and the extra pairs.
                const cp bmp_hi = std::min<cp>(item.hi, 0xFFFF);
                if (item.lo <= bmp_hi) {
                    cpset part;
                    part.add(item.lo, bmp_hi);
                    cpset drop, add;
                    cr.each_lowered_in(item.lo, bmp_hi, [&](cp x, cp lx) {
                        drop.add(x);
                        add.add(lx);
                    });
                    if (!drop.empty()) part = intersect(part, drop.normalize().complement(MAX_UNICODE));
                    part.add(add);
                    part.normalize();
                    if (cr.unicode) {
                        cpset fixes;
                        for (std::size_t i = 0; i < case_fixes_count; ++i) {
                            if (part.contains(case_fixes[i].from)) fixes.add(case_fixes[i].to);
                        }
                        part.add(fixes);
                    }
                    lowered.add(part);
                }
                if (item.hi > 0xFFFF) {
                    // sre gives up on the charmap and checks the whole range against the
                    // lowercase (and, for Unicode, the uppercase) of the subject character.
                    lowered.add(item.lo, item.hi);
                    if (cr.unicode) uni_ranges.add(item.lo, item.hi);
                    hascased = true;
                } else if (!hascased) {
                    hascased = cr.any_cased(item.lo, item.hi);
                }
            }
        }
        if (ignore && !hascased) {
            // No cased members: sre checks the character itself.
            for (const set_item& item : n.items) {
                if (item.kind != set_item::cat) spec.chars.add(item.lo, item.hi);
            }
        } else if (ignore) {
            lowered.normalize();
            if (!uni_ranges.empty()) {
                uni_ranges.normalize();
                for (std::size_t i = 0; i < upper_pairs_count; ++i) {
                    if (uni_ranges.contains(upper_pairs[i].to)) lowered.add(upper_pairs[i].from);
                }
                lowered.normalize();
            }
            spec.chars.add(cr.preimage(lowered));
        }
        return spec;
    }

    std::string spec_text(class_spec spec) {
        spec.chars.normalize();
        const bool all = (spec.word && spec.not_word) || (spec.digit && spec.not_digit) ||
                         (spec.word && spec.not_digit);
        if (spec.word) spec.digit = false;        // \d is part of \w
        if (spec.not_digit) spec.not_word = false;  // \W is part of \D
        if (all) return spec.negate ? set_text(cpset()) : "(?s:.)";
        std::string positive;
        if (spec.word) positive += word_props;
        if (spec.digit) positive += digit_props;
        std::vector<const char*> negative;
        if (spec.not_word) negative.push_back(word_props);
        if (spec.not_digit) negative.push_back(digit_props);
        if (positive.empty() && negative.empty()) {
            return set_text(spec.negate ? spec.chars.complement(universe_max()) : spec.chars);
        }
        const cpset chars = intersect(spec.chars, universe());
        std::string out = spec.negate ? "[^" : "[";
        if (negative.size() == 1 && chars.empty() && positive.empty()) {
            out = spec.negate ? "[" : "[^";
            out += negative[0];
            out += ']';
            return out;
        }
        for (const code_range& r : chars.r) range_text(r, out);
        out += positive;
        for (const char* props : negative) {
            extended_ = true;  // a negated class nested in a union: PCRE2_ALT_EXTENDED_CLASS
            out += "[^";
            out += props;
            out += ']';
        }
        out += ']';
        return out;
    }

    void flush() {
        if (!caseless_.empty()) {
            out_ += "(?i:";
            out_ += caseless_;
            out_ += ')';
            caseless_.clear();
        }
    }

    // A literal under IGNORECASE: PCRE2's (?i) where Python's equivalence is the plain
    // ASCII pair PCRE2 also uses, else the explicit set.
    void emit_literal(cp c, int flags) {
        if (!(flags & FLAG_IGNORECASE) || !rules(flags).iscased(c)) {
            flush();
            char_text(c, out_);
            return;
        }
        const cpset s = rules(flags).literal_set(c);
        const cp lo = c | 0x20;
        if (c < 0x80 && is_ascii_letter(static_cast<char32_t>(c)) && lo != 'k' && lo != 's' &&
            s.r.size() == 2 && s.count() == 2 && s.contains(lo) && s.contains(lo - 32)) {
            caseless_ += static_cast<char>(c);
            return;
        }
        flush();
        out_ += set_text(s);
    }

    static std::string word_class() { return std::string("[") + word_props + "]"; }

    void emit_seq(const seq& p, int flags) {
        for (const node& n : p) emit_node(n, flags);
    }

    std::string isolated(const seq& p, int flags) {
        std::string saved = std::move(out_);
        std::string saved_caseless = std::move(caseless_);
        out_.clear();
        caseless_.clear();
        emit_seq(p, flags);
        flush();
        std::string result = std::move(out_);
        out_ = std::move(saved);
        caseless_ = std::move(saved_caseless);
        return result;
    }

    static std::string quantifier(std::uint64_t min, std::uint64_t max) {
        if (min == 0 && max == MAXREPEAT) return "*";
        if (min == 1 && max == MAXREPEAT) return "+";
        if (min == 0 && max == 1) return "?";
        if (max == MAXREPEAT) return "{" + std::to_string(min) + ",}";
        if (min == max) return "{" + std::to_string(min) + "}";
        return "{" + std::to_string(min) + "," + std::to_string(max) + "}";
    }

    // atom{n} for any n: PCRE2 limits a count to 65535, so larger ones nest.
    static std::string exact(const std::string& atom, std::uint64_t n) {
        constexpr std::uint64_t limit = 65535;
        if (n == 0) return "";
        if (n == 1) return atom;
        if (n <= limit) return atom + "{" + std::to_string(n) + "}";
        return exact("(?:" + atom + "{65535})", n / limit) + exact(atom, n % limit);
    }

    // _compiler._simple: one character-wide item (through flag-only groups).
    static bool simple(const seq& p) {
        if (p.size() != 1) return false;
        const node& n = p[0];
        if (n.o == op::subpattern) return n.group < 0 && simple(n.body);
        return n.o == op::any || n.o == op::in || n.o == op::literal || n.o == op::not_literal;
    }

    void emit_repeat(const node& n, int flags) {
        flush();
        if (past_end_ && simple(n.body)) {
            out_ += "(?:(*FAIL))";
            return;
        }
        std::string item = isolated(n.body, flags);
        bool atom = false;
        if (n.body.size() == 1) {
            switch (n.body[0].o) {
            case op::literal:
            case op::not_literal:
            case op::any:
            case op::in:
            case op::subpattern:
            case op::atomic:
            case op::groupref:
            case op::groupref_exists:
                atom = true;
                break;
            default:
                break;
            }
        }
        if (!atom) item = "(?:" + item + ")";
        const char* suffix = n.kind == repeat_kind::lazy ? "?" : n.kind == repeat_kind::possessive ? "+" : "";
        constexpr std::uint64_t limit = 65535;
        if (n.min <= limit && (n.max == MAXREPEAT || n.max <= limit)) {
            out_ += item;
            out_ += quantifier(n.min, n.max);
            out_ += suffix;
            return;
        }
        if (n.max != MAXREPEAT && n.max != n.min) {
            throw PatternError("pyish re: a repeat with a bound over 65535 ({m,n} with n > 65535) is not supported");
        }
        // atom{m,} is atom{m} atom*, and atom{m} nests: the same matches in the same order.
        std::string text = exact(item, n.min);
        if (n.max == MAXREPEAT) {
            text += item + "*" + (n.kind == repeat_kind::lazy ? "?" : "");
        }
        out_ += n.kind == repeat_kind::possessive ? "(?>" + text + ")" : "(?:" + text + ")";
    }

    void emit_node(const node& n, int flags) {
        switch (n.o) {
        case op::literal:
            if (past_end_) {
                flush();
                out_ += "(?:(*FAIL))";
                break;
            }
            emit_literal(n.c, flags);
            break;
        case op::not_literal: {
            flush();
            if (past_end_) {
                out_ += "(?:(*FAIL))";
                break;
            }
            cpset s;
            if ((flags & FLAG_IGNORECASE) && rules(flags).iscased(n.c)) {
                s = rules(flags).literal_set(n.c);
            } else {
                s.add(n.c);
            }
            out_ += set_text(s.complement(universe_max()));
            break;
        }
        case op::any:
            flush();
            out_ += past_end_ ? "(?:(*FAIL))" : (flags & FLAG_DOTALL) ? "(?s:.)" : ".";
            break;
        case op::in:
            flush();
            out_ += past_end_ ? "(?:(*FAIL))" : spec_text(in_spec(n, flags));
            break;
        case op::at:
            flush();
            switch (n.at) {
            case at_kind::beginning:
                out_ += (flags & FLAG_MULTILINE) ? "(?m:^)" : "\\A";
                break;
            case at_kind::beginning_string:
                out_ += "\\A";
                break;
            case at_kind::end:
                // Past the end, sre's multiline $ still tests the character at pos.
                out_ += past_end_ ? ((flags & FLAG_MULTILINE) ? "(?=\\n)" : "(?:(*FAIL))")
                                  : (flags & FLAG_MULTILINE) ? "(?m:$)" : "$";
                break;
            case at_kind::end_string:
                out_ += past_end_ ? "(?:(*FAIL))" : "\\z";
                break;
            case at_kind::boundary:
            case at_kind::non_boundary:
                if (past_end_) {
                    // Past the end sre sees no character after pos: only the one before counts.
                    const std::string w = unicode(flags) ? word_class() : "[0-9A-Z_a-z]";
                    out_ += (n.at == at_kind::boundary ? "(?<=" : "(?<!") + w + ")";
                } else if (unicode(flags)) {
                    const std::string w = word_class();
                    if (n.at == at_kind::boundary) {
                        out_ += "(?:(?<=" + w + ")(?!" + w + ")|(?<!" + w + ")(?=" + w + "))";
                    } else {
                        out_ += "(?:(?<=" + w + ")(?=" + w + ")|(?<!" + w + ")(?!" + w + "))";
                    }
                } else {
                    out_ += n.at == at_kind::boundary ? "\\b" : "\\B";
                }
                break;
            }
            break;
        case op::branch:
            flush();
            out_ += "(?:";
            for (std::size_t i = 0; i < n.alts.size(); ++i) {
                if (i) out_ += '|';
                out_ += isolated(n.alts[i], flags);
            }
            out_ += ')';
            break;
        case op::subpattern:
            flush();
            out_ += n.group >= 0 ? "(" : "(?:";
            out_ += isolated(n.body, combine_flags(flags, n.add_flags, n.del_flags));
            out_ += ')';
            break;
        case op::atomic:
            flush();
            out_ += "(?>" + isolated(n.body, flags) + ")";
            break;
        case op::repeat:
            emit_repeat(n, flags);
            break;
        case op::groupref:
            flush();
            if (past_end_) {
                out_ += "(?:(*FAIL))";
                break;
            }
            out_ += (flags & FLAG_IGNORECASE) ? "(?i:\\g{" + std::to_string(n.group) + "})"
                                               : "\\g{" + std::to_string(n.group) + "}";
            break;
        case op::groupref_exists:
            flush();
            out_ += "(?(" + std::to_string(n.group) + ")" + isolated(n.body, flags);
            if (n.has_other) out_ += "|" + isolated(n.other, flags);
            out_ += ')';
            break;
        case op::assert_:
        case op::assert_not: {
            flush();
            if (n.dir < 0) {
                const width w = getwidth(n.body, state_);
                if (w.lo > static_cast<wide>(0xFFFFFFFFu)) throw PatternError("looks too much behind");
                if (w.lo != w.hi) throw PatternError("look-behind requires fixed-width pattern");
            }
            const bool positive = n.o == op::assert_;
            out_ += n.dir < 0 ? (positive ? "(?<=" : "(?<!") : (positive ? "(?=" : "(?!");
            out_ += isolated(n.body, flags);
            out_ += ')';
            break;
        }
        case op::failure:
            flush();
            out_ += "(?:(*FAIL))";
            break;
        }
    }

    bool is_bytes_;
    bool past_end_;
    bool extended_ = false;
    const parse_state& state_;
    std::string out_;
    std::string caseless_;
};

} // namespace

translation translate(const std::vector<std::uint32_t>& code_points, bool is_bytes, int flags,
                      const AnyObject& pattern, bool past_end) {
    tokenizer source(code_points, !is_bytes, pattern);
    parse_state state;
    state.flags = flags;
    seq p = parse_sub(source, state, flags & FLAG_VERBOSE, 0);
    state.flags = fix_flags(!is_bytes, state.flags);

    if (!source.next().empty()) source.error("unbalanced parenthesis");

    for (const auto& [g, pos] : state.grouprefpos) {
        if (g >= state.groups()) {
            throw PatternError("invalid group reference " + std::to_string(g), pattern,
                               static_cast<std::ptrdiff_t>(pos));
        }
    }

    translation out;
    emitter e(is_bytes, state, past_end);
    out.pcre = e.run(p, state.flags);
    out.extended_class = e.extended_class();
    out.flags = state.flags;
    out.groups = state.groups() - 1;
    out.group_names.resize(state.groups());
    for (const auto& [name, gid] : state.groupdict) {
        str s(to_utf8(name));
        out.group_names[gid] = s;
        out.groupindex.emplace_back(std::move(s), gid);
    }
    out.close_rank = std::move(state.close_rank);
    return out;
}

} // namespace pyish::re::detail
