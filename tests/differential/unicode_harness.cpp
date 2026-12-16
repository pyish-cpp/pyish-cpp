// Prints, for every code point but the surrogates, pyish's str predicates and case mappings
// of the one-character string: "cp<TAB>flags<TAB>upper<TAB>lower<TAB>casefold<TAB>title<TAB>
// capitalize<TAB>swapcase". flags is 0/1 for isalpha, isdecimal, isdigit, isnumeric, islower,
// isupper, istitle, isspace, isprintable, isidentifier; a mapping is "=" when it leaves the
// character unchanged, else its UTF-8 in hex. The first line is the tables' Unicode version.
// Then, for every code point (the surrogates too), str's predicates that take a
// code point: "P<TAB>cp<TAB>flags<TAB>decimal value", flags in the order above but
// with isalnum in the place of isidentifier. check_unicode.py computes the same with Python.
#include <pyish.h>

#include <cstdio>
#include <string>

using pyish::str;

namespace {

void put_mapping(const str& in, const str& out) {
    std::fputc('\t', stdout);
    if (out == in) {
        std::fputc('=', stdout);
        return;
    }
    for (unsigned char c : out.utf8_ref()) std::fprintf(stdout, "%02x", c);
}

} // namespace

int main() {
    std::printf("%s\n", pyish::detail::unicode::version);
    for (char32_t cp = 0; cp < 0x110000; ++cp) {
        if (cp >= 0xD800 && cp <= 0xDFFF) continue;
        const str s(std::vector<pyish::code_point>{cp});
        const bool flags[] = {s.isalpha(), s.isdecimal(), s.isdigit(), s.isnumeric(), s.islower(),
            s.isupper(), s.istitle(), s.isspace(), s.isprintable(), s.isidentifier()};
        std::printf("%x\t", static_cast<unsigned>(cp));
        for (bool f : flags) std::fputc(f ? '1' : '0', stdout);
        put_mapping(s, s.upper());
        put_mapping(s, s.lower());
        put_mapping(s, s.casefold());
        put_mapping(s, s.title());
        put_mapping(s, s.capitalize());
        put_mapping(s, s.swapcase());
        std::fputc('\n', stdout);
    }
    for (char32_t cp = 0; cp < 0x110000; ++cp) {
        const bool flags[] = {str::isalpha(cp), str::isdecimal(cp), str::isdigit(cp), str::isnumeric(cp), str::islower(cp),
            str::isupper(cp), str::istitle(cp), str::isspace(cp), str::isprintable(cp), str::isalnum(cp)};
        std::printf("P\t%x\t", static_cast<unsigned>(cp));
        for (bool f : flags) std::fputc(f ? '1' : '0', stdout);
        std::printf("\t%d\n", pyish::detail::unicode::decimal_value(cp));
    }
    return 0;
}
