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
print(s.strip().upper(), s.find(str("世")), s.count(str("e")));
print(s.split(str(", ")), str("-").join(std::vector<str>{str("a"), str("b")}));
print(s.startswith(str("Gr")), str("ab").__repr__());
```

<!-- output: examples/str_examples.cpp#basics -->
```text
11 17
ü 252 Grüße 世界!
GRÜSSE, 世界! 7 1
["Grüße", "世界! "] ab
True "ab"
```

pyish's `repr` always quotes with double quotes, where Python prefers single ones: the one
deliberate difference.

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

## Formatting

`str % args` is Python's printf-style formatting, with every conversion, flag, width and
precision, `%(key)s` with a `Dict`, and Python's errors for bad arguments; a `Tuple` gives several
arguments. `format` takes `{}` fields.

<!-- example: examples/str_examples.cpp#formatting -->
```cpp
print(str("%s: %d rows in %.2f s (%x)") % Tuple{"load", 12345, 0.123456, 255});
print(str("%-6s|%6s|%06.1f|%+d") % Tuple{"ab", "cd", 3.14159, 5});

Dict fields;
fields.set(str("name"), AnyObject(str("pyish")));
fields.set(str("n"), AnyObject(3));
print(str("%(name)s has %(n)d modules") % fields);
print(str("{} and {}").format(str("format"), str("works too")));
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
