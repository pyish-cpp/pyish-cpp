# pyish

`pyish` is a C++ library for giving C++ code a Pythonic semantic layer.

The main motivation is practical: when writing C++ extensions for Python, it is often useful to move polymorphic data across the boundary without inventing a bespoke type system for every project. `pyish` aims to make that kind of code feel more like Python while staying in C++.

## Why This Exists

This library is especially aimed at extension and embedding scenarios where you want:

- Python-like scalar types in C++
- heterogeneous containers
- iterator-friendly traversal
- predictable exceptions and builtin behavior
- a foundation for higher-level libraries like `json`

In other words, the goal is not “reimplement all of Python.” The goal is to make useful C++ libraries feel Pythonic enough that moving data and behavior between C++ and Python becomes simpler.

## Current Scope

`pyish` currently includes:

- Core object protocol via `object<Derived>`
- Python-style exception hierarchy
- `None`, `str`, `Bool`, `Int`, `Float`
- Heterogeneous `Tuple`, `List`, `Dict`
- `Set` and `FrozenSet`
- `Bytes` and `ByteArray`
- `Range` and `Slice`
- Type-erased `AnyObject` and `AnyIterator`
- Builtin-style helpers like `repr`, `len`, `hash`, `iter`, `next`, `sorted`, `reversed`, `enumerate`, `zip`
- An `itertools` module under `modules/itertools`
- A `json` module under `modules/json` (`loads` / `dumps`, built on [yyjson](https://github.com/ibireme/yyjson))

`str` stores UTF-8, so it passes to and from C++ strings and JSON without conversion. Indexing uses a code-point index built on first use: none for ASCII text, whose bytes are its code points, and otherwise a table at one, two or four bytes per code point, as in CPython's PEP 393 (`include/pyish/detail/str_index.h`). Methods that work on bytes (split, strip, replace, slicing) only need to know the text is well-formed, which is checked once and cached, so they never build the table.

Character properties and case mappings (`isalpha`, `upper`, `casefold`, `title`, ...) come from Unicode 16.0 tables built with CPython's rules, so they match Python 3.14 on every code point. The tables are compiled into the `pyish` shared library rather than a header, so they cost nothing per compiled file. `scripts/gen_unicode_tables.py` regenerates `src/unicode_tables.cpp` for another Unicode version.

Some Python features are intentionally incomplete or still represented as `Unsupported`. This is expected: the project is being built around the pieces that are most useful for real library work.

## Example

```cpp
#include <pyish.h>

using namespace pyish;

int main() {
    Dict payload{
        {"name", "example"},
        {"count", 3},
        {"values", List{1, 2, 3}},
        {"enabled", true},
    };

    auto keys = payload.keys();
    auto it = iter(keys);

    while (true) {
        try {
            AnyObject key = next(it);
        } catch (const StopIteration&) {
            break;
        }
    }
}
```

## JSON

```cpp
#include <json.h>

using namespace pyish;

AnyObject value = json::loads(R"({"name": "example", "values": [1, 2, 3]})");
const Dict& object = value.as<Dict>();
Int first = object.at("values").as<List>().at(0).as<Int>();

str text = json::dumps(value);  // {"name":"example","values":[1,2,3]}
```

Parsed JSON becomes ordinary `pyish` values, so it can be inspected and modified like any other `Dict` or `List`, and `dumps` serializes the same object graph. Behavior follows Python's `json` where it matters: integers of any size stay exact, and duplicate keys keep the last value.

On a 452 KB benchmark document, `loads` takes about 1.0 ms and `dumps` about 0.4 ms in a Release build, roughly 3x and 8x faster than CPython's `json` (`modules/json/benchmarks`).

## Attributes

A type gets Python-style dynamic attributes by declaring a `__dict__` member, as a Python class instance has one and an `int` does not:

```cpp
struct Point : object<Point> {
    InstanceDict __dict__;
};

Point p;
setattr(p, "label", AnyObject(str("origin")));
str label = getattr(p, "label").as<str>();
```

The attributes are stored in the object: a copy gets its own copy of them, and they are destroyed with it. `InstanceDict` is one null pointer until the first attribute is set. On a type without it, `setattr`, `delattr` and `vars` do not compile, and `getattr` and `hasattr` find nothing.

## Building

Requirements:

- CMake 3.20+
- A C++20 compiler
- Python 3, optional: enables the differential tests (the per-code-point Unicode test needs a Python with the same Unicode version as the tables, e.g. 3.14 for 16.0; with another it is skipped)

Build (defaults to a Release build):

```bash
cmake -S . -B build
cmake --build build
```

Run tests:

```bash
cd build
ctest --output-on-failure
```

`build/tests/benchmarks/str_benchmarks` times common `str` operations (`tests/benchmarks/python_str.py` times the same in CPython), and `build/modules/json/benchmarks/json_benchmarks` the json module.

The differential tests in `tests/differential` run `Int` arithmetic and `str` methods on many inputs and compare every result with CPython. `str` matches Python on all of them, except that `repr` always uses double quotes (a deliberate pyish convention); any new difference must be listed, with its reason, in `tests/differential/check_str.py`.

## Project Layout

- [include/pyish.h](include/pyish.h): main public umbrella header
- [include/pyish/builtins](include/pyish/builtins): builtin-style types and helpers
- [include/pyish/collections/abc](include/pyish/collections/abc): sequence mixins
- [modules](modules): separately built extension-style modules
- [tests](tests): test suites
- [scripts](scripts): project utilities
