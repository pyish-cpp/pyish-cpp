// Runs pyish's urllib.parse for check_parse.py. Reads lines "<op>\t<hex arg>\t..." from stdin
// and prints one line per case: the hex of the result's text, or "EXC:<type>: <message>".
#include <pyish/urllib/parse.h>

#include <cstdio>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

using namespace pyish;
namespace up = pyish::urllib::parse;

namespace {

std::string unhex(const std::string& text) {
    std::string out;
    for (std::size_t i = 0; i + 1 < text.size(); i += 2) {
        out.push_back(static_cast<char>(std::stoi(text.substr(i, 2), nullptr, 16)));
    }
    return out;
}

std::string hex(const std::string& bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (unsigned char c : bytes) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

std::string r(const str& s) {
    return up::detail::python_repr(s.utf8_ref());
}

std::string r(const Bytes& b) {
    // Python's bytes repr.
    bool has_single = false, has_double = false;
    for (std::uint8_t c : b.data()) {
        has_single |= c == '\'';
        has_double |= c == '"';
    }
    const char quote = has_single && !has_double ? '"' : '\'';
    std::string out = "b";
    out += quote;
    char buf[8];
    for (std::uint8_t c : b.data()) {
        if (c == static_cast<std::uint8_t>(quote) || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c == '\t') {
            out += "\\t";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c < 0x20 || c >= 0x7F) {
            std::snprintf(buf, sizeof buf, "\\x%02x", c);
            out += buf;
        } else {
            out += static_cast<char>(c);
        }
    }
    return out + quote;
}

std::string opt(const std::optional<str>& s) {
    return s ? r(*s) : "None";
}

std::string opt(const std::optional<int>& v) {
    return v ? std::to_string(*v) : "None";
}

template<typename R>
std::string attrs(const R& res) {
    std::string out;
    auto add = [&](const char* name, const std::function<std::string()>& fn) {
        out += std::string(" ") + name + "=";
        try {
            out += fn();
        } catch (const ValueError& e) {
            out += std::string("EXC:ValueError: ") + e.what();
        }
    };
    add("username", [&] { return opt(res.username()); });
    add("password", [&] { return opt(res.password()); });
    add("hostname", [&] { return opt(res.hostname()); });
    add("port", [&] { return opt(res.port()); });
    add("geturl", [&] { return r(res.geturl()); });
    return out;
}

std::string run(const std::string& op, const std::vector<std::string>& a) {
    auto s = [&](std::size_t i) { return str(a.at(i)); };
    if (op == "urlsplit") {
        const up::SplitResult res = up::urlsplit(s(0), s(1), a.at(2) == "1");
        return "SplitResult(scheme=" + r(res.scheme) + ", netloc=" + r(res.netloc) + ", path=" + r(res.path) +
            ", query=" + r(res.query) + ", fragment=" + r(res.fragment) + ")" + attrs(res);
    }
    if (op == "urlparse") {
        const up::ParseResult res = up::urlparse(s(0), s(1), a.at(2) == "1");
        return "ParseResult(scheme=" + r(res.scheme) + ", netloc=" + r(res.netloc) + ", path=" + r(res.path) +
            ", params=" + r(res.params) + ", query=" + r(res.query) + ", fragment=" + r(res.fragment) + ")" + attrs(res);
    }
    if (op == "urlunsplit") return r(up::urlunsplit({s(0), s(1), s(2), s(3), s(4)}));
    if (op == "urlunparse") return r(up::urlunparse({s(0), s(1), s(2), s(3), s(4), s(5)}));
    if (op == "urljoin") return r(up::urljoin(s(0), s(1), a.at(2) == "1"));
    if (op == "urldefrag") return [&] {
        const up::DefragResult d = up::urldefrag(s(0));
        return "DefragResult(url=" + r(d.url) + ", fragment=" + r(d.fragment) + ")";
    }();
    if (op == "quote") return r(up::quote(s(0), s(1)));
    if (op == "quote_plus") return r(up::quote_plus(s(0), s(1)));
    if (op == "quote_bytes") return r(up::quote(Bytes(a.at(0)), s(1)));
    if (op == "unquote") return r(up::unquote(s(0)));
    if (op == "unquote_plus") return r(up::unquote_plus(s(0)));
    if (op == "unquote_to_bytes") return r(up::unquote_to_bytes(s(0)));
    if (op == "parse_qsl") {
        up::ParseQsOptions o;
        o.keep_blank_values = a.at(1) == "1";
        o.strict_parsing = a.at(2) == "1";
        o.separator = s(3);
        std::string out = "[";
        for (const auto& [name, value] : up::parse_qsl_pairs(s(0), o)) {
            if (out.size() > 1) out += ", ";
            out += "(" + r(name) + ", " + r(value) + ")";
        }
        return out + "]";
    }
    if (op == "parse_qs") {
        up::ParseQsOptions o;
        o.keep_blank_values = a.at(1) == "1";
        const Dict d = up::parse_qs(s(0), o);
        std::string out = "{";
        for (std::size_t i = 0; i < d.size(); ++i) {
            if (i) out += ", ";
            out += r(d.key_at(i).value().as<str>()) + ": [";
            const List& values = d.value_at(i).as<List>();
            for (std::size_t k = 0; k < values.size(); ++k) out += (k ? ", " : "") + r(values.at(k).as<str>());
            out += "]";
        }
        return out + "}";
    }
    if (op == "urlencode") {
        // Pairs of arguments; values "#n" are the int n.
        List pairs;
        for (std::size_t i = 0; i + 1 < a.size(); i += 2) {
            const std::string& v = a[i + 1];
            if (!v.empty() && v[0] == '#') {
                pairs.append(Tuple{str(a[i]), Int(std::stoll(v.substr(1)))});
            } else {
                pairs.append(Tuple{str(a[i]), str(v)});
            }
        }
        return r(up::urlencode(pairs));
    }
    if (op == "urlencode_doseq") {
        Dict d;
        List values;
        for (std::size_t i = 1; i < a.size(); ++i) values.append(str(a[i]));
        d.set(str(a.at(0)), values);
        d.set(str("one"), str("x y"));
        return r(up::urlencode(d, {.doseq = true})) + " " +
            r(up::urlencode(d, {.doseq = true, .safe = str("/"), .quote_via = &up::quote}));
    }
    if (op == "ip") {
        return std::string(up::detail::is_ipv4_address(a.at(0)) ? "4" : "-") +
            (up::detail::is_ipv6_address(a.at(0)) ? "6" : "-");
    }
    return "unknown op " + op;
}

} // namespace

int main() {
    std::string line;
    while (std::getline(std::cin, line)) {
        std::vector<std::string> fields;
        std::size_t i = 0;
        while (true) {
            const std::size_t tab = line.find('\t', i);
            fields.push_back(line.substr(i, tab == std::string::npos ? std::string::npos : tab - i));
            if (tab == std::string::npos) break;
            i = tab + 1;
        }
        const std::string op = fields[0];
        std::vector<std::string> args;
        for (std::size_t k = 1; k < fields.size(); ++k) args.push_back(unhex(fields[k]));
        std::string out;
        try {
            out = run(op, args);
        } catch (const ValueError& e) {
            out = std::string("EXC:ValueError: ") + e.what();
        } catch (const TypeError& e) {
            out = std::string("EXC:TypeError: ") + e.what();
        }
        std::cout << hex(out) << '\n';
    }
}
