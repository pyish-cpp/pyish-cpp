#!/usr/bin/env python3
"""CPython counterpart of zlib.b.cpp: the same work, best of 7."""
import random
import time
import zlib


def best(runs, fn):
    b = float("inf")
    for _ in range(runs):
        start = time.perf_counter()
        fn()
        b = min(b, time.perf_counter() - start)
    return b


rng = random.Random(1)
big = rng.randbytes(64 << 20)
s = best(7, lambda: zlib.crc32(big))
print(f"zlib {zlib.ZLIB_RUNTIME_VERSION}")
print(f"  {'crc32, 64 MiB':<46} {len(big) / s / 1e9:8.2f} GB/s")

n = 1000000
crc32 = zlib.crc32
for size in (4, 10, 64, 1024):
    items = [rng.randbytes(size) for _ in range(1000)] * (n // 1000)

    def run():
        total = 0
        for item in items:
            total += crc32(item)
        return total

    s = best(7, run)
    print(f"  {f'crc32, {size} bytes':<46} {s / n * 1e9:8.2f} ns")

shape = "Xxxxx-dd"


def hashing():
    total = 0
    for _ in range(n):
        total += crc32(shape.encode()) % 4096
    return total


s = best(7, hashing)
print(f"  {'crc32(shape.encode()) % 4096, 8 characters':<46} {s / n * 1e9:8.2f} ns")
