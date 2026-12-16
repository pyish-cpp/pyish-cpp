# unicodedata

Python's `unicodedata` for normalization and the properties of characters: `normalize`,
`is_normalized`, `combining`, `decomposition`, `decimal`, `digit`, `numeric`, `category` and
`unidata_version`, with Python 3.14's data, Unicode 16.0.0.

```cpp
#include <pyish/unicodedata.h>  // CMake: target_link_libraries(app PRIVATE pyish::unicodedata)
```

Everything is in `pyish::unicodedata`. The tables are generated from CPython 3.14's
`unicodedata` (`scripts/gen_unicodedata_tables.py`), and `tests/check_unicodedata.py` compares
the module with CPython on every code point (each alone, in all four forms, with
`is_normalized`, `combining`, `decomposition`, `decimal`, `digit`, `numeric` and `category`) and
on 300,000 random sequences of the code
points where normalization is subtle: combining marks of many classes, Hangul jamo, singletons,
composition exclusions, compatibility characters. Given Unicode's `NormalizationTest.txt`, it
checks every line of that too. None differ.

## Normalizing

`normalize(form, text)` gives `"NFC"`, `"NFD"`, `"NFKC"` or `"NFKD"`. Text that is already in the
form comes back unchanged after a quick scan, as in CPython.

<!-- example: examples/unicodedata_examples.cpp#normalizing -->
```cpp
str composed("café");           // é as one code point
str decomposed("café");        // e + COMBINING ACUTE ACCENT
print(composed == decomposed, len(composed), len(decomposed));

print(unicodedata::normalize("NFC", decomposed) == composed);
print(len(unicodedata::normalize("NFD", composed)));
print(unicodedata::normalize("NFKC", str("ﬁve ① Ａ")));  // ligature, circled 1, fullwidth A
print(unicodedata::normalize("NFC", str("각")));        // Hangul jamo -> 각
```

<!-- output: examples/unicodedata_examples.cpp#normalizing -->
```text
False 4 5
True
5
five 1 A
각
```

## Checking without normalizing

`is_normalized(form, text)` answers without building the normalized text in almost every case:
it runs the quick check of UAX #15 and normalizes only when that says "maybe". The
`std::string_view` forms take UTF-8 directly (and raise `ValueError` if it is not valid UTF-8),
so large texts need not become a `str`; `Form::NFC` and the others name the forms without a
string.

<!-- example: examples/unicodedata_examples.cpp#checking -->
```cpp
print(unicodedata::is_normalized("NFC", str("café")), unicodedata::is_normalized("NFC", str("café")));

// Text that is not a str, as UTF-8 bytes: no copy.
std::string page = "Le c\xc5\x93ur a ses raisons.";
print(unicodedata::is_normalized(unicodedata::Form::NFC, std::string_view(page)));
print(unicodedata::unidata_version);
```

<!-- output: examples/unicodedata_examples.cpp#checking -->
```text
True False
True
16.0.0
```

## Properties

<!-- example: examples/unicodedata_examples.cpp#properties -->
```cpp
print(unicodedata::combining(str("́")), unicodedata::combining(str("a")));
print(unicodedata::decomposition(str("é")));
print(unicodedata::decomposition(str("½")));
try {
    unicodedata::normalize("nfc", str("x"));
} catch (const ValueError& e) {
    print("ValueError:", e.what());
}
```

<!-- output: examples/unicodedata_examples.cpp#properties -->
```text
230 0
0065 0301
<fraction> 0031 2044 0032
ValueError: invalid normalization form
```

## Numeric values and categories

`decimal(chr)` is the value 0 to 9 of a decimal digit of any script; `digit(chr)` also knows
superscripts, circled digits and the like; `numeric(chr)` is the value of any character that
has one, fractions and letter numerals included, as a `double`. Each raises `ValueError` for a
character without the value, unless a default follows. `category(chr)` is the general category.

Each also takes a code point (`char32_t`) in place of a one-character `str`, for text that is
not a `str`: then the default is required, nothing is allocated and nothing is raised, and
`category` gives a `std::string_view`.

<!-- example: examples/unicodedata_examples.cpp#values -->
```cpp
print(unicodedata::decimal("٣"), unicodedata::decimal("７"), unicodedata::decimal("²", -1));
print(unicodedata::digit("²"), unicodedata::numeric("½"), unicodedata::numeric("Ⅻ"));
print(unicodedata::category("A"), unicodedata::category("٣"), unicodedata::category(" "));
try {
    unicodedata::decimal("x");
} catch (const ValueError& e) {
    print("ValueError:", e.what());
}

// By code point, for text that is not a str: the default is required, nothing is allocated.
std::u32string digits = U"४२";
int number = 0;
for (char32_t c : digits) number = number * 10 + unicodedata::decimal(c, 0);
print(number, unicodedata::category(U'४'));
```

<!-- output: examples/unicodedata_examples.cpp#values -->
```text
3 7 -1
2 0.5 12.0
Lu Nd Zs
ValueError: not a decimal
42 Nd
```

## Speed

On an Apple M3 Ultra (`benchmarks/unicodedata.b.cpp` and `benchmarks/python_unicodedata.py`):

| | pyish | CPython 3.14 |
|---|---:|---:|
| `is_normalized` NFC, 64 MiB of French already in NFC | 2.9 GB/s | 1.5 GB/s |
| `is_normalized` NFC, 64 MiB of Chinese | 3.4 GB/s | 4.0 GB/s |
| `is_normalized` NFC, 64 MiB of ASCII | 31 GB/s | at once |
| `normalize` NFC, 4 KiB from NFD | 14 µs | 25 µs |
| `normalize` NFD, 4 KiB | 12 µs | 12 µs |
| `normalize` NFC, 4 KiB already NFC | 1.8 µs | 2.3 µs |

pyish checks UTF-8 as it is; CPython checks its `str`'s array of code points, which a text read
as UTF-8 must first be decoded into (and CPython knows an ASCII `str` is normalized without
looking).

## Differences from Python

- Present: `normalize`, `is_normalized`, `combining`, `decomposition`, `decimal`, `digit`,
  `numeric`, `category` and `unidata_version`. Not yet: `name`, `lookup`, `bidirectional`,
  `east_asian_width`, `mirrored` and `ucd_3_2_0`.
- The default of `decimal`, `digit` and `numeric` has the type of the result (an `int` or a
  `double`); in Python it may be any object, such as `None`.
- `unidata_version` is a `std::string_view`.
