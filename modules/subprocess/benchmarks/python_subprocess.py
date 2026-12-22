"""What subprocess.b.cpp measures, in CPython."""
import subprocess
import time


def measure(name):
    times = []
    for _ in range(400):
        start = time.perf_counter()
        assert subprocess.Popen(["/usr/bin/true"]).wait() == 0
        times.append((time.perf_counter() - start) * 1e6)
    times.sort()
    print(f"{name}: median {times[len(times) // 2]:.0f} us")


measure("start and wait")
memory = b"\1" * (1 << 30)
measure("start and wait, 1 GiB in use")
