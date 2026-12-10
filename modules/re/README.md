# re

Python's `re` module: regular expressions with Python's syntax, Python's meaning and Python's
API, matched by [PCRE2](https://github.com/PCRE2Project/pcre2) and its JIT compiler.

```cpp
#include <pyish/re.h>  // CMake: target_link_libraries(app PRIVATE pyish::re)
```

Everything is in `pyish::re`. A pattern is parsed by a port of CPython's `re/_parser.py` (the
same syntax, the same errors at the same positions), then written out as a PCRE2 pattern that
spells out what Python means: `\w`, `\d`, `\s` and `\b` as Python's Unicode classes, Python's
case-insensitive equivalences, `\Z` as the end of the string, `^` and `$` per `MULTILINE`. The
rest of the module (`sub` templates, `split`, `findall`, the rules for empty matches, positions
in code points) follows CPython's `_sre`.

## Searching

`search` finds the first match anywhere, `match` only at the start, `fullmatch` only the whole
string. A failed search returns an empty `Match`, which is falsy and prints as `None`, so
`if (auto m = re::search(...))` reads like Python's `if m := re.search(...)`.

<!-- example: examples/re_examples.cpp#basics -->
```cpp
str line("Contact alice@example.com or bob@test.org");
if (auto m = re::search(R"((\w+)@([\w.]+))", line)) {
    print(m.group(), m.group(1), m.group(2));
    print(m.span(), m.start(1), m.groups());
}
print(re::match(R"(\d+)", "abc 123"));           // match() only tries the start
print(re::fullmatch(R"(\d{4}-\d{2}-\d{2})", "2024-01-15"));
```

<!-- output: examples/re_examples.cpp#basics -->
```text
alice@example.com alice example.com
(8, 25) 8 ("alice", "example.com")
None
<re.Match object; span=(0, 10), match="2024-01-15">
```

`group()` returns an `AnyObject`: the `str` (or `Bytes`) a group matched, or `None` for a group
that did not take part, as in Python; `.as<str>()` gives the `str`. Positions (`start`, `end`,
`span`, `pos`, `endpos`) count code points, as Python's do; `byte_start()` and `byte_end()` give
UTF-8 byte offsets for code that works with bytes.

## Groups

Named groups work by name everywhere a number does: `m["year"]`, `m.group("year")`,
`m.start("year")`, `\g<year>` in templates. Several groups at once give a `Tuple`.

<!-- example: examples/re_examples.cpp#named -->
```cpp
auto date = re::compile(R"((?P<year>\d{4})-(?P<month>\d\d)-(?P<day>\d\d))");
auto m = date.search(str("released on 2024-03-09, fixed later"));
print(m["year"], m.group("month", "day"));
print(m.groupdict());
print(date.groupindex(), date.groups());
```

<!-- output: examples/re_examples.cpp#named -->
```text
2024 ("03", "09")
{"year": "2024", "month": "03", "day": "09"}
{"year": 1, "month": 2, "day": 3} 3
```

## findall, finditer and split

`finditer` loops in a range-for (and has Python's `__next__`). With groups in the pattern,
`findall` returns the groups, and `split` keeps them.

<!-- example: examples/re_examples.cpp#finding -->
```cpp
str text("3 apples, 12 pears and 7 figs");
print(re::findall(R"(\d+)", text));
print(re::findall(R"((\d+) (\w+))", text));      // with groups: the groups
for (const re::Match& m : re::finditer(R"(\d+)", text)) {
    print(m.group(), "at", m.start());
}
print(re::split(R"(,?\s+and\s+|,\s*)", text));
print(re::split(R"((\s)+)", str("a b  c"), 1));   // groups are kept, maxsplit limits
```

<!-- output: examples/re_examples.cpp#finding -->
```text
["3", "12", "7"]
[("3", "apples"), ("12", "pears"), ("7", "figs")]
3 at 0
12 at 10
7 at 23
["3 apples", "12 pears", "7 figs"]
["a", " ", "b  c"]
```

## sub and subn

The replacement is a template (`\1`, `\g<name>`, `\g<0>`, and escapes such as `\n`) or a
function of the `Match` returning `str` (or `None` for nothing). Empty matches are replaced as
Python 3.7 and later replace them.

<!-- example: examples/re_examples.cpp#replacing -->
```cpp
str text("2024-01-15 and 1999-12-31");
print(re::sub(R"((\d{4})-(\d\d)-(\d\d))", R"(\3/\2/\1)", text));
print(re::sub(R"(\d+)", [](const re::Match& m) {
    return str(std::to_string(m.group().as<str>().utf8_ref().size()));
}, text));
print(re::subn(R"(\s+)", " ", str("too   many    spaces")));
print(re::sub("x*", "-", "abc"));                 // empty matches, as Python 3.7+
```

<!-- output: examples/re_examples.cpp#replacing -->
```text
15/01/2024 and 31/12/1999
4-2-2 and 4-2-2
("too many spaces", 2)
-a-b-c-
```

## Flags

`re::I` (`IGNORECASE`), `re::M` (`MULTILINE`), `re::S` (`DOTALL`), `re::X` (`VERBOSE`),
`re::A` (`ASCII`), `re::U` and `re::L`, combined with `|`, or written inline as `(?i)` and
scoped as `(?i:...)`. `Pattern::flags()` is an `int`, as in Python.

<!-- example: examples/re_examples.cpp#flags -->
```cpp
print(re::findall("^\\w+", str("first line\nsecond line"), re::M));
print(re::search("HELLO", "say hello", re::I));
auto number = re::compile(R"(
    [-+]?        # sign
    \d+          # integer part
    (?:\.\d*)?   # fraction
)", re::VERBOSE);
print(number.findall(str("x = -3.5, y = 42")));
print(re::compile("(?i)a.c", re::S).flags(), re::I | re::M);
```

<!-- output: examples/re_examples.cpp#flags -->
```text
["first", "second"]
<re.Match object; span=(4, 9), match="hello">
["-3.5", "42"]
50 re.IGNORECASE|re.MULTILINE
```

## Unicode

`\w`, `\d`, `\s` and `\b` are Python's: a word character is a letter, a number or `_`, a digit
is any decimal digit, whatever the script. `IGNORECASE` uses Python's case equivalences, such
as `σ`, `ς` and `Σ` as one letter, `K` with the Kelvin sign, `s` with `ſ`, and `İ` with `i`.

<!-- example: examples/re_examples.cpp#unicode -->
```cpp
str text("Grüße, Ἀθῆναι! naïve café ٣٤");
print(re::findall(R"(\w+)", text));              // Python's Unicode \w
print(re::findall(R"(\w+)", text, re::ASCII));
print(re::findall(R"(\d)", text));               // any decimal digit
print(re::findall("straße", str("STRASSE Straße"), re::I));
print(re::findall("σ", str("ΣΑΣ σας"), re::I));  // σ, Σ and final ς are one letter
print(re::search("é", str("CAFÉ"), re::I).span());
```

<!-- output: examples/re_examples.cpp#unicode -->
```text
["Grüße", "Ἀθῆναι", "naïve", "café", "٣٤"]
["Gr", "e", "na", "ve", "caf"]
["٣", "٤"]
["Straße"]
["Σ", "Σ", "σ", "ς"]
(3, 4)
```

## Bytes patterns

A `Bytes` pattern matches `Bytes`, with ASCII classes, as in Python. Mixing a `str` pattern
with `Bytes` (or the other way round) raises `TypeError`.

<!-- example: examples/re_examples.cpp#bytes -->
```cpp
Bytes data(std::string("GET /index.html HTTP/1.1"));
auto request = re::compile(Bytes(std::string(R"((\w+) (\S+) HTTP/([\d.]+))")));
auto m = request.match(data);
print(m.groups());
print(request.sub(Bytes(std::string(R"(\1 \2)")), data));
```

<!-- output: examples/re_examples.cpp#bytes -->
```text
(b'GET', b'/index.html', b'1.1')
b'GET /index.html'
```

## Errors

An invalid pattern raises `re::error` (`re::PatternError`) with Python's message and position;
`msg()`, `pattern()`, `pos()`, `lineno()` and `colno()` are Python's attributes. A repeat count
over Python's limit raises `OverflowError`, bad flag combinations `ValueError`.

<!-- example: examples/re_examples.cpp#errors -->
```cpp
try {
    re::compile("(?P<name>\\w+");
} catch (const re::error& e) {
    print("re.error:", e.what());
    print(e.msg(), e.pos());
}
try {
    re::compile("(?<=a+)b");
} catch (const re::error& e) {
    print("re.error:", e.what());
}
try {
    re::compile("a").search(Bytes(std::string("a")));
} catch (const TypeError& e) {
    print("TypeError:", e.what());
}
print(re::escape(str("1+1=2? (yes)")));
```

<!-- output: examples/re_examples.cpp#errors -->
```text
re.error: missing ), unterminated subpattern at position 0
missing ), unterminated subpattern 0
re.error: look-behind requires fixed-width pattern
TypeError: cannot use a string pattern on a bytes-like object
1\+1=2\?\ \(yes\)
```

## Strings, threads and the cache

- A `Match` refers to the string it searched, as `std::string_view` does: keep a named string
  alive while its `Match` is in use. A `Match` (or `finditer`) of a temporary string owns it.
- A compiled pattern can be used from any number of threads at once.
- The module functions (`re::search(pattern, ...)` and the rest) cache compiled patterns per
  thread, as Python caches them, so calling them in a loop compiles each pattern once.
  `re::purge()` empties the cache.
- A pattern is matched with PCRE2's interpreter the first time and JIT-compiled on its second
  use, so a pattern used once does not pay for the JIT.

## Differences from Python

- pyish's `repr` quotes strings with double quotes: `<re.Match object; span=(0, 3), match="abc">`.
- `lastindex` (and `lastgroup`) is worked out from where groups end. Python's is the group that
  closed last while matching; they differ when a group inside a lookahead ends after a later
  group, as in `(?=(ab))(a)`.
- A group in a repeat whose iteration matched the empty string, or in nested repeats that had to
  backtrack, can capture differently: sre does not allow an empty iteration past the minimum,
  PCRE2 allows one. The overall match is the same.
- Case-insensitive backreferences (`(?i)(a)\1`) use PCRE2's case folding, not sre's lowercase
  comparison: they differ for `İ`, `ı` and `ſ`.
- Characters first assigned in Unicode 17 (unassigned in Python 3.14's Unicode 16) follow
  Unicode 17 in `\w` and `\d`, since PCRE2 has Unicode 17 tables.
- `LOCALE` uses the C locale: bytes from 0x80 up are not letters, as Python's behaviour there
  depends on the C library's locale.
- A repeat with an upper bound over 65,535 (`a{1,70000}`) raises `re.error`; exact counts and
  lower bounds of any size work.
- `FutureWarning`s for possible set syntax (`[[`, `--`, `&&`) are not printed, and `DEBUG` does
  not print the parsed pattern.
- Not yet: `\N{name}` escapes (they need Unicode character names; raises
  `NotImplementedError`), `re.Scanner`, `Match.regs`, `copy` and pickling.

## Tests and speed

`tests/check_re.py` runs about 212,000 operations through CPython 3.14's `re` and through pyish,
each once with PCRE2's interpreter and once with its JIT, and compares every result: spans in
code points, groups, `lastindex`, `split`, `sub` and `subn` output, and errors with their
messages. They include every assigned code point against `\w`, `\d`, `\s`, `\b` and their
ASCII forms, every cased character's `IGNORECASE` equivalents, pattern errors, and thousands of
random patterns. `tests/re.t.cpp` covers the API, including many threads sharing one pattern.

Against CPython 3.14 (`benchmarks/re.b.cpp` and `benchmarks/python_re.py`, ns per call):

| | pyish | CPython 3.14 |
|---|---:|---:|
| `re.search(pattern, line)`, cached pattern | 72 | 565 |
| `search` for an email address in a line | 66 | 1,087 |
| `match` a date | 36 | 123 |
| `fullmatch` a date | 35 | 124 |
| `m.group(1)` and `m.groups()` | 45 | 105 |
| `search` a 4 KB text, no match | 326 | 1,199 |
| `IGNORECASE` search, match at the end of 4 KB | 145 | 13,586 |
| `search(r"\bfox\b")` in 4 KB | 33 | 717 |
| `findall(r"\w+")`, 4 KB of ASCII | 25,447 | 63,292 |
| `findall(r"\w+")`, 4 KB of accented text | 20,547 | 53,540 |
| `finditer(r"\w+")` and `group()`, 4 KB | 33,037 | 103,981 |
| `sub(r"\s+", " ")`, 4 KB | 23,849 | 76,854 |
| `split(r",\s*")` of a short line | 200 | 285 |
| `compile`, cache emptied first | 7,192 | 19,296 |
