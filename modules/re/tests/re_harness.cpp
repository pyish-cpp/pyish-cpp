// Reads re operations from stdin (one per line, from check_re.py) and prints each result in
// the canonical form check_re.py also computes with CPython's re.
//
// Line: op <TAB> kind (s|b) <TAB> flags <TAB> pattern hex <TAB> string hex <TAB> a <TAB> b <TAB> repl hex
// (a and b are pos/endpos, count or maxsplit; "-" for the default).

#include <pyish/re.h>

#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

using namespace pyish;

namespace {

std::string unhex(const std::string& h) {
    std::string out;
    out.reserve(h.size() / 2);
    for (std::size_t i = 0; i + 1 < h.size(); i += 2) {
        out += static_cast<char>(std::stoi(h.substr(i, 2), nullptr, 16));
    }
    return out;
}

std::string hex(const std::string& bytes) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (unsigned char c : bytes) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

std::string enc(const AnyObject& v) {
    if (v.is<NoneType>()) return "N";
    if (v.is<Bool>()) return v.as<Bool>().__bool__() ? "i1" : "i0";
    if (v.is<Int>()) return "i" + v.as<Int>().__str__().utf8();
    if (v.is<str>()) return "s" + hex(v.as<str>().utf8_ref());
    if (v.is<Bytes>()) {
        const auto& d = v.as<Bytes>().data();
        return "b" + hex(std::string(d.begin(), d.end()));
    }
    auto seq = [](const auto& items) {
        std::string out = "[";
        bool first = true;
        for (const AnyObject& item : items) {
            if (!first) out += ',';
            first = false;
            out += enc(item);
        }
        return out + "]";
    };
    if (v.is<List>()) return seq(v.as<List>());
    if (v.is<Tuple>()) return seq(v.as<Tuple>());
    return "?" + v.type_name();
}

std::string enc_match(const re::Match& m) {
    if (!m) return "N";
    std::string out = "M";
    const std::size_t groups = m.re().groups();
    for (std::size_t g = 0; g <= groups; ++g) {
        out += std::to_string(m.start(static_cast<std::ptrdiff_t>(g))) + ":" +
               std::to_string(m.end(static_cast<std::ptrdiff_t>(g))) + ",";
    }
    out += ";" + enc(m.lastindex()) + ";" + enc(m.lastgroup()) + ";" + enc(AnyObject(m.groups())) + ";" +
           enc(m.group()) + ";" + std::to_string(m.pos()) + ":" + std::to_string(m.endpos());
    return out;
}

std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (true) {
        const std::size_t tab = line.find('\t', start);
        out.push_back(line.substr(start, tab - start));
        if (tab == std::string::npos) break;
        start = tab + 1;
    }
    return out;
}

template<typename S>
std::string run(const std::string& op, const re::Pattern& p, const S& subject, const std::string& a,
                const std::string& b, const S& repl) {
    const bool has_a = a != "-";
    const bool has_b = b != "-";
    const std::ptrdiff_t av = has_a ? std::stoll(a) : 0;
    const std::ptrdiff_t bv = has_b ? std::stoll(b) : re::maxsize;
    if (op == "search") return enc_match(p.search(subject, av, bv));
    if (op == "match") return enc_match(p.match(subject, av, bv));
    if (op == "fullmatch") return enc_match(p.fullmatch(subject, av, bv));
    if (op == "findall") return enc(AnyObject(p.findall(subject, av, bv)));
    if (op == "finditer") {
        std::string out = "[";
        bool first = true;
        for (const re::Match& m : p.finditer(subject, av, bv)) {
            if (!first) out += ',';
            first = false;
            out += enc_match(m);
        }
        return out + "]";
    }
    if (op == "spans") {
        std::string out = "[";
        bool first = true;
        for (const re::Match& m : p.finditer(subject)) {
            if (!first) out += ',';
            first = false;
            out += std::to_string(m.start()) + ":" + std::to_string(m.end());
        }
        return out + "]";
    }
    if (op == "split") return enc(AnyObject(p.split(subject, av)));
    if (op == "sub") return enc(AnyObject(p.sub(repl, subject, av)));
    if (op == "subn") return enc(AnyObject(p.subn(repl, subject, av)));
    if (op == "subfn") {
        // A function replacement: the group 0 text in brackets with its span.
        auto fn = [](const re::Match& m) -> AnyObject {
            const AnyObject g = m.group();
            std::string tag = "<" + std::to_string(m.start()) + ":" + std::to_string(m.end()) + ">";
            if (g.is<str>()) return AnyObject(str(tag + g.as<str>().utf8() + "|"));
            const auto& d = g.as<Bytes>().data();
            return AnyObject(Bytes(tag + std::string(d.begin(), d.end()) + "|"));
        };
        return enc(AnyObject(p.sub(fn, subject, av)));
    }
    if (op == "compile") {
        std::string out = "P" + std::to_string(p.flags()) + ";" + std::to_string(p.groups()) + ";";
        for (const auto& item : p.groupindex().items()) {
            out += enc(item.first) + "=" + enc(item.second) + ",";
        }
        return out;
    }
    return "?op";
}

std::string error_line(const char* type, const std::exception& e) {
    return std::string("E:") + type + ":" + hex(e.what());
}

} // namespace

int main(int argc, char** argv) {
    // --jit: run each operation once before the one printed, so the printed one uses the
    // JIT-compiled code (a pattern is JIT-compiled on its second use).
    const bool warm = argc > 1 && std::string(argv[1]) == "--jit";
    std::ios::sync_with_stdio(false);
    std::string line;
    while (std::getline(std::cin, line)) {
        const std::vector<std::string> f = split_tabs(line);
        if (f.size() < 8) {
            std::cout << "?line\n";
            continue;
        }
        const std::string& op = f[0];
        const bool bytes = f[1] == "b";
        const int flags = std::stoi(f[2]);
        const std::string pattern = unhex(f[3]);
        const std::string subject = unhex(f[4]);
        const std::string repl = unhex(f[7]);
        std::string result;
        try {
            if (bytes) {
                const re::Pattern p = re::compile(Bytes(pattern), flags);
                if (warm) (void)run(op, p, Bytes(subject), f[5], f[6], Bytes(repl));
                result = run(op, p, Bytes(subject), f[5], f[6], Bytes(repl));
            } else {
                const re::Pattern p = re::compile(str(pattern), flags);
                if (warm) (void)run(op, p, str(subject), f[5], f[6], str(repl));
                result = run(op, p, str(subject), f[5], f[6], str(repl));
            }
        } catch (const re::PatternError& e) {
            result = error_line("PatternError", e);
        } catch (const OverflowError& e) {
            result = error_line("OverflowError", e);
        } catch (const ValueError& e) {
            result = error_line("ValueError", e);
        } catch (const IndexError& e) {
            result = error_line("IndexError", e);
        } catch (const TypeError& e) {
            result = error_line("TypeError", e);
        } catch (const std::exception& e) {
            result = error_line("Other", e);
        }
        std::cout << result << '\n';
    }
    return 0;
}
