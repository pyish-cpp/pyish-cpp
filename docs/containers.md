# Containers and loops

`List`, `Tuple`, `Dict`, `Set` and `FrozenSet` hold `AnyObject`s, Python's values of any type.
`Range`, `str`, `Bytes` and `ByteArray` are sequences too. A range-for loop walks any of them
and sees what Python's `for` sees.

## Loops

A list, tuple or set gives its items. A dict gives its keys, and `items()` gives (key, value)
pairs to unpack. `range` gives `Int`s, a `str` gives one-character `str`s, and `Bytes` gives
each byte as an `Int`.

<!-- example: examples/containers_examples.cpp#loops -->
```cpp
List words{"pear", "fig", "plum"};
for (const AnyObject& w : words) print(w);

Dict stock{{"pear", 3}, {"fig", 0}};
for (const AnyObject& name : stock) print(name);              // keys, as in Python
for (auto [name, count] : stock.items()) print(name, count);

for (const Int& i : range(3)) print(i, i * i);
for (const str& ch : str("añ€")) print(ch, ch.utf8_ref().size());
for (const Int& b : Bytes("hi")) print(b);
```

<!-- output: examples/containers_examples.cpp#loops -->
```text
pear
fig
plum
pear
fig
pear 3
fig 0
0 0
1 1
2 4
a 1
ñ 2
€ 3
104
105
```

The items come by reference: no copies, and no `StopIteration` to end the loop. These loops run
as fast as a loop over a `std::vector`, 20 to 30 times faster than CPython's
(`tests/benchmarks/iteration.b.cpp` and `python_iteration.py`).

The iterators work with the standard algorithms (`std::find`, `std::count_if`, ...).

## Builtins

`sum`, `min`, `max`, `any`, `all`, `sorted`, `list`, `tuple_` and `reversed` take any of these
containers, and their results are Python's. `sum` adds as CPython does: exactly for ints, and
with Neumaier's compensation for floats, so `sum` of ten `0.1`s is `1.0`.

<!-- example: examples/containers_examples.cpp#builtins -->
```cpp
List prices{2.5, 0.1, 0.2};
print(sum(prices), min(prices), max(prices), sorted(prices));
Dict stock{{"pear", 3}, {"fig", 0}};
print(list(stock.items()), sum(stock.values()), any(stock.values()), all(stock.values()));
print(list(range(1, 10, 3)), tuple_(str("ab")));
```

<!-- output: examples/containers_examples.cpp#builtins -->
```text
2.8 0.1 2.5 [0.1, 0.2, 2.5]
[("pear", 3), ("fig", 0)] 3 True False
[1, 4, 7] ("a", "b")
```

## Changing a container inside its loop

As in Python, a loop over a list runs to the list's current length, so items appended inside it
are visited. A dict or set that changes size inside its loop raises `RuntimeError` at the next
step; changing a dict's values is fine.

<!-- example: examples/containers_examples.cpp#mutation -->
```cpp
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
```

<!-- output: examples/containers_examples.cpp#mutation -->
```text
[1, 2, 3, 4, 5]
RuntimeError: dictionary changed size during iteration
```

The iterators hold the container and an index, not pointers into its storage, so changing the
container never leaves the loop reading freed memory. The item a loop step gets is a reference,
though, and like a reference into a `std::vector` it is good only until the container changes:
read it before appending, as above, not after.

## Dict views

`keys()`, `values()` and `items()` are live views, as Python's: they show the dict as it is now.

<!-- example: examples/containers_examples.cpp#views -->
```cpp
Dict d{{"a", 1}};
auto keys = d.keys();
d.set("b", 2);
print(keys, len(keys), keys.contains("b"));
print(d.items().contains(Tuple{"b", 2}));
```

<!-- output: examples/containers_examples.cpp#views -->
```text
dict_keys(["a", "b"]) 2 True
True
```

A view refers to its dict, so it must not outlive it, as with `std::string_view`. A view of a
temporary dict (`make_dict().keys()`) keeps the dict alive.

## Numbers as keys and in order

As in Python, `True`, `1` and `1.0` are equal and hash alike, so they are one key in a `Dict` or
`Set`, and `hash()` of a number is Python's. Numbers of different types order by value, exactly
(`2**53 + 1 > 2.0**53`). Values that Python cannot order, such as a `str` and an `int`, raise
Python's `TypeError` from `<`, `sorted` and `min`, and `sort` is stable, as Python's is.

## Not there yet

- `AnyObject` has no `begin()`/`end()`: loop over `obj.as<List>()`.
- Python's `iter()` and `next()` are there, but `iter(list)` copies the list; range-for doesn't.
