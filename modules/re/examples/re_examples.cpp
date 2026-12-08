// The examples in modules/re/README.md, kept true by scripts/check_examples.py.
#include <pyish.h>
#include <pyish/re.h>

using namespace pyish;

namespace {

void basics() {
    // [example: basics]
    str line("Contact alice@example.com or bob@test.org");
    if (auto m = re::search(R"((\w+)@([\w.]+))", line)) {
        print(m.group(), m.group(1), m.group(2));
        print(m.span(), m.start(1), m.groups());
    }
    print(re::match(R"(\d+)", "abc 123"));           // match() only tries the start
    print(re::fullmatch(R"(\d{4}-\d{2}-\d{2})", "2024-01-15"));
    // [end]
}

void named() {
    // [example: named]
    auto date = re::compile(R"((?P<year>\d{4})-(?P<month>\d\d)-(?P<day>\d\d))");
    auto m = date.search(str("released on 2024-03-09, fixed later"));
    print(m["year"], m.group("month", "day"));
    print(m.groupdict());
    print(date.groupindex(), date.groups());
    // [end]
}

void finding() {
    // [example: finding]
    str text("3 apples, 12 pears and 7 figs");
    print(re::findall(R"(\d+)", text));
    print(re::findall(R"((\d+) (\w+))", text));      // with groups: the groups
    for (const re::Match& m : re::finditer(R"(\d+)", text)) {
        print(m.group(), "at", m.start());
    }
    print(re::split(R"(,?\s+and\s+|,\s*)", text));
    print(re::split(R"((\s)+)", str("a b  c"), 1));   // groups are kept, maxsplit limits
    // [end]
}

void replacing() {
    // [example: replacing]
    str text("2024-01-15 and 1999-12-31");
    print(re::sub(R"((\d{4})-(\d\d)-(\d\d))", R"(\3/\2/\1)", text));
    print(re::sub(R"(\d+)", [](const re::Match& m) {
        return str(std::to_string(m.group().as<str>().utf8_ref().size()));
    }, text));
    print(re::subn(R"(\s+)", " ", str("too   many    spaces")));
    print(re::sub("x*", "-", "abc"));                 // empty matches, as Python 3.7+
    // [end]
}

void flags() {
    // [example: flags]
    print(re::findall("^\\w+", str("first line\nsecond line"), re::M));
    print(re::search("HELLO", "say hello", re::I));
    auto number = re::compile(R"(
        [-+]?        # sign
        \d+          # integer part
        (?:\.\d*)?   # fraction
    )", re::VERBOSE);
    print(number.findall(str("x = -3.5, y = 42")));
    print(re::compile("(?i)a.c", re::S).flags(), re::I | re::M);
    // [end]
}

void unicode() {
    // [example: unicode]
    str text("Grüße, Ἀθῆναι! naïve café ٣٤");
    print(re::findall(R"(\w+)", text));              // Python's Unicode \w
    print(re::findall(R"(\w+)", text, re::ASCII));
    print(re::findall(R"(\d)", text));               // any decimal digit
    print(re::findall("straße", str("STRASSE Straße"), re::I));
    print(re::findall("σ", str("ΣΑΣ σας"), re::I));  // σ, Σ and final ς are one letter
    print(re::search("é", str("CAFÉ"), re::I).span());
    // [end]
}

void bytes_patterns() {
    // [example: bytes]
    Bytes data(std::string("GET /index.html HTTP/1.1"));
    auto request = re::compile(Bytes(std::string(R"((\w+) (\S+) HTTP/([\d.]+))")));
    auto m = request.match(data);
    print(m.groups());
    print(request.sub(Bytes(std::string(R"(\1 \2)")), data));
    // [end]
}

void errors() {
    // [example: errors]
    try {
        re::compile("(?P<name>\\w+");
    } catch (const re::error& e) {
        print("re.error:", e.what());
        print(e.msg(), e.pos());
    }
    try {
        re::compile("(?<=a+)b");
    } catch (const re::error& e) {
        print("re.error:", e.what());
    }
    try {
        re::compile("a").search(Bytes(std::string("a")));
    } catch (const TypeError& e) {
        print("TypeError:", e.what());
    }
    print(re::escape(str("1+1=2? (yes)")));
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

} // namespace

int main() {
    section("basics", basics);
    section("named", named);
    section("finding", finding);
    section("replacing", replacing);
    section("flags", flags);
    section("unicode", unicode);
    section("bytes", bytes_patterns);
    section("errors", errors);
    return 0;
}
