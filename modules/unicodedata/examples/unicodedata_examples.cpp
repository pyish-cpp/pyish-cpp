// The examples in modules/unicodedata/README.md, kept true by scripts/check_examples.py.
#include <pyish.h>
#include <pyish/unicodedata.h>

#include <string>

using namespace pyish;

namespace {

void normalizing() {
    // [example: normalizing]
    str composed("café");           // é as one code point
    str decomposed("café");        // e + COMBINING ACUTE ACCENT
    print(composed == decomposed, len(composed), len(decomposed));

    print(unicodedata::normalize("NFC", decomposed) == composed);
    print(len(unicodedata::normalize("NFD", composed)));
    print(unicodedata::normalize("NFKC", str("ﬁve ① Ａ")));  // ligature, circled 1, fullwidth A
    print(unicodedata::normalize("NFC", str("각")));        // Hangul jamo -> 각
    // [end]
}

void checking() {
    // [example: checking]
    print(unicodedata::is_normalized("NFC", str("café")), unicodedata::is_normalized("NFC", str("café")));

    // Text that is not a str, as UTF-8 bytes: no copy.
    std::string page = "Le c\xc5\x93ur a ses raisons.";
    print(unicodedata::is_normalized(unicodedata::Form::NFC, std::string_view(page)));
    print(unicodedata::unidata_version);
    // [end]
}

void properties() {
    // [example: properties]
    print(unicodedata::combining(str("́")), unicodedata::combining(str("a")));
    print(unicodedata::decomposition(str("é")));
    print(unicodedata::decomposition(str("½")));
    try {
        unicodedata::normalize("nfc", str("x"));
    } catch (const ValueError& e) {
        print("ValueError:", e.what());
    }
    // [end]
}

void values() {
    // [example: values]
    print(unicodedata::decimal("٣"), unicodedata::decimal("７"), unicodedata::decimal("²", -1));
    print(unicodedata::digit("²"), unicodedata::numeric("½"), unicodedata::numeric("Ⅻ"));
    print(unicodedata::category("A"), unicodedata::category("٣"), unicodedata::category(" "));
    try {
        unicodedata::decimal("x");
    } catch (const ValueError& e) {
        print("ValueError:", e.what());
    }

    // By code point, for text that is not a str: the default is required, nothing is allocated.
    std::u32string digits = U"४२";
    int number = 0;
    for (char32_t c : digits) number = number * 10 + unicodedata::decimal(c, 0);
    print(number, unicodedata::category(U'४'));
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

} // namespace

int main() {
    section("normalizing", normalizing);
    section("checking", checking);
    section("properties", properties);
    section("values", values);
    return 0;
}
