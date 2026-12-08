#!/usr/bin/env python3
"""Differential test of pyish's collections against CPython: random operation scripts run on
deque, Counter, OrderedDict and defaultdict(list), by collections_harness and by Python, must
give the same result and repr after every operation.

pyish's repr quotes str with double quotes, and its KeyError message for a missing key is the
key's repr: the Python side prints the same way. Usage: check_collections.py <harness>"""
import random
import subprocess
import sys
from collections import Counter, OrderedDict, defaultdict, deque

SEEDS = 40
OPS = 300


def rep(v):
    """repr with double-quoted strs (the values here contain no quotes or backslashes)."""
    return repr(v).replace("'", '"').replace('<class "list">', "<class 'list'>")


def tok(v):
    return f"i:{v}" if isinstance(v, int) else f"s:{v}"


def toks(vs):
    return ",".join(tok(v) for v in vs) or "-"


def mapping(d):
    return ",".join(f"{tok(k)}={tok(v)}" for k, v in d.items()) or "-"


def rand_value(rng):
    return rng.randint(-3, 6) if rng.random() < 0.6 else rng.choice("abcde")


def rand_count(rng):
    return rng.randint(-3, 4)


def deque_ops(rng):
    maxlen = rng.choice([None, None, 0, 1, 3, 6])
    lines = ["new deque" + ("" if maxlen is None else f" {maxlen}")]
    calls = [("deque", maxlen)]
    for _ in range(OPS):
        op = rng.choice(["append", "appendleft", "pop", "popleft", "extend", "extendleft", "rotate",
                         "insert", "remove", "index", "count", "getitem", "setitem", "delitem",
                         "reverse", "clear", "contains", "len", "lt", "eq", "add", "append", "append"])
        if op in ("append", "appendleft", "remove", "count", "contains"):
            args = [rand_value(rng)]
        elif op in ("extend", "extendleft", "lt", "eq", "add"):
            args = [[rand_value(rng) for _ in range(rng.randint(0, 4))]]
        elif op == "rotate":
            args = [rng.randint(-9, 9)]
        elif op == "insert":
            args = [rng.randint(-8, 8), rand_value(rng)]
        elif op == "index":
            args = [rand_value(rng), rng.randint(-6, 6), rng.randint(-6, 9)]
        elif op in ("getitem", "delitem"):
            args = [rng.randint(-7, 7)]
        elif op == "setitem":
            args = [rng.randint(-7, 7), rand_value(rng)]
        else:
            args = []
        lines.append(" ".join([op] + [toks(a) if isinstance(a, list) else (str(a) if op in ("rotate", "insert", "getitem", "delitem", "setitem") and i == 0 or op == "index" and i > 0 else tok(a)) for i, a in enumerate(args)]))
        calls.append((op, args))
    return lines, calls


def run_deque(calls):
    out = []
    d = None
    for op, args in calls:
        if op == "deque":
            d = deque(maxlen=args)
            out.append("new")
            continue
        try:
            if op == "append": r = d.append(*args)
            elif op == "appendleft": r = d.appendleft(*args)
            elif op == "pop": r = d.pop()
            elif op == "popleft": r = d.popleft()
            elif op == "extend": r = d.extend(*args)
            elif op == "extendleft": r = d.extendleft(*args)
            elif op == "rotate": r = d.rotate(*args)
            elif op == "insert": r = d.insert(*args)
            elif op == "remove": r = d.remove(*args)
            elif op == "index": r = d.index(*args)
            elif op == "count": r = d.count(*args)
            elif op == "getitem": r = d[args[0]]
            elif op == "setitem": d[args[0]] = args[1]; r = None
            elif op == "delitem": del d[args[0]]; r = None
            elif op == "reverse": r = d.reverse()
            elif op == "clear": r = d.clear()
            elif op == "contains": r = args[0] in d
            elif op == "len": r = len(d)
            elif op == "lt": r = d < deque(args[0])
            elif op == "eq": r = d == deque(args[0])
            elif op == "add": r = d + deque(args[0])
            out.append(f"{rep(r) if op not in ('index', 'count', 'len') else r} | {rep(d)}")
        except (IndexError, ValueError, TypeError, RuntimeError) as e:
            out.append(f"!! {type(e).__name__}: {e}")
    return out


def counter_ops(rng):
    lines, calls = ["new counter"], [("counter", None)]
    keys = "abcdef"

    def rand_counter():
        return {rng.choice(keys): rand_count(rng) for _ in range(rng.randint(0, 4))}

    for _ in range(OPS):
        op = rng.choice(["inc", "inc", "dec", "set", "get", "update", "subtract", "update_counter",
                         "subtract_counter", "pop", "popitem", "most_common", "elements", "total",
                         "add", "sub", "and", "or", "iadd", "isub", "iand", "ior", "pos", "neg",
                         "eq", "le", "lt", "len"])
        if op in ("inc", "dec", "set"):
            args = [rng.choice(keys), rand_count(rng)]
            line = f"{op} {tok(args[0])} {tok(args[1])}"
        elif op in ("get", "pop"):
            args = [rng.choice(keys)]
            line = f"{op} {tok(args[0])}"
        elif op in ("update", "subtract"):
            args = [[rng.choice(keys) for _ in range(rng.randint(0, 6))]]
            line = f"{op} {toks(args[0])}"
        elif op == "most_common":
            args = [rng.randint(0, 7)]
            line = f"{op} {args[0]}"
        elif op in ("popitem", "elements", "total", "pos", "neg", "len"):
            args, line = [], op
        else:
            args = [rand_counter()]
            line = f"{op} {mapping(args[0])}"
        lines.append(line)
        calls.append((op, args))
    return lines, calls


def run_counter(calls):
    out = []
    c = None
    for op, args in calls:
        if op == "counter":
            c = Counter()
            out.append("new")
            continue
        try:
            r = None
            if op == "inc": c[args[0]] += args[1]
            elif op == "dec": c[args[0]] -= args[1]
            elif op == "set": c[args[0]] = args[1]
            elif op == "get": r = c[args[0]]
            elif op == "update": c.update(args[0])
            elif op == "subtract": c.subtract(args[0])
            elif op == "update_counter": c.update(Counter(args[0]))
            elif op == "subtract_counter": c.subtract(Counter(args[0]))
            elif op == "pop": r = c.pop(args[0])
            elif op == "popitem": r = c.popitem()
            elif op == "most_common": r = c.most_common(args[0])
            elif op == "elements": r = list(c.elements())
            elif op == "total": r = c.total()
            elif op == "add": r = c + Counter(args[0])
            elif op == "sub": r = c - Counter(args[0])
            elif op == "and": r = c & Counter(args[0])
            elif op == "or": r = c | Counter(args[0])
            elif op == "iadd": c += Counter(args[0])
            elif op == "isub": c -= Counter(args[0])
            elif op == "iand": c &= Counter(args[0])
            elif op == "ior": c |= Counter(args[0])
            elif op == "pos": r = +c
            elif op == "neg": r = -c
            elif op == "eq": r = c == Counter(args[0])
            elif op == "le": r = c <= Counter(args[0])
            elif op == "lt": r = c < Counter(args[0])
            elif op == "len": r = len(c)
            out.append(f"{rep(r)} | {rep(c)}")
        except KeyError as e:
            out.append(f"!! KeyError: {key_error(e)}")
    return out


def key_error(e):
    """pyish's KeyError message: the missing key's repr, or the plain message."""
    arg = e.args[0]
    return arg if isinstance(arg, str) and " " in arg else rep(arg)


def ordered_ops(rng):
    lines, calls = ["new ordereddict"], [("ordereddict", None)]
    keys = [1, 2, 3, "a", "b", "c", "d"]
    for _ in range(OPS):
        op = rng.choice(["set", "set", "set", "get", "pop", "popitem", "move_to_end", "del",
                         "setdefault", "eq", "len", "keys", "items"])
        if op in ("set", "setdefault"):
            args = [rng.choice(keys), rand_value(rng)]
            line = f"{op} {tok(args[0])} {tok(args[1])}"
        elif op in ("get", "pop", "del"):
            args = [rng.choice(keys)]
            line = f"{op} {tok(args[0])}"
        elif op == "popitem":
            args = [rng.random() < 0.5]
            line = f"{op} {int(args[0])}"
        elif op == "move_to_end":
            args = [rng.choice(keys), rng.random() < 0.5]
            line = f"{op} {tok(args[0])} {int(args[1])}"
        elif op == "eq":
            args = [{rng.choice(keys): rand_value(rng) for _ in range(rng.randint(0, 3))}]
            line = f"{op} {mapping(args[0])}"
        else:
            args, line = [], op
        lines.append(line)
        calls.append((op, args))
    return lines, calls


def run_ordered(calls):
    out = []
    d = None
    for op, args in calls:
        if op == "ordereddict":
            d = OrderedDict()
            out.append("new")
            continue
        try:
            r = None
            if op == "set": d[args[0]] = args[1]
            elif op == "get": r = d[args[0]]
            elif op == "pop": r = d.pop(args[0])
            elif op == "popitem": r = d.popitem(last=args[0])
            elif op == "move_to_end": d.move_to_end(args[0], last=args[1])
            elif op == "del": del d[args[0]]
            elif op == "setdefault": r = d.setdefault(*args)
            elif op == "eq": r = d == OrderedDict(args[0])
            elif op == "len": r = len(d)
            elif op == "keys": r = list(d.keys())
            elif op == "items": r = list(d.items())
            out.append(f"{rep(r)} | {rep(d)}")
        except KeyError as e:
            out.append(f"!! KeyError: {key_error(e)}")
    return out


def default_ops(rng):
    lines, calls = ["new defaultdict"], [("defaultdict", None)]
    keys = "abcd"
    for _ in range(OPS):
        op = rng.choice(["append", "append", "get", "getdefault", "pop", "contains", "len"])
        if op == "append":
            args = [rng.choice(keys), rand_value(rng)]
            line = f"{op} {tok(args[0])} {tok(args[1])}"
        elif op == "len":
            args, line = [], op
        else:
            args = [rng.choice(keys)]
            line = f"{op} {tok(args[0])}"
        lines.append(line)
        calls.append((op, args))
    return lines, calls


def run_default(calls):
    out = []
    d = None
    for op, args in calls:
        if op == "defaultdict":
            d = defaultdict(list)
            out.append("new")
            continue
        try:
            r = None
            if op == "append": d[args[0]].append(args[1])
            elif op == "get": r = d[args[0]]
            elif op == "getdefault": r = d.get(args[0])
            elif op == "pop": r = d.pop(args[0])
            elif op == "contains": r = args[0] in d
            elif op == "len": r = len(d)
            out.append(f"{rep(r)} | {rep(d)}")
        except KeyError as e:
            out.append(f"!! KeyError: {key_error(e)}")
    return out


def main():
    harness = sys.argv[1]
    lines, expected, total = [], [], 0
    for seed in range(SEEDS):
        rng = random.Random(seed)
        for make, run in ((deque_ops, run_deque), (counter_ops, run_counter),
                          (ordered_ops, run_ordered), (default_ops, run_default)):
            script, calls = make(rng)
            lines += script
            expected += run(calls)
    result = subprocess.run([harness], input="\n".join(lines) + "\n", capture_output=True, text=True)
    if result.returncode != 0:
        print(f"FAIL harness exited {result.returncode}\n{result.stderr}")
        return 1
    actual = result.stdout.splitlines()
    failures = 0
    for i, (line, want) in enumerate(zip(lines, expected)):
        got = actual[i] if i < len(actual) else "<missing>"
        if got != want:
            failures += 1
            if failures <= 10:
                print(f"DIFF at {line!r}\n  python: {want}\n  pyish:  {got}")
    if len(actual) != len(expected):
        print(f"FAIL {len(actual)} lines of output, expected {len(expected)}")
        failures += 1
    print(f"collections: {len(expected)} results, {failures} differ")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
