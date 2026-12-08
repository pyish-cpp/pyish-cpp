#!/usr/bin/env python3
"""CPython counterpart of io.b.cpp: the same file operations on the same text, ms, best of 5."""
import os
import sys
import tempfile
import time


def run(name, fn):
    best = float("inf")
    for _ in range(5):
        start = time.perf_counter()
        fn()
        best = min(best, time.perf_counter() - start)
    print(f"  {name:<26} {best * 1000:8.2f} ms")


def line_for(i, ascii):
    if ascii:
        return f"line {i} the quick brown fox jumps over the lazy dog\n"
    return f"lïne {i} the quick brøwn fox — 日本語 over the lazy dog\n"


def bench(label, ascii, path):
    lines = 400000
    text = [line_for(i, ascii) for i in range(lines)]
    with open(path, "w", encoding="utf-8") as f:
        f.writelines(text)
    print(f"{label} ({os.path.getsize(path) >> 20} MB)")

    def iterate():
        n = 0
        with open(path, encoding="utf-8") as f:
            for line in f:
                n += len(line)
        return n

    def lines_split():
        n = 0
        with open(path, encoding="utf-8") as f:
            for line in f:
                n += len(line.split())
        return n

    def binary_lines():
        n = 0
        with open(path, "rb") as f:
            for line in f:
                n += len(line)
        return n

    def write_lines():
        with open(path + ".out", "w", encoding="utf-8") as f:
            for line in text:
                f.write(line)

    def print_lines():
        with open(path + ".out", "w", encoding="utf-8") as f:
            for i in range(lines):
                print(i, "word", file=f)

    run("for line in f", iterate)
    run("read()", lambda: open(path, encoding="utf-8").read())
    run("readlines()", lambda: open(path, encoding="utf-8").readlines())
    run("lines + split()", lines_split)
    run("binary read()", lambda: open(path, "rb").read())
    run("binary for line in f", binary_lines)
    run("write(line) x 400k", write_lines)
    run("print(i, word) x 400k", print_lines)
    os.remove(path + ".out")


print(sys.version.split()[0])
with tempfile.TemporaryDirectory() as tmp:
    bench("ascii", True, os.path.join(tmp, "bench.txt"))
    bench("non-ascii", False, os.path.join(tmp, "bench.txt"))
