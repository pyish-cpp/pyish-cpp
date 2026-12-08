// Unit tests for pyish's collections. Expected values are CPython 3.14's (with pyish's
// double-quoted str repr); check_collections.py compares random operation sequences too.
#include <gtest/gtest.h>
#include <pyish/collections.h>

#include <string>
#include <vector>

using namespace pyish;
using namespace pyish::collections;

namespace {

std::string r(const AnyObject& v) { return v.repr().utf8(); }

template<typename T>
std::string message(T&& fn) {
    try {
        fn();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "no exception";
}

} // namespace

// ——— deque ———

TEST(DequeTest, AppendPopBothEnds) {
    deque d;
    EXPECT_EQ(r(d), "deque([])");
    d.append(1);
    d.append(2);
    d.appendleft(0);
    EXPECT_EQ(r(d), "deque([0, 1, 2])");
    EXPECT_EQ(r(d.pop()), "2");
    EXPECT_EQ(r(d.popleft()), "0");
    EXPECT_EQ(r(d), "deque([1])");
    d.pop();
    EXPECT_EQ(message([&] { d.pop(); }), "pop from an empty deque");
    EXPECT_EQ(message([&] { d.popleft(); }), "pop from an empty deque");
}

TEST(DequeTest, GrowsAcrossTheRing) {
    deque d;
    for (int i = 0; i < 100; ++i) {
        d.append(i);
        d.appendleft(-i);
        if (i % 3 == 0) d.popleft();
    }
    List expected;
    for (const AnyObject& v : d) expected.append(v);
    EXPECT_EQ(d.size(), 166u);
    EXPECT_EQ(r(d[0]), "-98");  // the last popleft took -99
    EXPECT_EQ(r(d[-1]), "99");
    EXPECT_EQ(expected.size(), d.size());
}

TEST(DequeTest, Maxlen) {
    deque d({1, 2, 3}, 3);
    EXPECT_EQ(r(d), "deque([1, 2, 3], maxlen=3)");
    d.append(4);
    EXPECT_EQ(r(d), "deque([2, 3, 4], maxlen=3)");
    d.appendleft(1);
    EXPECT_EQ(r(d), "deque([1, 2, 3], maxlen=3)");
    EXPECT_EQ(message([&] { d.insert(0, 5); }), "deque already at its maximum size");
    deque zero({}, 0);
    zero.append(1);
    EXPECT_EQ(r(zero), "deque([], maxlen=0)");
    deque last(range(10), 3);
    EXPECT_EQ(r(last), "deque([7, 8, 9], maxlen=3)");
}

TEST(DequeTest, IndexingAndSearch) {
    deque d(str("abcab"));
    EXPECT_EQ(r(d[1]), "\"b\"");
    EXPECT_EQ(r(d[-1]), "\"b\"");
    EXPECT_EQ(message([&] { (void)d[5]; }), "deque index out of range");
    EXPECT_EQ(message([&] { (void)d[-6]; }), "deque index out of range");
    EXPECT_EQ(d.count("a"), 2u);
    EXPECT_EQ(d.index("b"), 1u);
    EXPECT_EQ(d.index("b", 2), 4u);
    EXPECT_EQ(d.index("a", -2), 3u);
    EXPECT_EQ(message([&] { (void)d.index("z"); }), "deque.index(x): x not in deque");
    EXPECT_TRUE(d.contains("c"));
    d.remove("a");
    EXPECT_EQ(r(d), "deque([\"b\", \"c\", \"a\", \"b\"])");
    EXPECT_EQ(message([&] { d.remove("z"); }), "deque.remove(x): x not in deque");
    d[0] = AnyObject("B");
    d.__delitem__(Int(-1));
    EXPECT_EQ(r(d), "deque([\"B\", \"c\", \"a\"])");
}

TEST(DequeTest, RotateInsertReverseExtend) {
    deque d(range(5));
    d.rotate(2);
    EXPECT_EQ(r(d), "deque([3, 4, 0, 1, 2])");
    d.rotate(-3);
    EXPECT_EQ(r(d), "deque([1, 2, 3, 4, 0])");
    d.rotate(11);
    EXPECT_EQ(r(d), "deque([0, 1, 2, 3, 4])");
    d.insert(2, "x");
    d.insert(-1, "y");
    d.insert(100, "z");
    d.insert(-100, "w");
    EXPECT_EQ(r(d), "deque([\"w\", 0, 1, \"x\", 2, 3, \"y\", 4, \"z\"])");
    d.reverse();
    EXPECT_EQ(r(d[0]), "\"z\"");
    deque e{1, 2};
    e.extendleft(List{3, 4});
    EXPECT_EQ(r(e), "deque([4, 3, 1, 2])");
    e.extend(e);
    EXPECT_EQ(r(e), "deque([4, 3, 1, 2, 4, 3, 1, 2])");
    EXPECT_EQ(r(deque({1, 2}, 2) + deque{3}), "deque([2, 3], maxlen=2)");
}

TEST(DequeTest, CompareAndIterate) {
    EXPECT_TRUE(deque({1, 2}) < deque({1, 3}));
    EXPECT_TRUE(deque({1}) < deque({1, 0}));
    EXPECT_TRUE(deque({1, 2}) == deque({1, 2}));
    EXPECT_FALSE(AnyObject(deque({1})) == AnyObject(List{1}));
    EXPECT_EQ(message([] { (void)hash(deque()); }), "unhashable type: 'collections.deque'");

    deque d{1, 2};
    for (AnyObject& v : d) v = AnyObject(Int(7));  // setting items is fine
    EXPECT_EQ(r(d), "deque([7, 7])");
    EXPECT_EQ(message([&] {
        for (const AnyObject& v : d) d.append(v);
    }), "deque mutated during iteration");
    EXPECT_EQ(r(sum(deque{1, 2, 3})), "6");
    EXPECT_EQ(r(list(deque(str("ab")))), "[\"a\", \"b\"]");
    d.clear();
    EXPECT_FALSE(d.__bool__());
}

// ——— Counter ———

TEST(CounterTest, CountsAndRepr) {
    EXPECT_EQ(r(Counter()), "Counter()");
    Counter c(str("abracadabra"));
    EXPECT_EQ(r(c), "Counter({\"a\": 5, \"b\": 2, \"r\": 2, \"c\": 1, \"d\": 1})");
    EXPECT_EQ(r(c.most_common(2)), "[(\"a\", 5), (\"b\", 2)]");
    EXPECT_EQ(r(c.most_common(0)), "[]");
    EXPECT_EQ(r(c["z"]), "0");
    EXPECT_EQ(c.size(), 5u);  // reading a missing key does not add it
    EXPECT_EQ(r(c.total()), "11");
    EXPECT_EQ(r(Counter(List{"x", 1, "x", 1.0, true})), "Counter({1: 3, \"x\": 2})");
    EXPECT_EQ(message([] { (void)Counter::fromkeys(List{}); }),
        "Counter.fromkeys() is undefined.  Use Counter(iterable) instead.");
}

TEST(CounterTest, ChangeCounts) {
    Counter c;
    c["a"] += 2;
    ++c["b"];
    c["c"] = 5;
    c["c"] -= 1;
    --c["d"];
    EXPECT_EQ(r(c), "Counter({\"c\": 4, \"a\": 2, \"b\": 1, \"d\": -1})");
    EXPECT_TRUE(c["a"] == 2);
    EXPECT_TRUE(c["c"] > 3);
    c.update(str("aab"));
    c.subtract(List{"c", "c"});
    EXPECT_EQ(r(c), "Counter({\"a\": 4, \"b\": 2, \"c\": 2, \"d\": -1})");
    c.update(Counter{{"a", 1}, {"e", 7}});
    c.update(Dict{{"b", 10}});
    EXPECT_EQ(r(c), "Counter({\"b\": 12, \"e\": 7, \"a\": 5, \"c\": 2, \"d\": -1})");
    EXPECT_EQ(r(c.pop("e")), "7");
    EXPECT_EQ(message([&] { c.pop("e"); }), "\"e\"");
    EXPECT_EQ(r(c.popitem()), "(\"d\", -1)");
    EXPECT_EQ(r(Counter{{"a", 2}, {"b", 0}, {"c", 1}}.elements()), "[\"a\", \"a\", \"c\"]");
}

TEST(CounterTest, Arithmetic) {
    const Counter ab(str("ab"));
    const Counter bc(str("bc"));
    const Counter abb(str("abb"));
    EXPECT_EQ(r(ab + bc), "Counter({\"b\": 2, \"a\": 1, \"c\": 1})");
    EXPECT_EQ(r(abb - bc), "Counter({\"a\": 1, \"b\": 1})");
    EXPECT_EQ(r(abb & bc), "Counter({\"b\": 1})");
    EXPECT_EQ(r(abb | bc), "Counter({\"b\": 2, \"a\": 1, \"c\": 1})");
    const Counter mixed{{"a", 1}, {"b", -2}};
    EXPECT_EQ(r(+mixed), "Counter({\"a\": 1})");
    EXPECT_EQ(r(-mixed), "Counter({\"b\": 2})");
    Counter c = abb;
    c -= Counter(str("aaab"));
    EXPECT_EQ(r(c), "Counter({\"b\": 1})");
    c += Counter{{"z", -1}, {"b", 1}};
    EXPECT_EQ(r(c), "Counter({\"b\": 2})");
    c |= Counter{{"b", 1}, {"q", 3}};
    EXPECT_EQ(r(c), "Counter({\"q\": 3, \"b\": 2})");
    c &= Counter{{"q", 1}};
    EXPECT_EQ(r(c), "Counter({\"q\": 1})");

    EXPECT_TRUE(Counter({{"a", 1}}) == Counter({{"a", 1}, {"b", 0}}));
    EXPECT_TRUE(Counter({{"a", 1}}) <= Counter({{"a", 2}}));
    EXPECT_TRUE(Counter({{"a", 1}}) < Counter({{"a", 2}}));
    EXPECT_FALSE(Counter({{"a", 1}}) < Counter({{"a", 1}}));
}

TEST(CounterTest, Iteration) {
    Counter c(str("abca"));
    std::vector<std::string> seen;
    for (auto [key, count] : c.items()) seen.push_back(key.as<str>().utf8() + count.to_string());
    EXPECT_EQ(seen, (std::vector<std::string>{"a2", "b1", "c1"}));
    EXPECT_EQ(r(list(c)), "[\"a\", \"b\", \"c\"]");
    EXPECT_EQ(r(sum(c.values())), "4");
    EXPECT_EQ(message([&] {
        for (const AnyObject& k : c) c["z" + k.as<str>().utf8()] += 1;
    }), "dictionary changed size during iteration");
    EXPECT_EQ(r(c.to_dict()), "{\"a\": 2, \"b\": 1, \"c\": 1, \"za\": 1}");
}

// ——— defaultdict ———

TEST(DefaultDictTest, MakesMissingValues) {
    defaultdict<List> groups;
    EXPECT_EQ(r(groups), "defaultdict(<class 'list'>, {})");
    for (const str& word : str("apple avocado banana blueberry cherry").split()) {
        groups[word.slice(0, 1)].append(word);
    }
    EXPECT_EQ(r(groups),
        "defaultdict(<class 'list'>, {\"a\": [\"apple\", \"avocado\"], \"b\": [\"banana\", \"blueberry\"], "
        "\"c\": [\"cherry\"]})");

    defaultdict<Int> counts;
    counts["x"] = counts["x"] + Int(1);
    (void)counts["y"];
    EXPECT_EQ(r(counts), "defaultdict(<class 'int'>, {\"x\": 1, \"y\": 0})");
    EXPECT_EQ(r(counts.get("zz")), "None");
    EXPECT_FALSE(counts.contains("zz"));  // get() does not call the factory
    EXPECT_EQ(message([&] { (void)counts.at("zz"); }), "\"zz\"");

    defaultdict<AnyObject> none(nullptr);
    EXPECT_EQ(r(none), "defaultdict(None, {})");
    EXPECT_EQ(message([&] { (void)none["x"]; }), "\"x\"");

    defaultdict<Int> sevens([] { return Int(7); }, {{"a", 1}});
    EXPECT_EQ(r(sevens["b"]), "7");
    EXPECT_EQ(r(sevens.to_dict()), "{\"a\": 1, \"b\": 7}");
    EXPECT_TRUE(sevens == sevens.copy());
    EXPECT_EQ(r(sevens.pop("a")), "1");
    EXPECT_EQ(message([&] { (void)sevens.pop("a"); }), "\"a\"");
}

TEST(DefaultDictTest, Sets) {
    defaultdict<Set> seen;
    seen["a"].add(1);
    seen["a"].add(1);
    seen["b"].add(2);
    EXPECT_EQ(r(seen), "defaultdict(<class 'set'>, {\"a\": {1}, \"b\": {2}})");
}

// ——— OrderedDict ———

TEST(OrderedDictTest, OrderOperations) {
    EXPECT_EQ(r(OrderedDict()), "OrderedDict()");
    OrderedDict od{{"a", 1}, {"b", 2}, {"c", 3}};
    EXPECT_EQ(r(od), "OrderedDict({\"a\": 1, \"b\": 2, \"c\": 3})");
    od.move_to_end("a");
    EXPECT_EQ(r(od), "OrderedDict({\"b\": 2, \"c\": 3, \"a\": 1})");
    od.move_to_end("a", false);
    EXPECT_EQ(r(od), "OrderedDict({\"a\": 1, \"b\": 2, \"c\": 3})");
    EXPECT_EQ(message([&] { od.move_to_end("z"); }), "\"z\"");
    EXPECT_EQ(r(od.popitem()), "(\"c\", 3)");
    EXPECT_EQ(r(od.popitem(false)), "(\"a\", 1)");
    EXPECT_EQ(r(od), "OrderedDict({\"b\": 2})");
    od.popitem();
    EXPECT_EQ(message([&] { od.popitem(); }), "dictionary is empty");
}

TEST(OrderedDictTest, Equality) {
    const OrderedDict ab{{"a", 1}, {"b", 2}};
    const OrderedDict ba{{"b", 2}, {"a", 1}};
    EXPECT_FALSE(ab == ba);
    EXPECT_TRUE(ab == (Dict{{"b", 2}, {"a", 1}}));
    EXPECT_TRUE(ab == OrderedDict(Dict{{"a", 1}, {"b", 2}}));
    EXPECT_EQ(message([&] { (void)(ab < ba); }),
        "'<' not supported between instances of 'collections.OrderedDict' and 'collections.OrderedDict'");
}

// An LRU cache: get moves to the end, a full cache drops the first.
TEST(OrderedDictTest, LruCache) {
    OrderedDict cache;
    const std::size_t capacity = 3;
    auto get = [&](int key) {
        if (cache.contains(key)) {
            cache.move_to_end(key);
            return cache.at(key);
        }
        const AnyObject value(Int(key * key));
        cache.set(key, value);
        if (cache.size() > capacity) cache.popitem(false);
        return value;
    };
    for (int key : {1, 2, 3, 1, 4, 5, 1, 6}) get(key);
    EXPECT_EQ(r(cache), "OrderedDict({5: 25, 1: 1, 6: 36})");

    // Many moves and pops, so the table compacts: the order must survive.
    OrderedDict big;
    for (int i = 0; i < 1000; ++i) big.set(i, i);
    for (int i = 0; i < 1000; i += 2) big.move_to_end(i);
    for (int i = 0; i < 400; ++i) big.popitem(false);
    EXPECT_EQ(big.size(), 600u);
    EXPECT_EQ(r(big.popitem(false)), "(801, 801)");
    EXPECT_EQ(r(big.popitem()), "(998, 998)");
}

TEST(OrderedDictTest, MutationDuringIteration) {
    OrderedDict od{{"a", 1}, {"b", 2}};
    for (const AnyObject& key : od) od.set(ObjectKey(key), 9);  // values may change
    EXPECT_EQ(r(od), "OrderedDict({\"a\": 9, \"b\": 9})");
    EXPECT_EQ(message([&] {
        for (const AnyObject& key : od) {
            (void)key;
            od.set("c", 1);
        }
    }), "OrderedDict mutated during iteration");
}
