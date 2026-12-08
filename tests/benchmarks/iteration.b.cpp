// Times walking pyish containers, in ns per item. Build in Release (the default). Each row is
// the best of several runs. python_iteration.py runs the same loops in CPython.
//
// "for" rows use range-for; "__next__" rows the Python protocol (iter() then __next__ until
// StopIteration), which is how loops ran before range-for.
#include <pyish.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

using namespace pyish;

namespace {

using Clock = std::chrono::steady_clock;

volatile std::size_t sink;

template<typename Fn>
void run(const char* name, std::size_t items, int iterations, Fn&& fn) {
    constexpr int runs = 7;
    double best = 1e300;
    for (int r = 0; r < runs; ++r) {
        std::size_t total = 0;
        const auto start = Clock::now();
        for (int i = 0; i < iterations; ++i) {
            total += fn();
        }
        const auto end = Clock::now();
        sink = total;
        best = std::min(best, std::chrono::duration<double, std::nano>(end - start).count() / iterations);
    }
    std::printf("  %-32s %8.2f ns/item\n", name, best / static_cast<double>(items));
}

std::size_t truthy(const AnyObject& v) { return v.is<Int>() ? static_cast<std::size_t>(v.as<Int>().to_int64()) : 1; }

} // namespace

int main() {
    constexpr int n = 1000;
    List list;
    Dict dict;
    Set set;
    std::vector<AnyObject> vec;
    for (int i = 0; i < n; ++i) {
        list.append(AnyObject(Int(i)));
        vec.emplace_back(Int(i));
        dict.set(Int(i), Int(i));
        set.add(Int(i));
    }
    std::string text;
    for (int i = 0; i < n / 10; ++i) text += "abcdefghi ";
    const str ascii(text);
    std::string utext;
    for (int i = 0; i < n / 10; ++i) utext += "äöü日本語ßé €";
    const str nonascii(utext);

    std::printf("loops over %d items\n", n);
    run("std::vector<AnyObject> for", n, 20000, [&] {
        std::size_t t = 0;
        for (const auto& v : vec) t += truthy(v);
        return t;
    });
    run("List for", n, 20000, [&] {
        std::size_t t = 0;
        for (const auto& v : list) t += truthy(v);
        return t;
    });
    run("List __next__", n, 200, [&] {
        std::size_t t = 0;
        auto it = iter(list);
        try {
            while (true) t += truthy(it.__next__());
        } catch (const StopIteration&) {}
        return t;
    });
    run("Dict for (keys)", n, 20000, [&] {
        std::size_t t = 0;
        for (const auto& k : dict) t += truthy(k);
        return t;
    });
    run("Dict items() for", n, 20000, [&] {
        std::size_t t = 0;
        for (auto [k, v] : dict.items()) t += truthy(k) + truthy(v);
        return t;
    });
    run("Dict __next__", n, 200, [&] {
        std::size_t t = 0;
        auto it = iter(dict);
        try {
            while (true) t += truthy(it.__next__());
        } catch (const StopIteration&) {}
        return t;
    });
    run("Set for", n, 20000, [&] {
        std::size_t t = 0;
        for (const auto& v : set) t += truthy(v);
        return t;
    });
    run("range for", n, 20000, [&] {
        std::size_t t = 0;
        for (const Int& i : range(n)) t += static_cast<std::size_t>(i.to_int64());
        return t;
    });
    run("str for (ascii)", n, 5000, [&] {
        std::size_t t = 0;
        for (const str& c : ascii) t += c.utf8_ref().size();
        return t;
    });
    run("str for (non-ascii)", nonascii.length(), 5000, [&] {
        std::size_t t = 0;
        for (const str& c : nonascii) t += c.utf8_ref().size();
        return t;
    });
    run("sum(list)", n, 20000, [&] { return static_cast<std::size_t>(sum(list).as<Int>().to_int64()); });
    run("max(list)", n, 20000, [&] { return static_cast<std::size_t>(max(list).as<Int>().to_int64()); });
    run("list(range(n))", n, 5000, [&] { return pyish::list(range(n)).size(); });
    run("list(dict.items())", n, 2000, [&] { return pyish::list(dict.items()).size(); });
    return 0;
}
