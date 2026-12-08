// The examples in modules/collections/README.md, kept true by scripts/check_examples.py.
#include <pyish.h>
#include <pyish/collections.h>

using namespace pyish;
using namespace pyish::collections;

namespace {

void counting() {
    // [example: counter]
    Counter words(str("the cat and the hat and the bat").split());
    print(words.most_common(2));
    print(words["the"], words["dog"], words.total());   // a missing word counts 0

    Counter letters;
    for (const str& ch : str("hello")) letters[ch] += 1;
    print(letters);
    print(letters - Counter(str("lo")), letters & Counter(str("ll")));
    // [end]
}

void grouping() {
    // [example: defaultdict]
    defaultdict<List> by_letter;                         // defaultdict(list)
    for (const str& word : str("apple avocado banana cherry blueberry").split()) {
        by_letter[word.slice(0, 1)].append(word);
    }
    print(by_letter);
    print(by_letter["b"], by_letter.contains("z"));

    defaultdict<Int> totals;                             // defaultdict(int)
    for (auto [fruit, n] : Dict{{"pear", 2}, {"fig", 3}}.items()) totals[fruit] = totals[fruit] + n.as<Int>();
    print(totals.to_dict());
    // [end]
}

void queues() {
    // [example: deque]
    deque queue{1, 2, 3};
    queue.append(4);
    queue.appendleft(0);
    AnyObject first = queue.popleft();
    AnyObject last = queue.pop();
    print(queue, first, last, queue[-1]);
    queue.rotate(1);
    print(queue);

    deque recent({}, 3);                                 // deque(maxlen=3)
    for (const Int& i : range(6)) recent.append(i);
    print(recent);
    // [end]
}

void lru() {
    // [example: ordereddict]
    OrderedDict cache;                                   // an LRU cache of 2 entries
    for (const str& page : str("home about home blog contact").split()) {
        if (cache.contains(page)) {
            cache.move_to_end(page);
            continue;
        }
        cache.set(page, page.upper());
        if (cache.size() > 2) print("evict", cache.popitem(false));
    }
    print(cache, cache == Dict{{"contact", "CONTACT"}, {"blog", "BLOG"}});
    // [end]
}

void loops() {
    // [example: loops]
    Counter stock{{"pear", 3}, {"fig", 0}};
    for (auto [fruit, count] : stock.items()) print(fruit, count);
    try {
        for (const AnyObject& fruit : stock) stock[fruit.as<str>() + str("s")] += 1;
    } catch (const RuntimeError& e) {
        print("RuntimeError:", e.what());
    }
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

} // namespace

int main() {
    section("counter", counting);
    section("defaultdict", grouping);
    section("deque", queues);
    section("ordereddict", lru);
    section("loops", loops);
    return 0;
}
