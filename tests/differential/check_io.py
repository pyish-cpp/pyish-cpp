"""Compare pyish's io with Python's. Usage: check_io.py <io_harness>

Random files (fixed seed) of characters, newlines and ill-formed UTF-8 are read back through
every codec, errors handler and newline mode, with tiny buffers so that characters and "\\r\\n"
fall across reads; and text is written through the same settings. See io_harness.cpp.
"""
import os
import random
import subprocess
import sys
import tempfile

CODECS = ["utf-8", "ascii", "latin-1"]
HANDLERS = ["strict", "replace", "ignore", "backslashreplace"]
NEWLINES = [None, "", "\n", "\r", "\r\n"]
PIECES = [b"a", b"b", b" ", "é".encode(), "日".encode(), "😀".encode(), b"\n", b"\r", b"\r\n", b"\r\n",
          b"\n\n", b"\xff", b"\xe2\x82", b"\xc3", b"\x80", b"\xe9"]


def contents(rng):
    out = [b"", b"\n", b"\r", b"\r\n", b"no newline", "é\r\n日\r😀\n".encode(), b"x" * 300 + b"\n" + b"y" * 300]
    for _ in range(120):
        out.append(b"".join(rng.choice(PIECES) for _ in range(rng.randrange(1, 30))))
    return out


def texts(rng):
    pieces = ["a", "é", "日", "😀", "\n", "\r", "\r\n", "ÿ", "€", " "]
    return ["", "plain\n", "é\n€\r\n"] + ["".join(rng.choice(pieces) for _ in range(rng.randrange(1, 20)))
                                         for _ in range(40)]


def run(fn):
    try:
        return fn()
    except (UnicodeDecodeError, UnicodeEncodeError, LookupError, ValueError) as error:
        return "EXC:" + type(error).__name__


def chunks(read):
    out = ""
    while True:
        chunk = read()
        if not chunk:
            return out
        out += chunk.encode().hex() + "|"


def expected(kind, data, encoding, errors, newline, buffering, scratch):
    def opened(mode):
        return open(scratch, mode, buffering=buffering, encoding=encoding, errors=errors, newline=newline)

    if kind == "W":
        def write():
            with opened("w") as f:
                f.write(data.decode())
            with open(scratch, "rb") as f:
                return f.read().hex()
        return {"write": run(write)}

    with open(scratch, "wb") as f:
        f.write(data)
    results = {}

    def read_all():
        with opened("r") as f:
            return f.read().encode().hex()

    def lines():
        with opened("r") as f:
            return "".join(line.encode().hex() + "|" for line in f)

    def read_n(n):
        with opened("r") as f:
            return chunks(lambda: f.read(n))

    def readline2():
        with opened("r") as f:
            return chunks(lambda: f.readline(2))

    def read2_then_lines():
        with opened("r") as f:
            return f.read(2).encode().hex() + "|" + chunks(f.readline)

    results["read"] = run(read_all)
    results["lines"] = run(lines)
    results["read1"] = run(lambda: read_n(1))
    results["read3"] = run(lambda: read_n(3))
    results["readline2"] = run(readline2)
    results["read2_then_lines"] = run(read2_then_lines)
    return results


def main():
    rng = random.Random(11)
    cases = []
    for data in contents(rng):
        for encoding in CODECS:
            for errors in HANDLERS:
                for newline in NEWLINES:
                    cases.append(("R", data, encoding, errors, newline, rng.choice([2, 3, 5, 16, 8192])))
    for text in texts(rng):
        for encoding in CODECS:
            for errors in HANDLERS + ["xmlcharrefreplace"]:
                for newline in NEWLINES:
                    cases.append(("W", text.encode(), encoding, errors, newline, rng.choice([2, 7, 8192])))

    with tempfile.TemporaryDirectory() as tmp:
        cases_path = os.path.join(tmp, "cases.txt")
        scratch = os.path.join(tmp, "scratch")
        with open(cases_path, "w") as f:
            for i, (kind, data, encoding, errors, newline, buffering) in enumerate(cases):
                nl = "None" if newline is None else (newline.encode().hex() or "-")
                f.write(f"{kind}\t{i}\t{data.hex()}\t{encoding}\t{errors}\t{nl}\t{buffering}\n")
        out = subprocess.run([sys.argv[1], cases_path, scratch], capture_output=True, text=True,
                             check=True).stdout.splitlines()

        failures = {}
        wanted = {}
        for line in out:
            i, op, got = line.split("\t")
            kind, data, encoding, errors, newline, buffering = cases[int(i)]
            if i not in wanted:
                wanted[i] = expected(kind, data, encoding, errors, newline, buffering, scratch)
            want = wanted[i][op]
            if got != want:
                failures.setdefault(op, []).append((data, encoding, errors, newline, buffering, got, want))

    for op, found in sorted(failures.items()):
        data, encoding, errors, newline, buffering, got, want = found[0]
        print(f"FAIL {op}: {len(found)} cases, e.g. data={data!r} {encoding} {errors} newline={newline!r} "
              f"buffering={buffering}\n  got  {got}\n  want {want}")
    print(f"{len(out)} results; {sum(len(v) for v in failures.values())} differ")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
