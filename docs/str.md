# str

pyish's `str` is Python's: an immutable sequence of Unicode code points, with Python's methods
and their exact results (compared with CPython by `tests/differential`). It stores UTF-8, so it
passes to and from C++ strings and JSON without conversion.

## Basics

`length()` counts characters, and `slice(start, stop, step)` and the methods index by character,
as Python does. `char_at(i)` is a character's code point (Python's `ord(s[i])`); `utf8()` and
`utf8_ref()` give the bytes.

<!-- example: examples/str_examples.cpp#basics -->
```cpp
str s("Grüße, 世界! ");
print(s.length(), s.utf8_ref().size());           // characters, UTF-8 bytes
print(s.slice(2, 3), s.char_at(2), s.slice(0, 5), s.slice(-4, -1));  // s[2], ord(s[2]), s[:5], s[-4:-1]
print(s.strip().upper(), s.find("世"), s.count("e"), s.startswith("Gr"));
print(s.split(", "), str("-").join({"a", "b"}), str("ab").__repr__());
```

<!-- output: examples/str_examples.cpp#basics -->
```text
11 17
ü 252 Grüße 世界!
GRÜSSE, 世界! 7 1 True
["Grüße", "世界! "] a-b "ab"
```

pyish's `repr` always quotes with double quotes, where Python prefers single ones: the one
deliberate difference.

String literals, `std::string`s and C++ numbers convert to `str` and `AnyObject` by themselves,
so `s.split(",")`, `f.write("x")`, `d.set("key", 1)` and `List{1, "a"}` need no wrapping. A
literal needs `str(...)` only to call a method on it or use `%` on it: `str("-").join(parts)`,
`str("%d rows") % n`.

## Unicode

Character properties and case mappings come from Unicode 16.0 tables built with CPython's rules,
so they match Python 3.14 on every one of the 1,112,064 code points: full case mappings
(`ß` → `SS`, ligatures), final sigma, title case, `casefold`, and every `is...()` predicate.

<!-- example: examples/str_examples.cpp#unicode -->
```cpp
print(str("straße").upper(), str("ΣΑΣ σας").lower(), str("ǅungla").casefold());
print(str("hello wörld").title(), str("ﬁne").upper());
print(str("٣4").isdigit(), str("Ⅻ").isnumeric(), str("名前").isidentifier(), str(" ").isspace());
```

<!-- output: examples/str_examples.cpp#unicode -->
```text
STRASSE σας σας ǆungla
Hello Wörld FINE
True True True True
```

The predicates also take one code point, for text that is not a `str`: `str::isalpha(cp)` is
what `chr(cp).isalpha()` is in Python, and likewise `isdecimal`, `isdigit`, `isnumeric`,
`isalnum`, `isspace`, `isprintable`, `isupper`, `islower` and `istitle`. They read the same
tables, allocate nothing, and take any code point (surrogates too; a value past U+10FFFF is no
character, so every answer is false). `isupper` is true only for an uppercase character, as
Python's is for a one-character string: not for a titlecase letter such as `ǅ`, nor for letters
without case.

<!-- example: examples/str_examples.cpp#code_points -->
```cpp
// Text that is not a str, one code point at a time: nothing is allocated.
print(str::isalpha(U'é'), str::isdigit(U'٣'), str::isspace(U'\u3000'), str::isalpha(U'3'));
print(str::isupper(U'É'), str::isupper(U'ǅ'), str::islower(U'ß'), str::isupper(U'中'));
```

<!-- output: examples/str_examples.cpp#code_points -->
```text
True True True False
True False True False
```

## Numbers from text

`Float(text)` is Python's `float(text)`: whitespace of any script around the number, decimal
digits of any script, underscores between digits, and `inf`, `infinity` and `nan` in any case.
A number too large for a double is `inf`, as in Python. Anything else raises `ValueError` with
Python's message: there are no hex floats, and the C locale does not matter. `text` is a `str`,
or UTF-8 in a `std::string`, `std::string_view` or literal.

<!-- example: examples/str_examples.cpp#numbers -->
```cpp
print(Float(str("3.25")), Float(str(" 1_000.5e-2 ")), Float(str("١٢٣")), Float(str("１２.５")));
print(Float(str("-Infinity")), Float(str("nan")), Float(str("1" + std::string(400, '0'))));
try {
    Float(str("0x1p3"));
} catch (const ValueError& e) {
    print("ValueError:", e.what());
}
```

<!-- output: examples/str_examples.cpp#numbers -->
```text
3.25 10.005 123.0 12.5
-inf nan inf
ValueError: could not convert string to float: '0x1p3'
```

## Formatting

`str % args` is Python's printf-style formatting, with every conversion, flag, width and
precision, `%(key)s` with a `Dict`, and Python's errors for bad arguments; a `Tuple` gives several
arguments. `format` takes `{}` fields.

<!-- example: examples/str_examples.cpp#formatting -->
```cpp
print(str("%s: %d rows in %.2f s (%x)") % Tuple{"load", 12345, 0.123456, 255});
print(str("%-6s|%6s|%06.1f|%+d") % Tuple{"ab", "cd", 3.14159, 5});

print(str("%(name)s has %(n)d modules") % Dict{{"name", "pyish"}, {"n", 3}});
print(str("{} and {}").format("format", "works too"));
```

<!-- output: examples/str_examples.cpp#formatting -->
```text
load: 12345 rows in 0.12 s (ff)
ab    |    cd|0003.1|+5
pyish has 3 modules
format and works too
```

## Encoding and decoding

`encode(encoding, errors)` gives the bytes (as a `std::string`) and `str::decode(bytes, encoding,
errors)` reads them, for `utf-8`, `ascii` and `latin-1` and Python's error handlers, with Python's
messages. Decoding is strict by default, as in Python.

<!-- example: examples/str_examples.cpp#bytes -->
```cpp
std::string encoded = str("café").encode("utf-8");
print(Bytes(encoded), Bytes(str("café").encode("latin-1")));
print(Bytes(str("café ☕").encode("ascii", "replace")), Bytes(str("☕").encode("ascii", "xmlcharrefreplace")));

std::string raw("caf\xe9", 4);                    // latin-1 bytes, not UTF-8
print(str::decode(raw, "latin-1"), str::decode(raw, "utf-8", "replace"));
try {
    str::decode(raw);                             // strict, as Python's default
} catch (const UnicodeDecodeError& e) {
    print(str(e.what()));
}
```

<!-- output: examples/str_examples.cpp#bytes -->
```text
b'caf\xc3\xa9' b'caf\xe9'
b'caf? ?' b'&#9749;'
café caf�
'utf-8' codec can't decode byte 0xe9 in position 3: unexpected end of data
```

A `str` can be made from bytes that are not valid UTF-8 (`str(std::string)` does not check); the
ill-formed parts then read as U+FFFD, everywhere, as Python's `decode(..., "replace")` would
read them.

## Storage and speed

A `str` keeps its UTF-8 bytes and, on first need, a code-point index: none for ASCII text, whose
bytes are its code points, and otherwise a table at one, two or four bytes per character, as in
CPython (PEP 393). Methods that work on bytes (`split`, `strip`, `replace`, slicing, the case
mappings) only need to know the text is well-formed, which is checked once and cached.

All the common operations are faster than CPython 3.14's (`tests/benchmarks/str.b.cpp` and
`python_str.py`); for example, on an 80-byte sentence, `split()` takes 133 ns against 217 ns, and
`upper()` on non-ASCII text 76 ns against 231 ns.

## Threads

A `str` follows the rule for `std::string`: any number of threads may read the same `str` at once,
through its `const` methods, but a thread that changes one (assigns to it, or moves from it) must
not share it with another thread without a lock. Reading includes the lazy index: the first
`len()`, indexing or `find` on non-ASCII text builds it inside a `const` method. When two threads
both find it missing, both build it and publish it with a compare-and-swap; one table wins and
the other thread frees its own. `tests/str/str.t.cpp` checks this with eight threads under
`-fsanitize=thread`.
