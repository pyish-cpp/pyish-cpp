"""What connection.b.cpp measures, in CPython."""
import multiprocessing
import time


def echo(ours, theirs):
    ours.close()
    buf = bytearray(4 << 20)
    view = memoryview(buf)
    try:
        while True:
            theirs.send_bytes(view, 0, theirs.recv_bytes_into(buf))
    except EOFError:
        pass


if __name__ == "__main__":
    context = multiprocessing.get_context("fork")
    ours, theirs = context.Pipe()
    child = context.Process(target=echo, args=(ours, theirs))
    child.start()
    theirs.close()
    for size in (16, 1024, 16384, 65536, 1 << 20):
        data = b"x" * size
        times = []
        end = time.perf_counter() + 1
        while (start := time.perf_counter()) < end:
            ours.send_bytes(data)
            assert len(ours.recv_bytes()) == size
            times.append((time.perf_counter() - start) * 1e6)
        times.sort()
        print(f"round trip {size:8} bytes: median {times[len(times) // 2]:7.1f} us, 99% {times[len(times) * 99 // 100]:7.1f} us")
    ours.close()
    child.join()
