// Formats each case in <cases> with pyish's str % args, for check_format.py to compare with
// CPython. A case line is "<format hex>\t<args JSON>", the arguments tagged so that their
// Python types survive JSON: {"i": "123"} int, {"f": 1.5} or {"f": "inf"} float, {"b": true}
// bool, {"n": null} None, {"s": "..."} str, {"y": "hex"} bytes, {"t": [...]} tuple,
// {"l": [...]} list, {"d": [[k, v], ...]} dict. Prints the result in hex, or
// "EXC:<type>: <message>".
#include <json.h>
#include <pyish.h>

#include <cmath>
#include <fstream>
#include <iostream>
#include <string>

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

AnyObject decode(const AnyObject& tagged) {
    const Dict& d = tagged.as<Dict>();
    const str tag = d.key_at(0).value().as<str>();
    const AnyObject& v = d.value_at(0);
    const std::string t = tag.utf8();
    if (t == "i") return AnyObject(Int(v.as<str>().utf8()));
    if (t == "f") {
        if (v.is<str>()) {
            const std::string name = v.as<str>().utf8();
            return AnyObject(Float(name == "nan" ? NAN : name == "inf" ? INFINITY : name == "-inf" ? -INFINITY : -0.0));
        }
        return AnyObject(Float(v.is<Int>() ? static_cast<double>(v.as<Int>().to_int64()) : v.as<Float>().value()));
    }
    if (t == "b") return AnyObject(v.as<Bool>());
    if (t == "n") return AnyObject(None);
    if (t == "s") return v;
    if (t == "y") return AnyObject(Bytes(unhex(v.as<str>().utf8())));
    std::vector<AnyObject> items;
    const List& list = v.as<List>();
    for (std::size_t k = 0; k < list.size(); ++k) items.push_back(t == "d" ? list.at(k) : decode(list.at(k)));
    if (t == "t") return AnyObject(Tuple(std::move(items)));
    if (t == "l") return AnyObject(List(std::move(items)));
    Dict dict;
    for (const AnyObject& pair : items) {
        dict.set(decode(pair.as<List>().at(0)), decode(pair.as<List>().at(1)));
    }
    return AnyObject(std::move(dict));
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: format_harness <cases>\n";
        return 2;
    }
    std::ifstream cases(argv[1]);
    for (std::string line; std::getline(cases, line);) {
        const auto tab = line.find('\t');
        const str format(unhex(line.substr(0, tab)));
        const AnyObject args = decode(json::loads(line.substr(tab + 1)));
        std::string result;
        try {
            result = hex((format % args).utf8());
        } catch (const TypeError& e) {
            result = std::string("EXC:TypeError: ") + e.what();
        } catch (const KeyError& e) {
            result = std::string("EXC:KeyError: ") + e.what();
        } catch (const OverflowError& e) {
            result = std::string("EXC:OverflowError: ") + e.what();
        } catch (const ValueError& e) {
            result = std::string("EXC:ValueError: ") + e.what();
        }
        std::cout << result << '\n';
    }
    return 0;
}
