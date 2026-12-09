// httpx.URL and httpx.QueryParams: a port of httpx 0.29's _urlparse.py and _urls.py, with
// the parts of the idna package that httpx uses (encode and decode, without the NFC,
// Bidi and CONTEXTJ/CONTEXTO rules).
#include <pyish/httpx.h>
#include <pyish/urllib/parse.h>

#include "idna_tables.h"

#include <algorithm>
#include <climits>
#include <cstring>
#include <unordered_map>

namespace pyish::httpx {

namespace {

namespace up = pyish::urllib::parse;

constexpr std::size_t kMaxUrlLength = 65536;

// ——— Safe sets (httpx/_urlparse.py) ———

struct char_set {
    bool has[128] = {};
};

char_set ascii_range_except(std::initializer_list<int> excluded) {
    char_set s;
    for (int c = 0x20; c < 0x7F; ++c) s.has[c] = true;
    for (int c : excluded) s.has[c] = false;
    return s;
}

const char_set& frag_safe() {
    static const char_set s = ascii_range_except({0x20, 0x22, 0x3C, 0x3E, 0x60});
    return s;
}
const char_set& query_safe() {
    static const char_set s = ascii_range_except({0x20, 0x22, 0x23, 0x3C, 0x3E});
    return s;
}
const char_set& path_safe() {
    static const char_set s = ascii_range_except({0x20, 0x22, 0x23, 0x3C, 0x3E, 0x3F, 0x60, 0x7B, 0x7D});
    return s;
}
const char_set& username_safe() {
    static const char_set s = ascii_range_except({0x20, 0x22, 0x23, 0x3C, 0x3E, 0x3F, 0x60, 0x7B, 0x7D, 0x2F, 0x3A,
                                                  0x3B, 0x3D, 0x40, 0x5B, 0x5C, 0x5D, 0x5E, 0x7C});
    return s;
}
const char_set& userinfo_safe() {
    static const char_set s = ascii_range_except({0x20, 0x22, 0x23, 0x3C, 0x3E, 0x3F, 0x60, 0x7B, 0x7D, 0x2F, 0x3B,
                                                  0x3D, 0x40, 0x5B, 0x5C, 0x5D, 0x5E, 0x7C});
    return s;
}
const char_set& host_safe() {
    static const char_set s = [] {
        char_set c;
        for (char ch : std::string_view("!$&'()*+,;=\"`{}%|\\")) c.has[static_cast<unsigned char>(ch)] = true;
        return c;
    }();
    return s;
}

bool unreserved(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
        c == '_' || c == '~';
}

// httpx's quote(): characters outside the unreserved and safe sets become %XX of their
// UTF-8 bytes; existing %XX escapes are kept (every safe set here includes '%').
std::string quote(std::string_view s, const char_set& safe) {
    std::string out;
    out.reserve(s.size());
    static constexpr char kHex[] = "0123456789ABCDEF";
    for (unsigned char c : s) {
        if (c < 0x80 && (unreserved(c) || safe.has[c])) {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 15];
        }
    }
    return out;
}

std::string ascii_lower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    }
    return s;
}

bool is_ascii(std::string_view s) {
    for (unsigned char c : s) {
        if (c >= 0x80) return false;
    }
    return true;
}

std::string py_repr(std::string_view s) {
    return up::detail::python_repr(s);
}

// UTF-8 to code points (the input is valid UTF-8: it came from a str).
std::vector<std::uint32_t> code_points(std::string_view s) {
    std::vector<std::uint32_t> out;
    out.reserve(s.size());
    const auto* p = reinterpret_cast<const unsigned char*>(s.data());
    const auto* end = p + s.size();
    while (p < end) {
        std::uint32_t c = *p++;
        int extra = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        if (extra) c &= (0x3F >> extra);
        for (int k = 0; k < extra && p < end; ++k) c = (c << 6) | (*p++ & 0x3F);
        out.push_back(c);
    }
    return out;
}

std::string utf8(const std::vector<std::uint32_t>& cps) {
    std::string out;
    for (std::uint32_t c : cps) pyish::detail::append_utf8(c, out);
    return out;
}

// The first ASCII control character (not printable ASCII), as Python's
// char.isascii() and not char.isprintable(); its position in code points.
std::optional<std::pair<char, std::size_t>> find_control(std::string_view s) {
    std::size_t position = 0;
    for (unsigned char c : s) {
        if (c < 0x80 && (c < 0x20 || c == 0x7F)) return std::make_pair(static_cast<char>(c), position);
        if ((c & 0xC0) != 0x80) ++position;
    }
    return std::nullopt;
}

// ——— Punycode (RFC 3492), as Python's punycode codec ———

constexpr std::uint32_t kBase = 36, kTMin = 1, kTMax = 26, kSkew = 38, kDamp = 700, kInitialBias = 72,
                        kInitialN = 128;

std::uint32_t adapt(std::uint32_t delta, std::uint32_t numpoints, bool first) {
    delta = first ? delta / kDamp : delta / 2;
    delta += delta / numpoints;
    std::uint32_t k = 0;
    while (delta > ((kBase - kTMin) * kTMax) / 2) {
        delta /= kBase - kTMin;
        k += kBase;
    }
    return k + (kBase - kTMin + 1) * delta / (delta + kSkew);
}

char encode_digit(std::uint32_t d) {
    return static_cast<char>(d < 26 ? 'a' + d : '0' + (d - 26));
}

std::string punycode_encode(const std::vector<std::uint32_t>& input) {
    std::string out;
    for (std::uint32_t c : input) {
        if (c < 0x80) out += static_cast<char>(c);
    }
    const std::size_t basic = out.size();
    std::size_t h = basic;
    if (basic > 0) out += '-';
    std::uint32_t n = kInitialN, delta = 0, bias = kInitialBias;
    while (h < input.size()) {
        std::uint32_t m = UINT32_MAX;
        for (std::uint32_t c : input) {
            if (c >= n && c < m) m = c;
        }
        delta += (m - n) * static_cast<std::uint32_t>(h + 1);
        n = m;
        for (std::uint32_t c : input) {
            if (c < n) ++delta;
            if (c == n) {
                std::uint32_t q = delta;
                for (std::uint32_t k = kBase;; k += kBase) {
                    const std::uint32_t t = k <= bias ? kTMin : k >= bias + kTMax ? kTMax : k - bias;
                    if (q < t) break;
                    out += encode_digit(t + (q - t) % (kBase - t));
                    q = (q - t) / (kBase - t);
                }
                out += encode_digit(q);
                bias = adapt(delta, static_cast<std::uint32_t>(h + 1), h == basic);
                delta = 0;
                ++h;
            }
        }
        ++delta;
        ++n;
    }
    return out;
}

std::optional<std::vector<std::uint32_t>> punycode_decode(std::string_view input) {
    std::vector<std::uint32_t> out;
    const std::size_t dash = input.rfind('-');
    std::size_t pos = 0;
    if (dash != std::string_view::npos) {
        for (std::size_t i = 0; i < dash; ++i) {
            const unsigned char c = static_cast<unsigned char>(input[i]);
            if (c >= 0x80) return std::nullopt;
            out.push_back(c);
        }
        pos = dash + 1;
    }
    std::uint32_t n = kInitialN, i = 0, bias = kInitialBias;
    while (pos < input.size()) {
        const std::uint32_t old_i = i;
        std::uint32_t w = 1;
        for (std::uint32_t k = kBase;; k += kBase) {
            if (pos >= input.size()) return std::nullopt;
            const unsigned char c = static_cast<unsigned char>(input[pos++]);
            std::uint32_t digit;
            if (c >= '0' && c <= '9') digit = c - '0' + 26;
            else if ((c | 32) >= 'a' && (c | 32) <= 'z') digit = (c | 32) - 'a';
            else return std::nullopt;
            if (digit > (UINT32_MAX - i) / w) return std::nullopt;
            i += digit * w;
            const std::uint32_t t = k <= bias ? kTMin : k >= bias + kTMax ? kTMax : k - bias;
            if (digit < t) break;
            if (w > UINT32_MAX / (kBase - t)) return std::nullopt;
            w *= kBase - t;
        }
        const std::uint32_t count = static_cast<std::uint32_t>(out.size() + 1);
        bias = adapt(i - old_i, count, old_i == 0);
        if (i / count > 0x10FFFF - n) return std::nullopt;
        n += i / count;
        i %= count;
        if (n > 0x10FFFF) return std::nullopt;
        out.insert(out.begin() + i, n);
        ++i;
    }
    return out;
}

// ——— IDNA (the idna package's encode and decode) ———

struct idna_error {
    std::string message;
};

bool is_ldh_label(const std::vector<std::uint32_t>& label) {
    // (?!..--)[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?\Z
    const std::size_t n = label.size();
    if (n == 0 || n > 63) return false;
    if (n >= 4 && label[2] == '-' && label[3] == '-') return false;
    auto alnum = [](std::uint32_t c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    if (!alnum(label.front()) || !alnum(label.back())) return false;
    for (std::uint32_t c : label) {
        if (!alnum(c) && c != '-') return false;
    }
    return true;
}

void check_label(const std::vector<std::uint32_t>& label) {
    if (label.size() > 1024) throw idna_error{"Label too long"};
    if (label.empty()) throw idna_error{"Empty Label"};
    if (is_ldh_label(label)) return;
    if (label.size() > 254) throw idna_error{"Label too long"};
    if (label.size() >= 4 && label[2] == '-' && label[3] == '-') {
        throw idna_error{"Label has disallowed hyphens in 3rd and 4th position"};
    }
    if (label.front() == '-' || label.back() == '-') throw idna_error{"Label must not start or end with a hyphen"};
    if (detail::in_ranges(detail::unicode_marks, detail::unicode_marks_size, label.front())) {
        throw idna_error{"Label begins with an illegal combining character"};
    }
    for (std::uint32_t c : label) {
        if (!detail::in_ranges(detail::idna_pvalid, detail::idna_pvalid_size, c)) {
            throw idna_error{"Codepoint not allowed"};
        }
    }
}

// Splits at the dots idna recognizes: . U+3002 U+FF0E U+FF61.
void split_dots(const std::vector<std::uint32_t>& s, std::vector<std::vector<std::uint32_t>>& labels) {
    labels.clear();
    labels.emplace_back();
    for (std::uint32_t c : s) {
        if (c == 0x2E || c == 0x3002 || c == 0xFF0E || c == 0xFF61) {
            labels.emplace_back();
        } else {
            labels.back().push_back(c);
        }
    }
}

std::string ulabel_ascii(std::string label);

// idna.alabel
std::string alabel(const std::vector<std::uint32_t>& label) {
    if (label.size() > 1024) throw idna_error{"Label too long"};
    bool ascii = true;
    for (std::uint32_t c : label) ascii = ascii && c < 0x80;
    if (ascii) {
        std::string bytes = utf8(label);
        ulabel_ascii(bytes);
        if (bytes.size() > 63) throw idna_error{"Label too long"};
        return bytes;
    }
    check_label(label);
    std::string bytes = "xn--" + punycode_encode(label);
    if (bytes.size() > 63) throw idna_error{"Label too long"};
    return bytes;
}

// idna.ulabel for an ASCII label: the U-label as UTF-8.
std::string ulabel_ascii(std::string label) {
    if (label.size() > 1024) throw idna_error{"Label too long"};
    label = ascii_lower(std::move(label));
    if (label.rfind("xn--", 0) == 0) {
        std::string rest = label.substr(4);
        if (rest.empty()) throw idna_error{"Malformed A-label, no Punycode eligible content found"};
        if (rest.back() == '-') throw idna_error{"A-label must not end with a hyphen"};
        std::optional<std::vector<std::uint32_t>> decoded = punycode_decode(rest);
        if (!decoded) throw idna_error{"Invalid A-label"};
        if (punycode_encode(*decoded) != rest) {
            throw idna_error{"A-label is not the canonical Punycode encoding of its U-label"};
        }
        check_label(*decoded);
        return utf8(*decoded);
    }
    check_label(code_points(label));
    return label;
}

std::string idna_encode(const std::string& host) {
    const std::vector<std::uint32_t> s = code_points(host);
    if (s.size() > 1024 || s.size() > 254) throw idna_error{"Domain too long"};
    std::vector<std::vector<std::uint32_t>> labels;
    split_dots(s, labels);
    if (labels.size() == 1 && labels[0].empty()) throw idna_error{"Empty domain"};
    bool trailing_dot = false;
    if (labels.back().empty()) {
        labels.pop_back();
        trailing_dot = true;
    }
    std::string out;
    for (std::size_t i = 0; i < labels.size(); ++i) {
        std::string a = alabel(labels[i]);
        if (a.empty()) throw idna_error{"Empty label"};
        if (i) out += '.';
        out += a;
    }
    if (trailing_dot) out += '.';
    if (out.size() > (trailing_dot ? 254u : 253u)) throw idna_error{"Domain too long"};
    return out;
}

std::string idna_decode(const std::string& host) {
    const std::vector<std::uint32_t> s = code_points(host);
    if (s.size() > 1024 || s.size() > 254) throw idna_error{"Domain too long"};
    std::vector<std::vector<std::uint32_t>> labels;
    split_dots(s, labels);
    if (labels.size() == 1 && labels[0].empty()) throw idna_error{"Empty domain"};
    bool trailing_dot = false;
    if (labels.back().empty()) {
        labels.pop_back();
        trailing_dot = true;
    }
    std::string out;
    for (std::size_t i = 0; i < labels.size(); ++i) {
        std::string u;
        bool ascii = true;
        for (std::uint32_t c : labels[i]) ascii = ascii && c < 0x80;
        if (ascii) {
            u = ulabel_ascii(utf8(labels[i]));
        } else {
            check_label(labels[i]);
            u = utf8(labels[i]);
        }
        if (u.empty()) throw idna_error{"Empty label"};
        if (i) out += '.';
        out += u;
    }
    if (trailing_dot) out += '.';
    return out;
}

// ——— urlparse ———

// A keyword argument of httpx's urlparse: absent, None, or a value.
struct kwarg {
    bool present = false;
    std::optional<std::string> value;

    static kwarg of(std::optional<std::string> v) { return kwarg{true, std::move(v)}; }
};

struct kwargs {
    kwarg scheme, authority, path, query, fragment, userinfo, host, port;
    // Rewritten into the above before validation.
    kwarg netloc, username, password, raw_path;

    bool any() const {
        for (const kwarg* k : {&scheme, &authority, &path, &query, &fragment, &userinfo, &host, &port, &netloc,
                               &username, &password, &raw_path}) {
            if (k->present) return true;
        }
        return false;
    }
};

bool scheme_fullmatch(std::string_view s) {
    if (s.empty()) return true;
    const auto alpha = [](unsigned char c) { return (c | 32) >= 'a' && (c | 32) <= 'z'; };
    if (!alpha(static_cast<unsigned char>(s[0]))) return false;
    for (unsigned char c : s.substr(1)) {
        if (!alpha(c) && !(c >= '0' && c <= '9') && c != '+' && c != '.' && c != '-') return false;
    }
    return true;
}

bool no_char_of(std::string_view s, std::string_view chars) {
    return s.find_first_of(chars) == std::string_view::npos;
}

bool component_fullmatch(const char* key, std::string_view v) {
    const std::string_view k(key);
    if (k == "scheme") return scheme_fullmatch(v);
    if (k == "authority") return no_char_of(v, "/?#");
    if (k == "path") return no_char_of(v, "?#");
    if (k == "query") return no_char_of(v, "#");
    if (k == "fragment") return no_char_of(v, "\n");
    if (k == "userinfo") return no_char_of(v, "@");
    if (k == "host") {
        if (v.size() >= 2 && v.front() == '[' && v.back() == ']' && no_char_of(v, "\n")) return true;
        return no_char_of(v, ":");
    }
    return no_char_of(v, "\n");  // port: .*
}

bool is_ipv4_style(std::string_view h) {
    // ^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$
    int groups = 0;
    std::size_t i = 0;
    while (true) {
        std::size_t start = i;
        while (i < h.size() && h[i] >= '0' && h[i] <= '9') ++i;
        if (i == start) return false;
        ++groups;
        if (i == h.size()) return groups == 4;
        if (h[i] != '.' || groups == 4) return false;
        ++i;
    }
}

std::string encode_host(const std::string& host) {
    if (host.empty()) return "";
    if (is_ipv4_style(host)) {
        if (!up::detail::is_ipv4_address(host)) throw InvalidURL("Invalid IPv4 address: " + py_repr(host));
        return host;
    }
    if (host.size() >= 2 && host.front() == '[' && host.back() == ']') {
        const std::string inner = host.substr(1, host.size() - 2);
        if (!up::detail::is_ipv6_address(inner)) throw InvalidURL("Invalid IPv6 address: " + py_repr(host));
        return inner;
    }
    if (is_ascii(host)) return quote(ascii_lower(host), host_safe());
    const std::string lowered = str(host).lower().utf8_ref();
    try {
        return idna_encode(lowered);
    } catch (const idna_error&) {
        throw InvalidURL("Invalid IDNA hostname: " + py_repr(host));
    }
}

// Python's int(text) for a port: surrounding whitespace, a sign, digits with single
// underscores between them.
std::optional<long long> parse_int(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || (s.front() >= '\t' && s.front() <= '\r'))) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || (s.back() >= '\t' && s.back() <= '\r'))) s.remove_suffix(1);
    bool negative = false;
    if (!s.empty() && (s[0] == '+' || s[0] == '-')) {
        negative = s[0] == '-';
        s.remove_prefix(1);
    }
    if (s.empty() || s.front() == '_' || s.back() == '_') return std::nullopt;
    long long value = 0;
    bool previous_underscore = false;
    for (char c : s) {
        if (c == '_') {
            if (previous_underscore) return std::nullopt;
            previous_underscore = true;
            continue;
        }
        previous_underscore = false;
        if (c < '0' || c > '9') return std::nullopt;
        if (value > (LLONG_MAX - 9) / 10) return std::nullopt;
        value = value * 10 + (c - '0');
    }
    return negative ? -value : value;
}

std::optional<int> normalize_port(const std::optional<std::string>& port, const std::string& scheme) {
    if (!port || port->empty()) return std::nullopt;
    const std::optional<long long> value = parse_int(*port);
    if (!value || *value < INT_MIN || *value > INT_MAX) throw InvalidURL("Invalid port: " + py_repr(*port));
    static const std::unordered_map<std::string, int> defaults = {
        {"ftp", 21}, {"http", 80}, {"https", 443}, {"ws", 80}, {"wss", 443}};
    auto it = defaults.find(scheme);
    if (it != defaults.end() && it->second == *value) return std::nullopt;
    return static_cast<int>(*value);
}

void validate_path(const std::string& path, bool has_scheme, bool has_authority) {
    if (has_authority && !path.empty() && path[0] != '/') {
        throw InvalidURL("For absolute URLs, path must be empty or begin with '/'");
    }
    if (!has_scheme && !has_authority) {
        if (path.rfind("//", 0) == 0) throw InvalidURL("Relative URLs cannot have a path starting with '//'");
        if (!path.empty() && path[0] == ':') throw InvalidURL("Relative URLs cannot have a path starting with ':'");
    }
}

std::string normalize_path(const std::string& path) {
    if (path.find('.') == std::string::npos) return path;
    std::vector<std::string> components;
    std::size_t i = 0;
    while (true) {
        const std::size_t slash = path.find('/', i);
        components.push_back(path.substr(i, slash == std::string::npos ? std::string::npos : slash - i));
        if (slash == std::string::npos) break;
        i = slash + 1;
    }
    if (std::find(components.begin(), components.end(), ".") == components.end() &&
        std::find(components.begin(), components.end(), "..") == components.end()) {
        return path;
    }
    std::vector<std::string> output;
    for (const std::string& c : components) {
        if (c == ".") {
        } else if (c == "..") {
            if (!output.empty() && !(output.size() == 1 && output[0].empty())) output.pop_back();
        } else {
            output.push_back(c);
        }
    }
    std::string out;
    for (std::size_t k = 0; k < output.size(); ++k) {
        if (k) out += '/';
        out += output[k];
    }
    return out;
}

} // namespace

struct URL::parsed {
    std::string scheme, userinfo, host;
    std::optional<int> port;
    std::string path;
    std::optional<std::string> query, fragment;
    std::string text;  // str(url)

    std::string authority() const {
        std::string out;
        if (!userinfo.empty()) out += userinfo + "@";
        out += netloc();
        return out;
    }
    std::string netloc() const {
        std::string out = host.find(':') != std::string::npos ? "[" + host + "]" : host;
        if (port) out += ":" + std::to_string(*port);
        return out;
    }
    void build_text() {
        const std::string auth = authority();
        text.clear();
        if (!scheme.empty()) text += scheme + ":";
        if (!auth.empty()) text += "//" + auth;
        text += path;
        if (query) text += "?" + *query;
        if (fragment) text += "#" + *fragment;
    }
};

namespace {

std::shared_ptr<URL::parsed> urlparse(const std::string& url, kwargs kw) {
    if (url.size() > kMaxUrlLength) throw InvalidURL("URL too long");
    if (auto c = find_control(url)) {
        throw InvalidURL("Invalid non-printable ASCII character in URL, " + py_repr(std::string(1, c->first)) +
                         " at position " + std::to_string(c->second) + ".");
    }

    if (kw.netloc.present) {
        const std::string netloc = kw.netloc.value.value_or("");
        const std::size_t colon = netloc.find(':');
        kw.host = kwarg::of(netloc.substr(0, colon));
        kw.port = kwarg::of(colon == std::string::npos ? std::string() : netloc.substr(colon + 1));
    }
    if (kw.username.present || kw.password.present) {
        const std::string username = quote(kw.username.value.value_or(""), username_safe());
        const std::string password = quote(kw.password.value.value_or(""), username_safe());
        kw.userinfo = kwarg::of(password.empty() ? username : username + ":" + password);
    }
    if (kw.raw_path.present) {
        const std::string raw = kw.raw_path.value.value_or("");
        const std::size_t q = raw.find('?');
        kw.path = kwarg::of(raw.substr(0, q));
        kw.query = q == std::string::npos ? kwarg::of(std::nullopt) : kwarg::of(raw.substr(q + 1));
    }
    if (kw.host.present) {
        const std::string host = kw.host.value.value_or("");
        if (host.find(':') != std::string::npos && !(host.size() >= 2 && host.front() == '[' && host.back() == ']')) {
            kw.host = kwarg::of("[" + host + "]");
        }
    }

    const std::pair<const char*, const kwarg*> checks[] = {{"scheme", &kw.scheme}, {"authority", &kw.authority},
        {"path", &kw.path}, {"query", &kw.query}, {"fragment", &kw.fragment}, {"userinfo", &kw.userinfo},
        {"host", &kw.host}, {"port", &kw.port}};
    for (const auto& [key, k] : checks) {
        if (!k->present || !k->value) continue;
        const std::string& value = *k->value;
        if (value.size() > kMaxUrlLength) throw InvalidURL(std::string("URL component '") + key + "' too long");
        if (auto c = find_control(value)) {
            throw InvalidURL(std::string("Invalid non-printable ASCII character in URL ") + key + " component, " +
                             py_repr(std::string(1, c->first)) + " at position " + std::to_string(c->second) + ".");
        }
        if (!component_fullmatch(key, value)) throw InvalidURL(std::string("Invalid URL component '") + key + "'");
    }

    // URL_REGEX: (scheme:)? (//authority)? path (?query)? (#fragment)?
    std::optional<std::string> url_scheme, url_authority, url_query, url_fragment;
    std::string url_path;
    {
        std::size_t i = 0;
        std::size_t j = 0;
        if (j < url.size() && ((url[j] | 32) >= 'a' && (url[j] | 32) <= 'z')) {
            ++j;
            while (j < url.size()) {
                const unsigned char c = static_cast<unsigned char>(url[j]);
                if ((c | 32) >= 'a' && (c | 32) <= 'z') ++j;
                else if ((c >= '0' && c <= '9') || c == '+' || c == '.' || c == '-') ++j;
                else break;
            }
        }
        if (j < url.size() && url[j] == ':') {
            url_scheme = url.substr(0, j);
            i = j + 1;
        }
        if (url.compare(i, 2, "//") == 0) {
            const std::size_t end = url.find_first_of("/?#", i + 2);
            url_authority = url.substr(i + 2, end == std::string::npos ? std::string::npos : end - i - 2);
            i = end == std::string::npos ? url.size() : end;
        }
        const std::size_t path_end = std::min(url.find_first_of("?#", i), url.size());
        url_path = url.substr(i, path_end - i);
        i = path_end;
        if (i < url.size() && url[i] == '?') {
            const std::size_t end = std::min(url.find('#', i + 1), url.size());
            url_query = url.substr(i + 1, end - i - 1);
            i = end;
        }
        if (i < url.size() && url[i] == '#') url_fragment = url.substr(i + 1);
    }

    auto pick = [](const kwarg& k, const std::optional<std::string>& fallback) {
        return k.present ? k.value : fallback;
    };
    const std::string scheme = pick(kw.scheme, url_scheme).value_or("");
    const std::string authority = pick(kw.authority, url_authority).value_or("");
    const std::string path = pick(kw.path, url_path).value_or("");
    const std::optional<std::string> query = pick(kw.query, url_query);
    const std::optional<std::string> fragment = pick(kw.fragment, url_fragment);

    // AUTHORITY_REGEX: (userinfo@)? host (:port)?
    std::optional<std::string> auth_userinfo, auth_port;
    std::string auth_host;
    {
        std::string rest = authority;
        const std::size_t at = rest.rfind('@');
        if (at != std::string::npos) {
            auth_userinfo = rest.substr(0, at);
            rest.erase(0, at + 1);
        }
        std::size_t host_end;
        const std::size_t close = rest.rfind(']');
        if (!rest.empty() && rest[0] == '[' && close != std::string::npos) {
            host_end = close + 1;
        } else {
            host_end = std::min(rest.find_first_of(":@"), rest.size());
        }
        auth_host = rest.substr(0, host_end);
        std::size_t p = host_end;
        if (p < rest.size() && rest[p] == ':') ++p;
        auth_port = rest.substr(p);
    }
    const std::string userinfo = pick(kw.userinfo, auth_userinfo).value_or("");
    const std::string host = pick(kw.host, auth_host).value_or("");
    const std::optional<std::string> port = pick(kw.port, auth_port);

    auto out = std::make_shared<URL::parsed>();
    out->scheme = ascii_lower(scheme);
    out->userinfo = quote(userinfo, userinfo_safe());
    out->host = encode_host(host);
    out->port = normalize_port(port, scheme);

    const bool has_scheme = !out->scheme.empty();
    const bool has_authority = !out->userinfo.empty() || !out->host.empty() || out->port.has_value();
    validate_path(path, has_scheme, has_authority);
    const std::string normalized = has_scheme || has_authority ? normalize_path(path) : path;

    out->path = quote(normalized, path_safe());
    if (query) out->query = quote(*query, query_safe());
    if (fragment) out->fragment = quote(*fragment, frag_safe());
    out->build_text();
    return out;
}

kwargs to_kwargs(const URL::Parts& parts) {
    kwargs kw;
    auto set = [](kwarg& k, const std::optional<str>& v) {
        if (v) k = kwarg::of(v->utf8_ref());
    };
    set(kw.scheme, parts.scheme);
    set(kw.username, parts.username);
    set(kw.password, parts.password);
    set(kw.userinfo, parts.userinfo);
    set(kw.host, parts.host);
    if (parts.port) kw.port = kwarg::of(std::to_string(*parts.port));
    set(kw.netloc, parts.netloc);
    set(kw.path, parts.path);
    set(kw.query, parts.query);
    set(kw.raw_path, parts.raw_path);
    set(kw.fragment, parts.fragment);
    if (parts.params) {
        kw.query = parts.params->empty() ? kwarg::of(std::nullopt) : kwarg::of(parts.params->__str__().utf8_ref());
    }
    return kw;
}

std::shared_ptr<URL::parsed> copy_with_(const URL::parsed& base, kwargs kw) {
    if (!kw.any()) return std::make_shared<URL::parsed>(base);
    // ParseResult.copy_with: the current scheme, authority, path, query and fragment, updated.
    kwargs merged = kw;
    if (!merged.scheme.present) merged.scheme = kwarg::of(base.scheme);
    if (!merged.authority.present) merged.authority = kwarg::of(base.authority());
    if (!merged.path.present) merged.path = kwarg::of(base.path);
    if (!merged.query.present) merged.query = kwarg::of(base.query);
    if (!merged.fragment.present) merged.fragment = kwarg::of(base.fragment);
    return urlparse("", std::move(merged));
}

const std::shared_ptr<const URL::parsed>& empty_url() {
    static const std::shared_ptr<const URL::parsed> empty = urlparse("", {});
    return empty;
}

} // namespace

// ——— URL ———

URL::URL() : p_(empty_url()) {}
URL::URL(const str& url) : p_(urlparse(url.utf8_ref(), {})) {}
URL::URL(const char* url) : p_(urlparse(url ? url : "", {})) {}
URL::URL(const std::string& url) : p_(urlparse(url, {})) {}
URL::URL(const str& url, const Parts& parts) : p_(urlparse(url.utf8_ref(), to_kwargs(parts))) {}
URL::URL(const char* url, const Parts& parts) : p_(urlparse(url ? url : "", to_kwargs(parts))) {}
URL::URL(const URL& url, const Parts& parts) : p_(copy_with_(*url.p_, to_kwargs(parts))) {}

str URL::scheme() const { return str(p_->scheme); }
Bytes URL::raw_scheme() const { return Bytes(p_->scheme); }
Bytes URL::userinfo() const { return Bytes(p_->userinfo); }

str URL::username() const {
    return up::unquote(str(p_->userinfo.substr(0, p_->userinfo.find(':'))));
}

str URL::password() const {
    const std::size_t colon = p_->userinfo.find(':');
    return colon == std::string::npos ? str() : up::unquote(str(p_->userinfo.substr(colon + 1)));
}

str URL::host() const {
    if (p_->host.rfind("xn--", 0) == 0) {
        try {
            return str(idna_decode(p_->host));
        } catch (const idna_error& e) {
            throw UnicodeError(e.message);
        }
    }
    return str(p_->host);
}

Bytes URL::raw_host() const { return Bytes(p_->host); }
std::optional<int> URL::port() const { return p_->port; }
Bytes URL::netloc() const { return Bytes(p_->netloc()); }
str URL::path() const { return up::unquote(str(p_->path.empty() ? std::string("/") : p_->path)); }
Bytes URL::query() const { return Bytes(p_->query.value_or("")); }
QueryParams URL::params() const { return QueryParams(str(p_->query.value_or(""))); }

Bytes URL::raw_path() const {
    std::string out = p_->path.empty() ? "/" : p_->path;
    if (p_->query) out += "?" + *p_->query;
    return Bytes(std::move(out));
}

str URL::fragment() const { return up::unquote(str(p_->fragment.value_or(""))); }
bool URL::is_absolute_url() const { return !p_->scheme.empty() && !p_->host.empty(); }
bool URL::is_relative_url() const { return !is_absolute_url(); }

URL URL::copy_with(const Parts& parts) const { return URL(*this, parts); }

URL URL::copy_set_param(const str& key, const AnyObject& value) const {
    const QueryParams q = params().set(key, value);
    return copy_with({.params = &q});
}

URL URL::copy_add_param(const str& key, const AnyObject& value) const {
    const QueryParams q = params().add(key, value);
    return copy_with({.params = &q});
}

URL URL::copy_remove_param(const str& key) const {
    const QueryParams q = params().remove(key);
    return copy_with({.params = &q});
}

URL URL::copy_merge_params(const QueryParams& merge) const {
    const QueryParams q = params().merge(merge);
    return copy_with({.params = &q});
}

URL URL::join(const URL& url) const {
    return URL(up::urljoin(str(p_->text), str(url.p_->text)));
}

str URL::__str__() const { return str(p_->text); }
const std::string& URL::text() const noexcept { return p_->text; }
URL::operator std::string() const { return p_->text; }
std::size_t URL::__hash__() const { return std::hash<std::string>{}(p_->text); }
bool URL::__eq__(const URL& other) const { return p_->text == other.p_->text; }

str URL::__repr__() const {
    std::string userinfo = p_->userinfo;
    const std::size_t colon = userinfo.find(':');
    if (colon != std::string::npos) userinfo = userinfo.substr(0, colon) + ":[secure]";
    std::string authority;
    if (!userinfo.empty()) authority += userinfo + "@";
    authority += p_->netloc();
    std::string url;
    if (!p_->scheme.empty()) url += p_->scheme + ":";
    if (!authority.empty()) url += "//" + authority;
    url += p_->path;
    if (p_->query) url += "?" + *p_->query;
    if (p_->fragment) url += "#" + *p_->fragment;
    return str("URL(" + str(url).__repr__().utf8() + ")");
}

// ——— QueryParams ———

namespace {

// httpx's primitive_value_to_str.
str primitive_to_str(const AnyObject& v) {
    if (v.is<Bool>()) return str(v.as<Bool>().value() ? "true" : "false");
    if (v.is<NoneType>()) return str();
    if (v.is<str>()) return v.as<str>();
    return v.__str__();
}

} // namespace

void QueryParams::append_(const str& key, str value) {
    for (auto& [k, values] : entries_) {
        if (k == key) {
            values.push_back(std::move(value));
            return;
        }
    }
    entries_.emplace_back(key, std::vector<str>{std::move(value)});
}

QueryParams::QueryParams(const str& query) {
    for (auto& [k, v] : up::parse_qsl_pairs(query, {.keep_blank_values = true})) append_(k, std::move(v));
}

QueryParams::QueryParams(const char* query) : QueryParams(str(query ? query : "")) {}

QueryParams::QueryParams(const Dict& params) {
    for (std::size_t i = 0; i < params.size(); ++i) {
        const str key = primitive_to_str(params.key_at(i).value());
        const AnyObject& value = params.value_at(i);
        std::vector<str> values;
        if (value.is<List>()) {
            for (const AnyObject& item : value.as<List>()) values.push_back(primitive_to_str(item));
        } else if (value.is<Tuple>()) {
            for (const AnyObject& item : value.as<Tuple>()) values.push_back(primitive_to_str(item));
        } else {
            values.push_back(primitive_to_str(value));
        }
        // {str(k): [...]}: a later key with the same text replaces an earlier one.
        bool replaced = false;
        for (auto& [k, existing] : entries_) {
            if (k == key) {
                existing = std::move(values);
                replaced = true;
                break;
            }
        }
        if (!replaced) entries_.emplace_back(key, std::move(values));
    }
}

QueryParams::QueryParams(const List& pairs) {
    for (const AnyObject& item : pairs) {
        if (!item.is<Tuple>() || item.as<Tuple>().size() != 2) throw TypeError("QueryParams: expected (key, value) pairs");
        const Tuple& t = item.as<Tuple>();
        append_(primitive_to_str(t.at(0)), primitive_to_str(t.at(1)));
    }
}

QueryParams::QueryParams(std::initializer_list<std::pair<str, AnyObject>> pairs) {
    for (const auto& [k, v] : pairs) {
        if (v.is<List>()) {
            for (const AnyObject& item : v.as<List>()) append_(k, primitive_to_str(item));
        } else if (v.is<Tuple>()) {
            for (const AnyObject& item : v.as<Tuple>()) append_(k, primitive_to_str(item));
        } else {
            append_(k, primitive_to_str(v));
        }
    }
}

QueryParams::QueryParams(std::vector<std::pair<str, str>> pairs) {
    for (auto& [k, v] : pairs) append_(k, std::move(v));
}

std::vector<str> QueryParams::keys() const {
    std::vector<str> out;
    for (const auto& e : entries_) out.push_back(e.first);
    return out;
}

std::vector<str> QueryParams::values() const {
    std::vector<str> out;
    for (const auto& e : entries_) out.push_back(e.second.front());
    return out;
}

std::vector<std::pair<str, str>> QueryParams::items() const {
    std::vector<std::pair<str, str>> out;
    for (const auto& e : entries_) out.emplace_back(e.first, e.second.front());
    return out;
}

std::vector<std::pair<str, str>> QueryParams::multi_items() const {
    std::vector<std::pair<str, str>> out;
    for (const auto& e : entries_) {
        for (const str& v : e.second) out.emplace_back(e.first, v);
    }
    return out;
}

std::optional<str> QueryParams::get(const str& key) const {
    for (const auto& e : entries_) {
        if (e.first == key) return e.second.front();
    }
    return std::nullopt;
}

std::vector<str> QueryParams::get_list(const str& key) const {
    for (const auto& e : entries_) {
        if (e.first == key) return e.second;
    }
    return {};
}

QueryParams QueryParams::set(const str& key, const AnyObject& value) const {
    QueryParams q = *this;
    for (auto& e : q.entries_) {
        if (e.first == key) {
            e.second = {primitive_to_str(value)};
            return q;
        }
    }
    q.entries_.emplace_back(key, std::vector<str>{primitive_to_str(value)});
    return q;
}

QueryParams QueryParams::add(const str& key, const AnyObject& value) const {
    QueryParams q = *this;
    q.append_(key, primitive_to_str(value));
    return q;
}

QueryParams QueryParams::remove(const str& key) const {
    QueryParams q = *this;
    std::erase_if(q.entries_, [&](const auto& e) { return e.first == key; });
    return q;
}

QueryParams QueryParams::merge(const QueryParams& params) const {
    // {**self, **other}: other's keys replace ours in place; new keys go at the end.
    QueryParams q = *this;
    for (const auto& [k, values] : params.entries_) {
        bool replaced = false;
        for (auto& e : q.entries_) {
            if (e.first == k) {
                e.second = values;
                replaced = true;
                break;
            }
        }
        if (!replaced) q.entries_.emplace_back(k, values);
    }
    return q;
}

str QueryParams::operator[](const str& key) const {
    if (auto v = get(key)) return *v;
    throw KeyError(key.__repr__().utf8());
}

bool QueryParams::contains(const str& key) const {
    return std::any_of(entries_.begin(), entries_.end(), [&](const auto& e) { return e.first == key; });
}

str QueryParams::__str__() const {
    return up::urlencode(multi_items());
}

str QueryParams::__repr__() const {
    return str("QueryParams(" + __str__().__repr__().utf8() + ")");
}

std::size_t QueryParams::__hash__() const {
    return std::hash<std::string>{}(__str__().utf8_ref());
}

bool QueryParams::__eq__(const QueryParams& other) const {
    auto a = multi_items();
    auto b = other.multi_items();
    auto less = [](const auto& x, const auto& y) {
        return x.first.utf8_ref() != y.first.utf8_ref() ? x.first.utf8_ref() < y.first.utf8_ref()
                                                        : x.second.utf8_ref() < y.second.utf8_ref();
    };
    std::sort(a.begin(), a.end(), less);
    std::sort(b.begin(), b.end(), less);
    return a == b;
}

} // namespace pyish::httpx
