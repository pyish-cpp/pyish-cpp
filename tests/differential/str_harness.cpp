// Runs pyish::str methods over the strings in <inputs> and <patterns> (one hex-encoded UTF-8
// string per line) and prints "method<TAB>input<TAB>pattern<TAB>result" lines. Strings are
// printed hex-encoded, lists as "hex|hex|...|", booleans as 0/1, "not found" as -1, and an
// exception as EXC. check_str.py computes the same with Python and compares.
#include <pyish.h>

#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using pyish::str;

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

std::string hex(const str& value) { return hex(value.utf8()); }

std::string list(const std::vector<str>& values) {
    std::string out;
    for (const auto& value : values) {
        out += hex(value) + "|";
    }
    return out;
}

std::string index(std::size_t position) {
    return position == str::npos ? "-1" : std::to_string(position);
}

std::string flag(bool value) { return value ? "1" : "0"; }

std::vector<std::string> load(const char* path) {
    std::ifstream file(path);
    std::vector<std::string> values;
    for (std::string line; std::getline(file, line);) {
        values.push_back(unhex(line));
    }
    return values;
}

template<typename Fn>
void emit(const char* method, std::size_t i, std::size_t j, Fn&& fn) {
    std::string result;
    try {
        result = fn();
    } catch (const std::exception&) {
        result = "EXC";
    }
    std::cout << method << '\t' << i << '\t' << j << '\t' << result << '\n';
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) {
        std::cerr << "usage: str_harness <inputs> <patterns> [<byte inputs>]\n";
        return 2;
    }
    const auto inputs = load(argv[1]);
    const auto patterns = load(argv[2]);

    for (std::size_t i = 0; i < inputs.size(); ++i) {
        const str s(inputs[i]);
        emit("len", i, 0, [&] { return std::to_string(s.length()); });
        emit("upper", i, 0, [&] { return hex(s.upper()); });
        emit("lower", i, 0, [&] { return hex(s.lower()); });
        emit("casefold", i, 0, [&] { return hex(s.casefold()); });
        emit("title", i, 0, [&] { return hex(s.title()); });
        emit("capitalize", i, 0, [&] { return hex(s.capitalize()); });
        emit("swapcase", i, 0, [&] { return hex(s.swapcase()); });
        emit("split", i, 0, [&] { return list(s.split()); });
        emit("split_max1", i, 0, [&] { return list(s.split(str(), 1)); });
        emit("rsplit_max1", i, 0, [&] { return list(s.rsplit(str(), 1)); });
        emit("splitlines", i, 0, [&] { return list(s.splitlines()); });
        emit("splitlines_keepends", i, 0, [&] { return list(s.splitlines(true)); });
        emit("strip", i, 0, [&] { return hex(s.strip()); });
        emit("lstrip", i, 0, [&] { return hex(s.lstrip()); });
        emit("rstrip", i, 0, [&] { return hex(s.rstrip()); });
        // Fresh strs (no index state yet), and rvalues, which strip in place.
        emit("strip_fresh", i, 0, [&] { return hex(str(inputs[i]).strip()); });
        emit("lstrip_fresh", i, 0, [&] { return hex(str(inputs[i]).lstrip()); });
        emit("rstrip_fresh", i, 0, [&] { return hex(str(inputs[i]).rstrip()); });
        emit("split_fresh", i, 0, [&] { return list(str(inputs[i]).split()); });
        emit("slice_3_50_fresh", i, 0, [&] { return hex(str(inputs[i]).slice(3, 50)); });
        emit("slice_3_50", i, 0, [&] { return hex(s.slice(3, 50)); });
        emit("expandtabs4", i, 0, [&] { return hex(s.expandtabs(4)); });
        emit("zfill6", i, 0, [&] { return hex(s.zfill(6)); });
        emit("center7", i, 0, [&] { return hex(s.center(7)); });
        emit("center8", i, 0, [&] { return hex(s.center(8)); });
        emit("reversed", i, 0, [&] { return hex(s.slice(-1, -1000000, -1)); });
        emit("slice_1_step2", i, 0, [&] { return hex(s.slice(1, 1000000, 2)); });
        emit("repr", i, 0, [&] { return hex(s.__repr__()); });
        emit("isalpha", i, 0, [&] { return flag(s.isalpha()); });
        emit("isalnum", i, 0, [&] { return flag(s.isalnum()); });
        emit("isdigit", i, 0, [&] { return flag(s.isdigit()); });
        emit("isdecimal", i, 0, [&] { return flag(s.isdecimal()); });
        emit("isnumeric", i, 0, [&] { return flag(s.isnumeric()); });
        emit("islower", i, 0, [&] { return flag(s.islower()); });
        emit("isupper", i, 0, [&] { return flag(s.isupper()); });
        emit("istitle", i, 0, [&] { return flag(s.istitle()); });
        emit("isspace", i, 0, [&] { return flag(s.isspace()); });
        emit("isprintable", i, 0, [&] { return flag(s.isprintable()); });
        emit("isidentifier", i, 0, [&] { return flag(s.isidentifier()); });
        for (const char* codec : {"utf-8", "ascii", "latin-1"}) {
            for (const char* handler : {"strict", "ignore", "replace", "backslashreplace", "xmlcharrefreplace"}) {
                const std::string method = std::string("encode_") + codec + "_" + handler;
                std::string result;
                try {
                    result = hex(s.encode(codec, handler));
                } catch (const pyish::UnicodeEncodeError& error) {
                    result = std::string("EXC:") + error.what();
                }
                std::cout << method << '\t' << i << "\t0\t" << result << '\n';
            }
        }

        for (std::size_t j = 0; j < patterns.size(); ++j) {
            const str p(patterns[j]);
            emit("find", i, j, [&] { return index(s.find(p)); });
            emit("find_from1", i, j, [&] { return index(s.find(p, 1)); });
            emit("rfind", i, j, [&] { return index(s.rfind(p)); });
            emit("rfind_0_3", i, j, [&] { return index(s.rfind(p, 0, 3)); });
            emit("count", i, j, [&] { return std::to_string(s.count(p)); });
            emit("replace", i, j, [&] { return hex(s.replace(p, str("<>"))); });
            emit("replace_max1", i, j, [&] { return hex(s.replace(p, str("#"), 1)); });
            emit("join_split", i, j, [&] { return hex(p.join(s.split())); });
            emit("replace_upper", i, j, [&] { return hex(s.replace(p, p.upper())); });
            emit("replace_e_acute", i, j, [&] { return hex(s.replace(p, str("\u00e9"))); });
            emit("replace_e_acute_max2", i, j, [&] { return hex(s.replace(p, str("\u00e9"), 2)); });
            emit("startswith", i, j, [&] { return flag(s.startswith(p)); });
            emit("startswith_from1", i, j, [&] { return flag(s.startswith(p, 1)); });
            emit("endswith", i, j, [&] { return flag(s.endswith(p)); });
            emit("endswith_from2", i, j, [&] { return flag(s.endswith(p, 2)); });
            if (!p.utf8().empty()) {  // an empty separator means "whitespace" in pyish
                emit("split_sep", i, j, [&] { return list(s.split(p)); });
                emit("split_sep_max1", i, j, [&] { return list(s.split(p, 1)); });
                emit("rsplit_sep_max1", i, j, [&] { return list(s.rsplit(p, 1)); });
                emit("partition", i, j, [&] { return list(s.partition(p)); });
                emit("rpartition", i, j, [&] { return list(s.rpartition(p)); });
                emit("strip_chars", i, j, [&] { return hex(s.strip(p)); });
                emit("lstrip_chars", i, j, [&] { return hex(s.lstrip(p)); });
                emit("rstrip_chars", i, j, [&] { return hex(str(inputs[i]).rstrip(p)); });
            }
        }
    }
    // Byte strings, mostly ill-formed UTF-8, through str::decode's error handlers. For
    // strict, the exception message is compared too.
    if (argc == 4) {
        const auto byte_inputs = load(argv[3]);
        for (std::size_t i = 0; i < byte_inputs.size(); ++i) {
            const std::string& b = byte_inputs[i];
            for (const char* codec : {"utf-8", "ascii", "latin-1"}) {
                for (const char* handler : {"strict", "replace", "ignore", "backslashreplace"}) {
                    std::string result;
                    try {
                        result = hex(str::decode(b, codec, handler));
                    } catch (const pyish::UnicodeDecodeError& error) {
                        result = std::string("EXC:") + error.what();
                    }
                    std::cout << "decode_" << codec << "_" << handler << '\t' << i << "\t0\t" << result << '\n';
                }
            }
        }
    }
    return 0;
}
