// Times pyish's collections, in ns per operation (per item for the loops). Build in Release
// (the default). Each row is the best of several runs. python_collections.py times the same
// operations in CPython.
#include <pyish/collections.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>

using namespace pyish;
using namespace pyish::collections;

namespace {

using Clock = std::chrono::steady_clock;

volatile std::size_t sink;

template<typename Fn>
void run(const char* name, std::size_t ops, int iterations, Fn&& fn) {
    constexpr int runs = 7;
    double best = 1e300;
    for (int r = 0; r < runs; ++r) {
        std::size_t total = 0;
        const auto start = Clock::now();
        for (int i = 0; i < iterations; ++i) total += fn();
        const auto end = Clock::now();
        sink = total;
        best = std::min(best, std::chrono::duration<double, std::nano>(end - start).count() / iterations);
    }
    std::printf("  %-34s %8.2f ns/op\n", name, best / static_cast<double>(ops));
}

} // namespace

int main() {
    constexpr int n = 1000;
    // 1000 words from a 100-word vocabulary.
    List words;
    for (int i = 0; i < n; ++i) words.append(AnyObject(str("word" + std::to_string((i * 37) % 100))));

    std::printf("collections, %d operations\n", n);
    run("deque append + popleft", n, 2000, [&] {
        deque d;
        for (int i = 0; i < n; ++i) d.append(i);
        std::size_t t = 0;
        while (!d.empty()) t += d.popleft().is<Int>();
        return t;
    });
    run("deque(maxlen=100) append", n, 2000, [&] {
        deque d({}, 100);
        for (int i = 0; i < n; ++i) d.append(i);
        return d.size();
    });
    run("deque iterate", n, 20000, [&, d = deque(range(n))] {
        std::size_t t = 0;
        for (const AnyObject& v : d) t += v.is<Int>();
        return t;
    });
    run("Counter(words)", n, 2000, [&] { return Counter(words).size(); });
    run("counts[w] += 1", n, 2000, [&] {
        Counter c;
        for (const AnyObject& w : words) c[w] += 1;
        return c.size();
    });
    const Counter counted(words);
    run("most_common(10)", 1, 20000, [&] { return counted.most_common(10).size(); });
    run("defaultdict(list) append", n, 2000, [&] {
        defaultdict<List> groups;
        for (const AnyObject& w : words) groups[w].append(w);
        return groups.size();
    });
    run("OrderedDict LRU get/put (cap 64)", n, 2000, [&] {
        OrderedDict cache;
        std::size_t hits = 0;
        for (const AnyObject& w : words) {
            if (cache.contains(w)) {
                cache.move_to_end(w);
                ++hits;
            } else {
                cache.set(w, w);
                if (cache.size() > 64) cache.popitem(false);
            }
        }
        return hits;
    });
    return 0;
}
