// The examples in modules/itertools/README.md, kept true by scripts/check_examples.py.
#include <itertools.h>
#include <pyish.h>

using namespace pyish;

namespace {

void infinite() {
    // [example: infinite]
    print(list(itertools::islice(itertools::count(10, 5), 4)));
    print(list(itertools::islice(itertools::cycle(str("ab")), 5)));
    print(list(itertools::repeat("x", 3)));
    // [end]
}

void combining() {
    // [example: combining]
    print(list(itertools::chain(List{1, 2}, Tuple{"a"}, str("bc"))));
    print(list(itertools::zip_longest(List{1, 2, 3}, str("ab"))));
    print(list(itertools::zip_longest_with(AnyObject(0), List{1, 2, 3}, List{10})));
    // [end]
}

void selecting() {
    // [example: selecting]
    List letters{"a", "b", "c", "d", "e"};
    print(list(itertools::islice(letters, 1, 5, 2)));
    print(list(itertools::compress(letters, List{1, 0, 1, 0, 1})));
    print(list(itertools::enumerate(str("xyz"), Int(1))));
    print(list(itertools::accumulate(List{1, 2, 3, 4})));
    // [end]
}

void stepping() {
    // [example: stepping]
    AnyIterator squares = itertools::count();
    for (;;) {
        const Int n = next(squares).as<Int>();
        if (n * n > 30) break;
        print(n * n, kw::end = " ");
    }
    print();
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

} // namespace

int main() {
    section("infinite", infinite);
    section("combining", combining);
    section("selecting", selecting);
    section("stepping", stepping);
    return 0;
}
