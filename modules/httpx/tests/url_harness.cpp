// Runs pyish's httpx.URL and QueryParams for check_urls.py. Reads "<op>\t<hex arg>..." lines
// and prints the hex of one result line per case ("EXC:<type>: <message>" for an error).
#include <pyish/httpx.h>
#include <pyish/urllib/parse.h>

#include <cstdio>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

using namespace pyish;

namespace {

std::string unhex(const std::string& text) {
    std::string out;
    for (std::size_t i = 0; i + 1 < text.size(); i += 2) out.push_back(static_cast<char>(std::stoi(text.substr(i, 2), nullptr, 16)));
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

std::string r(const str& s) { return urllib::parse::detail::python_repr(s.utf8_ref()); }

std::string rb(const Bytes& b) {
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
        } else if (c < 0x20 || c >= 0x7F) {
            std::snprintf(buf, sizeof buf, "\\x%02x", c);
            out += buf;
        } else {
            out += static_cast<char>(c);
        }
    }
    return out + quote;
}

std::string guard(const std::function<std::string()>& fn) {
    try {
        return fn();
    } catch (const httpx::InvalidURL& e) {
        return std::string("EXC:InvalidURL: ") + e.what();
    } catch (const UnicodeError& e) {
        return std::string("EXC:UnicodeError: ") + e.what();
    } catch (const ValueError& e) {
        return std::string("EXC:ValueError: ") + e.what();
    }
}

// Python's repr of the URL: its text, with the password shown as [secure].
std::string url_repr(const httpx::URL& u) {
    std::string text = u.text();
    const std::string userinfo = httpx::detail::raw_bytes(u.userinfo());
    const std::size_t colon = userinfo.find(':');
    if (colon != std::string::npos) {
        const std::size_t at = text.find("//" + userinfo + "@");
        if (at != std::string::npos) text.replace(at + 2, userinfo.size(), userinfo.substr(0, colon) + ":[secure]");
    }
    return "URL(" + urllib::parse::detail::python_repr(text) + ")";
}

std::string describe(const httpx::URL& u) {
    std::string out = url_repr(u);
    out += " str=" + r(u.__str__());
    out += " scheme=" + r(u.scheme());
    out += " userinfo=" + rb(u.userinfo());
    out += " username=" + guard([&] { return r(u.username()); });
    out += " password=" + guard([&] { return r(u.password()); });
    out += " host=" + guard([&] { return r(u.host()); });
    out += " raw_host=" + rb(u.raw_host());
    out += " port=" + (u.port() ? std::to_string(*u.port()) : std::string("None"));
    out += " netloc=" + rb(u.netloc());
    out += " path=" + r(u.path());
    out += " query=" + rb(u.query());
    out += " raw_path=" + rb(u.raw_path());
    out += " fragment=" + r(u.fragment());
    out += " absolute=" + std::string(u.is_absolute_url() ? "True" : "False");
    out += " params=QueryParams(" + r(u.params().__str__()) + ")";
    return out;
}

std::string run(const std::string& op, const std::vector<std::string>& a) {
    if (op == "url") return describe(httpx::URL(str(a.at(0))));
    if (op == "join") return describe(httpx::URL(str(a.at(0))).join(httpx::URL(str(a.at(1)))));
    if (op == "copy") {
        const httpx::URL base(str(a.at(0)));
        const std::string& key = a.at(1);
        const str value(a.at(2));
        httpx::URL::Parts parts;
        if (key == "scheme") parts.scheme = value;
        else if (key == "host") parts.host = value;
        else if (key == "path") parts.path = value;
        else if (key == "query") parts.query = value;
        else if (key == "raw_path") parts.raw_path = value;
        else if (key == "fragment") parts.fragment = value;
        else if (key == "username") parts.username = value;
        else if (key == "password") parts.password = value;
        else if (key == "netloc") parts.netloc = value;
        else if (key == "port") parts.port = std::stoi(a.at(2));
        return describe(base.copy_with(parts));
    }
    if (op == "params") {
        const httpx::QueryParams q(str(a.at(0)));
        std::string out = "QueryParams(" + r(q.__str__()) + ") len=" + std::to_string(q.size());
        for (const auto& [k, v] : q.multi_items()) out += " " + r(k) + "=" + r(v);
        out += " merged=QueryParams(" + r(q.merge(httpx::QueryParams(str(a.at(1)))).__str__()) + ")";
        return out;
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
        std::vector<std::string> args;
        for (std::size_t k = 1; k < fields.size(); ++k) args.push_back(unhex(fields[k]));
        std::cout << hex(guard([&] { return run(fields[0], args); })) << '\n';
    }
}
