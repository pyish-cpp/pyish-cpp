# itertools

Python's `itertools` iterators for pyish values.

```cpp
#include <itertools.h>         // CMake: target_link_libraries(app PRIVATE itertools)
```

Each function returns an `AnyIterator`, which yields `AnyObject`s. Take items with `next()`
(which raises `StopIteration` at the end, as Python's does) or collect them with `list()`. The
inputs can be any pyish iterable: `List`, `Tuple`, `str`, `Range`, another `AnyIterator`, and so on.

## Infinite iterators

<!-- example: examples/itertools_examples.cpp#infinite -->
```cpp
print(list(itertools::islice(itertools::count(10, 5), 4)));
print(list(itertools::islice(itertools::cycle(str("ab")), 5)));
print(list(itertools::repeat("x", 3)));
```

<!-- output: examples/itertools_examples.cpp#infinite -->
```text
[10, 15, 20, 25]
["a", "b", "a", "b", "a"]
["x", "x", "x"]
```

(pyish's `repr` quotes strings with double quotes; Python's shows `['a', 'b', ...]`.)

## Combining iterables

`zip_longest_with` is `zip_longest(..., fillvalue=...)`:

<!-- example: examples/itertools_examples.cpp#combining -->
```cpp
print(list(itertools::chain(List{1, 2}, Tuple{"a"}, str("bc"))));
print(list(itertools::zip_longest(List{1, 2, 3}, str("ab"))));
print(list(itertools::zip_longest_with(AnyObject(0), List{1, 2, 3}, List{10})));
```

<!-- output: examples/itertools_examples.cpp#combining -->
```text
[1, 2, "a", "b", "c"]
[(1, "a"), (2, "b"), (3, None)]
[(1, 10), (2, 0), (3, 0)]
```

## Selecting and running totals

<!-- example: examples/itertools_examples.cpp#selecting -->
```cpp
List letters{"a", "b", "c", "d", "e"};
print(list(itertools::islice(letters, 1, 5, 2)));
print(list(itertools::compress(letters, List{1, 0, 1, 0, 1})));
print(list(itertools::enumerate(str("xyz"), Int(1))));
print(list(itertools::accumulate(List{1, 2, 3, 4})));
```

<!-- output: examples/itertools_examples.cpp#selecting -->
```text
["b", "d"]
["a", "c", "e"]
[(1, "x"), (2, "y"), (3, "z")]
[1, 3, 6, 10]
```

## Stepping by hand

<!-- example: examples/itertools_examples.cpp#stepping -->
```cpp
AnyIterator squares = itertools::count();
for (;;) {
    const Int n = next(squares).as<Int>();
    if (n * n > 30) break;
    print(n * n, kw::end = " ");
}
print();
```

<!-- output: examples/itertools_examples.cpp#stepping -->
```text
0 1 4 9 16 25 
```

## Reference

| pyish | Python |
|---|---|
| `count(start = 0, step = 1)` | `count(start, step)` |
| `repeat(value)`, `repeat(value, times)` | `repeat(object[, times])` |
| `cycle(iterable)` | `cycle(iterable)` |
| `chain(iterables...)` | `chain(*iterables)` |
| `islice(iterable, stop)`, `islice(iterable, start, stop, step = 1)` | `islice(...)`; a step of 0 raises `ValueError` |
| `enumerate(iterable, start = 0)` | the builtin `enumerate` |
| `accumulate(iterable)` | `accumulate(iterable)`: running sums with `+` |
| `compress(data, selectors)` | `compress(data, selectors)` |
| `zip_longest(iterables...)`, `zip_longest_with(fillvalue, iterables...)` | `zip_longest(*iterables, fillvalue=None)` |

## Not yet

`accumulate`'s `func` and `initial`, `product`, `permutations`, `combinations`,
`combinations_with_replacement`, `groupby`, `takewhile`, `dropwhile`, `filterfalse`, `starmap`,
`tee`, `pairwise` and `batched`.
