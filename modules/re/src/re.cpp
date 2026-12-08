// Python's re on PCRE2: compiling and caching, matching, Match, Pattern and the module
// functions. The pattern translation is in translate.cpp.

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

#include <pyish/re.h>

#include "translate.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>

namespace pyish::re {

using detail::FLAG_ASCII;
using detail::FLAG_LOCALE;
using detail::FLAG_UNICODE;

// ——— RegexFlag ———

namespace {

const std::pair<int, const char*> flag_names[] = {
    {2, "re.IGNORECASE"}, {4, "re.LOCALE"}, {8, "re.MULTILINE"}, {16, "re.DOTALL"},
    {32, "re.UNICODE"}, {64, "re.VERBOSE"}, {128, "re.DEBUG"}, {256, "re.ASCII"},
};

std::string flags_text(int value) {
    std::string out;
    for (const auto& [bit, name] : flag_names) {
        if (value & bit) {
            if (!out.empty()) out += '|';
            out += name;
            value &= ~bit;
        }
    }
    if (value) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "0x%x", static_cast<unsigned>(value));
        if (!out.empty()) out += '|';
        out += buf;
    }
    return out;
}

} // namespace

str RegexFlag::__repr__() const {
    if (value_ == 0) return str("re.NOFLAG");
    return str(flags_text(value_));
}

str RegexFlag::__str__() const { return __repr__(); }

// ——— PatternError ———

namespace {

std::string error_text(const std::string& msg, const AnyObject& pattern, std::ptrdiff_t pos,
                       std::ptrdiff_t& lineno, std::ptrdiff_t& colno) {
    if (pos < 0 || pattern.is<NoneType>()) return msg;
    std::string text = msg + " at position " + std::to_string(pos);
    // Lines and columns count code points of a str pattern, bytes of a bytes pattern.
    std::vector<std::uint32_t> units;
    if (pattern.is<str>()) {
        pyish::detail::decode_utf8(pattern.as<str>().utf8_ref(), [&](std::uint32_t c) { units.push_back(c); });
    } else if (pattern.is<Bytes>()) {
        for (std::uint8_t b : pattern.as<Bytes>().data()) units.push_back(b);
    }
    const std::size_t end = std::min<std::size_t>(static_cast<std::size_t>(pos), units.size());
    std::ptrdiff_t newlines = 0;
    std::ptrdiff_t last_newline = -1;
    for (std::size_t i = 0; i < end; ++i) {
        if (units[i] == '\n') {
            ++newlines;
            last_newline = static_cast<std::ptrdiff_t>(i);
        }
    }
    lineno = newlines + 1;
    colno = pos - last_newline;
    if (std::find(units.begin(), units.end(), static_cast<std::uint32_t>('\n')) != units.end()) {
        text += " (line " + std::to_string(lineno) + ", column " + std::to_string(colno) + ")";
    }
    return text;
}

} // namespace

PatternError::PatternError(std::string msg, AnyObject pattern, std::ptrdiff_t pos)
    : Exception([&] {
          std::ptrdiff_t line, column;
          return error_text(msg, pattern, pos, line, column);
      }()),
      msg_(msg), pattern_(std::move(pattern)), pos_(pattern_.is<NoneType>() ? -1 : pos) {
    if (pos_ >= 0) {
        (void)error_text(msg, pattern_, pos_, lineno_, colno_);
    }
}

AnyObject PatternError::pos() const { return pos_ < 0 ? AnyObject(None) : AnyObject(pos_); }
AnyObject PatternError::lineno() const { return lineno_ < 0 ? AnyObject(None) : AnyObject(lineno_); }
AnyObject PatternError::colno() const { return colno_ < 0 ? AnyObject(None) : AnyObject(colno_); }

// ——— Subjects and offsets ———

namespace detail {

namespace {

void describe(subject& s, const str& text) {
    s.data = text.utf8_ref().data();
    s.size = text.utf8_ref().size();
    s.is_bytes = false;
    s.text = &text;
    // Validates once; a str remembers what it learned (and whether it is ASCII).
    s.well_formed = pyish::detail::str_access::is_well_formed(text);
    s.ascii = pyish::detail::str_access::known_ascii(text);
}

void describe(subject& s, const Bytes& b) {
    s.data = reinterpret_cast<const char*>(b.data().data());
    s.size = b.size();
    s.is_bytes = true;
    s.bytes = &b;
}

} // namespace

subject subject::borrow(const str& text) {
    subject s;
    describe(s, text);
    return s;
}

subject subject::borrow(const Bytes& b) {
    subject s;
    describe(s, b);
    return s;
}

subject subject::own(str&& text) {
    auto owned = std::make_shared<const str>(std::move(text));
    subject s;
    describe(s, *owned);
    s.owner = std::move(owned);
    return s;
}

subject subject::own(Bytes&& b) {
    auto owned = std::make_shared<const Bytes>(std::move(b));
    subject s;
    describe(s, *owned);
    s.owner = std::move(owned);
    return s;
}

offsets::offsets(std::size_t count) : size_(count) {
    if (count > inline_size) data_ = new std::ptrdiff_t[count];
}

offsets::offsets(const offsets& other) : size_(other.size_) {
    if (size_ > inline_size) data_ = new std::ptrdiff_t[size_];
    std::memcpy(data_, other.data_, size_ * sizeof(std::ptrdiff_t));
}

offsets::offsets(offsets&& other) noexcept : size_(other.size_) {
    if (other.data_ != other.inline_) {
        data_ = other.data_;
        other.data_ = other.inline_;
    } else {
        std::memcpy(inline_, other.inline_, size_ * sizeof(std::ptrdiff_t));
    }
    other.size_ = 0;
}

offsets& offsets::operator=(const offsets& other) {
    if (this != &other) {
        offsets copy(other);
        *this = std::move(copy);
    }
    return *this;
}

offsets& offsets::operator=(offsets&& other) noexcept {
    if (this != &other) {
        if (data_ != inline_) delete[] data_;
        data_ = inline_;
        size_ = other.size_;
        if (other.data_ != other.inline_) {
            data_ = other.data_;
            other.data_ = other.inline_;
        } else {
            std::memcpy(inline_, other.inline_, size_ * sizeof(std::ptrdiff_t));
        }
        other.size_ = 0;
    }
    return *this;
}

// ——— Compiled patterns ———

namespace {

// A compiled PCRE2 code. It is first used through PCRE2's interpreter; on its second use a
// JIT-compiled copy is made and published (a pattern used once never pays for the JIT, and
// threads already matching with the first code are never disturbed).
struct code_entry {
    pcre2_code* code;
    const bool jit;
    std::atomic<std::uint32_t> uses{0};
    std::atomic<bool> no_jit{false};  // the JIT failed (or is unavailable): stay interpreted
    std::atomic<code_entry*> jitted{nullptr};

    code_entry(pcre2_code* c, bool j) : code(c), jit(j) {}
    ~code_entry() {
        delete jitted.load(std::memory_order_relaxed);
        pcre2_code_free(code);
    }

    const code_entry& runnable() {
        if (jit) return *this;
        if (code_entry* j = jitted.load(std::memory_order_acquire)) return *j;
        if (no_jit.load(std::memory_order_relaxed)) return *this;
        if (uses.fetch_add(1, std::memory_order_relaxed) == 0) return *this;
        pcre2_code* copy = pcre2_code_copy(code);
        if (!copy) return *this;
        if (pcre2_jit_compile(copy, PCRE2_JIT_COMPLETE) != 0) {
            pcre2_code_free(copy);
            no_jit.store(true, std::memory_order_relaxed);
            return *this;
        }
        auto* entry = new code_entry(copy, true);
        code_entry* expected = nullptr;
        if (!jitted.compare_exchange_strong(expected, entry, std::memory_order_acq_rel, std::memory_order_acquire)) {
            delete entry;
            return *expected;
        }
        return *entry;
    }
};

// search, match, fullmatch, and match with pos past endpos (from its own translation).
constexpr int mode_count = 4;
constexpr int past_end_mode = 3;

} // namespace

struct compiled {
    AnyObject pattern;           // the str or Bytes
    std::string pattern_bytes;   // its bytes (UTF-8 for str), for equality and the cache
    bool is_bytes = false;
    int flags = 0;
    std::size_t groups = 0;
    std::vector<std::pair<str, std::size_t>> groupindex;
    std::vector<str> group_names;
    std::vector<std::uint32_t> close_rank;
    std::string pcre;
    bool extended_class = false;
    mutable std::atomic<std::string*> pcre_past_end{nullptr};

    // [ill-formed subject][run_mode, or past_end_mode]: built on first use, published with a compare-and-swap.
    mutable std::atomic<code_entry*> codes[2][mode_count] = {};

    compiled() = default;
    compiled(const compiled&) = delete;
    compiled& operator=(const compiled&) = delete;

    ~compiled() {
        delete pcre_past_end.load(std::memory_order_relaxed);
        for (auto& row : codes) {
            for (auto& slot : row) {
                delete slot.load(std::memory_order_relaxed);
            }
        }
    }

    const std::string& past_end_pattern() const {
        if (std::string* p = pcre_past_end.load(std::memory_order_acquire)) return *p;
        std::vector<std::uint32_t> units;
        if (is_bytes) {
            units.assign(reinterpret_cast<const unsigned char*>(pattern_bytes.data()),
                         reinterpret_cast<const unsigned char*>(pattern_bytes.data()) + pattern_bytes.size());
        } else {
            pyish::detail::decode_utf8(pattern_bytes, [&](std::uint32_t ch) { units.push_back(ch); });
        }
        auto* text = new std::string(translate(units, is_bytes, flags, pattern, true).pcre);
        std::string* expected = nullptr;
        if (!pcre_past_end.compare_exchange_strong(expected, text, std::memory_order_acq_rel,
                                                   std::memory_order_acquire)) {
            delete text;
            return *expected;
        }
        return *text;
    }

    code_entry& code(bool invalid_utf, run_mode mode, bool past_end = false) const {
        const int index = past_end ? past_end_mode : static_cast<int>(mode);
        auto& slot = codes[invalid_utf][index];
        if (code_entry* e = slot.load(std::memory_order_acquire)) return *e;

        std::uint32_t options = PCRE2_ALT_CIRCUMFLEX | PCRE2_NEVER_BACKSLASH_C;
        if (extended_class) options |= PCRE2_ALT_EXTENDED_CLASS;
        if (!is_bytes) options |= PCRE2_UTF | (invalid_utf ? PCRE2_MATCH_INVALID_UTF : 0);
        if (mode == run_mode::match || past_end) options |= PCRE2_ANCHORED;
        if (mode == run_mode::fullmatch) options |= PCRE2_ANCHORED | PCRE2_ENDANCHORED;
        const std::string& source = past_end ? past_end_pattern() : pcre;

        pcre2_compile_context* context = pcre2_compile_context_create(nullptr);
        pcre2_set_newline(context, PCRE2_NEWLINE_LF);
        pcre2_set_max_pattern_compiled_length(context, ~static_cast<PCRE2_SIZE>(0));
        int error = 0;
        PCRE2_SIZE error_offset = 0;
        pcre2_code* code = pcre2_compile(reinterpret_cast<PCRE2_SPTR>(source.data()), source.size(), options,
                                         &error, &error_offset, context);
        pcre2_compile_context_free(context);
        if (!code) {
            PCRE2_UCHAR message[256];
            pcre2_get_error_message(error, message, sizeof message);
            throw PatternError(std::string("PCRE2 cannot compile this pattern: ") +
                               reinterpret_cast<const char*>(message));
        }
        auto* entry = new code_entry(code, false);
        code_entry* expected = nullptr;
        if (!slot.compare_exchange_strong(expected, entry, std::memory_order_acq_rel, std::memory_order_acquire)) {
            delete entry;  // another thread built it first
            return *expected;
        }
        return *entry;
    }
};

namespace {

// Per-thread match data and limits. Python's re has no match limits, so neither do these.
struct match_resources {
    pcre2_match_data* data = nullptr;
    std::uint32_t pairs = 0;
    pcre2_match_context* context = nullptr;
    pcre2_jit_stack* jit_stack = nullptr;

    match_resources() {
        context = pcre2_match_context_create(nullptr);
        pcre2_set_match_limit(context, UINT32_MAX);
        pcre2_set_depth_limit(context, UINT32_MAX);
        pcre2_set_heap_limit(context, UINT32_MAX);
    }
    ~match_resources() {
        if (data) pcre2_match_data_free(data);
        if (jit_stack) pcre2_jit_stack_free(jit_stack);
        pcre2_match_context_free(context);
    }

    pcre2_match_data* data_for(std::size_t groups) {
        const auto needed = static_cast<std::uint32_t>(groups + 1);
        if (needed > pairs) {
            if (data) pcre2_match_data_free(data);
            pairs = std::max<std::uint32_t>(needed, 16);
            data = pcre2_match_data_create(pairs, nullptr);
        }
        return data;
    }

    bool grow_jit_stack() {
        if (jit_stack) return false;
        jit_stack = pcre2_jit_stack_create(256 * 1024, 256 * 1024 * 1024, nullptr);
        if (!jit_stack) return false;
        pcre2_jit_stack_assign(context, nullptr, jit_stack);
        return true;
    }
};

match_resources& resources() {
    thread_local match_resources r;
    return r;
}

[[noreturn]] void raise_match_error(int rc) {
    PCRE2_UCHAR message[256];
    pcre2_get_error_message(rc, message, sizeof message);
    throw RuntimeError(std::string("re: PCRE2 matching failed: ") + reinterpret_cast<const char*>(message));
}

// One PCRE2 match of [start, end) bytes of the subject. Fills out (byte offsets, -1 for groups
// that did not take part) and returns true on a match.
bool run_pcre(const compiled& c, const subject& s, run_mode mode, std::size_t start, std::size_t end,
              bool not_empty_at_start, offsets& out, bool past_end = false) {
    const bool invalid = !s.is_bytes && !s.well_formed;
    const code_entry& entry = c.code(invalid, mode, past_end).runnable();
    match_resources& r = resources();
    pcre2_match_data* md = r.data_for(c.groups);
    std::uint32_t options = not_empty_at_start ? PCRE2_NOTEMPTY_ATSTART : 0;
    if (!s.is_bytes && !invalid) options |= PCRE2_NO_UTF_CHECK;
    const auto* subject_data = reinterpret_cast<PCRE2_SPTR>(s.data ? s.data : "");
    int rc;
    if (entry.jit) {
        rc = pcre2_jit_match(entry.code, subject_data, end, start, options, md, r.context);
        if (rc == PCRE2_ERROR_JIT_STACKLIMIT && r.grow_jit_stack()) {
            rc = pcre2_jit_match(entry.code, subject_data, end, start, options, md, r.context);
        }
        if (rc == PCRE2_ERROR_JIT_STACKLIMIT) {
            rc = pcre2_match(entry.code, subject_data, end, start, options | PCRE2_NO_JIT, md, r.context);
        }
    } else {
        rc = pcre2_match(entry.code, subject_data, end, start, options, md, r.context);
    }
    if (rc == PCRE2_ERROR_NOMATCH) return false;
    if (rc < 0) raise_match_error(rc);
    const PCRE2_SIZE* ov = pcre2_get_ovector_pointer(md);
    const std::size_t n = 2 * (c.groups + 1);
    if (out.size() != n) out = offsets(n);
    std::ptrdiff_t* o = out.data();
    const std::size_t set = static_cast<std::size_t>(rc) * 2;
    for (std::size_t i = 0; i < n; ++i) {
        o[i] = i < set && ov[i] != PCRE2_UNSET ? static_cast<std::ptrdiff_t>(ov[i]) : -1;
    }
    return true;
}

// ——— Code points and bytes ———

std::size_t next_char(const subject& s, std::size_t i) {
    const auto* p = reinterpret_cast<const unsigned char*>(s.data);
    if (p[i] < 0x80) return i + 1;
    std::uint32_t cp;
    bool ok;
    return pyish::detail::decode_utf8_one(p, s.size, i, cp, ok);
}

// Code points in bytes [from, to).
std::ptrdiff_t count_chars(const subject& s, std::ptrdiff_t from, std::ptrdiff_t to) {
    if (s.is_bytes || s.ascii) return to - from;
    if (s.well_formed) {
        const auto* p = reinterpret_cast<const unsigned char*>(s.data);
        std::ptrdiff_t n = 0;
        for (std::ptrdiff_t i = from; i < to; ++i) n += (p[i] & 0xC0) != 0x80;
        return n;
    }
    std::ptrdiff_t n = 0;
    for (std::size_t i = static_cast<std::size_t>(from); i < static_cast<std::size_t>(to); i = next_char(s, i)) ++n;
    return n;
}

struct position {
    std::ptrdiff_t byte;
    std::ptrdiff_t cp;
};

// The byte offset of code point index (clamped to the text, as Python clamps pos and endpos).
position byte_of(const subject& s, std::ptrdiff_t index) {
    const auto size = static_cast<std::ptrdiff_t>(s.size);
    if (index <= 0) return {0, 0};
    if (s.is_bytes || s.ascii) {
        const std::ptrdiff_t b = std::min(index, size);
        return {b, b};
    }
    std::ptrdiff_t cp = 0;
    std::size_t i = 0;
    if (s.well_formed) {
        const auto* p = reinterpret_cast<const unsigned char*>(s.data);
        while (i < s.size) {
            if ((p[i] & 0xC0) != 0x80) {
                if (cp == index) break;
                ++cp;
            }
            ++i;
        }
        return {static_cast<std::ptrdiff_t>(i), cp};
    }
    while (i < s.size && cp < index) {
        i = next_char(s, i);
        ++cp;
    }
    return {static_cast<std::ptrdiff_t>(i), cp};
}

AnyObject slice_of(const subject& s, std::ptrdiff_t start, std::ptrdiff_t end) {
    std::string bytes(s.data + start, static_cast<std::size_t>(end - start));
    if (s.is_bytes) return AnyObject(Bytes(std::move(bytes)));
    if (s.ascii) return AnyObject(pyish::detail::str_access::from_ascii(std::move(bytes)));
    if (s.well_formed) return AnyObject(pyish::detail::str_access::from_well_formed(std::move(bytes)));
    return AnyObject(str(std::move(bytes)));
}

[[noreturn]] void wrong_kind(bool pattern_is_bytes) {
    throw TypeError(pattern_is_bytes ? "cannot use a bytes pattern on a string-like object"
                                     : "cannot use a string pattern on a bytes-like object");
}

void check_kind(const compiled& c, const subject& s) {
    if (c.is_bytes != s.is_bytes) wrong_kind(c.is_bytes);
}

// ——— The cache of compiled patterns (per thread, as large as Python's) ———

struct pattern_cache {
    std::unordered_map<std::string, std::shared_ptr<const compiled>> map;
    std::string key;
};

pattern_cache& cache() {
    thread_local pattern_cache c;
    return c;
}

constexpr std::size_t max_cache = 512;

std::shared_ptr<const compiled> build(const AnyObject& pattern, std::string bytes, bool is_bytes, int flags) {
    std::vector<std::uint32_t> units;
    if (is_bytes) {
        units.assign(reinterpret_cast<const unsigned char*>(bytes.data()),
                     reinterpret_cast<const unsigned char*>(bytes.data()) + bytes.size());
    } else {
        pyish::detail::decode_utf8(bytes, [&](std::uint32_t c) { units.push_back(c); });
    }
    translation t = translate(units, is_bytes, flags, pattern);
    auto c = std::make_shared<compiled>();
    c->pattern = pattern;
    c->pattern_bytes = std::move(bytes);
    c->is_bytes = is_bytes;
    c->flags = t.flags;
    c->groups = t.groups;
    c->groupindex = std::move(t.groupindex);
    c->group_names = std::move(t.group_names);
    c->close_rank = std::move(t.close_rank);
    c->pcre = std::move(t.pcre);
    c->extended_class = t.extended_class;
    (void)c->code(false, run_mode::search);  // PCRE2's own errors surface at compile()
    return c;
}

std::shared_ptr<const compiled> lookup(std::string_view bytes, bool is_bytes, int flags,
                                       const AnyObject* original) {
    pattern_cache& pc = cache();
    std::string& key = pc.key;
    key.clear();
    key += is_bytes ? 'b' : 's';
    key.append(reinterpret_cast<const char*>(&flags), sizeof flags);
    key.append(bytes);
    if (auto it = pc.map.find(key); it != pc.map.end()) return it->second;
    AnyObject pattern = original ? *original
        : is_bytes ? AnyObject(Bytes(std::string(bytes))) : AnyObject(str(std::string(bytes)));
    auto c = build(pattern, std::string(bytes), is_bytes, flags);
    if (pc.map.size() >= max_cache) pc.map.clear();
    pc.map.emplace(key, c);
    return c;
}

} // namespace

} // namespace detail

using detail::compiled;
using detail::run_mode;
using detail::subject;

// ——— Match ———

void Match::require_() const {
    if (!re_) throw AttributeError("'NoneType' object has no attribute 'group'");
}

std::ptrdiff_t Match::index_of_(const str& name) const {
    require_();
    for (const auto& [n, gid] : re_->groupindex) {
        if (n == name) return static_cast<std::ptrdiff_t>(gid);
    }
    throw IndexError("no such group");
}

std::ptrdiff_t Match::index_of_(const AnyObject& key) const {
    require_();
    if (key.is<str>()) return index_of_(key.as<str>());
    if (key.is<Int>()) {
        long long v;
        if (key.as<Int>().fits_int64(reinterpret_cast<std::int64_t&>(v)) && v >= 0 &&
            static_cast<std::size_t>(v) <= re_->groups) {
            return static_cast<std::ptrdiff_t>(v);
        }
        throw IndexError("no such group");
    }
    if (key.is<Bool>()) return key.as<Bool>().__bool__() ? (re_->groups >= 1 ? 1 : throw IndexError("no such group")) : 0;
    throw IndexError("no such group");
}

std::ptrdiff_t Match::code_points_to_(std::ptrdiff_t byte) const {
    if (byte < 0) return -1;
    if (subject_.is_bytes || subject_.ascii) return byte;
    if (byte >= mark_byte_) return mark_cp_ + detail::count_chars(subject_, mark_byte_, byte);
    return detail::count_chars(subject_, 0, byte);
}

AnyObject Match::slice_(std::ptrdiff_t start, std::ptrdiff_t end) const {
    if (start < 0 || end < 0) return None;
    return detail::slice_of(subject_, start, end);
}

AnyObject Match::group(std::ptrdiff_t index) const {
    require_();
    if (index < 0 || static_cast<std::size_t>(index) > re_->groups) throw IndexError("no such group");
    const std::ptrdiff_t* o = offsets_.data();
    return slice_(o[2 * index], o[2 * index + 1]);
}

AnyObject Match::group(const str& name) const { return group(index_of_(name)); }
AnyObject Match::group(const Int& index) const { return group(index_of_(AnyObject(index))); }
AnyObject Match::group(const AnyObject& key) const { return group(index_of_(key)); }

Tuple Match::groups(const AnyObject& default_value) const {
    require_();
    std::vector<AnyObject> items;
    items.reserve(re_->groups);
    const std::ptrdiff_t* o = offsets_.data();
    for (std::size_t g = 1; g <= re_->groups; ++g) {
        items.push_back(o[2 * g] < 0 ? default_value : slice_(o[2 * g], o[2 * g + 1]));
    }
    return Tuple(std::move(items));
}

Dict Match::groupdict(const AnyObject& default_value) const {
    require_();
    Dict d;
    const std::ptrdiff_t* o = offsets_.data();
    for (const auto& [name, g] : re_->groupindex) {
        d.set(name, o[2 * g] < 0 ? default_value : slice_(o[2 * g], o[2 * g + 1]));
    }
    return d;
}

std::ptrdiff_t Match::start(std::ptrdiff_t index) const {
    require_();
    if (index < 0 || static_cast<std::size_t>(index) > re_->groups) throw IndexError("no such group");
    return code_points_to_(offsets_.data()[2 * index]);
}

std::ptrdiff_t Match::end(std::ptrdiff_t index) const {
    require_();
    if (index < 0 || static_cast<std::size_t>(index) > re_->groups) throw IndexError("no such group");
    return code_points_to_(offsets_.data()[2 * index + 1]);
}

std::ptrdiff_t Match::start(const str& name) const { return start(index_of_(name)); }
std::ptrdiff_t Match::end(const str& name) const { return end(index_of_(name)); }
Tuple Match::span(std::ptrdiff_t index) const { return Tuple{start(index), end(index)}; }
Tuple Match::span(const str& name) const { return span(index_of_(name)); }

std::ptrdiff_t Match::byte_start(std::ptrdiff_t index) const {
    require_();
    if (index < 0 || static_cast<std::size_t>(index) > re_->groups) throw IndexError("no such group");
    return offsets_.data()[2 * index];
}

std::ptrdiff_t Match::byte_end(std::ptrdiff_t index) const {
    require_();
    if (index < 0 || static_cast<std::size_t>(index) > re_->groups) throw IndexError("no such group");
    return offsets_.data()[2 * index + 1];
}

std::ptrdiff_t Match::pos() const {
    require_();
    return pos_;
}

std::ptrdiff_t Match::endpos() const {
    require_();
    if (endpos_ >= 0) return endpos_;
    return code_points_to_(endpos_byte_);
}

AnyObject Match::lastindex() const {
    require_();
    // The group that closed last: the one ending furthest on, and of groups ending at the same
    // place, the one whose ')' comes later in the pattern (an outer group, or a later one).
    const std::ptrdiff_t* o = offsets_.data();
    std::ptrdiff_t best = -1;
    std::ptrdiff_t best_end = -1;
    std::uint32_t best_rank = 0;
    for (std::size_t g = 1; g <= re_->groups; ++g) {
        const std::ptrdiff_t e = o[2 * g + 1];
        if (o[2 * g] < 0) continue;
        const std::uint32_t rank = re_->close_rank[g];
        if (e > best_end || (e == best_end && rank > best_rank)) {
            best = static_cast<std::ptrdiff_t>(g);
            best_end = e;
            best_rank = rank;
        }
    }
    return best < 0 ? AnyObject(None) : AnyObject(best);
}

AnyObject Match::lastgroup() const {
    const AnyObject index = lastindex();
    if (index.is<NoneType>()) return None;
    long long g = 0;
    (void)index.as<Int>().fits_int64(reinterpret_cast<std::int64_t&>(g));
    const str& name = re_->group_names[static_cast<std::size_t>(g)];
    if (name.utf8_ref().empty()) return None;
    return name;
}

Pattern Match::re() const {
    require_();
    return Pattern(re_);
}

AnyObject Match::string() const {
    require_();
    if (subject_.is_bytes) return AnyObject(*subject_.bytes);
    return AnyObject(*subject_.text);
}

str Match::__repr__() const {
    if (!re_) return str("None");
    std::string text = "<re.Match object; span=(" + std::to_string(start()) + ", " + std::to_string(end()) + "), match=";
    // Python's %.50R: the repr, cut to 50 characters.
    const str r = pyish::repr(group(0));
    const std::string& bytes = r.utf8_ref();
    std::size_t i = 0;
    int chars = 0;
    while (i < bytes.size() && chars < 50) {
        const auto b = static_cast<unsigned char>(bytes[i]);
        i += b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
        ++chars;
    }
    text.append(bytes, 0, std::min(i, bytes.size()));
    text += '>';
    return str(std::move(text));
}

// ——— Replacement templates (parse_template) ———

namespace {

struct template_item {
    std::string literal;   // bytes to copy, or
    std::ptrdiff_t group;  // a group (-1 for a literal)
};

struct parsed_template {
    std::vector<template_item> items;
};

parsed_template parse_template(const AnyObject& templ, const compiled& pattern) {
    const bool istext = templ.is<str>();
    std::vector<std::uint32_t> s;
    if (istext) {
        pyish::detail::decode_utf8(templ.as<str>().utf8_ref(), [&](std::uint32_t ch) { s.push_back(ch); });
    } else {
        for (std::uint8_t b : templ.as<Bytes>().data()) s.push_back(b);
    }
    parsed_template out;
    std::string literal;
    auto add_char = [&](std::uint32_t ch) {
        if (istext) {
            pyish::detail::append_utf8(ch, literal);
        } else {
            literal += static_cast<char>(ch & 0xFF);
        }
    };
    auto add_group = [&](std::ptrdiff_t index) {
        if (!literal.empty()) out.items.push_back({std::move(literal), -1});
        literal.clear();
        out.items.push_back({std::string(), index});
    };
    auto error = [&](const std::string& msg, std::size_t pos) {
        std::string m = msg;
        if (!istext) {
            std::string ascii;
            char buf[16];
            pyish::detail::decode_utf8(m, [&](std::uint32_t ch) {
                if (ch < 0x80) {
                    ascii += static_cast<char>(ch);
                } else {
                    std::snprintf(buf, sizeof buf, ch <= 0xFF ? "\\x%02x" : "\\u%04x", ch);
                    ascii += buf;
                }
            });
            m = ascii;
        }
        throw PatternError(m, templ, static_cast<std::ptrdiff_t>(pos));
    };
    auto is_digit = [](std::uint32_t ch) { return ch >= '0' && ch <= '9'; };
    auto is_oct = [](std::uint32_t ch) { return ch >= '0' && ch <= '7'; };
    auto text_of = [&](std::size_t a, std::size_t b) {
        std::string t;
        for (std::size_t k = a; k < b; ++k) pyish::detail::append_utf8(s[k], t);
        return t;
    };
    std::size_t i = 0;
    while (i < s.size()) {
        if (s[i] != '\\') {
            add_char(s[i]);
            ++i;
            continue;
        }
        if (i + 1 >= s.size()) error("bad escape (end of pattern)", s.size() - 1);
        const std::uint32_t e = s[i + 1];
        const std::size_t this_start = i;
        i += 2;
        if (e == 'g') {
            if (i >= s.size() || s[i] != '<') error("missing <", i);
            ++i;
            const std::size_t name_start = i;
            while (i < s.size() && s[i] != '>') ++i;
            if (i >= s.size()) {
                if (i == name_start) error("missing group name", i);
                error("missing >, unterminated name", name_start);
            }
            if (i == name_start) error("missing group name", i);
            const std::vector<std::uint32_t> name(s.begin() + static_cast<std::ptrdiff_t>(name_start),
                                                  s.begin() + static_cast<std::ptrdiff_t>(i));
            ++i;  // past '>'
            bool decimal = true;
            for (std::uint32_t d : name) decimal &= is_digit(d) ? true : false;
            std::ptrdiff_t index = -1;
            if (!decimal) {
                bool ascii = true;
                for (std::uint32_t d : name) ascii &= d < 0x80;
                const std::string name_text = text_of(name_start, name_start + name.size());
                if (!istext && !ascii) {
                    error("bad character in group name " + detail::python_repr(name, true), name_start);
                }
                if (!str(name_text).isidentifier()) {
                    error("bad character in group name " + detail::python_repr(name), name_start);
                }
                for (const auto& [n, gid] : pattern.groupindex) {
                    if (n.utf8_ref() == name_text) index = static_cast<std::ptrdiff_t>(gid);
                }
                if (index < 0) throw IndexError("unknown group name " + detail::python_repr(name));
            } else {
                std::uint64_t v = 0;
                for (std::uint32_t d : name) v = v > (UINT64_MAX / 16) ? UINT64_MAX : v * 10 + (d - '0');
                if (v >= detail::MAXGROUPS) error("invalid group reference " + std::to_string(v), name_start);
                index = static_cast<std::ptrdiff_t>(v);
            }
            if (static_cast<std::size_t>(index) > pattern.groups) {
                error("invalid group reference " + std::to_string(index), name_start);
            }
            add_group(index);
        } else if (e == '0') {
            std::uint32_t v = 0;
            for (int digits = 0; digits < 2 && i < s.size() && is_oct(s[i]); ++digits, ++i) v = v * 8 + (s[i] - '0');
            add_char(v & 0xFF);
        } else if (is_digit(e)) {
            bool isoctal = false;
            std::size_t end = i;
            if (i < s.size() && is_digit(s[i])) {
                end = i + 1;
                if (is_oct(e) && is_oct(s[i]) && end < s.size() && is_oct(s[end])) {
                    const std::uint32_t v = (e - '0') * 64 + (s[i] - '0') * 8 + (s[end] - '0');
                    ++end;
                    if (v > 0377) {
                        error("octal escape value " + text_of(this_start, end) + " outside of range 0-0o377",
                              this_start);
                    }
                    add_char(v);
                    isoctal = true;
                }
            }
            if (!isoctal) {
                std::ptrdiff_t index = e - '0';
                if (end > i) index = index * 10 + (s[i] - '0');
                if (static_cast<std::size_t>(index) > pattern.groups) {
                    error("invalid group reference " + std::to_string(index), this_start + 1);
                }
                add_group(index);
            }
            i = end;
        } else {
            std::uint32_t value = 0;
            switch (e) {
            case 'a': value = 7; break;
            case 'b': value = 8; break;
            case 'f': value = 12; break;
            case 'n': value = 10; break;
            case 'r': value = 13; break;
            case 't': value = 9; break;
            case 'v': value = 11; break;
            case '\\': value = '\\'; break;
            default:
                if ((e >= 'a' && e <= 'z') || (e >= 'A' && e <= 'Z')) {
                    error("bad escape " + text_of(this_start, this_start + 2), this_start);
                }
                add_char('\\');  // an unknown escape of anything else keeps its backslash
                add_char(e);
                continue;
            }
            add_char(value);
        }
    }
    if (!literal.empty()) out.items.push_back({std::move(literal), -1});
    return out;
}

// A small per-thread cache of parsed templates, as re caches _compile_template. The key is
// the pattern (its kind, flags and text, which decide its groups) and the template.
const parsed_template& template_for(const AnyObject& templ, const compiled& pattern) {
    struct entry {
        std::string key;
        parsed_template parsed;
    };
    thread_local std::vector<entry> recent;
    std::string key;
    key += pattern.is_bytes ? 'b' : 's';
    key.append(reinterpret_cast<const char*>(&pattern.flags), sizeof pattern.flags);
    key += std::to_string(pattern.pattern_bytes.size());
    key += ':';
    key += pattern.pattern_bytes;
    if (templ.is<str>()) {
        key += templ.as<str>().utf8_ref();
    } else {
        const auto& data = templ.as<Bytes>().data();
        key.append(data.begin(), data.end());
    }
    for (entry& e : recent) {
        if (e.key == key) return e.parsed;
    }
    if (recent.size() >= 16) recent.erase(recent.begin());
    parsed_template parsed = parse_template(templ, pattern);
    recent.push_back({std::move(key), std::move(parsed)});
    return recent.back().parsed;
}

void expand_into(const parsed_template& t, const subject& s, const detail::offsets& o, std::string& out) {
    const std::ptrdiff_t* off = o.data();
    for (const template_item& item : t.items) {
        if (item.group < 0) {
            out += item.literal;
        } else if (off[2 * item.group] >= 0) {
            out.append(s.data + off[2 * item.group],
                       static_cast<std::size_t>(off[2 * item.group + 1] - off[2 * item.group]));
        }
    }
}

AnyObject make_text(std::string bytes, bool is_bytes) {
    if (is_bytes) return AnyObject(Bytes(std::move(bytes)));
    return AnyObject(str(std::move(bytes)));
}

} // namespace

AnyObject Match::expand(const str& templ) const {
    require_();
    if (subject_.is_bytes) throw TypeError("expected a bytes-like object, str found");
    std::string out;
    expand_into(parse_template(AnyObject(templ), *re_), subject_, offsets_, out);
    return make_text(std::move(out), false);
}

AnyObject Match::expand(const Bytes& templ) const {
    require_();
    if (!subject_.is_bytes) throw TypeError("expected str instance, bytes found");
    std::string out;
    expand_into(parse_template(AnyObject(templ), *re_), subject_, offsets_, out);
    return make_text(std::move(out), true);
}

// ——— MatchIterator ———

void MatchIterator::advance_() {
    if (done_) return;
    detail::offsets o;
    const bool found = detail::run_pcre(*re_, subject_, run_mode::search, static_cast<std::size_t>(next_byte_),
                                        static_cast<std::size_t>(endpos_byte_), must_advance_, o);
    if (!found) {
        done_ = true;
        current_ = Match();
        return;
    }
    const std::ptrdiff_t start = o.data()[0];
    const std::ptrdiff_t end = o.data()[1];
    // Keep a running (byte, code point) mark so positions cost only the text between matches.
    const std::ptrdiff_t prev_mark_byte = current_.re_ ? current_.mark_byte_ : pos_byte_;
    const std::ptrdiff_t prev_mark_cp = current_.re_ ? current_.mark_cp_ : pos_;
    Match m;
    m.re_ = re_;
    m.subject_ = subject_;
    m.offsets_ = std::move(o);
    m.pos_ = pos_;
    m.endpos_ = endpos_;
    m.pos_byte_ = pos_byte_;
    m.endpos_byte_ = endpos_byte_;
    m.mark_byte_ = start;
    m.mark_cp_ = prev_mark_cp + detail::count_chars(subject_, prev_mark_byte, start);
    current_ = std::move(m);
    must_advance_ = end == start;
    next_byte_ = end;
}

Match MatchIterator::__next__() {
    if (!started_) {
        started_ = true;
    } else {
        advance_();
    }
    if (done_) throw StopIteration();
    return current_;
}

// ——— Pattern ———

Match Pattern::run_(subject s, std::ptrdiff_t pos, std::ptrdiff_t endpos, run_mode mode) const {
    detail::check_kind(*impl_, s);
    const detail::position start = detail::byte_of(s, pos);
    detail::position stop{static_cast<std::ptrdiff_t>(s.size), -1};
    if (endpos < maxsize) stop = detail::byte_of(s, endpos);
    Match m;
    if (start.byte > stop.byte) {
        // pos past endpos: sre's match() still tries at pos, seeing the text before it (for
        // lookbehind) but nothing from pos on (see translate's past_end); search() and
        // fullmatch() find nothing.
        if (mode != run_mode::match ||
            !detail::run_pcre(*impl_, s, mode, static_cast<std::size_t>(start.byte), s.size, false,
                              m.offsets_, true)) {
            return Match();
        }
    } else if (!detail::run_pcre(*impl_, s, mode, static_cast<std::size_t>(start.byte),
                                 static_cast<std::size_t>(stop.byte), false, m.offsets_)) {
        return Match();
    }
    m.re_ = impl_;
    m.subject_ = std::move(s);
    m.pos_ = start.cp;
    m.endpos_ = stop.cp == static_cast<std::ptrdiff_t>(-1) && (m.subject_.is_bytes || m.subject_.ascii)
        ? static_cast<std::ptrdiff_t>(m.subject_.size) : stop.cp;
    m.pos_byte_ = start.byte;
    m.endpos_byte_ = stop.byte;
    m.mark_byte_ = start.byte;
    m.mark_cp_ = start.cp;
    return m;
}

Match Pattern::search(const str& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return run_(subject::borrow(s), pos, endpos, run_mode::search);
}
Match Pattern::search(str&& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return run_(subject::own(std::move(s)), pos, endpos, run_mode::search);
}
Match Pattern::search(const Bytes& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return run_(subject::borrow(s), pos, endpos, run_mode::search);
}
Match Pattern::search(Bytes&& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return run_(subject::own(std::move(s)), pos, endpos, run_mode::search);
}
Match Pattern::match(const str& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return run_(subject::borrow(s), pos, endpos, run_mode::match);
}
Match Pattern::match(str&& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return run_(subject::own(std::move(s)), pos, endpos, run_mode::match);
}
Match Pattern::match(const Bytes& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return run_(subject::borrow(s), pos, endpos, run_mode::match);
}
Match Pattern::match(Bytes&& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return run_(subject::own(std::move(s)), pos, endpos, run_mode::match);
}
Match Pattern::fullmatch(const str& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return run_(subject::borrow(s), pos, endpos, run_mode::fullmatch);
}
Match Pattern::fullmatch(str&& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return run_(subject::own(std::move(s)), pos, endpos, run_mode::fullmatch);
}
Match Pattern::fullmatch(const Bytes& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return run_(subject::borrow(s), pos, endpos, run_mode::fullmatch);
}
Match Pattern::fullmatch(Bytes&& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return run_(subject::own(std::move(s)), pos, endpos, run_mode::fullmatch);
}

MatchIterator Pattern::iter_(subject s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    detail::check_kind(*impl_, s);
    MatchIterator it;
    const detail::position start = detail::byte_of(s, pos);
    detail::position stop{static_cast<std::ptrdiff_t>(s.size), -1};
    if (endpos < maxsize) stop = detail::byte_of(s, endpos);
    it.re_ = impl_;
    it.subject_ = std::move(s);
    it.pos_ = start.cp;
    it.pos_byte_ = start.byte;
    it.endpos_ = stop.cp;
    it.endpos_byte_ = stop.byte;
    it.next_byte_ = start.byte;
    it.done_ = start.byte > stop.byte;
    if (!it.done_) it.advance_();
    return it;
}

MatchIterator Pattern::finditer(const str& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return iter_(subject::borrow(s), pos, endpos);
}
MatchIterator Pattern::finditer(str&& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return iter_(subject::own(std::move(s)), pos, endpos);
}
MatchIterator Pattern::finditer(const Bytes& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return iter_(subject::borrow(s), pos, endpos);
}
MatchIterator Pattern::finditer(Bytes&& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return iter_(subject::own(std::move(s)), pos, endpos);
}

namespace {

List findall_(const compiled& c, const subject& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) {
    detail::check_kind(c, s);
    const detail::position start = detail::byte_of(s, pos);
    std::ptrdiff_t stop = static_cast<std::ptrdiff_t>(s.size);
    if (endpos < maxsize) stop = detail::byte_of(s, endpos).byte;
    std::vector<AnyObject> items;
    detail::offsets o;
    std::ptrdiff_t at = start.byte;
    bool must_advance = false;
    while (at <= stop) {
        if (!detail::run_pcre(c, s, run_mode::search, static_cast<std::size_t>(at), static_cast<std::size_t>(stop),
                              must_advance, o)) {
            break;
        }
        const std::ptrdiff_t* off = o.data();
        auto group_or_empty = [&](std::size_t g) {
            return off[2 * g] < 0 ? detail::slice_of(s, 0, 0) : detail::slice_of(s, off[2 * g], off[2 * g + 1]);
        };
        if (c.groups == 0) {
            items.push_back(detail::slice_of(s, off[0], off[1]));
        } else if (c.groups == 1) {
            items.push_back(group_or_empty(1));
        } else {
            std::vector<AnyObject> t;
            t.reserve(c.groups);
            for (std::size_t g = 1; g <= c.groups; ++g) t.push_back(group_or_empty(g));
            items.emplace_back(Tuple(std::move(t)));
        }
        must_advance = off[1] == off[0];
        at = off[1];
    }
    return List(std::move(items));
}

List split_(const compiled& c, const subject& s, std::ptrdiff_t maxsplit) {
    detail::check_kind(c, s);
    std::vector<AnyObject> items;
    const auto size = static_cast<std::ptrdiff_t>(s.size);
    if (maxsplit < 0) {
        items.push_back(detail::slice_of(s, 0, size));
        return List(std::move(items));
    }
    detail::offsets o;
    std::ptrdiff_t last = 0;
    std::ptrdiff_t at = 0;
    bool must_advance = false;
    std::ptrdiff_t n = 0;
    while (!maxsplit || n < maxsplit) {
        if (!detail::run_pcre(c, s, run_mode::search, static_cast<std::size_t>(at), s.size, must_advance, o)) break;
        const std::ptrdiff_t* off = o.data();
        items.push_back(detail::slice_of(s, last, off[0]));
        for (std::size_t g = 1; g <= c.groups; ++g) {
            items.push_back(off[2 * g] < 0 ? AnyObject(None) : detail::slice_of(s, off[2 * g], off[2 * g + 1]));
        }
        ++n;
        must_advance = off[1] == off[0];
        last = at = off[1];
    }
    items.push_back(detail::slice_of(s, last, size));
    return List(std::move(items));
}

} // namespace

List Pattern::split(const str& s, std::ptrdiff_t maxsplit) const { return split_(*impl_, subject::borrow(s), maxsplit); }
List Pattern::split(const Bytes& s, std::ptrdiff_t maxsplit) const { return split_(*impl_, subject::borrow(s), maxsplit); }
List Pattern::findall(const str& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return findall_(*impl_, subject::borrow(s), pos, endpos);
}
List Pattern::findall(const Bytes& s, std::ptrdiff_t pos, std::ptrdiff_t endpos) const {
    return findall_(*impl_, subject::borrow(s), pos, endpos);
}

std::pair<AnyObject, std::ptrdiff_t> Pattern::subn_(const subject& s, std::ptrdiff_t count, const AnyObject* templ,
                                                    const detail::repl_function* fn) const {
    detail::check_kind(*impl_, s);
    const compiled& c = *impl_;
    const parsed_template* parsed = nullptr;
    // A template without backslashes is used as it is.
    std::string plain;
    bool literal_only = false;
    if (templ) {
        if (templ->is<str>()) {
            if (s.is_bytes) throw TypeError("expected a bytes-like object, str found");
            const std::string& t = templ->as<str>().utf8_ref();
            literal_only = t.find('\\') == std::string::npos;
            if (literal_only) plain = t;
        } else {
            if (!s.is_bytes) throw TypeError("expected str instance, bytes found");
            const auto& data = templ->as<Bytes>().data();
            literal_only = std::find(data.begin(), data.end(), '\\') == data.end();
            if (literal_only) plain.assign(data.begin(), data.end());
        }
        if (!literal_only) parsed = &template_for(*templ, c);
    }
    std::string out;
    detail::offsets o;
    std::ptrdiff_t i = 0;
    std::ptrdiff_t at = 0;
    std::ptrdiff_t n = 0;
    std::ptrdiff_t pieces = 0;
    bool must_advance = false;
    std::ptrdiff_t mark_byte = 0, mark_cp = 0;
    while (!count || n < count) {
        if (!detail::run_pcre(c, s, run_mode::search, static_cast<std::size_t>(at), s.size, must_advance, o)) break;
        const std::ptrdiff_t b = o.data()[0];
        const std::ptrdiff_t e = o.data()[1];
        if (i < b) {
            out.append(s.data + i, static_cast<std::size_t>(b - i));
            ++pieces;
        }
        if (fn) {
            Match m;
            m.re_ = impl_;
            m.subject_ = s;
            m.offsets_ = o;
            m.pos_ = 0;
            m.endpos_ = s.is_bytes || s.ascii ? static_cast<std::ptrdiff_t>(s.size) : -1;
            m.pos_byte_ = 0;
            m.endpos_byte_ = static_cast<std::ptrdiff_t>(s.size);
            mark_cp += detail::count_chars(s, mark_byte, b);
            mark_byte = b;
            m.mark_byte_ = mark_byte;
            m.mark_cp_ = mark_cp;
            const AnyObject item = fn->call(fn->object, m);
            if (!item.is<NoneType>()) {
                if (!s.is_bytes && item.is<str>()) {
                    out += item.as<str>().utf8_ref();
                } else if (s.is_bytes && item.is<Bytes>()) {
                    const auto& data = item.as<Bytes>().data();
                    out.append(data.begin(), data.end());
                } else {
                    throw TypeError("sequence item " + std::to_string(pieces) +
                                    (s.is_bytes ? ": expected a bytes-like object, " : ": expected str instance, ") +
                                    item.type_name() + " found");
                }
                ++pieces;
            }
        } else if (literal_only) {
            out += plain;
            ++pieces;
        } else {
            expand_into(*parsed, s, o, out);
            ++pieces;
        }
        i = e;
        ++n;
        must_advance = e == b;
        at = e;
    }
    if (i < static_cast<std::ptrdiff_t>(s.size)) out.append(s.data + i, s.size - static_cast<std::size_t>(i));
    return {make_text(std::move(out), s.is_bytes), n};
}

std::pair<AnyObject, std::ptrdiff_t> Pattern::subn_template_(const AnyObject& repl, const subject& s,
                                                             std::ptrdiff_t count) const {
    return subn_(s, count, &repl, nullptr);
}

std::pair<AnyObject, std::ptrdiff_t> Pattern::subn_function_(detail::repl_function repl, const str& s,
                                                             std::ptrdiff_t count) const {
    return subn_(subject::borrow(s), count, nullptr, &repl);
}

std::pair<AnyObject, std::ptrdiff_t> Pattern::subn_function_(detail::repl_function repl, const Bytes& s,
                                                             std::ptrdiff_t count) const {
    return subn_(subject::borrow(s), count, nullptr, &repl);
}

str Pattern::sub(const str& repl, const str& s, std::ptrdiff_t count) const {
    return subn_template_(AnyObject(repl), subject::borrow(s), count).first.as<str>();
}

Bytes Pattern::sub(const Bytes& repl, const Bytes& s, std::ptrdiff_t count) const {
    return subn_template_(AnyObject(repl), subject::borrow(s), count).first.as<Bytes>();
}

Tuple Pattern::subn(const str& repl, const str& s, std::ptrdiff_t count) const {
    auto [text, n] = subn_template_(AnyObject(repl), subject::borrow(s), count);
    return Tuple{std::move(text), n};
}

Tuple Pattern::subn(const Bytes& repl, const Bytes& s, std::ptrdiff_t count) const {
    auto [text, n] = subn_template_(AnyObject(repl), subject::borrow(s), count);
    return Tuple{std::move(text), n};
}

AnyObject Pattern::pattern() const { return impl_->pattern; }

int Pattern::flags() const { return impl_->flags; }

std::size_t Pattern::groups() const { return impl_->groups; }

Dict Pattern::groupindex() const {
    Dict d;
    for (const auto& [name, gid] : impl_->groupindex) d.set(name, AnyObject(static_cast<long long>(gid)));
    return d;
}

str Pattern::__repr__() const {
    // re.compile(%.200R, flags): the pattern's repr cut to 200 characters; re.UNICODE is left
    // out for str patterns, where it is the default.
    const str r = pyish::repr(impl_->pattern);
    const std::string& bytes = r.utf8_ref();
    std::size_t i = 0;
    int chars = 0;
    while (i < bytes.size() && chars < 200) {
        const auto b = static_cast<unsigned char>(bytes[i]);
        i += b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
        ++chars;
    }
    std::string text = "re.compile(" + bytes.substr(0, std::min(i, bytes.size()));
    int flags = impl_->flags;
    if (!impl_->is_bytes && (flags & (FLAG_LOCALE | FLAG_UNICODE | FLAG_ASCII)) == FLAG_UNICODE) {
        flags &= ~FLAG_UNICODE;
    }
    if (flags) text += ", " + flags_text(flags);
    text += ')';
    return str(std::move(text));
}

bool Pattern::__eq__(const Pattern& other) const {
    if (impl_ == other.impl_) return true;
    if (!impl_ || !other.impl_) return false;
    return impl_->is_bytes == other.impl_->is_bytes && impl_->flags == other.impl_->flags &&
           impl_->pattern_bytes == other.impl_->pattern_bytes;
}

std::size_t Pattern::__hash__() const {
    if (!impl_) return 0;
    return std::hash<std::string>()(impl_->pattern_bytes) ^ static_cast<std::size_t>(impl_->flags) * 0x9E3779B97F4A7C15ull;
}

// ——— Module functions ———

Pattern compile(const str& pattern, RegexFlag flags) {
    const AnyObject original(pattern);
    return Pattern(detail::lookup(pattern.utf8_ref(), false, flags.value(), &original));
}

Pattern compile(const Bytes& pattern, RegexFlag flags) {
    const auto& data = pattern.data();
    const AnyObject original(pattern);
    return Pattern(detail::lookup(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()), true,
                                  flags.value(), &original));
}

Pattern compile(std::string_view pattern, RegexFlag flags) {
    return Pattern(detail::lookup(pattern, false, flags.value(), nullptr));
}

Pattern compile(const Pattern& pattern, RegexFlag flags) {
    if (flags) throw ValueError("cannot process flags argument with a compiled pattern");
    return pattern;
}

void purge() { detail::cache().map.clear(); }

namespace {

bool special(std::uint32_t c) {
    static constexpr const char* chars = "()[]{}?*+-|^$\\.&~# \t\n\r\v\f";
    return c < 0x80 && c != 0 && std::strchr(chars, static_cast<int>(c)) != nullptr;
}

} // namespace

str escape(const str& pattern) {
    std::string out;
    const std::string& in = pattern.utf8_ref();
    out.reserve(in.size());
    for (char ch : in) {
        if (special(static_cast<unsigned char>(ch))) out += '\\';
        out += ch;
    }
    return str(std::move(out));
}

Bytes escape(const Bytes& pattern) {
    std::string out;
    for (std::uint8_t b : pattern.data()) {
        if (special(b)) out += '\\';
        out += static_cast<char>(b);
    }
    return Bytes(std::move(out));
}

Pattern pattern_arg::get(RegexFlag flags) const {
    if (pattern_) return compile(*pattern_, flags);
    if (str_) return compile(*str_, flags);
    if (bytes_) return compile(*bytes_, flags);
    return compile(view_, flags);
}

List split(const pattern_arg& pattern, const str& string, std::ptrdiff_t maxsplit, RegexFlag flags) {
    return pattern.get(flags).split(string, maxsplit);
}
List split(const pattern_arg& pattern, const Bytes& string, std::ptrdiff_t maxsplit, RegexFlag flags) {
    return pattern.get(flags).split(string, maxsplit);
}
List findall(const pattern_arg& pattern, const str& string, RegexFlag flags) {
    return pattern.get(flags).findall(string);
}
List findall(const pattern_arg& pattern, const Bytes& string, RegexFlag flags) {
    return pattern.get(flags).findall(string);
}
str sub(const pattern_arg& pattern, const str& repl, const str& string, std::ptrdiff_t count, RegexFlag flags) {
    return pattern.get(flags).sub(repl, string, count);
}
Bytes sub(const pattern_arg& pattern, const Bytes& repl, const Bytes& string, std::ptrdiff_t count, RegexFlag flags) {
    return pattern.get(flags).sub(repl, string, count);
}
Tuple subn(const pattern_arg& pattern, const str& repl, const str& string, std::ptrdiff_t count, RegexFlag flags) {
    return pattern.get(flags).subn(repl, string, count);
}
Tuple subn(const pattern_arg& pattern, const Bytes& repl, const Bytes& string, std::ptrdiff_t count, RegexFlag flags) {
    return pattern.get(flags).subn(repl, string, count);
}

} // namespace pyish::re
