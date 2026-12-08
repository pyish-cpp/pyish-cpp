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
- `io`: `open` for text and binary files, `print`, `input`, and `sys.stdin` / `stdout` / `stderr`
- An `itertools` module under `modules/itertools`
- A `json` module under `modules/json` (`loads` / `dumps`, built on [yyjson](https://github.com/ibireme/yyjson))
- A `logging` module under `modules/logging` (`#include <pyish/logging.h>`): loggers, handlers, formatters, filters, `basicConfig` and `config::dictConfig`
- A `time` module under `modules/time` (`#include <pyish/time.h>`): clocks, `struct_time`, `gmtime` / `localtime` / `mktime`, `strftime`, `asctime` / `ctime` and the local time zone, compared with CPython across time zones

`str` stores UTF-8, so it passes to and from C++ strings and JSON without conversion. Indexing uses a code-point index built on first use: none for ASCII text, whose bytes are its code points, and otherwise a table at one, two or four bytes per code point, as in CPython's PEP 393 (`include/pyish/detail/str_index.h`). Methods that work on bytes (split, strip, replace, slicing) only need to know the text is well-formed, which is checked once and cached, so they never build the table.

`str % args` is Python's printf-style formatting (`str("%s: %d rows") % Tuple{name, n}`, `%(key)s` with a `Dict`), with CPython's conversions, flags and error messages; a differential test compares about 24,000 formats and arguments with CPython.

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

## Files and printing

```cpp
auto f = open("data.txt");                  // text: str in and out
for (const str& line : f) {
    print(line.strip(), kw::end = "");      // Python's keyword arguments are in pyish::kw
}

auto out = open("out.txt", "w", -1, "latin-1");   // open(file, mode, buffering, encoding,
out.write(str("café\n"));                         //      errors, newline, closefd)

auto image = open<Bytes>("logo.png");       // binary: Bytes in and out
Bytes header = image.read(8);
```

`open` takes Python's modes, encodings (`utf-8`, `ascii`, `latin-1`), error handlers and newline modes, and raises Python's exceptions with Python's messages (`FileNotFoundError: [Errno 2] No such file or directory: 'x'`). Because C++ needs one return type per call, text and binary files are told apart by type: `open(...)` returns a text file, `open<Bytes>(...)` a binary one. Files close when they go out of scope. `print` writes `str()` of its arguments to `sys::stdout_()` by default (the `_` because `stdout` is a C macro).

Reading checks the bytes once as they arrive, and each line is copied out already known to be ASCII or well-formed UTF-8, so `str` methods on it never check it again. Iterating lines, `read()`, `readlines()`, writing and `print` are all faster than CPython 3.14 on a 21 MB file, from 1.1x (`readlines()`) to 4x (`print`) (`tests/benchmarks/io.b.cpp`, `python_io.py`). `tests/differential/check_io.py` reads and writes random files, with ill-formed bytes and every kind of newline, through every codec, handler and newline mode with tiny buffers, and compares each result with CPython.

## Logging

```cpp
#include <pyish/logging.h>

namespace logging = pyish::logging;

logging::basicConfig({.level = logging::INFO, .format = "%(asctime)s %(levelname)s %(name)s: %(message)s"});
auto& log = logging::getLogger("app.db");
log.info("loaded %d rows from %s", n, path);    // formatted only if emitted
log.debug("cache %r", key);                     // disabled: one comparison, 1.6 ns

try { ... } catch (...) { log.exception("query failed"); }
```

Python's logging: the logger hierarchy and propagation, levels, `Filter`s, `Formatter` with Python's record attributes (`%(levelname)-8s`, `%(asctime)s`, ...), `StreamHandler`, `FileHandler`, `NullHandler`, `handlers::RotatingFileHandler`, `basicConfig`, `disable`, `lastResort`, and `config::dictConfig` (so a configuration can come from JSON). Messages use Python's lazy `%` formatting; keyword arguments are `kw::exc_info`, `kw::extra` and `kw::stack_info`. Records know their call site through `std::source_location`. As C++ has no tracebacks, an exception is shown as its type and message.

`modules/logging/tests/check_logging.py` runs scenarios (configuration, hierarchies, filters, formats, errors, `dictConfig`, rotation) with pyish and CPython and compares stdout, stderr and the files written. Calls are 2.6x (to a file) to 48x (disabled) faster than CPython 3.14 (`modules/logging/benchmarks`).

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

`build/tests/benchmarks/str_benchmarks` times common `str` operations and `io_benchmarks` file reading and writing (`tests/benchmarks/python_str.py` and `python_io.py` time the same in CPython), and `build/modules/json/benchmarks/json_benchmarks` the json module.

The differential tests in `tests/differential` run `Int` arithmetic, `str` methods and codecs, `Float`'s text form, and file reading and writing on many inputs and compare every result with CPython. `str` matches Python on all of them, except that `repr` always uses double quotes (a deliberate pyish convention); any new difference must be listed, with its reason, in `tests/differential/check_str.py`.

## Project Layout

- [include/pyish.h](include/pyish.h): main public umbrella header
- [include/pyish/builtins](include/pyish/builtins): builtin-style types and helpers
- [include/pyish/collections/abc](include/pyish/collections/abc): sequence mixins
- [modules](modules): separately built extension-style modules
- [tests](tests): test suites
- [scripts](scripts): project utilities
