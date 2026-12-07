// Reads and writes files with pyish's io for check_io.py, which does the same with CPython's
// and compares. Usage: io_harness <cases> <scratch file>
//
// Each case line is tab-separated:
//   R <id> <content hex> <encoding> <errors> <newline> <buffering>   read <content> back
//   W <id> <text hex> <encoding> <errors> <newline> <buffering>      write <text>, show the bytes
// where newline is "None" or the hex of the newline string ("-" for ""). Output lines are
// "<id>\t<operation>\t<result>", results hex-encoded, lists as "hex|hex|...|", and an
// exception as "EXC:<type>" (its message depends on how far each side had decoded).
#include <pyish.h>

#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace pyish;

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

std::string run(const std::function<std::string()>& fn) {
    try {
        return fn();
    } catch (const UnicodeDecodeError&) {
        return "EXC:UnicodeDecodeError";
    } catch (const UnicodeEncodeError&) {
        return "EXC:UnicodeEncodeError";
    } catch (const LookupError&) {
        return "EXC:LookupError";
    } catch (const ValueError&) {
        return "EXC:ValueError";
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "usage: io_harness <cases> <scratch file>\n";
        return 2;
    }
    const std::string scratch = argv[2];
    std::ifstream cases(argv[1]);
    for (std::string line; std::getline(cases, line);) {
        std::istringstream fields(line);
        std::string kind, id, data, encoding, errors, newline_field, buffering_field;
        std::getline(fields, kind, '\t');
        std::getline(fields, id, '\t');
        std::getline(fields, data, '\t');
        std::getline(fields, encoding, '\t');
        std::getline(fields, errors, '\t');
        std::getline(fields, newline_field, '\t');
        std::getline(fields, buffering_field, '\t');
        const std::string newline_value = newline_field == "-" || newline_field == "None" ? "" : unhex(newline_field);
        std::optional<std::string_view> newline;
        if (newline_field != "None") newline = newline_value;
        const int buffering = std::stoi(buffering_field);
        const std::string bytes = unhex(data);

        auto emit = [&](const char* op, const std::function<std::string()>& fn) {
            std::cout << id << '\t' << op << '\t' << run(fn) << '\n';
        };
        auto open_case = [&](const char* mode) {
            return open(scratch, mode, buffering, encoding, errors, newline);
        };

        if (kind == "R") {
            {
                auto raw = open<Bytes>(scratch, "wb");
                raw.write(Bytes(bytes));
            }
            emit("read", [&] { return hex(open_case("r").read().utf8()); });
            emit("lines", [&] {
                std::string out;
                for (const str& text : open_case("r")) out += hex(text.utf8()) + "|";
                return out;
            });
            for (int n : {1, 3}) {
                const std::string op = "read" + std::to_string(n);
                emit(op.c_str(), [&] {
                    auto f = open_case("r");
                    std::string out;
                    for (str chunk = f.read(n); !chunk.utf8_ref().empty(); chunk = f.read(n)) out += hex(chunk.utf8()) + "|";
                    return out;
                });
            }
            emit("readline2", [&] {
                auto f = open_case("r");
                std::string out;
                for (str chunk = f.readline(2); !chunk.utf8_ref().empty(); chunk = f.readline(2)) out += hex(chunk.utf8()) + "|";
                return out;
            });
            emit("read2_then_lines", [&] {
                auto f = open_case("r");
                std::string out = hex(f.read(2).utf8()) + "|";
                for (str text = f.readline(); !text.utf8_ref().empty(); text = f.readline()) out += hex(text.utf8()) + "|";
                return out;
            });
        } else {
            emit("write", [&] {
                {
                    auto f = open_case("w");
                    f.write(str(bytes));
                }
                const Bytes written = open<Bytes>(scratch).read();
                return hex(std::string(written.data().begin(), written.data().end()));
            });
        }
    }
    return 0;
}
