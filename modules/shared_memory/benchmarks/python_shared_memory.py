"""What shared_memory.b.cpp measures, in CPython (3.13 or later, for track=False)."""
import time
from multiprocessing.shared_memory import SharedMemory


def measure(name, size, fn):
    times = []
    end = time.perf_counter() + 0.7
    while (start := time.perf_counter()) < end:
        fn()
        times.append((time.perf_counter() - start) * 1e6)
    times.sort()
    print(f"{name:24} {size:9} bytes: median {times[len(times) // 2]:8.1f} us")


for size in (4096, 1 << 20, 32 << 20):
    data = b"\1" * size

    def create():
        shm = SharedMemory(create=True, size=size, track=False)
        shm.unlink()
        shm.buf[:size] = data
        shm.close()

    measure("create, fill, free", size, create)
    kept = SharedMemory(create=True, size=size, track=False)
    kept.unlink()

    def fill():
        kept.buf[:size] = data

    measure("fill one that is kept", size, fill)
    kept.close()
