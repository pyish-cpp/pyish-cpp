# io: files, print and input

Python's `open`, `print`, `input` and `sys.stdin`/`stdout`/`stderr`, in the pyish core library
(`#include <pyish.h>`, CMake target `pyish`), as they are builtins in Python. The code is
compiled into `libpyish` (`src/io.cpp`); the header only declares it.

## Text files

`open(path, mode = "r", buffering = -1, encoding = "utf-8", errors = "strict", newline = None,
closefd = true)` returns an `io::TextIOWrapper`: `str` in, `str` out. Files close (after
flushing) when they go out of scope, or with `close()`. The path can be a `str`, a
`std::string`, a `const char*`, a `std::filesystem::path`, or an open file descriptor.

<!-- example: examples/io_examples.cpp#text-files -->
```cpp
{
    auto f = open("notes.txt", "w");
    f.write(str("first line\n"));
    f.writelines(std::vector<str>{str("second\n"), str("third\n")});
}                                               // closed (and flushed) here

for (const str& line : open("notes.txt")) {     // for line in open(...)
    print(line.strip().upper());
}

auto f = open("notes.txt");
print(f.readline(), kw::end = "");
print(f.read().split());
```

<!-- output: examples/io_examples.cpp#text-files -->
```text
FIRST LINE
SECOND
THIRD
first line
["second", "third"]
```

`for (const str& line : f)` reads a line at a time (reusing the line's buffer), as
`for line in f` does. Lines come out already known to be ASCII or well-formed UTF-8, so `str`
methods on them never check them again.

## Binary files

C++ needs one return type per call, so binary files are asked for by type: `open<Bytes>(path,
mode = "rb", buffering = -1, closefd = true)` returns an `io::BufferedFile`, `Bytes` in and out
(`"b"` may be left out of the mode).

<!-- example: examples/io_examples.cpp#binary-files -->
```cpp
{
    auto out = open<Bytes>("data.bin", "wb");
    out.write(Bytes{0x89, 'P', 'N', 'G', 0, 1});
}
auto in = open<Bytes>("data.bin");
Bytes header = in.read(4);
print(header, in.tell(), in.read());
```

<!-- output: examples/io_examples.cpp#binary-files -->
```text
b'\x89PNG' 4 b'\x00\x01'
```

## print

`print` writes `str()` of its arguments to `sys::stdout_()`. Python's keyword arguments are in
`pyish::kw`, written last: `kw::sep`, `kw::end`, `kw::file` and `kw::flush`. C++ values print as
Python's would: `bool` as `True`/`False`, `nullptr` as `None`, a `double` as Python's `repr`,
and a `std::vector` as a list.

<!-- example: examples/io_examples.cpp#printing -->
```cpp
print("rows:", 3, 2.5, true, None);
print("a", "b", "c", kw::sep = ", ", kw::end = "!\n");

auto log = open("log.txt", "w");
print("to a file", kw::file = log, kw::flush = true);
print(open("log.txt").read(), kw::end = "");
```

<!-- output: examples/io_examples.cpp#printing -->
```text
rows: 3 2.5 True None
a, b, c!
to a file
```

## Encodings and errors

Text files read and write `utf-8`, `ascii` and `latin-1` (with Python's other names for them),
with Python's error handlers: `strict`, `replace`, `ignore` and `backslashreplace` for reading,
and also `xmlcharrefreplace` for writing.

<!-- example: examples/io_examples.cpp#encodings -->
```cpp
{
    auto f = open("latin.txt", "w", -1, "latin-1");
    f.write(str("café\n"));
}
print(open<Bytes>("latin.txt").read());
print(open("latin.txt", "r", -1, "latin-1").read(), kw::end = "");

try {
    open("latin.txt").read();                   // not UTF-8
} catch (const UnicodeDecodeError& e) {
    print(str(e.what()));
}
print(open("latin.txt", "r", -1, "utf-8", "replace").read(), kw::end = "");
print(open("latin.txt", "r", -1, "utf-8", "backslashreplace").read(), kw::end = "");
```

<!-- output: examples/io_examples.cpp#encodings -->
```text
b'caf\xe9\n'
café
'utf-8' codec can't decode byte 0xe9 in position 3: invalid continuation byte
caf�
caf\xe9
```

## Newlines

`newline` is Python's: `None` (the default) reads `\r\n` and `\r` as `\n`; `""` splits lines at
any of them but leaves them as they are; `"\n"`, `"\r"` or `"\r\n"` split lines at that one only
and, when writing, turn `\n` into it.

<!-- example: examples/io_examples.cpp#newlines -->
```cpp
{
    auto f = open<Bytes>("windows.txt", "wb");
    f.write(Bytes(std::string("one\r\ntwo\rthree\n")));
}
print(open("windows.txt").readlines());                                         // newline=None
print(open("windows.txt", "r", -1, "utf-8", "strict", std::string_view("")).readlines());

{
    auto f = open("crlf.txt", "w", -1, "utf-8", "strict", std::string_view("\r\n"));
    f.write(str("a\nb\n"));
}
print(open<Bytes>("crlf.txt").read());
```

<!-- output: examples/io_examples.cpp#newlines -->
```text
["one\n", "two\n", "three\n"]
["one\r\n", "two\r", "three\n"]
b'a\r\nb\r\n'
```

## Positions and modes

Python's modes: `r`, `w`, `x`, `a`, with `+` for reading and writing. `tell()` is the byte offset
in the file (also for text files, whatever their encoding); `seek(offset, whence)` takes one, or
0 with whence 1 or 2 for text files, as in Python.

<!-- example: examples/io_examples.cpp#seeking -->
```cpp
auto f = open("notes.txt", "r+");
f.readline();
auto mark = f.tell();
print(f.readline(), kw::end = "");
f.seek(mark);
print(f.readline(), kw::end = "");
f.seek(0, 2);                                   // to the end
f.write(str("fourth\n"));
f.seek(0);
print(f.read().count(str("\n")), "lines");
```

<!-- output: examples/io_examples.cpp#seeking -->
```text
second
second
4 lines
```

## Errors

Python's exceptions and messages: an OS error raises the matching `OSError` subclass
(`FileNotFoundError`, `PermissionError`, `IsADirectoryError`, `FileExistsError`, ...), a bad
mode `ValueError`, reading a file opened for writing `io::UnsupportedOperation`, and using a
closed file `ValueError`.

<!-- example: examples/io_examples.cpp#errors -->
```cpp
try {
    open("missing.txt");
} catch (const FileNotFoundError& e) {          // an OSError, as in Python
    print(str(e.what()));
}
try {
    open("notes.txt", "rw");
} catch (const ValueError& e) {
    print(str(e.what()));
}
auto f = open("notes.txt");
try {
    f.write(str("x"));
} catch (const io::UnsupportedOperation& e) {
    print(str(e.what()));
}
f.close();
try {
    f.read();
} catch (const ValueError& e) {
    print(str(e.what()));
}
```

<!-- output: examples/io_examples.cpp#errors -->
```text
[Errno 2] No such file or directory: 'missing.txt'
must have exactly one of create/read/write/append mode
not writable
I/O operation on closed file.
```

## Standard streams and input

`sys::stdin_()`, `sys::stdout_()` and `sys::stderr_()` are Python's `sys.stdin`, `sys.stdout` and
`sys.stderr` (the `_` because `stdin` and the others are C macros). `stdout` is line-buffered on
a terminal and block-buffered otherwise, `stderr` line-buffered, and both are flushed at exit.
Their output is not ordered with `std::cout` or `printf`, as mixing those with `sys.stdout` is not
in Python.

`input(prompt)` writes the prompt, reads a line from `sys::stdin_()` and returns it without its
newline, raising `EOFError` at the end of input.

## Speed

Reading and writing are faster than CPython 3.14's on a 21 MB file: iterating lines 9 ms against
18 ms (ASCII) and 15 ms against 42 ms (other text), `read()` 2.6 ms against 3.1 ms,
`readlines()` 15 ms against 16 ms, writing 400,000 lines 7 ms against 17 ms, and `print` to a file
4x faster. `tests/benchmarks/io.b.cpp` and `python_io.py` time them.

## Tests

`tests/differential/check_io.py` writes random files of characters, newlines and ill-formed UTF-8,
reads them back through every encoding, error handler and newline mode with buffers as small as
2 bytes (so characters and `\r\n` fall across reads), whole, by lines, by characters and mixed,
and writes text through the same settings; every result is compared with CPython's.

## Differences from Python

- Only `utf-8`, `ascii` and `latin-1`; other encodings raise `LookupError`.
- `buffering=0` makes binary writes unbuffered; reads still go through a buffer.
- `tell()` partway through a `\xNN` that `backslashreplace` made points at its start.
- macOS and Linux only (POSIX file descriptors).
- Not yet: `io.StringIO` and `io.BytesIO`, `readinto`, `peek`, `detach`, `reconfigure`.
