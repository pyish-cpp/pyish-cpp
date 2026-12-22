"""pyish's SharedMemory and send_handle against CPython's. Usage: check_shared_memory.py <harness>

Python and pyish open each other's blocks, by name and by descriptor, and change them; and make
the same mistakes, which must raise the same."""
import mmap
import os
import random
import re
import subprocess
import sys
from multiprocessing import Pipe
from multiprocessing.reduction import recv_handle, send_handle
from multiprocessing.shared_memory import SharedMemory


def main():
    ours, theirs = Pipe()
    p = subprocess.Popen([sys.argv[1], str(theirs.fileno())], pass_fds=[theirs.fileno()])
    theirs.close()
    failures = count = 0

    def ask(*words):
        ours.send_bytes(" ".join(map(str, words)).encode())
        return ours.recv_bytes().decode()

    def check(what, got, want):
        nonlocal failures, count
        count += 1
        if got != want:
            failures += 1
            print(f"{what}\n  python: {want}\n  pyish:  {got}")

    def python(**options):
        try:
            SharedMemory(track=False, **options).close()
            return "no exception"
        except Exception as e:
            return f"{type(e).__name__}: {e}"

    def expect_changed(what, data, buf, answer):
        check(what + ", as pyish saw it", answer, f"{len(buf)} {sum(data)}")
        check(what + ", as pyish changed it", bytes(buf[:len(data)]), bytes((b + 1) % 256 for b in data))

    rng = random.Random(7)
    prefix = f"pyish_{os.getpid()}_"
    for i, size in enumerate((1, 5, 4096, 16384, 16385, 1000000, 32 << 20)):
        data = rng.randbytes(size)
        name = prefix + str(i)
        shm = SharedMemory(name, create=True, size=size, track=False)
        try:
            shm.buf[:size] = data
            expect_changed(f"{size} bytes by name", data, shm.buf, ask("attach", name))
            check("create again", ask("create", name, 1), python(name=name, create=True, size=1))
        finally:
            shm.unlink()
        # Without a name, by its descriptor. (pyish changed the padding of the last page too.)
        shm.buf[:] = data + bytes(len(shm.buf) - size)
        ours.send_bytes(b"receive")
        send_handle(ours, shm._fd, p.pid)
        expect_changed(f"{size} bytes by descriptor", data, shm.buf, ours.recv_bytes().decode())
        shm.close()

        # pyish's block, opened here.
        answer = ask("create", name, size)
        shm = SharedMemory(name, track=False)
        try:
            check("repr", answer.replace('"', "'"), repr(shm))
            check("pyish's block", bytes(shm.buf[:size]), b"\x2a" + bytes(size - 1))
        finally:
            shm.close()
            check("unlink", ask("unlink", name), "ok")
        check("after unlink", ask("attach", name), python(name=name))

        ours.send_bytes(f"send {size}".encode())
        fd = recv_handle(ours)
        check("send", ours.recv_bytes(), b"sent")
        with mmap.mmap(fd, size) as m:
            check("pyish's block by descriptor", m[:], b"\x2b" + bytes(size - 1))
        os.close(fd)

    check("size 0", ask("create", prefix + "x", 0), python(name=prefix + "x", create=True, size=0))
    check("size -1", ask("create", prefix + "x", -1), python(name=prefix + "x", create=True, size=-1))
    check("long name", ask("create", "x" * 300, 1), python(name="x" * 300, create=True, size=1))
    check("made-up name", bool(re.fullmatch("psm_[0-9a-f]{8}", ask("unnamed"))), True)
    ours.close()
    check("the harness's end", p.wait(10), 0)
    print(f"{count} checks, {failures} differ")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
