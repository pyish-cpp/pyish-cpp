# unicodedata

Python's `unicodedata` for normalization: `normalize`, `is_normalized`, `combining`,
`decomposition` and `unidata_version`, with Python 3.14's data, Unicode 16.0.0.

```cpp
#include <pyish/unicodedata.h>  // CMake: target_link_libraries(app PRIVATE pyish::unicodedata)
```

Everything is in `pyish::unicodedata`. The tables are generated from CPython 3.14's
`unicodedata` (`scripts/gen_unicodedata_tables.py`), and `tests/check_unicodedata.py` compares
the module with CPython on every code point (each alone, in all four forms, with
`is_normalized`, `combining` and `decomposition`) and on 300,000 random sequences of the code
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

- Present: `normalize`, `is_normalized`, `combining`, `decomposition` and `unidata_version`.
  Not yet: `name`, `lookup`, `category`, `bidirectional`, `east_asian_width`, `mirrored`,
  `numeric`, `decimal`, `digit` and `ucd_3_2_0`.
- `unidata_version` is a `std::string_view`.
