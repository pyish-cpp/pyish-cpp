// Python's urllib.parse, following CPython 3.14's Lib/urllib/parse.py step by step. All the
// delimiters are ASCII, so the work is done on the UTF-8 bytes of the text.
#include <pyish/urllib/parse.h>

#include <pyish/detail/unicode.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace pyish::urllib::parse {

namespace {

constexpr std::string_view kUsesRelative[] = {"", "ftp", "http", "gopher", "nntp", "imap", "wais", "file",
    "https", "shttp", "mms", "prospero", "rtsp", "rtsps", "rtspu", "sftp", "svn", "svn+ssh", "ws", "wss"};
constexpr std::string_view kUsesNetloc[] = {"", "ftp", "http", "gopher", "nntp", "telnet", "imap", "wais",
    "file", "mms", "https", "shttp", "snews", "prospero", "rtsp", "rtsps", "rtspu", "rsync", "svn",
    "svn+ssh", "sftp", "nfs", "git", "git+ssh", "ws", "wss", "itms-services"};
constexpr std::string_view kUsesParams[] = {"", "ftp", "hdl", "prospero", "http", "imap", "https", "shttp",
    "rtsp", "rtsps", "rtspu", "sip", "sips", "mms", "sftp", "tel"};

template<std::size_t N>
bool in(const std::string_view (&list)[N], std::string_view scheme) {
    return std::find(std::begin(list), std::end(list), scheme) != std::end(list);
}

// Code points whose NFKC form contains one of / ? # @ : (Unicode 16.0, from unicodedata).
constexpr std::uint32_t kNfkcDelimiters[] = {0x2047, 0x2048, 0x2049, 0x2100, 0x2101, 0x2105, 0x2106,
    0x2a74, 0xfe13, 0xfe16, 0xfe55, 0xfe56, 0xfe5f, 0xfe6b, 0xff03, 0xff0f, 0xff1a, 0xff1f, 0xff20};

bool is_scheme_char(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '+' ||
        c == '-' || c == '.';
}

bool is_hex(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

int hex_value(unsigned char c) {
    return c <= '9' ? c - '0' : (c | 32) - 'a' + 10;
}

bool is_ascii(std::string_view s) {
    for (unsigned char c : s) {
        if (c >= 0x80) return false;
    }
    return true;
}

bool contains(std::string_view s, char c) {
    return s.find(c) != std::string_view::npos;
}

std::string remove_unsafe(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c != '\t' && c != '\r' && c != '\n') out += c;
    }
    return out;
}

std::string ascii_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    }
    return out;
}

// Python's repr of a str: single quotes unless the text has a ' and no ", Python's escapes.
std::string py_repr(std::string_view s) {
    bool has_single = false, has_double = false;
    for (char c : s) {
        has_single |= c == '\'';
        has_double |= c == '"';
    }
    const char quote = has_single && !has_double ? '"' : '\'';
    std::string out(1, quote);
    char buf[16];
    const auto* p = reinterpret_cast<const unsigned char*>(s.data());
    const auto* end = p + s.size();
    while (p < end) {
        std::uint32_t c = *p;
        const unsigned char* start = p;
        int extra = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        if (extra) c &= (0x3F >> extra);
        ++p;
        for (int k = 0; k < extra && p < end; ++k) c = (c << 6) | (*p++ & 0x3F);
        if (c == static_cast<std::uint32_t>(quote) || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c == '\t') {
            out += "\\t";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (!pyish::detail::unicode::has(c, pyish::detail::unicode::printable)) {
            if (c <= 0xFF) {
                std::snprintf(buf, sizeof buf, "\\x%02x", c);
            } else if (c <= 0xFFFF) {
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
            } else {
                std::snprintf(buf, sizeof buf, "\\U%08x", c);
            }
            out += buf;
        } else {
            out.append(reinterpret_cast<const char*>(start), static_cast<std::size_t>(p - start));
        }
    }
    out += quote;
    return out;
}

// The components of _urlsplit, where None (nullopt) and "" differ.
struct parts {
    std::optional<std::string> scheme;
    std::optional<std::string> netloc;
    std::string path;
    std::optional<std::string> query;
    std::optional<std::string> fragment;
};

void check_bracketed_host(std::string_view hostname) {
    if (!hostname.empty() && hostname[0] == 'v') {
        // \Av[a-fA-F0-9]+\..+\z
        std::size_t i = 1;
        while (i < hostname.size() && is_hex(static_cast<unsigned char>(hostname[i]))) ++i;
        bool ok = i > 1 && i < hostname.size() && hostname[i] == '.' && i + 1 < hostname.size();
        if (ok) {
            for (std::size_t j = i + 1; j < hostname.size(); ++j) {
                if (hostname[j] == '\n') ok = false;
            }
        }
        if (!ok) throw ValueError("IPvFuture address is invalid");
        return;
    }
    if (detail::is_ipv4_address(hostname)) throw ValueError("An IPv4 address cannot be in brackets");
    if (!detail::is_ipv6_address(hostname)) {
        throw ValueError(py_repr(hostname) + " does not appear to be an IPv4 or IPv6 address");
    }
}

void check_bracketed_netloc(std::string_view netloc) {
    const std::size_t at = netloc.rfind('@');
    const std::string_view hostname_and_port = at == std::string_view::npos ? netloc : netloc.substr(at + 1);
    const std::size_t open = hostname_and_port.find('[');
    std::string_view hostname;
    if (open != std::string_view::npos) {
        if (open != 0) throw ValueError("Invalid IPv6 URL");
        const std::string_view bracketed = hostname_and_port.substr(open + 1);
        const std::size_t close = bracketed.find(']');
        hostname = bracketed.substr(0, close);
        const std::string_view port = close == std::string_view::npos ? std::string_view() : bracketed.substr(close + 1);
        if (!port.empty() && port[0] != ':') throw ValueError("Invalid IPv6 URL");
    } else {
        hostname = hostname_and_port.substr(0, hostname_and_port.find(':'));
    }
    check_bracketed_host(hostname);
}

void check_netloc(const std::optional<std::string>& netloc) {
    if (!netloc || netloc->empty() || is_ascii(*netloc)) return;
    // NFKC changes n (netloc without @ : # ?) into something holding one of those only through
    // the characters listed in kNfkcDelimiters.
    const str text(*netloc);
    for (std::size_t i = 0, n = text.length(); i < n; ++i) {
        const std::uint32_t c = text.char_at(i);
        if (std::find(std::begin(kNfkcDelimiters), std::end(kNfkcDelimiters), c) != std::end(kNfkcDelimiters)) {
            throw ValueError("netloc '" + *netloc + "' contains invalid characters under NFKC normalization");
        }
    }
}

bool is_c0_or_space(unsigned char c) {
    return c <= 0x20;
}

parts urlsplit_impl(std::string_view input, std::optional<std::string_view> scheme_in, bool allow_fragments) {
    std::size_t start = 0;
    while (start < input.size() && is_c0_or_space(static_cast<unsigned char>(input[start]))) ++start;
    std::string url = remove_unsafe(input.substr(start));

    parts out;
    if (scheme_in) {
        std::string_view s = *scheme_in;
        while (!s.empty() && is_c0_or_space(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
        while (!s.empty() && is_c0_or_space(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
        out.scheme = remove_unsafe(s);
    }

    const std::size_t colon = url.find(':');
    if (colon != std::string::npos && colon > 0) {
        const unsigned char first = static_cast<unsigned char>(url[0]);
        if ((first | 32) >= 'a' && (first | 32) <= 'z') {
            bool all = true;
            for (std::size_t i = 0; i < colon; ++i) {
                if (!is_scheme_char(static_cast<unsigned char>(url[i]))) {
                    all = false;
                    break;
                }
            }
            if (all) {
                out.scheme = ascii_lower(std::string_view(url).substr(0, colon));
                url.erase(0, colon + 1);
            }
        }
    }

    if (url.size() >= 2 && url[0] == '/' && url[1] == '/') {
        std::size_t delim = url.size();
        for (char c : {'/', '?', '#'}) {
            const std::size_t w = url.find(c, 2);
            if (w != std::string::npos) delim = std::min(delim, w);
        }
        out.netloc = url.substr(2, delim - 2);
        url.erase(0, delim);
        const bool open = contains(*out.netloc, '[');
        const bool close = contains(*out.netloc, ']');
        if (open != close) throw ValueError("Invalid IPv6 URL");
        if (open && close) check_bracketed_netloc(*out.netloc);
    }
    if (allow_fragments) {
        const std::size_t hash = url.find('#');
        if (hash != std::string::npos) {
            out.fragment = url.substr(hash + 1);
            url.erase(hash);
        }
    }
    const std::size_t question = url.find('?');
    if (question != std::string::npos) {
        out.query = url.substr(question + 1);
        url.erase(question);
    }
    check_netloc(out.netloc);
    out.path = std::move(url);
    return out;
}

std::string urlunsplit_impl(const std::optional<std::string>& scheme, const std::optional<std::string>& netloc,
                            std::string url, const std::optional<std::string>& query,
                            const std::optional<std::string>& fragment) {
    if (netloc) {
        if (!url.empty() && url[0] != '/') url.insert(0, "/");
        url = "//" + *netloc + url;
    } else if (url.size() >= 2 && url[0] == '/' && url[1] == '/') {
        url.insert(0, "//");
    }
    if (scheme && !scheme->empty()) url = *scheme + ":" + url;
    if (query) url += "?" + *query;
    if (fragment) url += "#" + *fragment;
    return url;
}

std::optional<std::string> or_none(const str& s) {
    if (s.utf8_ref().empty()) return std::nullopt;
    return s.utf8_ref();
}

std::optional<std::string> unsplit_netloc(const str& scheme, const str& netloc, const str& path) {
    if (!netloc.utf8_ref().empty()) return netloc.utf8_ref();
    const std::string& s = scheme.utf8_ref();
    const std::string& p = path.utf8_ref();
    if (!s.empty() && in(kUsesNetloc, s) && (p.empty() || p[0] == '/')) return std::string();
    return std::nullopt;
}

str to_str(std::string s) {
    return str(std::move(s));
}

str value_or_empty(const std::optional<std::string>& s) {
    return s ? str(*s) : str();
}

// Safe-character tables: A-Z a-z 0-9 _ . - ~ and the ASCII characters of safe.
struct safe_table {
    bool safe[128] = {};
    explicit safe_table(std::string_view extra) {
        for (int c = 'A'; c <= 'Z'; ++c) safe[c] = true;
        for (int c = 'a'; c <= 'z'; ++c) safe[c] = true;
        for (int c = '0'; c <= '9'; ++c) safe[c] = true;
        for (char c : std::string_view("_.-~")) safe[static_cast<unsigned char>(c)] = true;
        for (unsigned char c : extra) {
            if (c < 128) safe[c] = true;
        }
    }
};

str quote_bytes(std::string_view bytes, std::string_view safe) {
    if (bytes.empty()) return str();
    const safe_table table(safe);
    std::string out;
    out.reserve(bytes.size() + bytes.size() / 2);
    detail::percent_encode(bytes, table.safe, out);
    return str(std::move(out));
}

// Reprs of the result types use pyish's str repr (double quotes), as all pyish reprs do;
// error messages use Python's (py_repr), to read as Python's.
std::string repr_str(const str& s) {
    return s.__repr__().utf8();
}

} // namespace

// ——— IP addresses, as Python's ipaddress module ———

namespace detail {

std::string python_repr(std::string_view utf8) {
    return py_repr(utf8);
}

bool is_ipv4_address(std::string_view text) noexcept {
    if (text.empty()) return false;
    int octets = 0;
    std::size_t i = 0;
    while (true) {
        const std::size_t dot = text.find('.', i);
        const std::string_view octet = text.substr(i, dot == std::string_view::npos ? std::string_view::npos : dot - i);
        if (octet.empty() || octet.size() > 3) return false;
        int value = 0;
        for (char c : octet) {
            if (c < '0' || c > '9') return false;
            value = value * 10 + (c - '0');
        }
        if (octet.size() > 1 && octet[0] == '0') return false;
        if (value > 255) return false;
        ++octets;
        if (dot == std::string_view::npos) break;
        i = dot + 1;
    }
    return octets == 4;
}

bool is_ipv6_address(std::string_view text) noexcept {
    // CPython's IPv6Address: an optional %scope, then ipaddress._ip_int_from_string.
    const std::size_t percent = text.find('%');
    if (percent != std::string_view::npos) {
        const std::string_view scope = text.substr(percent + 1);
        if (scope.empty() || scope.find('%') != std::string_view::npos) return false;
        text = text.substr(0, percent);
    }
    if (text.empty()) return false;
    std::vector<std::string_view> parts;
    for (std::size_t i = 0;;) {
        const std::size_t colon = text.find(':', i);
        parts.push_back(text.substr(i, colon == std::string_view::npos ? std::string_view::npos : colon - i));
        if (colon == std::string_view::npos) break;
        i = colon + 1;
    }
    if (parts.size() < 3) return false;
    if (parts.back().find('.') != std::string_view::npos) {
        if (!is_ipv4_address(parts.back())) return false;
        parts.back() = "0";  // the IPv4 address stands for two hextets
        parts.push_back("0");
    }
    if (parts.size() > 9) return false;
    std::optional<std::size_t> skip_index;
    for (std::size_t k = 1; k + 1 < parts.size(); ++k) {
        if (parts[k].empty()) {
            if (skip_index) return false;  // more than one '::'
            skip_index = k;
        }
    }
    std::size_t parts_hi, parts_lo;
    if (skip_index) {
        parts_hi = *skip_index;
        parts_lo = parts.size() - *skip_index - 1;
        if (parts.front().empty() && --parts_hi) return false;
        if (parts.back().empty() && --parts_lo) return false;
        if (parts_hi + parts_lo >= 8) return false;
    } else {
        if (parts.size() != 8 || parts.front().empty() || parts.back().empty()) return false;
        parts_hi = parts.size();
        parts_lo = 0;
    }
    auto hextet = [](std::string_view h) {
        if (h.empty() || h.size() > 4) return false;
        for (char c : h) {
            if (!is_hex(static_cast<unsigned char>(c))) return false;
        }
        return true;
    };
    for (std::size_t k = 0; k < parts_hi; ++k) {
        if (!hextet(parts[k])) return false;
    }
    for (std::size_t k = parts.size() - parts_lo; k < parts.size(); ++k) {
        if (!hextet(parts[k])) return false;
    }
    return true;
}

void percent_encode(std::string_view bytes, const bool (&safe)[128], std::string& out) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    for (unsigned char c : bytes) {
        if (c < 128 && safe[c]) {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 15];
        }
    }
}

std::string percent_decode(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    const std::size_t n = text.size();
    for (std::size_t i = 0; i < n; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == '%' && i + 2 < n && is_hex(static_cast<unsigned char>(text[i + 1])) &&
            is_hex(static_cast<unsigned char>(text[i + 2]))) {
            out += static_cast<char>(hex_value(static_cast<unsigned char>(text[i + 1])) * 16 +
                                     hex_value(static_cast<unsigned char>(text[i + 2])));
            i += 2;
        } else {
            out += static_cast<char>(c);
        }
    }
    return out;
}

std::optional<str> netloc_username(const str& netloc) {
    const std::string& n = netloc.utf8_ref();
    const std::size_t at = n.rfind('@');
    if (at == std::string::npos) return std::nullopt;
    const std::string userinfo = n.substr(0, at);
    return str(userinfo.substr(0, userinfo.find(':')));
}

std::optional<str> netloc_password(const str& netloc) {
    const std::string& n = netloc.utf8_ref();
    const std::size_t at = n.rfind('@');
    if (at == std::string::npos) return std::nullopt;
    const std::string userinfo = n.substr(0, at);
    const std::size_t colon = userinfo.find(':');
    if (colon == std::string::npos) return std::nullopt;
    return str(userinfo.substr(colon + 1));
}

namespace {

std::pair<std::string, std::optional<std::string>> hostinfo(const str& netloc) {
    const std::string& n = netloc.utf8_ref();
    const std::size_t at = n.rfind('@');
    const std::string info = at == std::string::npos ? n : n.substr(at + 1);
    std::string hostname, port;
    const std::size_t open = info.find('[');
    if (open != std::string::npos) {
        const std::string bracketed = info.substr(open + 1);
        const std::size_t close = bracketed.find(']');
        hostname = bracketed.substr(0, close);
        if (close != std::string::npos) {
            const std::string rest = bracketed.substr(close + 1);
            const std::size_t colon = rest.find(':');
            if (colon != std::string::npos) port = rest.substr(colon + 1);
        }
    } else {
        const std::size_t colon = info.find(':');
        hostname = info.substr(0, colon);
        if (colon != std::string::npos) port = info.substr(colon + 1);
    }
    if (port.empty()) return {hostname, std::nullopt};
    return {hostname, port};
}

} // namespace

std::optional<str> netloc_hostname(const str& netloc) {
    const std::string hostname = hostinfo(netloc).first;
    if (hostname.empty()) return std::nullopt;
    const std::size_t percent = hostname.find('%');
    if (percent == std::string::npos) return str(hostname).lower();
    return str(str(hostname.substr(0, percent)).lower().utf8_ref() + hostname.substr(percent));
}

std::optional<int> netloc_port(const str& netloc) {
    const std::optional<std::string> port = hostinfo(netloc).second;
    if (!port) return std::nullopt;
    bool digits = true;
    for (char c : *port) {
        if (c < '0' || c > '9') digits = false;
    }
    if (!digits) {
        throw ValueError("Port could not be cast to integer value as " + py_repr(*port));
    }
    std::size_t first = port->find_first_not_of('0');
    if (first == std::string::npos) return 0;
    if (port->size() - first > 5) throw ValueError("Port out of range 0-65535");
    const int value = std::stoi(port->substr(first));
    if (value > 65535) throw ValueError("Port out of range 0-65535");
    return value;
}

} // namespace detail

// ——— Result types ———

str SplitResult::geturl() const {
    return urlunsplit(*this);
}

str SplitResult::__repr__() const {
    return str("SplitResult(scheme=" + repr_str(scheme) + ", netloc=" + repr_str(netloc) + ", path=" +
               repr_str(path) + ", query=" + repr_str(query) + ", fragment=" + repr_str(fragment) + ")");
}

bool SplitResult::__eq__(const SplitResult& o) const {
    return scheme == o.scheme && netloc == o.netloc && path == o.path && query == o.query && fragment == o.fragment;
}

std::size_t SplitResult::__hash__() const {
    std::size_t h = 0;
    for (const str* s : {&scheme, &netloc, &path, &query, &fragment}) h = h * 1000003u ^ s->__hash__();
    return h;
}

str ParseResult::geturl() const {
    return urlunparse(*this);
}

str ParseResult::__repr__() const {
    return str("ParseResult(scheme=" + repr_str(scheme) + ", netloc=" + repr_str(netloc) + ", path=" +
               repr_str(path) + ", params=" + repr_str(params) + ", query=" + repr_str(query) +
               ", fragment=" + repr_str(fragment) + ")");
}

bool ParseResult::__eq__(const ParseResult& o) const {
    return scheme == o.scheme && netloc == o.netloc && path == o.path && params == o.params &&
        query == o.query && fragment == o.fragment;
}

std::size_t ParseResult::__hash__() const {
    std::size_t h = 0;
    for (const str* s : {&scheme, &netloc, &path, &params, &query, &fragment}) h = h * 1000003u ^ s->__hash__();
    return h;
}

str DefragResult::geturl() const {
    if (!fragment.utf8_ref().empty()) return url + str("#") + fragment;
    return url;
}

str DefragResult::__repr__() const {
    return str("DefragResult(url=" + repr_str(url) + ", fragment=" + repr_str(fragment) + ")");
}

std::size_t DefragResult::__hash__() const {
    return url.__hash__() * 1000003u ^ fragment.__hash__();
}

// ——— URLs ———

SplitResult urlsplit(const str& url, const str& scheme, bool allow_fragments) {
    parts p = urlsplit_impl(url.utf8_ref(), std::string_view(scheme.utf8_ref()), allow_fragments);
    return SplitResult(value_or_empty(p.scheme), value_or_empty(p.netloc), to_str(std::move(p.path)),
                       value_or_empty(p.query), value_or_empty(p.fragment));
}

ParseResult urlparse(const str& url, const str& scheme, bool allow_fragments) {
    parts p = urlsplit_impl(url.utf8_ref(), std::string_view(scheme.utf8_ref()), allow_fragments);
    std::optional<std::string> params;
    if (in(kUsesParams, p.scheme.value_or("")) && contains(p.path, ';')) {
        std::size_t i;
        if (contains(p.path, '/')) {
            i = p.path.find(';', p.path.rfind('/'));
        } else {
            i = p.path.find(';');
        }
        if (i != std::string::npos) {
            params = p.path.substr(i + 1);
            p.path.erase(i);
        }
    }
    return ParseResult(value_or_empty(p.scheme), value_or_empty(p.netloc), to_str(std::move(p.path)),
                       value_or_empty(params), value_or_empty(p.query), value_or_empty(p.fragment));
}

str urlunsplit(const SplitResult& c) {
    return str(urlunsplit_impl(or_none(c.scheme), unsplit_netloc(c.scheme, c.netloc, c.path), c.path.utf8_ref(),
                               or_none(c.query), or_none(c.fragment)));
}

str urlunparse(const ParseResult& c) {
    std::string url = c.path.utf8_ref();
    if (!c.params.utf8_ref().empty()) url += ";" + c.params.utf8_ref();
    return str(urlunsplit_impl(or_none(c.scheme), unsplit_netloc(c.scheme, c.netloc, c.path), std::move(url),
                               or_none(c.query), or_none(c.fragment)));
}

str urljoin(const str& base_text, const str& url_text, bool allow_fragments) {
    if (base_text.utf8_ref().empty()) return url_text;
    if (url_text.utf8_ref().empty()) return base_text;
    const parts base = urlsplit_impl(base_text.utf8_ref(), std::nullopt, allow_fragments);
    parts url = urlsplit_impl(url_text.utf8_ref(), std::nullopt, allow_fragments);

    if (!url.scheme) url.scheme = base.scheme;
    const std::string scheme = url.scheme.value_or("");
    if (url.scheme != base.scheme || (!scheme.empty() && !in(kUsesRelative, scheme))) return url_text;
    if (scheme.empty() || in(kUsesNetloc, scheme)) {
        if (url.netloc && !url.netloc->empty()) {
            return str(urlunsplit_impl(url.scheme, url.netloc, url.path, url.query, url.fragment));
        }
        url.netloc = base.netloc;
    }

    if (url.path.empty()) {
        url.path = base.path;
        if (!url.query) {
            url.query = base.query;
            if (!url.fragment) url.fragment = base.fragment;
        }
        return str(urlunsplit_impl(url.scheme, url.netloc, url.path, url.query, url.fragment));
    }

    auto split = [](const std::string& s) {
        std::vector<std::string> out;
        std::size_t i = 0;
        while (true) {
            const std::size_t slash = s.find('/', i);
            out.push_back(s.substr(i, slash == std::string::npos ? std::string::npos : slash - i));
            if (slash == std::string::npos) break;
            i = slash + 1;
        }
        return out;
    };

    std::vector<std::string> base_parts = split(base.path);
    if (!base_parts.back().empty()) base_parts.pop_back();

    std::vector<std::string> segments;
    if (url.path[0] == '/') {
        segments = split(url.path);
    } else {
        segments = base_parts;
        for (std::string& s : split(url.path)) segments.push_back(std::move(s));
        // segments[1:-1] = filter(None, segments[1:-1])
        if (segments.size() > 2) {
            std::vector<std::string> kept;
            kept.push_back(segments.front());
            for (std::size_t k = 1; k + 1 < segments.size(); ++k) {
                if (!segments[k].empty()) kept.push_back(segments[k]);
            }
            kept.push_back(segments.back());
            segments = std::move(kept);
        }
    }

    std::vector<std::string> resolved;
    for (const std::string& seg : segments) {
        if (seg == "..") {
            if (!resolved.empty()) resolved.pop_back();
        } else if (seg == ".") {
            continue;
        } else {
            resolved.push_back(seg);
        }
    }
    if (segments.back() == "." || segments.back() == "..") resolved.emplace_back();

    std::string path;
    for (std::size_t k = 0; k < resolved.size(); ++k) {
        if (k) path += '/';
        path += resolved[k];
    }
    if (path.empty()) path = "/";
    return str(urlunsplit_impl(url.scheme, url.netloc, std::move(path), url.query, url.fragment));
}

DefragResult urldefrag(const str& url) {
    if (!contains(url.utf8_ref(), '#')) return DefragResult(url, str());
    const parts p = urlsplit_impl(url.utf8_ref(), std::nullopt, true);
    return DefragResult(str(urlunsplit_impl(p.scheme, p.netloc, p.path, p.query, std::nullopt)),
                        value_or_empty(p.fragment));
}

// ——— Percent-encoding ———

str quote(const str& string, const str& safe, std::string_view encoding, std::string_view errors) {
    if (string.utf8_ref().empty()) return string;
    if (encoding == "utf-8" || encoding == "utf8" || encoding == "UTF-8") {
        return quote_bytes(string.utf8_ref(), safe.utf8_ref());
    }
    return quote_bytes(string.encode(std::string(encoding), std::string(errors)), safe.utf8_ref());
}

str quote(const Bytes& string, const str& safe) {
    return quote_from_bytes(string, safe);
}

str quote_plus(const str& string, const str& safe, std::string_view encoding, std::string_view errors) {
    if (!contains(string.utf8_ref(), ' ')) return quote(string, safe, encoding, errors);
    std::string quoted = quote(string, str(safe.utf8_ref() + " "), encoding, errors).utf8_ref();
    std::replace(quoted.begin(), quoted.end(), ' ', '+');
    return str(std::move(quoted));
}

str quote_plus(const Bytes& string, const str& safe) {
    const auto& data = string.data();
    if (std::find(data.begin(), data.end(), ' ') == data.end()) return quote_from_bytes(string, safe);
    std::string quoted = quote_from_bytes(string, str(safe.utf8_ref() + " ")).utf8_ref();
    std::replace(quoted.begin(), quoted.end(), ' ', '+');
    return str(std::move(quoted));
}

str quote_from_bytes(const Bytes& bytes, const str& safe) {
    const auto& data = bytes.data();
    return quote_bytes(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()), safe.utf8_ref());
}

str unquote(const str& string, std::string_view encoding, std::string_view errors) {
    const std::string& s = string.utf8_ref();
    if (!contains(s, '%')) return string;
    // As CPython: each run of ASCII characters is unquoted and decoded on its own; the
    // non-ASCII characters between runs are kept as they are.
    std::string out;
    out.reserve(s.size());
    std::size_t i = 0;
    while (i < s.size()) {
        std::size_t j = i;
        if (static_cast<unsigned char>(s[i]) < 0x80) {
            while (j < s.size() && static_cast<unsigned char>(s[j]) < 0x80) ++j;
            const std::string bytes = detail::percent_decode(std::string_view(s).substr(i, j - i));
            out += str::decode(bytes, encoding, errors).utf8_ref();
        } else {
            while (j < s.size() && static_cast<unsigned char>(s[j]) >= 0x80) ++j;
            out.append(s, i, j - i);
        }
        i = j;
    }
    return str(std::move(out));
}

str unquote(const Bytes& string, std::string_view encoding, std::string_view errors) {
    const auto& data = string.data();
    const std::string bytes =
        detail::percent_decode(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
    return str::decode(bytes, encoding, errors);
}

str unquote_plus(const str& string, std::string_view encoding, std::string_view errors) {
    std::string s = string.utf8_ref();
    std::replace(s.begin(), s.end(), '+', ' ');
    return unquote(str(std::move(s)), encoding, errors);
}

Bytes unquote_to_bytes(const str& string) {
    return Bytes(detail::percent_decode(string.utf8_ref()));
}

Bytes unquote_to_bytes(const Bytes& string) {
    const auto& data = string.data();
    return Bytes(detail::percent_decode(std::string_view(reinterpret_cast<const char*>(data.data()), data.size())));
}

// ——— Query strings ———

namespace {

bool quotes_like_plain_quote(const UrlencodeOptions& o) {
    return o.quote_via == static_cast<str (*)(const str&, const str&, std::string_view, std::string_view)>(&quote);
}

str quote_value(const AnyObject& v, const UrlencodeOptions& o) {
    if (v.is<Bytes>()) {
        return quotes_like_plain_quote(o) ? quote(v.as<Bytes>(), o.safe) : quote_plus(v.as<Bytes>(), o.safe);
    }
    if (v.is<str>()) return o.quote_via(v.as<str>(), o.safe, o.encoding, o.errors);
    return o.quote_via(v.__str__(), o.safe, o.encoding, o.errors);
}

void append_pair(std::string& out, const str& k, const str& v) {
    if (!out.empty()) out += '&';
    out += k.utf8_ref();
    out += '=';
    out += v.utf8_ref();
}

void encode_item(std::string& out, const AnyObject& key, const AnyObject& value, const UrlencodeOptions& o) {
    const str k = quote_value(key, o);
    if (!o.doseq || value.is<str>() || value.is<Bytes>()) {
        append_pair(out, k, quote_value(value, o));
        return;
    }
    // doseq: a value with a length gives one pair per element.
    if (value.is<List>()) {
        for (const AnyObject& e : value.as<List>()) append_pair(out, k, quote_value(e, o));
    } else if (value.is<Tuple>()) {
        for (const AnyObject& e : value.as<Tuple>()) append_pair(out, k, quote_value(e, o));
    } else if (value.is<Dict>()) {
        const Dict& d = value.as<Dict>();
        for (std::size_t i = 0; i < d.size(); ++i) append_pair(out, k, quote_value(d.key_at(i).value(), o));
    } else {
        append_pair(out, k, quote_value(value, o));
    }
}

} // namespace

str urlencode(const Dict& query, const UrlencodeOptions& options) {
    std::string out;
    for (std::size_t i = 0; i < query.size(); ++i) {
        encode_item(out, query.key_at(i).value(), query.value_at(i), options);
    }
    return str(std::move(out));
}

str urlencode(const List& query, const UrlencodeOptions& options) {
    if (query.size() && !query.at(0).is<Tuple>()) {
        throw TypeError("not a valid non-string sequence or mapping object");
    }
    std::string out;
    for (const AnyObject& item : query) {
        std::size_t n = 0;
        const AnyObject* key = nullptr;
        const AnyObject* value = nullptr;
        if (item.is<Tuple>()) {
            const Tuple& t = item.as<Tuple>();
            n = t.size();
            if (n == 2) {
                key = &t.at(0);
                value = &t.at(1);
            }
        } else if (item.is<List>()) {
            const List& l = item.as<List>();
            n = l.size();
            if (n == 2) {
                key = &l.at(0);
                value = &l.at(1);
            }
        } else {
            throw TypeError("cannot unpack non-iterable " + item.type_name() + " object");
        }
        if (n > 2) throw ValueError("too many values to unpack (expected 2, got " + std::to_string(n) + ")");
        if (n < 2) throw ValueError("not enough values to unpack (expected 2, got " + std::to_string(n) + ")");
        encode_item(out, *key, *value, options);
    }
    return str(std::move(out));
}

str urlencode(const std::vector<std::pair<str, str>>& query, const UrlencodeOptions& options) {
    std::string out;
    for (const auto& [k, v] : query) {
        append_pair(out, options.quote_via(k, options.safe, options.encoding, options.errors),
                    options.quote_via(v, options.safe, options.encoding, options.errors));
    }
    return str(std::move(out));
}

std::vector<std::pair<str, str>> parse_qsl_pairs(const str& qs_text, const ParseQsOptions& o) {
    const std::string& sep = o.separator.utf8_ref();
    if (sep.empty()) throw ValueError("Separator must be of type string or bytes.");
    const std::string& qs = qs_text.utf8_ref();
    std::vector<std::pair<str, str>> out;
    if (qs.empty()) return out;
    if (o.max_num_fields) {
        std::size_t fields = 1;
        for (std::size_t i = qs.find(sep); i != std::string::npos; i = qs.find(sep, i + sep.size())) ++fields;
        if (*o.max_num_fields < fields) throw ValueError("Max number of fields exceeded");
    }
    std::size_t start = 0;
    while (true) {
        const std::size_t end = qs.find(sep, start);
        const std::string_view field =
            std::string_view(qs).substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!field.empty() || o.strict_parsing) {
            const std::size_t eq = field.find('=');
            if (eq == std::string_view::npos && o.strict_parsing) {
                throw ValueError("bad query field: " + py_repr(field));
            }
            const std::string_view name = field.substr(0, eq);
            const std::string_view value = eq == std::string_view::npos ? std::string_view() : field.substr(eq + 1);
            if (!value.empty() || o.keep_blank_values) {
                out.emplace_back(unquote_plus(str(std::string(name)), o.encoding, o.errors),
                                 unquote_plus(str(std::string(value)), o.encoding, o.errors));
            }
        }
        if (end == std::string::npos) break;
        start = end + sep.size();
    }
    return out;
}

List parse_qsl(const str& qs, const ParseQsOptions& options) {
    List out;
    for (auto& [name, value] : parse_qsl_pairs(qs, options)) out.append(Tuple{std::move(name), std::move(value)});
    return out;
}

Dict parse_qs(const str& qs, const ParseQsOptions& options) {
    std::vector<std::pair<str, List>> groups;
    std::unordered_map<std::string, std::size_t> index;
    for (auto& [name, value] : parse_qsl_pairs(qs, options)) {
        const auto [it, inserted] = index.emplace(name.utf8_ref(), groups.size());
        if (inserted) groups.emplace_back(name, List());
        groups[it->second].second.append(std::move(value));
    }
    std::vector<Dict::storage_item> items;
    items.reserve(groups.size());
    for (auto& [name, values] : groups) items.emplace_back(ObjectKey(std::move(name)), AnyObject(std::move(values)));
    return Dict(std::move(items));
}

} // namespace pyish::urllib::parse
