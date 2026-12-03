"""Compare pyish::str methods with Python's str. Usage: check_str.py <str_harness>

KNOWN_DIFFERENCES lists methods that still differ from Python, with the reason. The test
fails on any other difference, and also when a listed method starts matching, so the list
only ever shrinks.
"""
import os
import subprocess
import sys
import tempfile

INPUTS = ["", "a", "abc", "abcab", "aaaa", "  hello  world  ", "Hello World", "hELLO wORLD", "ABC", "Hello",
          "ß straße", "ǅungla ǆ", "İstanbul", "ﬁne", "x\ty\tzz\t", "line1\nline2\r\nline3\rline4\x1c5 end\n",
          "+42", "-7", "a\x1fb\x1cc", " nbsp　", "日本語テキスト", "😀a😀b😀", "one,two,,three,", ",",
          "abababababab", "Ab Cd-ef_gh 3rd", "\x85x\x85", "İi", "ΣΑΣ σας", "٣4", "Ⅻ", "x²",
          "²", "ª", "ᾼ ᾳ", "a\u00a0b", "\u115f", "they're bill's", "ΌΣΟΣ.Σ", "Σ", "aΣ'", "\x00\x7f\x80\u200b\U000e0001",
          "'\"\\", "ŉ ǰ ﬃ", "AbC ǅ"]
PATTERNS = ["", "a", "ab", "abc", ",", "😀", " ", "ß"]

KNOWN_DIFFERENCES = {}


def double_quoted_repr(s):
    """Python's repr escaping, always in double quotes (pyish's convention)."""
    return '"' + "".join('\\"' if c == '"' else "'" if c == "'" else repr(c)[1:-1] for c in s) + '"'


def expected(method, s, p):
    h = lambda value: value.encode().hex()
    joined = lambda values: "".join(h(v) + "|" for v in values)
    table = {
        "len": lambda: str(len(s)), "upper": lambda: h(s.upper()), "lower": lambda: h(s.lower()),
        "casefold": lambda: h(s.casefold()), "title": lambda: h(s.title()), "capitalize": lambda: h(s.capitalize()),
        "swapcase": lambda: h(s.swapcase()), "split": lambda: joined(s.split()),
        "split_max1": lambda: joined(s.split(None, 1)), "rsplit_max1": lambda: joined(s.rsplit(None, 1)),
        "splitlines": lambda: joined(s.splitlines()), "splitlines_keepends": lambda: joined(s.splitlines(True)),
        "strip": lambda: h(s.strip()), "expandtabs4": lambda: h(s.expandtabs(4)), "zfill6": lambda: h(s.zfill(6)),
        "center7": lambda: h(s.center(7)), "center8": lambda: h(s.center(8)), "reversed": lambda: h(s[::-1]),
        "slice_1_step2": lambda: h(s[1::2]), "repr": lambda: h(double_quoted_repr(s)),
        "find": lambda: str(s.find(p)), "find_from1": lambda: str(s.find(p, 1)), "rfind": lambda: str(s.rfind(p)),
        "rfind_0_3": lambda: str(s.rfind(p, 0, 3)), "count": lambda: str(s.count(p)),
        "replace": lambda: h(s.replace(p, "<>")), "replace_max1": lambda: h(s.replace(p, "#", 1)),
        "startswith": lambda: str(int(s.startswith(p))), "startswith_from1": lambda: str(int(s.startswith(p, 1))),
        "endswith": lambda: str(int(s.endswith(p))),
        "endswith_from2": lambda: str(int(s.endswith(p, 2))), "split_sep": lambda: joined(s.split(p)),
        "split_sep_max1": lambda: joined(s.split(p, 1)), "rsplit_sep_max1": lambda: joined(s.rsplit(p, 1)),
        "partition": lambda: joined(s.partition(p)), "rpartition": lambda: joined(s.rpartition(p)),
        "strip_chars": lambda: h(s.strip(p)),
    }
    try:
        if method in table:
            return table[method]()
        return str(int(getattr(s, method)()))  # the is*() predicates
    except Exception:
        return "EXC"


def main():
    with tempfile.TemporaryDirectory() as tmp:
        inputs_path = os.path.join(tmp, "inputs.hex")
        patterns_path = os.path.join(tmp, "patterns.hex")
        with open(inputs_path, "w") as f:
            f.writelines(s.encode().hex() + "\n" for s in INPUTS)
        with open(patterns_path, "w") as f:
            f.writelines(p.encode().hex() + "\n" for p in PATTERNS)
        out = subprocess.run([sys.argv[1], inputs_path, patterns_path],
                             capture_output=True, text=True, check=True).stdout.splitlines()

    mismatches = {}
    checked = set()
    for line in out:
        method, i, j, got = line.split("\t")
        checked.add(method)
        s, p = INPUTS[int(i)], PATTERNS[int(j)]
        want = expected(method, s, p)
        if got != want:
            mismatches.setdefault(method, []).append((s, p, got, want))

    failed = False
    for method, cases in sorted(mismatches.items()):
        if method in KNOWN_DIFFERENCES:
            continue
        failed = True
        s, p, got, want = cases[0]
        print(f"FAIL {method}: {len(cases)} mismatches, e.g. s={s!r} p={p!r} got={got} want={want}")
    for method in sorted(KNOWN_DIFFERENCES):
        if method in checked and method not in mismatches:
            failed = True
            print(f"FAIL {method} now matches Python: remove it from KNOWN_DIFFERENCES")
    print(f"{len(out)} results across {len(checked)} methods; "
          f"{len(mismatches)} methods differ ({len(KNOWN_DIFFERENCES)} known)")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
