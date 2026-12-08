// The examples in docs/io.md, kept true by scripts/check_examples.py (which runs them in an
// empty directory).
#include <pyish.h>

using namespace pyish;

namespace {

void text_files() {
    // [example: text-files]
    {
        auto f = open("notes.txt", "w");
        f.write(str("first line\n"));
        f.writelines(std::vector<str>{str("second\n"), str("third\n")});
    }                                               // closed (and flushed) here

    for (const str& line : open("notes.txt")) {     // for line in open(...)
        print(line.strip().upper());
    }

    auto f = open("notes.txt");
    print(f.readline(), kw::end = "");
    print(f.read().split());
    // [end]
}

void binary_files() {
    // [example: binary-files]
    {
        auto out = open<Bytes>("data.bin", "wb");
        out.write(Bytes{0x89, 'P', 'N', 'G', 0, 1});
    }
    auto in = open<Bytes>("data.bin");
    Bytes header = in.read(4);
    print(header, in.tell(), in.read());
    // [end]
}

void printing() {
    // [example: printing]
    print("rows:", 3, 2.5, true, None);
    print("a", "b", "c", kw::sep = ", ", kw::end = "!\n");

    auto log = open("log.txt", "w");
    print("to a file", kw::file = log, kw::flush = true);
    print(open("log.txt").read(), kw::end = "");
    // [end]
}

void encodings() {
    // [example: encodings]
    {
        auto f = open("latin.txt", "w", -1, "latin-1");
        f.write(str("café\n"));
    }
    print(open<Bytes>("latin.txt").read());
    print(open("latin.txt", "r", -1, "latin-1").read(), kw::end = "");

    try {
        open("latin.txt").read();                   // not UTF-8
    } catch (const UnicodeDecodeError& e) {
        print(str(e.what()));
    }
    print(open("latin.txt", "r", -1, "utf-8", "replace").read(), kw::end = "");
    print(open("latin.txt", "r", -1, "utf-8", "backslashreplace").read(), kw::end = "");
    // [end]
}

void newlines() {
    // [example: newlines]
    {
        auto f = open<Bytes>("windows.txt", "wb");
        f.write(Bytes(std::string("one\r\ntwo\rthree\n")));
    }
    print(open("windows.txt").readlines());                                         // newline=None
    print(open("windows.txt", "r", -1, "utf-8", "strict", std::string_view("")).readlines());

    {
        auto f = open("crlf.txt", "w", -1, "utf-8", "strict", std::string_view("\r\n"));
        f.write(str("a\nb\n"));
    }
    print(open<Bytes>("crlf.txt").read());
    // [end]
}

void seeking() {
    // [example: seeking]
    auto f = open("notes.txt", "r+");
    f.readline();
    auto mark = f.tell();
    print(f.readline(), kw::end = "");
    f.seek(mark);
    print(f.readline(), kw::end = "");
    f.seek(0, 2);                                   // to the end
    f.write(str("fourth\n"));
    f.seek(0);
    print(f.read().count(str("\n")), "lines");
    // [end]
}

void errors() {
    // [example: errors]
    try {
        open("missing.txt");
    } catch (const FileNotFoundError& e) {          // an OSError, as in Python
        print(str(e.what()));
    }
    try {
        open("notes.txt", "rw");
    } catch (const ValueError& e) {
        print(str(e.what()));
    }
    auto f = open("notes.txt");
    try {
        f.write(str("x"));
    } catch (const io::UnsupportedOperation& e) {
        print(str(e.what()));
    }
    f.close();
    try {
        f.read();
    } catch (const ValueError& e) {
        print(str(e.what()));
    }
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

} // namespace

int main() {
    section("text-files", text_files);
    section("binary-files", binary_files);
    section("printing", printing);
    section("encodings", encodings);
    section("newlines", newlines);
    section("seeking", seeking);
    section("errors", errors);
    return 0;
}
