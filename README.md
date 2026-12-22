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
- `open`, `print` and `input`, and `sys.stdin` / `stdout` / `stderr`

and these modules (Python's standard library's, and httpx), each with its own documentation and
examples (which the tests compile, run and compare with the documents):

| Module | Include, CMake target | Documentation |
|---|---|---|
| Containers and loops (`List`, `Dict`, `Set`, `range`, `sum`, ...) | `<pyish.h>`, `pyish::core` | [docs/containers.md](docs/containers.md) |
| `str` (methods, Unicode, `%` formatting, codecs) | `<pyish.h>`, `pyish::core` | [docs/str.md](docs/str.md) |
| `io` (`open`, `print`, `input`, standard streams) | `<pyish.h>`, `pyish::core` | [docs/io.md](docs/io.md) |
| `asyncio` (coroutines, tasks, `gather`, cancellation, timeouts; on kqueue or epoll) | `<pyish/asyncio.h>`, `pyish::asyncio` | [modules/asyncio](modules/asyncio/README.md) |
| `collections` (`Counter`, `defaultdict`, `deque`, `OrderedDict`) | `<pyish/collections.h>`, `pyish::collections` | [modules/collections](modules/collections/README.md) |
| `concurrent.futures` (`Future`) | `<pyish/concurrent/futures.h>`, `pyish::concurrent_futures` | [modules/concurrent_futures](modules/concurrent_futures/README.md) |
| `httpx` (Python's HTTP client: `Client`, `AsyncClient`, on libcurl) | `<pyish/httpx.h>`, `pyish::httpx` | [modules/httpx](modules/httpx/README.md) |
| `itertools` | `<itertools.h>`, `pyish::itertools` | [modules/itertools](modules/itertools/README.md) |
| `json` | `<json.h>`, `pyish::json` | [modules/json](modules/json/README.md) |
| `logging` (with `handlers` and `config.dictConfig`) | `<pyish/logging.h>`, `pyish::logging` | [modules/logging](modules/logging/README.md) |
| `multiprocessing.connection` (`Pipe`, `Connection`, `wait`, `Listener`, `Client`; `reduction`'s `send_handle`, `recv_handle`) | `<pyish/multiprocessing/connection.h>`, `pyish::connection` | [modules/connection](modules/connection/README.md) |
| `multiprocessing.shared_memory` (`SharedMemory`) | `<pyish/multiprocessing/shared_memory.h>`, `pyish::shared_memory` | [modules/shared_memory](modules/shared_memory/README.md) |
| `re` (Python's syntax and API, matched by PCRE2 with its JIT) | `<pyish/re.h>`, `pyish::re` | [modules/re](modules/re/README.md) |
| `subprocess` (`Popen`) | `<pyish/subprocess.h>`, `pyish::subprocess` | [modules/subprocess](modules/subprocess/README.md) |
| `time` | `<pyish/time.h>`, `pyish::time` | [modules/time](modules/time/README.md) |
| `unicodedata` (normalization: NFC, NFD, NFKC, NFKD; `decimal`, `digit`, `numeric`, `category`; Unicode 16.0.0) | `<pyish/unicodedata.h>`, `pyish::unicodedata` | [modules/unicodedata](modules/unicodedata/README.md) |
| `urllib.parse` | `<pyish/urllib/parse.h>`, `pyish::urllib` | [modules/urllib](modules/urllib/README.md) |
| `zlib` (`crc32`) | `<pyish/zlib.h>`, `pyish::zlib` | [modules/zlib](modules/zlib/README.md) |

Their behavior is Python's, checked by differential tests against CPython (and httpx against
httpx 0.29), and they are faster than CPython 3.14 on their benchmarks. Some Python features are still missing or represented as
`Unsupported`; each document lists what is not there yet.

## Example

```cpp
#include <json.h>
#include <pyish/logging.h>

using namespace pyish;
```

<!-- example: docs/examples/readme_examples.cpp#overview -->
```cpp
int report() {
    logging::basicConfig({.level = logging::INFO});
    auto& log = logging::getLogger("report");

    Dict totals;
    for (const str& line : open("sales.csv")) {
        auto fields = line.strip().split(",");
        totals.set(fields[0], Int(fields[1].utf8()));
    }
    log.info("%d regions", totals.size());

    auto out = open("totals.json", "w");
    out.write(json::dumps(totals));
    print("wrote", "totals.json");
    return 0;
}
```

<!-- output: docs/examples/readme_examples.cpp#overview -->
```text
wrote totals.json
{"north": 120, "south": 95}
```

## str

<!-- example: docs/examples/readme_examples.cpp#str -->
```cpp
str s("Grüße, 世界!");
s.length();                                   // 10 characters
s.upper();                                    // "GRÜSSE, 世界!"
str("%s: %.2f") % Tuple{"ratio", 0.125};      // "ratio: 0.12"
```

`str` stores UTF-8 with a code-point index built on first use, as CPython does (PEP 393); its
Unicode data matches Python 3.14 on every code point. See [docs/str.md](docs/str.md).

## Files and printing

<!-- example: docs/examples/readme_examples.cpp#files -->
```cpp
for (const str& line : open("data.txt")) print(line.strip());
auto image = open<Bytes>("logo.png");         // binary: Bytes in and out
print("a", "b", kw::sep = ", ");              // Python's keyword arguments, in pyish::kw
```

Python's modes, encodings, error handlers, newline modes and exceptions. See [docs/io.md](docs/io.md).

## Logging

<!-- example: docs/examples/readme_examples.cpp#logging -->
```cpp
auto& log = logging::getLogger("app.db");
log.info("loaded %d rows from %s", n, path);  // formatted only if emitted
log.debug("cache %r", key);                   // disabled: one comparison, 1.6 ns
```

Loggers, handlers, formatters, filters, `basicConfig` and `dictConfig`, as Python's. See
[modules/logging](modules/logging/README.md).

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
- libcurl 7.80+ with its headers, for `httpx`: macOS includes it; on Linux install `libcurl4-openssl-dev` (Debian, Ubuntu) or `libcurl-devel` (Fedora)
- Python 3, optional: enables the differential tests (the per-code-point Unicode test needs a Python with the same Unicode version as the tables, e.g. 3.14 for 16.0; with another it is skipped). httpx's need a Python with httpx installed: `-DPYISH_HTTPX_PYTHON=/path/to/venv/bin/python`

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

`build/tests/benchmarks/str_benchmarks` times common `str` operations and `io_benchmarks` file reading and writing (`tests/benchmarks/python_str.py` and `python_io.py` time the same in CPython); each module's `benchmarks` directory does the same for it.

The differential tests in `tests/differential` run `Int` arithmetic, `str` methods, `%` formatting and codecs, `Float`'s text form and `Float(text)`, `str`'s predicates by code point, and file reading and writing on many inputs and compare every result with CPython; `time` and `logging` have their own, in their modules' `tests`. Every example in this README, `docs/` and the modules' READMEs is compiled, run and compared with the document (`scripts/check_examples.py`). `str` matches Python on all of them, except that `repr` always uses double quotes (a deliberate pyish convention); any new difference must be listed, with its reason, in `tests/differential/check_str.py`.

## Using pyish in another project

Add pyish with `FetchContent` (or `add_subdirectory`), pinned to a commit or a release archive,
and link the modules you use by their `pyish::` names:

```cmake
include(FetchContent)
set(PYISH_MODULES logging CACHE STRING "")   # only logging, and what it needs (time, core)
FetchContent_Declare(pyish
    URL https://github.com/pyish-cpp/pyish-cpp/archive/<commit>.tar.gz
    URL_HASH SHA256=<hash of that archive>)
FetchContent_MakeAvailable(pyish)
target_link_libraries(app PRIVATE pyish::logging)
```

When pyish is not the top-level project, it builds only its libraries: no tests, examples or
benchmarks (so no GoogleTest of its own), static libraries (position-independent if the parent
sets `CMAKE_POSITION_INDEPENDENT_CODE`), and it leaves `CMAKE_BUILD_TYPE` and the C++ standard to
the parent (pyish's targets require C++20 or later of themselves and those that link them).
These options change that:

| Option | Default | |
|---|---|---|
| `PYISH_MODULES` | `all` | The modules to build (`logging;json`, ...); those they need are added. With `all`, `httpx` is left out if libcurl is missing. |
| `PYISH_SHARED` | `BUILD_SHARED_LIBS` if set; else on at the top level, off in another project | Shared or static libraries. |
| `PYISH_BUILD_TESTS` | on at the top level | Tests (and GoogleTest). |
| `PYISH_BUILD_EXAMPLES` | on at the top level | The documents' examples, which tests run. |
| `PYISH_BUILD_BENCHMARKS` | on at the top level | Benchmarks. |

The targets are `pyish::core` (`<pyish.h>`), `pyish::asyncio`, `pyish::collections`,
`pyish::concurrent_futures`, `pyish::connection`, `pyish::httpx`, `pyish::itertools`,
`pyish::json`, `pyish::logging`, `pyish::re`, `pyish::shared_memory`, `pyish::subprocess`,
`pyish::time`, `pyish::unicodedata`, `pyish::urllib` and `pyish::zlib`.

## Project Layout

- [include/pyish.h](include/pyish.h): main public umbrella header
- [include/pyish/builtins](include/pyish/builtins): builtin-style types and helpers
- [include/pyish/collections/abc](include/pyish/collections/abc): sequence mixins
- [modules](modules): separately built extension-style modules
- [tests](tests): test suites
- [scripts](scripts): project utilities

## Licence

pyish is released under the [MIT licence](LICENSE): it may be used in open and closed software
alike, as long as copies carry the copyright and permission notice. These parts come from others:

- `modules/json/third_party/yyjson`: [yyjson](https://github.com/ibireme/yyjson), MIT, notice in
  `yyjson.h`. Software that ships the `json` module carries that notice too.
- `src/unicode_tables.cpp` and `modules/unicodedata/src/unicodedata_tables.cpp` are generated from
  the Unicode Character Database, which is under the
  [Unicode License v3](https://www.unicode.org/license.txt).
- The `re` module builds [PCRE2](https://github.com/PCRE2Project/pcre2) 10.49 into
  `libpyish-re` (downloaded at configure time, not kept in this repository). PCRE2 is under the
  BSD licence with an exemption for binary library-like packages (`LICENCE.md` in its source);
  its JIT compiler, sljit, is under the 2-clause BSD licence. A binary distribution of the `re`
  module reproduces PCRE2's copyright notices; under PCRE2's exemption, software that includes
  such a package does not have to, unless it uses PCRE2 directly.
- `re`'s pattern parser and `urllib.parse` are translations of CPython's `Lib/re/_parser.py` and
  `Lib/urllib/parse.py`, which are under the [PSF License](https://docs.python.org/3/license.html)
  (Copyright (c) 2001 Python Software Foundation; All Rights Reserved).
- `httpx`'s URL parser, models and client logic are translations of
  [httpx](https://github.com/encode/httpx) 0.29, under the BSD 3-Clause licence (Copyright (c)
  2019, Encode OSS Ltd.), in [modules/httpx/LICENSE-httpx.md](modules/httpx/LICENSE-httpx.md);
  its IDNA code follows the [idna](https://github.com/kjd/idna) package, BSD 3-Clause, in
  [modules/httpx/LICENSE-idna.md](modules/httpx/LICENSE-idna.md), whose tables
  `src/idna_tables.cpp` is generated from. Software that ships the `httpx` module carries those
  notices too.
- `httpx` uses the system's [libcurl](https://curl.se/libcurl/), linked dynamically and not
  distributed with pyish; libcurl is under the [curl licence](https://curl.se/docs/copyright.html),
  an MIT-style licence.
