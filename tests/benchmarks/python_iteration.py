#!/usr/bin/env python3
"""CPython counterpart of iteration.b.cpp: the same loops, ns per item, best of 7."""
import sys
import timeit

n = 1000
lst = list(range(n))
dct = {i: i for i in range(n)}
st = set(range(n))
ascii_text = "abcdefghi " * (n // 10)
nonascii_text = "äöü日本語ßé €" * (n // 10)


def loop_list():
    t = 0
    for v in lst:
        t += v
    return t


def loop_dict():
    t = 0
    for k in dct:
        t += k
    return t


def loop_items():
    t = 0
    for k, v in dct.items():
        t += k + v
    return t


def loop_set():
    t = 0
    for v in st:
        t += v
    return t


def loop_range():
    t = 0
    for i in range(n):
        t += i
    return t


def loop_str(s):
    t = 0
    for c in s:
        t += len(c)
    return t


rows = [
    ("List for", n, 20000, loop_list),
    ("Dict for (keys)", n, 20000, loop_dict),
    ("Dict items() for", n, 20000, loop_items),
    ("Set for", n, 20000, loop_set),
    ("range for", n, 20000, loop_range),
    ("str for (ascii)", n, 5000, lambda: loop_str(ascii_text)),
    ("str for (non-ascii)", len(nonascii_text), 5000, lambda: loop_str(nonascii_text)),
    ("sum(list)", n, 20000, lambda: sum(lst)),
    ("max(list)", n, 20000, lambda: max(lst)),
    ("list(range(n))", n, 5000, lambda: list(range(n))),
    ("list(dict.items())", n, 2000, lambda: list(dct.items())),
]

print(sys.version.split()[0])
print(f"loops over {n} items")
for name, items, number, fn in rows:
    best = min(timeit.repeat(fn, number=number, repeat=7)) / number * 1e9
    print(f"  {name:<32} {best / items:8.2f} ns/item")
