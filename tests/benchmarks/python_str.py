#!/usr/bin/env python3
"""CPython counterpart of str.b.cpp: the same operations on the same text, ns per call, best
of 5. bytes.decode() stands in for building a str from UTF-8 bytes in the "fresh" rows."""
import sys
import timeit

def bench(label, text):
    print(f"{label} ({len(text.encode())} bytes)")
    data = text.encode()
    s = text
    rows = [
        ("len (fresh)", 200000, lambda: len(data.decode())),
        ("char_at (fresh)", 200000, lambda: data.decode()[30]),
        ("find (fresh)", 200000, lambda: data.decode().find("here")),
        ("startswith (fresh)", 200000, lambda: data.decode().startswith("The")),
        ("isalpha (fresh)", 200000, lambda: data.decode().isalpha()),
        ("strip (fresh)", 100000, lambda: data.decode().strip()),
        ("split()", 100000, lambda: s.split()),
        ("split(',')", 100000, lambda: s.split(",")),
        ("replace", 100000, lambda: s.replace("e", "E")),
        ("upper", 100000, lambda: s.upper()),
        ("lower", 100000, lambda: s.lower()),
        ("casefold", 100000, lambda: s.casefold()),
        ("title", 100000, lambda: s.title()),
        ("capitalize", 100000, lambda: s.capitalize()),
        ("swapcase", 100000, lambda: s.swapcase()),
        ("isupper", 200000, lambda: s.isupper()),
        ("isspace", 200000, lambda: s.isspace()),
        ("isidentifier", 200000, lambda: s.isidentifier()),
        ("%-format", 100000, lambda: "%s: %d rows in %.2f s (%x)" % (s, 12345, 0.123456, 255)),
        ("slice [5:40]", 100000, lambda: s[5:40]),
        ("split + strip + upper", 50000, lambda: sum(len(w.strip().upper()) for w in s.split())),
    ]
    for name, n, fn in rows:
        best = min(timeit.repeat(fn, number=n, repeat=5)) / n * 1e9
        print(f"  {name:<28} {best:9.1f} ns")

print(sys.version.split()[0])
bench("ascii", "The quick brown fox jumps over the lazy dog, again and again; 12345 words here.")
bench("non-ascii", "Ünïcödé text — with ß and 日本語 mixed into a fairly ordinary sentence here.")
