// The examples in docs/str.md, kept true by scripts/check_examples.py.
#include <pyish.h>

using namespace pyish;

namespace {

void basics() {
    // [example: basics]
    str s("Grüße, 世界! ");
    print(s.length(), s.utf8_ref().size());           // characters, UTF-8 bytes
    print(s.slice(2, 3), s.char_at(2), s.slice(0, 5), s.slice(-4, -1));  // s[2], ord(s[2]), s[:5], s[-4:-1]
    print(s.strip().upper(), s.find(str("世")), s.count(str("e")));
    print(s.split(str(", ")), str("-").join(std::vector<str>{str("a"), str("b")}));
    print(s.startswith(str("Gr")), str("ab").__repr__());
    // [end]
}

void unicode_text() {
    // [example: unicode]
    print(str("straße").upper(), str("ΣΑΣ σας").lower(), str("ǅungla").casefold());
    print(str("hello wörld").title(), str("ﬁne").upper());
    print(str("٣4").isdigit(), str("Ⅻ").isnumeric(), str("名前").isidentifier(), str(" ").isspace());
    // [end]
}

void formatting() {
    // [example: formatting]
    print(str("%s: %d rows in %.2f s (%x)") % Tuple{"load", 12345, 0.123456, 255});
    print(str("%-6s|%6s|%06.1f|%+d") % Tuple{"ab", "cd", 3.14159, 5});

    Dict fields;
    fields.set(str("name"), AnyObject(str("pyish")));
    fields.set(str("n"), AnyObject(3));
    print(str("%(name)s has %(n)d modules") % fields);
    print(str("{} and {}").format(str("format"), str("works too")));
    // [end]
}

void bytes() {
    // [example: bytes]
    std::string encoded = str("café").encode("utf-8");
    print(Bytes(encoded), Bytes(str("café").encode("latin-1")));
    print(Bytes(str("café ☕").encode("ascii", "replace")), Bytes(str("☕").encode("ascii", "xmlcharrefreplace")));

    std::string raw("caf\xe9", 4);                    // latin-1 bytes, not UTF-8
    print(str::decode(raw, "latin-1"), str::decode(raw, "utf-8", "replace"));
    try {
        str::decode(raw);                             // strict, as Python's default
    } catch (const UnicodeDecodeError& e) {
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
    section("basics", basics);
    section("unicode", unicode_text);
    section("formatting", formatting);
    section("bytes", bytes);
    return 0;
}
