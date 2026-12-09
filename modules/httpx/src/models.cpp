// httpx's models: Headers, Request, Response, Timeout, Limits, the status codes and the
// exceptions (httpx 0.29's _models.py, _config.py, _content.py, _status_codes.py and
// _exceptions.py).
#include <pyish/httpx.h>
#include <pyish/urllib/parse.h>

#include <json.h>

#include "models_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace pyish::httpx {

namespace {

namespace up = pyish::urllib::parse;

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

bool is_utf8(std::string_view s) {
    try {
        (void)str::decode(s, "utf-8", "strict");
        return true;
    } catch (const UnicodeError&) {
        return false;
    }
}

// Python's repr of a float or None, for Timeout and Limits.
std::string seconds_repr(const Seconds& s) {
    if (!s) return "None";
    return AnyObject(*s).__repr__().utf8();
}

Seconds override_value(double v) {
    if (std::isinf(v)) return std::nullopt;
    return v;
}

} // namespace

// ——— Text decoding ———

namespace detail {

// The canonical name of an encoding pyish can decode, or nullopt (Python's codecs.lookup).
std::optional<std::string> known_encoding(std::string_view name) {
    std::string n = ascii_lower(std::string(name));
    for (char& c : n) {
        if (c == '_' || c == ' ') c = '-';
    }
    static const std::unordered_map<std::string, std::string> aliases = {
        {"utf-8", "utf-8"}, {"utf8", "utf-8"}, {"u8", "utf-8"}, {"utf", "utf-8"}, {"cp65001", "utf-8"},
        {"ascii", "ascii"}, {"us-ascii", "ascii"}, {"646", "ascii"}, {"us", "ascii"}, {"ansi-x3.4-1968", "ascii"},
        {"latin-1", "latin-1"}, {"latin1", "latin-1"}, {"iso-8859-1", "latin-1"}, {"iso8859-1", "latin-1"},
        {"8859", "latin-1"}, {"cp819", "latin-1"}, {"l1", "latin-1"}, {"latin", "latin-1"},
        {"iso-ir-100", "latin-1"}, {"cp1252", "cp1252"}, {"windows-1252", "cp1252"},
    };
    auto it = aliases.find(n);
    if (it == aliases.end()) return std::nullopt;
    return it->second;
}

// Decodes with errors="replace". encoding must be one known_encoding accepts.
str decode_text(std::string_view bytes, std::string_view encoding) {
    const std::optional<std::string> name = known_encoding(encoding);
    if (name && *name == "cp1252") {
        static const char16_t high[32] = {0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
                                          0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD,
                                          0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
                                          0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178};
        std::string out;
        out.reserve(bytes.size());
        for (unsigned char c : bytes) {
            const std::uint32_t cp = c >= 0x80 && c < 0xA0 ? high[c - 0x80] : c;
            pyish::detail::append_utf8(cp, out);
        }
        return str(std::move(out));
    }
    return str::decode(bytes, name ? std::string_view(*name) : std::string_view("utf-8"), "replace");
}

// email.message's get_content_charset: the charset parameter of a Content-Type, lowercased.
std::optional<std::string> content_type_charset(std::string_view content_type) {
    // Parameters after the first ';', split at ';' outside quotes.
    std::size_t i = 0;
    bool quoted = false;
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    for (; i < content_type.size(); ++i) {
        const char c = content_type[i];
        if (c == '"') quoted = !quoted;
        else if (c == '\\' && quoted) ++i;
        else if (c == ';' && !quoted) {
            parts.push_back(content_type.substr(start, i - start));
            start = i + 1;
        }
    }
    parts.push_back(content_type.substr(std::min(start, content_type.size())));
    auto strip = [](std::string_view s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
        return s;
    };
    for (std::size_t k = 1; k < parts.size(); ++k) {
        std::string_view p = strip(parts[k]);
        const std::size_t eq = p.find('=');
        if (eq == std::string_view::npos) continue;
        if (ascii_lower(std::string(strip(p.substr(0, eq)))) != "charset") continue;
        std::string_view value = strip(p.substr(eq + 1));
        std::string out;
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
            value = value.substr(1, value.size() - 2);
            for (std::size_t j = 0; j < value.size(); ++j) {
                if (value[j] == '\\' && j + 1 < value.size()) ++j;
                out += value[j];
            }
        } else {
            out = std::string(value);
        }
        if (!is_ascii(out)) return std::nullopt;
        return ascii_lower(out);
    }
    return std::nullopt;
}

std::string json_body(const AnyObject& value) {
    // httpx: json.dumps(value, ensure_ascii=False, separators=(",", ":"), allow_nan=False).
    std::function<void(const AnyObject&)> check = [&](const AnyObject& v) {
        if (v.is<Float>()) {
            if (!std::isfinite(v.as<Float>().value())) {
                throw ValueError("Out of range float values are not JSON compliant: " + v.__repr__().utf8());
            }
        } else if (v.is<List>()) {
            for (const AnyObject& e : v.as<List>()) check(e);
        } else if (v.is<Tuple>()) {
            for (const AnyObject& e : v.as<Tuple>()) check(e);
        } else if (v.is<Dict>()) {
            const Dict& d = v.as<Dict>();
            for (std::size_t i = 0; i < d.size(); ++i) check(d.value_at(i));
        }
    };
    check(value);
    return json::dumps(value).utf8();
}

} // namespace detail

// ——— Headers ———

namespace {

std::string encode_header(const str& s, std::string_view encoding) {
    return s.encode(std::string(encoding), "strict");
}

} // namespace

Headers::Headers(std::initializer_list<std::pair<str, str>> headers) {
    for (const auto& [k, v] : headers) {
        std::string key = encode_header(k, "ascii");
        std::string lower = ascii_lower(key);
        list_.push_back({std::move(key), std::move(lower), encode_header(v, "ascii")});
    }
}

Headers::Headers(std::vector<std::pair<str, str>> headers) {
    for (const auto& [k, v] : headers) {
        std::string key = encode_header(k, "ascii");
        std::string lower = ascii_lower(key);
        list_.push_back({std::move(key), std::move(lower), encode_header(v, "ascii")});
    }
}

Headers::Headers(const Dict& headers) {
    for (std::size_t i = 0; i < headers.size(); ++i) {
        const AnyObject& k = headers.key_at(i).value();
        const AnyObject& v = headers.value_at(i);
        std::string key = k.is<Bytes>() ? detail::raw_bytes(k.as<Bytes>()) : encode_header(k.as<str>(), "ascii");
        std::string value;
        if (v.is<Bytes>()) value = detail::raw_bytes(v.as<Bytes>());
        else if (v.is<str>()) value = encode_header(v.as<str>(), "ascii");
        else throw TypeError("Header value must be str or bytes, not <class '" + v.type_name() + "'>");
        std::string lower = ascii_lower(key);
        list_.push_back({std::move(key), std::move(lower), std::move(value)});
    }
}

Headers::Headers(const List& pairs) {
    for (const AnyObject& item : pairs) {
        if (!item.is<Tuple>() || item.as<Tuple>().size() != 2) throw TypeError("Headers: expected (key, value) pairs");
        const Tuple& t = item.as<Tuple>();
        std::string key = t.at(0).is<Bytes>() ? detail::raw_bytes(t.at(0).as<Bytes>()) : encode_header(t.at(0).as<str>(), "ascii");
        std::string value = t.at(1).is<Bytes>() ? detail::raw_bytes(t.at(1).as<Bytes>()) : encode_header(t.at(1).as<str>(), "ascii");
        std::string lower = ascii_lower(key);
        list_.push_back({std::move(key), std::move(lower), std::move(value)});
    }
}

Headers Headers::from_raw(std::vector<std::pair<std::string, std::string>> raw) {
    Headers h;
    h.list_.reserve(raw.size());
    for (auto& [k, v] : raw) {
        std::string lower = ascii_lower(k);
        h.list_.push_back({std::move(k), std::move(lower), std::move(v)});
    }
    return h;
}

str Headers::encoding() const {
    if (!encoding_) {
        bool ascii = true, utf8 = true;
        for (const entry& e : list_) {
            ascii = ascii && is_ascii(e.raw_key) && is_ascii(e.value);
        }
        if (!ascii) {
            for (const entry& e : list_) utf8 = utf8 && is_utf8(e.raw_key) && is_utf8(e.value);
        }
        encoding_ = ascii ? "ascii" : utf8 ? "utf-8" : "iso-8859-1";
    }
    return str(*encoding_);
}

void Headers::set_encoding(const str& encoding) {
    encoding_ = encoding.utf8_ref();
    explicit_encoding_ = true;
}

std::string Headers::decode_(const std::string& bytes) const {
    const std::string enc = encoding().utf8_ref();
    if (enc == "ascii" || enc == "utf-8") return bytes;  // checked when the encoding was chosen
    return str::decode(bytes, enc == "iso-8859-1" ? "latin-1" : enc, "strict").utf8_ref();
}

std::vector<std::pair<Bytes, Bytes>> Headers::raw() const {
    std::vector<std::pair<Bytes, Bytes>> out;
    for (const entry& e : list_) out.emplace_back(Bytes(e.raw_key), Bytes(e.value));
    return out;
}

std::vector<str> Headers::keys() const {
    std::vector<str> out;
    std::vector<const std::string*> seen;
    for (const entry& e : list_) {
        if (std::none_of(seen.begin(), seen.end(), [&](const std::string* s) { return *s == e.key; })) {
            seen.push_back(&e.key);
            out.emplace_back(decode_(e.key));
        }
    }
    return out;
}

std::vector<std::pair<str, str>> Headers::items() const {
    std::vector<std::pair<std::string, std::string>> merged;
    for (const entry& e : list_) {
        auto it = std::find_if(merged.begin(), merged.end(), [&](const auto& m) { return m.first == e.key; });
        if (it == merged.end()) {
            merged.emplace_back(e.key, decode_(e.value));
        } else {
            it->second += ", " + decode_(e.value);
        }
    }
    std::vector<std::pair<str, str>> out;
    for (auto& [k, v] : merged) out.emplace_back(str(decode_(k)), str(std::move(v)));
    return out;
}

std::vector<str> Headers::values() const {
    std::vector<str> out;
    for (auto& [k, v] : items()) out.push_back(v);
    return out;
}

std::vector<std::pair<str, str>> Headers::multi_items() const {
    std::vector<std::pair<str, str>> out;
    for (const entry& e : list_) out.emplace_back(str(decode_(e.key)), str(decode_(e.value)));
    return out;
}

namespace {

std::string lookup_key(const Headers& h, const str& key) {
    return ascii_lower(key.lower().encode(h.encoding().utf8_ref() == "iso-8859-1" ? std::string("latin-1")
                                                                                   : h.encoding().utf8_ref(),
                                          "strict"));
}

} // namespace

std::optional<str> Headers::get(const str& key) const {
    const std::string k = lookup_key(*this, key);
    std::string out;
    bool found = false;
    for (const entry& e : list_) {
        if (e.key == k) {
            if (found) out += ", ";
            out += decode_(e.value);
            found = true;
        }
    }
    if (!found) return std::nullopt;
    return str(std::move(out));
}

str Headers::get(const str& key, const str& default_value) const {
    std::optional<str> v = get(key);
    return v ? *v : default_value;
}

std::vector<str> Headers::get_list(const str& key, bool split_commas) const {
    const std::string k = lookup_key(*this, key);
    std::vector<str> values;
    for (const entry& e : list_) {
        if (e.key == k) values.emplace_back(decode_(e.value));
    }
    if (!split_commas) return values;
    std::vector<str> out;
    for (const str& v : values) {
        for (const str& part : v.split(str(","))) out.push_back(part.strip());
    }
    return out;
}

str Headers::operator[](const str& key) const {
    std::optional<str> v = get(key);
    if (!v) throw KeyError(key.__repr__().utf8());
    return *v;
}

void Headers::set(const str& key, const str& value) {
    const std::string enc = encoding_ ? (*encoding_ == "iso-8859-1" ? std::string("latin-1") : *encoding_) : "utf-8";
    std::string set_key = key.encode(enc, "strict");
    std::string set_value = value.encode(enc, "strict");
    std::string lower = ascii_lower(set_key);
    std::size_t first = list_.size();
    for (std::size_t i = 0; i < list_.size();) {
        if (list_[i].key == lower) {
            if (first == list_.size()) {
                first = i;
                ++i;
            } else {
                list_.erase(list_.begin() + static_cast<std::ptrdiff_t>(i));
            }
        } else {
            ++i;
        }
    }
    if (first < list_.size()) {
        list_[first] = {std::move(set_key), std::move(lower), std::move(set_value)};
    } else {
        list_.push_back({std::move(set_key), std::move(lower), std::move(set_value)});
    }
}

void Headers::__delitem__(const str& key) {
    const std::string k = lookup_key(*this, key);
    const std::size_t before = list_.size();
    std::erase_if(list_, [&](const entry& e) { return e.key == k; });
    if (list_.size() == before) throw KeyError(key.__repr__().utf8());
}

bool Headers::contains(const str& key) const {
    const std::string k = lookup_key(*this, key);
    return std::any_of(list_.begin(), list_.end(), [&](const entry& e) { return e.key == k; });
}

std::optional<str> Headers::pop(const str& key) {
    std::optional<str> v = get(key);
    if (v) __delitem__(key);
    return v;
}

str Headers::setdefault(const str& key, const str& value) {
    if (std::optional<str> v = get(key)) return *v;
    set(key, value);
    return value;
}

void Headers::update(const Headers& headers) {
    for (const str& k : headers.keys()) {
        if (contains(k)) pop(k);
    }
    list_.insert(list_.end(), headers.list_.begin(), headers.list_.end());
}

bool Headers::__eq__(const Headers& other) const {
    std::vector<std::pair<std::string, std::string>> a, b;
    for (const entry& e : list_) a.emplace_back(e.key, e.value);
    for (const entry& e : other.list_) b.emplace_back(e.key, e.value);
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    return a == b;
}

str Headers::__repr__() const {
    std::vector<std::pair<str, str>> items = multi_items();
    for (auto& [k, v] : items) {
        const std::string lower = ascii_lower(k.utf8_ref());
        if (lower == "authorization" || lower == "proxy-authorization") v = str("[secure]");
    }
    // dict(as_list): the last value of a repeated key wins, in the first key's place.
    std::vector<std::pair<std::string, std::string>> as_dict;
    for (const auto& [k, v] : items) {
        auto it = std::find_if(as_dict.begin(), as_dict.end(), [&](const auto& d) { return d.first == k.utf8_ref(); });
        if (it == as_dict.end()) as_dict.emplace_back(k.utf8_ref(), v.utf8_ref());
        else it->second = v.utf8_ref();
    }
    const std::string enc = encoding().utf8_ref();
    auto q = [](const std::string& s) { return str(s).__repr__().utf8(); };
    const std::string encoding_str = enc != "ascii" ? ", encoding=" + q(enc) : "";
    std::string out = "Headers(";
    if (as_dict.size() == items.size()) {
        out += "{";
        for (std::size_t i = 0; i < as_dict.size(); ++i) {
            if (i) out += ", ";
            out += q(as_dict[i].first) + ": " + q(as_dict[i].second);
        }
        out += "}";
    } else {
        out += "[";
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (i) out += ", ";
            out += "(" + q(items[i].first.utf8_ref()) + ", " + q(items[i].second.utf8_ref()) + ")";
        }
        out += "]";
    }
    return str(out + encoding_str + ")");
}

// ——— Timeout and Limits ———

Timeout::Timeout(Seconds timeout, const Overrides& o)
    : connect(o.connect ? override_value(*o.connect) : timeout),
      read(o.read ? override_value(*o.read) : timeout),
      write(o.write ? override_value(*o.write) : timeout),
      pool(o.pool ? override_value(*o.pool) : timeout) {}

Timeout::Timeout(Seconds c, Seconds r, Seconds w, Seconds p) : connect(c), read(r), write(w), pool(p) {}

str Timeout::__repr__() const {
    if (connect == read && read == write && write == pool) return str("Timeout(timeout=" + seconds_repr(connect) + ")");
    return str("Timeout(connect=" + seconds_repr(connect) + ", read=" + seconds_repr(read) + ", write=" +
               seconds_repr(write) + ", pool=" + seconds_repr(pool) + ")");
}

bool Timeout::__eq__(const Timeout& o) const {
    return connect == o.connect && read == o.read && write == o.write && pool == o.pool;
}

str Limits::__repr__() const {
    auto opt = [](const std::optional<int>& v) { return v ? std::to_string(*v) : std::string("None"); };
    return str("Limits(max_connections=" + opt(max_connections) + ", max_keepalive_connections=" +
               opt(max_keepalive_connections) + ", keepalive_expiry=" + seconds_repr(keepalive_expiry) + ")");
}

// ——— Request ———

namespace detail {

// encode_request: the body and the headers it implies.
std::pair<std::string, std::vector<std::pair<std::string, std::string>>> encode_request(
    const std::optional<Content>& content, const Dict& data, const std::optional<AnyObject>& json) {
    std::vector<std::pair<std::string, std::string>> headers;
    if (content) {
        const std::string& body = content->bytes();
        if (!body.empty()) headers.emplace_back("Content-Length", std::to_string(body.size()));
        return {body, std::move(headers)};
    }
    if (data.size()) {
        std::vector<std::pair<str, str>> plain;
        for (std::size_t i = 0; i < data.size(); ++i) {
            const str key = data.key_at(i).value().__str__();
            const AnyObject& value = data.value_at(i);
            auto add = [&](const AnyObject& v) {
                if (v.is<Bool>()) plain.emplace_back(key, str(v.as<Bool>().value() ? "true" : "false"));
                else if (v.is<NoneType>()) plain.emplace_back(key, str());
                else if (v.is<str>()) plain.emplace_back(key, v.as<str>());
                else plain.emplace_back(key, v.__str__());
            };
            if (value.is<List>()) {
                for (const AnyObject& v : value.as<List>()) add(v);
            } else if (value.is<Tuple>()) {
                for (const AnyObject& v : value.as<Tuple>()) add(v);
            } else {
                add(value);
            }
        }
        std::string body = up::urlencode(plain).utf8_ref();
        headers.emplace_back("Content-Length", std::to_string(body.size()));
        headers.emplace_back("Content-Type", "application/x-www-form-urlencoded");
        return {std::move(body), std::move(headers)};
    }
    if (json) {
        std::string body = json_body(*json);
        headers.emplace_back("Content-Length", std::to_string(body.size()));
        headers.emplace_back("Content-Type", "application/json");
        return {std::move(body), std::move(headers)};
    }
    return {std::string(), std::move(headers)};
}

std::string cookie_header(const std::vector<std::pair<str, str>>& cookies) {
    std::string out;
    for (const auto& [k, v] : cookies) {
        if (!out.empty()) out += "; ";
        out += k.utf8_ref() + "=" + v.utf8_ref();
    }
    return out;
}

} // namespace detail

Request::Request(const str& m, const URL& u, const RequestArgs& args)
    : method(m.upper()), url(args.params ? URL(u, {.params = &*args.params}) : u), headers(args.headers) {
    if (!args.cookies.empty()) headers.set(str("Cookie"), str(detail::cookie_header(args.cookies)));
    auto [body, defaults] = detail::encode_request(args.content, args.data, args.json);
    // _prepare: the body's headers as defaults, then Host and an empty Content-Length first.
    for (auto& [k, v] : defaults) {
        if (ascii_lower(k) == "transfer-encoding" && headers.contains(str("Content-Length"))) continue;
        headers.setdefault(str(k), str(v));
    }
    std::vector<std::pair<std::string, std::string>> raw;
    const bool has_host = headers.contains(str("Host"));
    const bool has_length = headers.contains(str("Content-Length")) || headers.contains(str("Transfer-Encoding"));
    if (!has_host && !url.raw_host().data().empty()) raw.emplace_back("Host", detail::raw_bytes(url.netloc()));
    if (!has_length && (method == str("POST") || method == str("PUT") || method == str("PATCH"))) {
        raw.emplace_back("Content-Length", "0");
    }
    if (!raw.empty()) {
        for (const auto& e : headers.entries()) raw.emplace_back(e.raw_key, e.value);
        headers = Headers::from_raw(std::move(raw));
    }
    content_ = Bytes(std::move(body));
}

str Request::__repr__() const {
    return str("<Request(" + method.__repr__().utf8() + ", " + str(url.text()).__repr__().utf8() + ")>");
}

// ——— Status codes ———

str get_reason_phrase(int code) {
    static const std::unordered_map<int, const char*> phrases = {
        {100, "Continue"}, {101, "Switching Protocols"}, {102, "Processing"}, {103, "Early Hints"}, {200, "OK"},
        {201, "Created"}, {202, "Accepted"}, {203, "Non-Authoritative Information"}, {204, "No Content"},
        {205, "Reset Content"}, {206, "Partial Content"}, {207, "Multi-Status"}, {208, "Already Reported"},
        {226, "IM Used"}, {300, "Multiple Choices"}, {301, "Moved Permanently"}, {302, "Found"},
        {303, "See Other"}, {304, "Not Modified"}, {305, "Use Proxy"}, {307, "Temporary Redirect"},
        {308, "Permanent Redirect"}, {400, "Bad Request"}, {401, "Unauthorized"}, {402, "Payment Required"},
        {403, "Forbidden"}, {404, "Not Found"}, {405, "Method Not Allowed"}, {406, "Not Acceptable"},
        {407, "Proxy Authentication Required"}, {408, "Request Timeout"}, {409, "Conflict"}, {410, "Gone"},
        {411, "Length Required"}, {412, "Precondition Failed"}, {413, "Request Entity Too Large"},
        {414, "Request-URI Too Long"}, {415, "Unsupported Media Type"}, {416, "Requested Range Not Satisfiable"},
        {417, "Expectation Failed"}, {418, "I'm a teapot"}, {421, "Misdirected Request"},
        {422, "Unprocessable Entity"}, {423, "Locked"}, {424, "Failed Dependency"}, {425, "Too Early"},
        {426, "Upgrade Required"}, {428, "Precondition Required"}, {429, "Too Many Requests"},
        {431, "Request Header Fields Too Large"}, {451, "Unavailable For Legal Reasons"},
        {500, "Internal Server Error"}, {501, "Not Implemented"}, {502, "Bad Gateway"},
        {503, "Service Unavailable"}, {504, "Gateway Timeout"}, {505, "HTTP Version Not Supported"},
        {506, "Variant Also Negotiates"}, {507, "Insufficient Storage"}, {508, "Loop Detected"},
        {510, "Not Extended"}, {511, "Network Authentication Required"},
    };
    auto it = phrases.find(code);
    return str(it == phrases.end() ? "" : it->second);
}

// ——— Response ———

Response::Response(int status_code, const ResponseArgs& args) : s_(std::make_shared<state>()) {
    s_->status_code = status_code;
    s_->headers = args.headers;
    if (args.request) s_->request = *args.request;
    std::string body;
    std::vector<std::pair<std::string, std::string>> defaults;
    if (args.content) {
        body = args.content->bytes();
        if (!body.empty()) defaults.emplace_back("Content-Length", std::to_string(body.size()));
    } else if (args.text) {
        body = args.text->utf8_ref();
        defaults = {{"Content-Length", std::to_string(body.size())}, {"Content-Type", "text/plain; charset=utf-8"}};
    } else if (args.html) {
        body = args.html->utf8_ref();
        defaults = {{"Content-Length", std::to_string(body.size())}, {"Content-Type", "text/html; charset=utf-8"}};
    } else if (args.json) {
        body = detail::json_body(*args.json);
        defaults = {{"Content-Length", std::to_string(body.size())}, {"Content-Type", "application/json"}};
    }
    for (auto& [k, v] : defaults) s_->headers.setdefault(str(k), str(v));
    s_->content = Bytes(std::move(body));
    s_->num_bytes_downloaded = 0;
}

int Response::status_code() const noexcept { return s_->status_code; }
const Headers& Response::headers() const noexcept { return s_->headers; }
Headers& Response::headers() noexcept { return s_->headers; }
str Response::http_version() const { return str(s_->http_version); }

str Response::reason_phrase() const {
    if (s_->reason_phrase) return str(*s_->reason_phrase);
    return get_reason_phrase(s_->status_code);
}

const Request& Response::request() const {
    if (!s_->request) throw RuntimeError("The request instance has not been set on this response.");
    return *s_->request;
}

const URL& Response::url() const { return request().url; }
const std::vector<Response>& Response::history() const noexcept { return s_->history; }
const std::optional<Request>& Response::next_request() const noexcept { return s_->next_request; }
const Bytes& Response::content() const { return s_->content; }

std::optional<str> Response::charset_encoding() const {
    std::optional<str> content_type = s_->headers.get(str("Content-Type"));
    if (!content_type) return std::nullopt;
    std::optional<std::string> charset = detail::content_type_charset(content_type->utf8_ref());
    if (!charset) return std::nullopt;
    return str(*charset);
}

std::optional<str> Response::encoding() const {
    if (!s_->encoding) {
        std::optional<str> charset = charset_encoding();
        if (charset && detail::known_encoding(charset->utf8_ref())) {
            s_->encoding = charset->utf8_ref();
        } else {
            s_->encoding = s_->default_encoding;
        }
    }
    return str(*s_->encoding);
}

void Response::set_encoding(const str& encoding) {
    if (s_->text) throw ValueError("Setting encoding after `text` has been accessed is not allowed.");
    s_->encoding = encoding.utf8_ref();
}

str Response::text() const {
    if (!s_->text) {
        const auto& data = s_->content.data();
        if (data.empty()) {
            s_->text = str();
        } else {
            const std::string_view bytes(reinterpret_cast<const char*>(data.data()), data.size());
            s_->text = detail::decode_text(bytes, encoding()->utf8_ref());
        }
    }
    return *s_->text;
}

AnyObject Response::json() const {
    std::string body = detail::raw_bytes(s_->content);
    if (body.rfind("\xEF\xBB\xBF", 0) == 0) body.erase(0, 3);  // json.loads skips a UTF-8 BOM
    return json::loads(body);
}

Dict Response::links() const {
    Dict out;
    std::optional<str> header = s_->headers.get(str("link"));
    if (!header) return out;
    // httpx's _parse_header_links.
    const std::string replace_chars = " '\"";
    auto strip = [&](std::string s, const std::string& chars) {
        const std::size_t a = s.find_first_not_of(chars);
        if (a == std::string::npos) return std::string();
        const std::size_t b = s.find_last_not_of(chars);
        return s.substr(a, b - a + 1);
    };
    std::string value = strip(header->utf8_ref(), replace_chars);
    if (value.empty()) return out;
    // re.split(", *<", value)
    std::vector<std::string> links;
    std::size_t start = 0;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] != ',') continue;
        std::size_t j = i + 1;
        while (j < value.size() && value[j] == ' ') ++j;
        if (j < value.size() && value[j] == '<') {
            links.push_back(value.substr(start, i - start));
            start = j + 1;
            i = j;
        }
    }
    links.push_back(value.substr(start));
    for (const std::string& val : links) {
        const std::size_t semi = val.find(';');
        const std::string url = semi == std::string::npos ? val : val.substr(0, semi);
        const std::string params = semi == std::string::npos ? std::string() : val.substr(semi + 1);
        Dict link;
        link.set(str("url"), str(strip(url, "<> '\"")));
        std::size_t p = 0;
        while (true) {
            const std::size_t next = params.find(';', p);
            const std::string param = params.substr(p, next == std::string::npos ? std::string::npos : next - p);
            const std::size_t eq = param.find('=');
            if (eq == std::string::npos || param.find('=', eq + 1) != std::string::npos) break;
            link.set(str(strip(param.substr(0, eq), replace_chars)), str(strip(param.substr(eq + 1), replace_chars)));
            if (next == std::string::npos) break;
            p = next + 1;
        }
        AnyObject key = link.contains(str("rel")) && link.at(str("rel")).as<str>().__bool__() ? link.at(str("rel"))
                                                                                              : link.at(str("url"));
        out.set(key, link);
    }
    return out;
}

std::size_t Response::num_bytes_downloaded() const noexcept { return s_->num_bytes_downloaded; }

std::chrono::duration<double> Response::elapsed() const {
    if (!s_->elapsed) {
        throw RuntimeError("'.elapsed' may only be accessed after the response has been read or closed.");
    }
    return *s_->elapsed;
}

bool Response::is_informational() const noexcept { return s_->status_code >= 100 && s_->status_code <= 199; }
bool Response::is_success() const noexcept { return s_->status_code >= 200 && s_->status_code <= 299; }
bool Response::is_redirect() const noexcept {
    const int c = s_->status_code;
    return c == 301 || c == 302 || c == 303 || c == 307 || c == 308;
}
bool Response::is_client_error() const noexcept { return s_->status_code >= 400 && s_->status_code <= 499; }
bool Response::is_server_error() const noexcept { return s_->status_code >= 500 && s_->status_code <= 599; }
bool Response::is_error() const noexcept { return s_->status_code >= 400 && s_->status_code <= 599; }

bool Response::has_redirect_location() const {
    return is_redirect() && s_->headers.contains(str("Location"));
}

const Response& Response::raise_for_status() const {
    if (!s_->request) {
        throw RuntimeError("Cannot call `raise_for_status` as the request instance has not been set on this response.");
    }
    if (is_success()) return *this;
    static const std::unordered_map<int, const char*> types = {
        {1, "Informational response"}, {3, "Redirect response"}, {4, "Client error"}, {5, "Server error"}};
    auto it = types.find(s_->status_code / 100);
    const std::string error_type = it == types.end() ? "Invalid status code" : it->second;
    const std::string code = std::to_string(s_->status_code);
    std::string message = error_type + " '" + code + " " + reason_phrase().utf8_ref() + "' for url '" +
        s_->request->url.text() + "'\n";
    if (has_redirect_location()) message += "Redirect location: '" + s_->headers[str("location")].utf8_ref() + "'\n";
    message += "For more information check: https://developer.mozilla.org/en-US/docs/Web/HTTP/Status/" + code;
    throw HTTPStatusError(message, *s_->request, *this);
}

std::vector<Bytes> Response::iter_bytes(std::optional<std::size_t> chunk_size) const {
    const std::string data = detail::raw_bytes(s_->content);
    std::vector<Bytes> out;
    const std::size_t size = std::max<std::size_t>(chunk_size.value_or(data.size()), 1);
    for (std::size_t i = 0; i < data.size(); i += size) out.emplace_back(data.substr(i, size));
    return out;
}

std::vector<str> Response::iter_lines() const {
    return text().splitlines();
}

str Response::__repr__() const {
    return str("<Response [" + std::to_string(s_->status_code) + " " + reason_phrase().utf8_ref() + "]>");
}

// ——— Exceptions ———

HTTPError::HTTPError(const std::string& message) : Exception(message) {}

const Request& HTTPError::request() const {
    if (!request_) throw RuntimeError("The .request property has not been set.");
    return *request_;
}

void HTTPError::set_request(const Request& request) {
    request_ = std::make_shared<const Request>(request);
}

RequestError::RequestError(const std::string& message, const Request* request) : HTTPError(message) {
    if (request) request_ = std::make_shared<const Request>(*request);
}

HTTPStatusError::HTTPStatusError(const std::string& message, const Request& request, const Response& response)
    : HTTPError(message), response_(response) {
    request_ = std::make_shared<const Request>(request);
}

InvalidURL::InvalidURL(const std::string& message) : Exception(message) {}
StreamError::StreamError(const std::string& message) : RuntimeError(message) {}

} // namespace pyish::httpx
