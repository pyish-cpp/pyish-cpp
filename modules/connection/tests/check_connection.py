"""pyish's Connection against CPython's. Usage: check_connection.py <connection_harness> [--large]

Python sends messages of many sizes to pyish, which sends them back, over a socket and with
Python's own Connection; and broken streams, on which the two must raise the same. With --large,
a message of more than 2 GiB too (it takes 4 GB of memory)."""
import os
import random
import socket
import subprocess
import sys
import tempfile
import threading
from multiprocessing import Pipe
from multiprocessing.connection import Client, Connection, Listener


def start(harness, mode, *more):
    ours, theirs = Pipe()
    p = subprocess.Popen([harness, mode, str(theirs.fileno()), *more], pass_fds=[theirs.fileno()],
                         stdout=subprocess.PIPE, text=True)
    theirs.close()
    return ours, p


def python_errors(data):
    a, b = socket.socketpair()
    a.sendall(data)
    a.close()
    conn = Connection(b.detach())
    lines = []
    try:
        while True:
            lines.append(f"message {len(conn.recv_bytes(100))}")
    except EOFError:
        lines.append("EOFError")
    except OSError as e:
        lines.append(f"OSError: {e}")
    return "\n".join(lines) + "\n"


def pyish_errors(harness, data):
    a, b = socket.socketpair()
    p = subprocess.Popen([harness, "errors", str(b.fileno())], pass_fds=[b.fileno()],
                         stdout=subprocess.PIPE, text=True)
    b.close()
    try:
        a.sendall(data)
    except BrokenPipeError:
        pass
    a.close()
    return p.communicate()[0]


def check_listeners(harness):
    """Python's Client with pyish's Listener, the reverse, and what goes wrong. The failures."""
    failures = []

    def check(what, got, want):
        if got != want:
            failures.append(f"{what}\n  python: {want!r}\n  pyish:  {got!r}")

    def pyish(mode, path):
        return subprocess.run([harness, mode, path], capture_output=True, text=True, timeout=10).stdout.strip()

    def python(call):
        try:
            call().close()
            return "no exception"
        except Exception as e:
            return f"{type(e).__name__}: {e}"

    with tempfile.TemporaryDirectory(dir="/tmp") as d:
        path = d + "/socket"
        p = subprocess.Popen([harness, "listen", path], stdout=subprocess.PIPE, text=True)
        check("listen", p.stdout.readline(), "listening\n")
        check("mode", oct(os.stat(path).st_mode & 0o777), "0o600")
        check("address in use", pyish("listen", path), python(lambda: Listener(path)))
        for data in (b"one", bytes(1000000)):
            with Client(path) as conn:
                conn.send_bytes(data)
                check("echo", conn.recv_bytes() == data, True)
        p.wait(10)
        check("the file afterwards", os.path.exists(path), False)
        check("no file", pyish("connect", path), python(lambda: Client(path)))
        with Listener(path) as listener:
            p = subprocess.Popen([harness, "connect", path], stdout=subprocess.PIPE, text=True)
            with listener.accept() as conn:
                check("hello", conn.recv_bytes(), b"hello from pyish")
                conn.send_bytes(b"hello from Python")
            check("hello back", p.communicate(timeout=10)[0], "hello from Python\n")
        with socket.socket(socket.AF_UNIX) as s:
            s.bind(path)
        check("nobody listens", pyish("connect", path), python(lambda: Client(path)))
        check("long path", pyish("listen", "/tmp/" + "x" * 200), python(lambda: Listener("/tmp/" + "x" * 200)))
    return failures


def main():
    harness = sys.argv[1]
    rng = random.Random(4)
    sizes = [*range(0, 130), 1000, 4092, 4096, 8188, 8192, 16383, 16384, 16385, 65536, 1 << 20, (64 << 20) + 5]
    sizes += [rng.randint(0, 40000) for _ in range(300)]
    count = failures = 0

    for mode in ("echo", "into"):
        conn, p = start(harness, mode)
        for size in sizes:
            data = rng.randbytes(size)
            sender = threading.Thread(target=conn.send_bytes, args=(data,))
            sender.start()
            back = conn.recv_bytes()
            sender.join()
            count += 1
            if back != data:
                failures += 1
                print(f"{mode}: {size} bytes came back as {len(back)} others")
        conn.close()
        if p.wait(10):
            failures += 1
            print(f"{mode}: the harness ended with {p.returncode}")

    # Python's bytes on the wire, cut short everywhere, too long, and with the long form.
    whole = b"\0\0\0\5hello" + b"\0\0\0\0" + b"\xff\xff\xff\xff" + bytes(7) + b"\3abc"
    streams = [whole[:n] for n in range(len(whole) + 1)]
    streams += [b"\0\0\0\x64" + bytes(100), b"\0\0\0\x65" + bytes(101), b"\x7f\xff\xff\xff",
                b"\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff"]
    for data in streams:
        count += 1
        want, got = python_errors(data), pyish_errors(harness, data)
        if want != got:
            failures += 1
            print(f"stream {data[:40]!r}\n  python: {want!r}\n  pyish:  {got!r}")

    listeners = check_listeners(harness)
    failures += len(listeners)
    print("\n".join(listeners), end="\n" if listeners else "")

    if "--large" in sys.argv:
        size = (1 << 31) + 7
        conn, p = start(harness, "large", str(size))
        data = conn.recv_bytes()
        count += 1
        if len(data) != size or data.count(0) != size or p.wait(10):
            failures += 1
            print(f"large: got {len(data)} bytes")

    print(f"{count} messages and streams, {failures} differ")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
