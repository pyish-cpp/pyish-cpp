// Runs pyish's json.dumps for check_json.py: each input line is "<hex JSON text>\t<options>",
// and each output line the hex of what dumps(loads(text), options) gives, or
// "EXC:<type>: <message>". Options: a comma-separated subset of ascii0 (ensure_ascii=False),
// indent2, indent0, indenttab, compact, sort, nonan.
#include <json.h>
#include <pyish.h>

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

} // namespace

int main() {
    std::string line;
    while (std::getline(std::cin, line)) {
        const std::size_t tab = line.find('\t');
        const std::string text = unhex(line.substr(0, tab));
        const std::string opts = line.substr(tab + 1);
        json::DumpsOptions o;
        auto has = [&](const char* name) { return ("," + opts + ",").find("," + std::string(name) + ",") != std::string::npos; };
        if (has("ascii0")) o.ensure_ascii = false;
        if (has("indent2")) o.indent = 2;
        if (has("indent0")) o.indent = 0;
        if (has("indenttab")) o.indent = str("\t");
        if (has("compact")) o.separators = json::compact;
        if (has("sort")) o.sort_keys = true;
        if (has("nonan")) o.allow_nan = false;
        std::string out;
        try {
            out = hex(json::dumps(json::loads(text), o).utf8());
        } catch (const TypeError& e) {
            out = std::string("EXC:TypeError: ") + e.what();
        } catch (const ValueError& e) {
            out = std::string("EXC:ValueError: ") + e.what();
        }
        std::cout << out << '\n';
    }
}
