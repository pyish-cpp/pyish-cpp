#!/usr/bin/env python3
"""CPython counterpart of collections.b.cpp: the same operations, ns per operation, best of 7."""
import sys
import timeit
from collections import Counter, OrderedDict, defaultdict, deque

n = 1000
words = ["word" + str((i * 37) % 100) for i in range(n)]
counted = Counter(words)
full = deque(range(n))


def append_popleft():
    d = deque()
    for i in range(n):
        d.append(i)
    t = 0
    while d:
        d.popleft()
        t += 1
    return t


def maxlen_append():
    d = deque(maxlen=100)
    for i in range(n):
        d.append(i)
    return len(d)


def iterate():
    t = 0
    for v in full:
        t += 1
    return t


def count_loop():
    c = Counter()
    for w in words:
        c[w] += 1
    return len(c)


def group():
    groups = defaultdict(list)
    for w in words:
        groups[w].append(w)
    return len(groups)


def lru():
    cache = OrderedDict()
    hits = 0
    for w in words:
        if w in cache:
            cache.move_to_end(w)
            hits += 1
        else:
            cache[w] = w
            if len(cache) > 64:
                cache.popitem(last=False)
    return hits


rows = [
    ("deque append + popleft", n, 2000, append_popleft),
    ("deque(maxlen=100) append", n, 2000, maxlen_append),
    ("deque iterate", n, 20000, iterate),
    ("Counter(words)", n, 2000, lambda: Counter(words)),
    ("counts[w] += 1", n, 2000, count_loop),
    ("most_common(10)", 1, 20000, lambda: counted.most_common(10)),
    ("defaultdict(list) append", n, 2000, group),
    ("OrderedDict LRU get/put (cap 64)", n, 2000, lru),
]

print(sys.version.split()[0])
print(f"collections, {n} operations")
for name, ops, number, fn in rows:
    best = min(timeit.repeat(fn, number=number, repeat=7)) / number * 1e9
    print(f"  {name:<34} {best / ops:8.2f} ns/op")
