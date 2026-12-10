"""Compare pyish's json.dumps with Python's. Usage: check_json.py <json_dumps_harness>

Random JSON documents (nested lists and objects; strings with control characters, non-ASCII,
astral characters, quotes and backslashes; big integers; floats of every magnitude; NaN and
infinities), each loaded by both and written with several of dumps's options: ensure_ascii,
indent (number, zero, string), separators, sort_keys, allow_nan. Prints the differences;
exits 1 if any."""
import json
import math
import random
import subprocess
import sys

OPTIONS = ["", "ascii0", "indent2", "indent0", "indenttab", "compact", "sort", "nonan", "ascii0,compact",
           "indent2,sort,ascii0", "indent0,compact"]


def kwargs(opts):
    k = {}
    names = opts.split(",") if opts else []
    if "ascii0" in names:
        k["ensure_ascii"] = False
    if "indent2" in names:
        k["indent"] = 2
    if "indent0" in names:
        k["indent"] = 0
    if "indenttab" in names:
        k["indent"] = "\t"
    if "compact" in names:
        k["separators"] = (",", ":")
    if "sort" in names:
        k["sort_keys"] = True
    if "nonan" in names:
        k["allow_nan"] = False
    return k


def expected(text, opts):
    try:
        return json.dumps(json.loads(text), **kwargs(opts)).encode().hex()
    except TypeError as e:
        return f"EXC:TypeError: {e}"
    except ValueError as e:
        return f"EXC:ValueError: {e}"


def random_string(rng):
    pieces = ["a", "key", " ", '"', "\\", "/", "\n", "\t", "\x01", "\x1f", "\x7f", "é", "ü", "中", " ",
              "\U0001F600", "퟿", "", "￿", "\U00010000", "'"]
    return "".join(rng.choice(pieces) for _ in range(rng.randint(0, 6)))


def random_number(rng):
    choice = rng.randint(0, 7)
    if choice == 0:
        return rng.randint(-10**30, 10**30)
    if choice == 1:
        return rng.randint(-1000, 1000)
    if choice == 2:
        return rng.choice([0.0, -0.0, 0.1, 1.5, 100.0, 1e16, 1e15, 1e-5, 1e-4, 1e22, 5e-324, 1.7976931348623157e308,
                           float("nan"), float("inf"), float("-inf"), 123456789.0, 2.5e-7])
    return rng.uniform(-1e6, 1e6) * 10 ** rng.randint(-30, 30)


def random_value(rng, depth=0):
    kind = rng.randint(0, 9 if depth < 4 else 5)
    if kind == 0:
        return None
    if kind == 1:
        return rng.choice([True, False])
    if kind in (2, 3):
        return random_number(rng)
    if kind in (4, 5):
        return random_string(rng)
    if kind in (6, 7):
        return [random_value(rng, depth + 1) for _ in range(rng.randint(0, 4))]
    return {random_string(rng): random_value(rng, depth + 1) for _ in range(rng.randint(0, 4))}


def main():
    rng = random.Random(5)
    cases = []
    for _ in range(4000):
        text = json.dumps(random_value(rng))  # Python writes NaN and Infinity, which both read
        for opts in OPTIONS:
            cases.append((text, opts))
    lines = "\n".join(f"{text.encode().hex()}\t{opts}" for text, opts in cases) + "\n"
    result = subprocess.run([sys.argv[1]], input=lines, capture_output=True, text=True)
    if result.returncode:
        print(result.stderr)
        return 1
    differ = 0
    for (text, opts), line in zip(cases, result.stdout.split("\n")):
        want = expected(text, opts)
        if line != want:
            differ += 1
            if differ <= 20:
                show = lambda v: bytes.fromhex(v).decode("utf-8", "replace") if not v.startswith("EXC") else v
                print(f"{text!r} [{opts}]\n  python: {show(want)!r}\n  pyish:  {show(line)!r}")
    print(f"{len(cases)} cases, {differ} differ")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
