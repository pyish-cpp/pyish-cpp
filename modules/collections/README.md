# collections

Python's `collections` module: `Counter`, `defaultdict`, `deque` and `OrderedDict`.

```cpp
#include <pyish/collections.h>  // CMake: target_link_libraries(app PRIVATE pyish::collections)
```

Everything is in `pyish::collections`. Keys are any hashable pyish value, and are looked up
without being copied; equal numbers are one key, as in Python (`1`, `1.0` and `True`).

## Counter

A dict of counts. `counts[key]` is 0 for a missing key, and reading it does not add the key.
`+= 1` and `= n` write the count. `most_common`, `total`, `elements`, `update`, `subtract` and
the arithmetic `+`, `-`, `&`, `|` (which keep only positive counts) are Python's.

<!-- example: examples/collections_examples.cpp#counter -->
```cpp
Counter words(str("the cat and the hat and the bat").split());
print(words.most_common(2));
print(words["the"], words["dog"], words.total());   // a missing word counts 0

Counter letters;
for (const str& ch : str("hello")) letters[ch] += 1;
print(letters);
print(letters - Counter(str("lo")), letters & Counter(str("ll")));
```

<!-- output: examples/collections_examples.cpp#counter -->
```text
[("the", 3), ("and", 2)]
3 0 8
Counter({"l": 2, "h": 1, "e": 1, "o": 1})
Counter({"h": 1, "e": 1, "l": 1}) Counter({"l": 2})
```

`Counter(iterable)` counts the items of a `List`, `str`, `range` or any other iterable;
`Counter{{"a", 2}, {"b", 1}}` gives the counts directly.

## defaultdict

`defaultdict<V>` holds values of type `V` and makes `V()` for a missing key on `d[key]`, as
Python's `defaultdict(list)` and `defaultdict(int)` do. The values are stored as `V`, so they
change in place: `groups[k].append(x)`. Another factory can be given:
`defaultdict<Int>([] { return Int(1); })`, or `nullptr` for Python's `defaultdict(None)`, where
a missing key raises `KeyError`. `get()` and `at()` never call the factory.

<!-- example: examples/collections_examples.cpp#defaultdict -->
```cpp
defaultdict<List> by_letter;                         // defaultdict(list)
for (const str& word : str("apple avocado banana cherry blueberry").split()) {
    by_letter[word.slice(0, 1)].append(word);
}
print(by_letter);
print(by_letter["b"], by_letter.contains("z"));

defaultdict<Int> totals;                             // defaultdict(int)
for (auto [fruit, n] : Dict{{"pear", 2}, {"fig", 3}}.items()) totals[fruit] = totals[fruit] + n.as<Int>();
print(totals.to_dict());
```

<!-- output: examples/collections_examples.cpp#defaultdict -->
```text
defaultdict(<class 'list'>, {"a": ["apple", "avocado"], "b": ["banana", "blueberry"], "c": ["cherry"]})
["banana", "blueberry"] False
{"pear": 2, "fig": 3}
```

`to_dict()` gives a plain `Dict` (Python's `dict(d)`), for `json` and other code that takes one.

## deque

Appends and pops at both ends in O(1), indexing in O(1) (a ring buffer), and with a `maxlen`,
appending to a full deque drops an item from the other end.

<!-- example: examples/collections_examples.cpp#deque -->
```cpp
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
```

<!-- output: examples/collections_examples.cpp#deque -->
```text
deque([1, 2, 3]) 0 4 3
deque([3, 1, 2])
deque([3, 4, 5], maxlen=3)
```

`extend`, `extendleft`, `insert`, `remove`, `index`, `count`, `reverse`, `rotate`, `clear`,
`d[i] = x`, `__delitem__` and comparisons are Python's, with Python's errors (`IndexError("pop
from an empty deque")`, ...).

## OrderedDict

A dict whose order matters for equality, and which can reorder: `move_to_end(key, last)` and
`popitem(last)` are O(1), so it serves as an LRU cache. Compared with a `Dict`, only the items
matter, as in Python.

<!-- example: examples/collections_examples.cpp#ordereddict -->
```cpp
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
```

<!-- output: examples/collections_examples.cpp#ordereddict -->
```text
evict ("about", "ABOUT")
evict ("home", "HOME")
OrderedDict({"blog": "BLOG", "contact": "CONTACT"}) True
```

## Loops

Each one works with range-for: a `deque` gives its items, the others their keys, and
`items()`, `keys()` and `values()` work as for a `Dict`. Adding or removing keys inside the loop
raises `RuntimeError` at the next step, with Python's message; changing values is fine.

<!-- example: examples/collections_examples.cpp#loops -->
```cpp
Counter stock{{"pear", 3}, {"fig", 0}};
for (auto [fruit, count] : stock.items()) print(fruit, count);
try {
    for (const AnyObject& fruit : stock) stock[fruit.as<str>() + str("s")] += 1;
} catch (const RuntimeError& e) {
    print("RuntimeError:", e.what());
}
```

<!-- output: examples/collections_examples.cpp#loops -->
```text
pear 3
fig 0
RuntimeError: dictionary changed size during iteration
```

## Differences from Python

- `Counter`'s counts are `Int`s, and a `defaultdict<V>`'s values are `V`s: Python allows any
  value in either.
- An `OrderedDict` changed inside a loop over it raises `RuntimeError` at the next step. CPython
  lets a loop finish quietly in a few such cases (a key added during its last step).
- `keys()`, `values()` and `items()` give ranges to loop over and `len()`, not full views.
- pyish's `repr` quotes strings with double quotes.
- Not yet: `namedtuple`, `ChainMap`, `UserDict`, `UserList`, `UserString`, and `reversed()` of an
  `OrderedDict` or a `deque`.

## Tests and speed

`tests/check_collections.py` runs random sequences of operations (48,160 results) on each type
with pyish and with CPython, and compares every result and repr. Against CPython 3.14
(`benchmarks/collections.b.cpp` and `benchmarks/python_collections.py`, ns per operation):

| | pyish | CPython 3.14 |
|---|---:|---:|
| `deque` append + popleft | 12.5 | 28.8 |
| `deque(maxlen=100)` append | 5.7 | 11.9 |
| loop over a `deque` | 0.25 | 8.4 |
| `Counter(words)` | 14.7 | 24.9 |
| `counts[w] += 1` | 21.8 | 68.2 |
| `most_common(10)` of 100 | 724 | 3,578 |
| `defaultdict(list)` append | 25.8 | 24.6 |
| `OrderedDict` LRU get or put | 76.3 | 90.1 |
