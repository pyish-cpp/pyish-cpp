#!/usr/bin/env python3
"""httpx's counterpart of httpx.b.cpp: the same requests to the same bench_server, best of
several runs. Usage: python_httpx.py <base url> (needs httpx installed)."""
import asyncio
import sys
import threading
import time

import httpx


def best_seconds(runs, fn):
    best = float("inf")
    for _ in range(runs):
        start = time.perf_counter()
        fn()
        best = min(best, time.perf_counter() - start)
    return best


def per_request(name, n, seconds):
    print(f"  {name:<44} {seconds / n * 1e6:10.1f} us")


def per_call_ns(name, n, seconds):
    print(f"  {name:<44} {seconds / n * 1e9:10.1f} ns")


def rate(name, n, seconds):
    print(f"  {name:<44} {n / seconds:10.0f} req/s")


async def many(url, n, in_flight):
    # Keep a connection per request in flight (the default keeps 20 and churns the rest).
    limits = httpx.Limits(max_connections=100, max_keepalive_connections=100)
    async with httpx.AsyncClient(limits=limits) as client:
        sem = asyncio.Semaphore(in_flight)

        async def one():
            async with sem:
                r = await client.get(url)
            return len(r.content)

        sizes = await asyncio.gather(*[one() for _ in range(n)])
        return sum(sizes)


def main():
    base = sys.argv[1]
    small, big = base + "/small", base + "/big"
    print(f"Python httpx {httpx.__version__} (Python {sys.version.split()[0]})")
    with httpx.Client() as client:
        client.get(small)
        n = 2000
        per_request("Client.get, small JSON", n, best_seconds(5, lambda: [client.get(small).content for _ in range(n)]))
        per_request("Client.post(json=...)", n, best_seconds(5, lambda: [client.post(small, json={"a": 1, "b": "two"}).content for _ in range(n)]))
        per_request("Client.get, 100 KB body", 500, best_seconds(5, lambda: [client.get(big).content for _ in range(500)]))
        per_request("httpx.get (module function)", 200, best_seconds(3, lambda: [httpx.get(small).content for _ in range(200)]))

        threads, each = 8, 500

        def run_threads():
            def work():
                for _ in range(each):
                    client.get(small).content
            pool = [threading.Thread(target=work) for _ in range(threads)]
            for t in pool:
                t.start()
            for t in pool:
                t.join()

        rate("8 threads sharing a Client", threads * each, best_seconds(3, run_threads))

    n = 5000
    rate("AsyncClient, 100 in flight", n, best_seconds(3, lambda: asyncio.run(many(small, n, 100))))
    rate("AsyncClient, 10 in flight", n, best_seconds(3, lambda: asyncio.run(many(small, n, 10))))

    n = 100000
    per_call_ns('URL("https://example.com/a/b?x=1&y=2")', n,
                best_seconds(5, lambda: [httpx.URL("https://example.com/a/b?x=1&y=2") for _ in range(n)]))
    r = httpx.Response(200, content=b'{"ok": true, "value": 42, "items": [1, 2, 3], "name": "pyish"}')
    per_call_ns("Response.json(), small document", n, best_seconds(5, lambda: [r.json() for _ in range(n)]))


if __name__ == "__main__":
    main()
