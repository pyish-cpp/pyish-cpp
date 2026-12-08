"""Compare pyish's str % args with Python's. Usage: check_format.py <format_harness>

Every conversion with combinations of flags, widths, precisions (fixed and *), over values of
each type, and the error cases: argument counts, mappings, bad conversions. pyish's repr
quotes strings with double quotes (a deliberate convention), so %r and %a are only given
arguments whose repr has no quotes."""
import itertools
import json
import math
import os
import random
import subprocess
import sys
import tempfile

INTS = [0, 7, -255, 1 << 70, -(1 << 65) - 3, 123456789]
FLOATS = [0.0, -0.0, 3.14159, -2.5e-7, 1e22, 0.5, 1.5, 2.675, 1e16, float("inf"), float("-inf"), float("nan"), 123456.789]
STRS = ["", "a", "héllo", "日本語", "x" * 12]
OTHERS = [True, False, None, [1, 2], b"ab", (1, 2)]


def tag(v):
    if isinstance(v, bool):
        return {"b": v}
    if v is None:
        return {"n": None}
    if isinstance(v, int):
        return {"i": str(v)}
    if isinstance(v, float):
        if math.isnan(v) or math.isinf(v) or (v == 0 and math.copysign(1, v) < 0):
            return {"f": "nan" if math.isnan(v) else "-0" if v == 0 else ("inf" if v > 0 else "-inf")}
        return {"f": v}
    if isinstance(v, str):
        return {"s": v}
    if isinstance(v, bytes):
        return {"y": v.hex()}
    if isinstance(v, tuple):
        return {"t": [tag(x) for x in v]}
    if isinstance(v, list):
        return {"l": [tag(x) for x in v]}
    if isinstance(v, dict):
        return {"d": [[tag(k), tag(x)] for k, x in v.items()]}
    raise TypeError(v)


def cases():
    rng = random.Random(3)
    out = []
    values = INTS + FLOATS + STRS + OTHERS
    flag_sets = ["".join(c) for n in range(0, 3) for c in itertools.combinations("-+ #0", n)]
    for conversion in "sdiuoxXeEfFgGcra":
        for flags in flag_sets:
            for width in ["", "1", "8", "*"]:
                for precision in ["", ".0", ".3", ".*"]:
                    fmt = "%" + flags + width + precision + conversion
                    for v in rng.sample(values, 6):
                        if conversion in "ra" and (isinstance(v, (str, bytes)) or isinstance(v, (list, tuple))):
                            continue
                        args = ([rng.choice([9, -9, 0])] if width == "*" else []) + \
                               ([rng.choice([2, 0, -1])] if precision == ".*" else []) + [v]
                        out.append((f"<{fmt}>", tuple(args)))
    for c in [65, 0x65e5, "é", "ab", 1.5, -1, 0x110000, True]:
        out.append(("%c|%5c|%-3c|", (c, c, c)))
    out += [
        ("%5%", ()), ("%5%", (1,)), ("%%", ()), ("100%% %s", ("sure",)), ("%", ()), ("%q", (1,)), ("%é", (1,)),
        ("%s %s", (1,)), ("%s", (1, 2)), ("hi", 5), ("hi", ()), ("%s", [1]), ("%s", {}), ("%s", 5), ("%s", (5,)),
        ("%(a)s", 5), ("%(a", {}), ("%(a)s and %(b)d", {"a": "x", "b": 2}), ("%(a)s %(b)d", {"a": 1}),
        ("%(a)s %s", {"a": 1}), ("%(a(b))s", {"a(b)": 3}), ("%(a)s", [1]), ("%(a)s", b"x"), ("%*d", ("x", 3)),
        ("%ld %hd %Lf", (1, 2, 3.5)), ("%d", "x"), ("%x", 1.5), ("%f", "x"), ("%e", None), ("%d", 1e30),
        ("%d", float("inf")), ("%d", float("nan")), ("%e", 10 ** 400), ("%s", ()), ("%s", ((),)), ("%r", ()),
        ("%-*d|", (-5, 3)), ("%.*s", (2, "héllo")), ("%(x)%", {"x": 1}), ("é%dé", (5,)), ("%s%%%s", (1, 2)),
    ]
    return out


def expected(fmt, args):
    try:
        return (fmt % args).encode().hex()
    except (TypeError, KeyError, OverflowError, ValueError) as error:
        return f"EXC:{type(error).__name__}: {error}"


def main():
    all_cases = cases()
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "cases.txt")
        with open(path, "w") as f:
            for fmt, args in all_cases:
                f.write(fmt.encode().hex() + "\t" + json.dumps(tag(args)) + "\n")
        got = subprocess.run([sys.argv[1], path], capture_output=True, text=True, check=True).stdout.splitlines()
    bad = [(fmt, args, g, expected(fmt, args)) for (fmt, args), g in zip(all_cases, got) if g != expected(fmt, args)]
    for fmt, args, g, want in bad[:15]:
        print(f"FAIL {fmt!r} % {args!r}\n  got  {g}\n  want {want}")
    print(f"{len(got)} cases; {len(bad)} differ")
    return 1 if bad or len(got) != len(all_cases) else 0


if __name__ == "__main__":
    sys.exit(main())
