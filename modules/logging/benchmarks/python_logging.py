#!/usr/bin/env python3
"""CPython counterpart of logging.b.cpp: the same calls, ns per call, best of 5."""
import logging
import os
import sys
import tempfile
import time


def run(name, iterations, fn):
    best = float("inf")
    for _ in range(5):
        start = time.perf_counter_ns()
        for i in range(iterations):
            fn(i)
        best = min(best, (time.perf_counter_ns() - start) / iterations)
    print(f"  {name:<34} {best:8.1f} ns")


def file_handler(path, fmt):
    handler = logging.FileHandler(path, "w")
    handler.setFormatter(logging.Formatter(fmt))
    return handler


print(sys.version.split()[0])
print("logging")
with tempfile.TemporaryDirectory() as tmp:
    path = os.path.join(tmp, "bench.log")
    quiet = logging.getLogger("bench.quiet")
    quiet.setLevel(logging.WARNING)
    run('disabled debug("%d", i)', 2000000, lambda i: quiet.debug("value %d", i))

    null = logging.getLogger("bench.null")
    null.setLevel(logging.INFO)
    null.propagate = False
    null.addHandler(logging.NullHandler())
    run("info -> NullHandler", 200000, lambda i: null.info("value %d", i))

    plain = logging.getLogger("bench.plain")
    plain.setLevel(logging.INFO)
    plain.propagate = False
    plain.addHandler(file_handler(path, "%(levelname)s:%(name)s:%(message)s"))
    run("info -> file, no time", 200000, lambda i: plain.info("request %d took %.2f ms", i, 1.25))

    timed = logging.getLogger("bench.timed")
    timed.setLevel(logging.INFO)
    timed.propagate = False
    timed.addHandler(file_handler(path, "%(asctime)s %(levelname)s %(name)s: %(message)s"))
    run("info -> file, with asctime", 200000, lambda i: timed.info("request %d took %.2f ms", i, 1.25))

    logging.root.setLevel(logging.INFO)
    logging.root.addHandler(file_handler(path, "%(levelname)s:%(name)s:%(message)s"))
    deep = logging.getLogger("bench.deep.a.b")
    run("info propagated 4 levels to root", 200000, lambda i: deep.info("value %d", i))
    logging.shutdown()
