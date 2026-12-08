// The examples in docs/containers.md, kept true by scripts/check_examples.py.
#include <pyish.h>

using namespace pyish;

namespace {

void loops() {
    // [example: loops]
    List words{"pear", "fig", "plum"};
    for (const AnyObject& w : words) print(w);

    Dict stock{{"pear", 3}, {"fig", 0}};
    for (const AnyObject& name : stock) print(name);              // keys, as in Python
    for (auto [name, count] : stock.items()) print(name, count);

    for (const Int& i : range(3)) print(i, i * i);
    for (const str& ch : str("añ€")) print(ch, ch.utf8_ref().size());
    for (const Int& b : Bytes("hi")) print(b);
    // [end]
}

void builtins() {
    // [example: builtins]
    List prices{2.5, 0.1, 0.2};
    print(sum(prices), min(prices), max(prices), sorted(prices));
    Dict stock{{"pear", 3}, {"fig", 0}};
    print(list(stock.items()), sum(stock.values()), any(stock.values()), all(stock.values()));
    print(list(range(1, 10, 3)), tuple_(str("ab")));
    // [end]
}

void mutation() {
    // [example: mutation]
    List queue{1, 2};
    for (const AnyObject& item : queue) {
        if (item.as<Int>() < Int(4)) queue.append(item.as<Int>() + Int(2));  // visited too
    }
    print(queue);

    Dict seen{{"a", 1}};
    try {
        for (const AnyObject& key : seen) seen.set(key.as<str>() + str("!"), 0);
    } catch (const RuntimeError& e) {
        print("RuntimeError:", e.what());
    }
    // [end]
}

void views() {
    // [example: views]
    Dict d{{"a", 1}};
    auto keys = d.keys();
    d.set("b", 2);
    print(keys, len(keys), keys.contains("b"));
    print(d.items().contains(Tuple{"b", 2}));
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

} // namespace

int main() {
    section("loops", loops);
    section("builtins", builtins);
    section("mutation", mutation);
    section("views", views);
    return 0;
}
