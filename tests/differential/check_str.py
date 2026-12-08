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
# Every whitespace character Python knows, and lookalikes that are not (U+180E, U+200B, U+FEFF).
WHITESPACE = "".join(chr(c) for c in range(0x110000) if chr(c).isspace())
INPUTS += [
    WHITESPACE + "a" + WHITESPACE + "b" + WHITESPACE,
    "a\u180eb\u200bc\ufeffd\u2000e\u3000f\u1680g\u205fh\u202fi\x85j\xa0k",
    " ".join(f"w{i}" for i in range(40)),  # more pieces than split batches at once
    "ü日 " * 30,  # longer than a 64-byte block, non-ASCII
    "Ünïcödé text — with ß and 日本語 mixed into a fairly ordinary sentence here, twice over.",
]
# A multi-byte space at each offset around the 64-byte block boundary.
INPUTS += ["x" * n + sp + "y" + sp for n in range(58, 66) for sp in ("\u3000", "\xa0", "\u2028")]
# Byte strings for str::decode: the edge cases of each sequence length, then random bytes
# weighted toward lead and continuation bytes (fixed seed, so the inputs are stable).
def _byte_inputs():
    import random
    fixed = [b"", b"ok", b"\xff", b"\xc3", b"\xc3A", b"\xc3\xa9", b"\xe2\x82", b"\xe2\x82\xac", b"\xe0\x80\x80",
             b"\xed\xa0\x80", b"\xf0\x9f\x98", b"\xf0\x9f\x98\x80", b"\xf4\x90\x80\x80", b"\xc0\xaf",
             b"a\x80b", b"\xf5x", b"ab\xe2\x82\xacc\xff\xfed"]
    rng = random.Random(7)
    pool = [0x41, 0x80, 0x8f, 0x90, 0x9f, 0xa0, 0xbf, 0xc0, 0xc2, 0xdf, 0xe0, 0xe1, 0xed, 0xef, 0xf0, 0xf1, 0xf4, 0xf5, 0xff]
    rand = [bytes(rng.choice(pool) if rng.random() < 0.7 else rng.randrange(256) for _ in range(rng.randrange(1, 9)))
            for _ in range(400)]
    return fixed + rand


BYTE_INPUTS = _byte_inputs()
PATTERNS = ["", "a", "ab", "abc", ",", "😀", " ", "ß", "x", " \t", "xy ", "日", "\u3000 "]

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
        "strip_chars": lambda: h(s.strip(p)), "lstrip": lambda: h(s.lstrip()), "rstrip": lambda: h(s.rstrip()),
        "strip_fresh": lambda: h(s.strip()), "lstrip_fresh": lambda: h(s.lstrip()),
        "rstrip_fresh": lambda: h(s.rstrip()), "split_fresh": lambda: joined(s.split()),
        "slice_3_50": lambda: h(s[3:50]), "slice_3_50_fresh": lambda: h(s[3:50]),
        "replace_upper": lambda: h(s.replace(p, p.upper())), "join_split": lambda: h(p.join(s.split())), "replace_e_acute": lambda: h(s.replace(p, "é")),
        "replace_e_acute_max2": lambda: h(s.replace(p, "é", 2)),
        "lstrip_chars": lambda: h(s.lstrip(p)), "rstrip_chars": lambda: h(s.rstrip(p)),
    }
    if method.startswith(("decode_", "encode_")):
        codec, handler = method.split("_", 2)[1:]
        try:
            return h(s.decode(codec, handler)) if method.startswith("decode_") else s.encode(codec, handler).hex()
        except (UnicodeDecodeError, UnicodeEncodeError) as error:
            return "EXC:" + str(error)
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
        bytes_path = os.path.join(tmp, "bytes.hex")
        with open(bytes_path, "w") as f:
            f.writelines(b.hex() + "\n" for b in BYTE_INPUTS)
        with open(inputs_path, "w") as f:
            f.writelines(s.encode().hex() + "\n" for s in INPUTS)
        with open(patterns_path, "w") as f:
            f.writelines(p.encode().hex() + "\n" for p in PATTERNS)
        out = subprocess.run([sys.argv[1], inputs_path, patterns_path, bytes_path],
                             capture_output=True, text=True, check=True).stdout.splitlines()

    mismatches = {}
    checked = set()
    for line in out:
        method, i, j, got = line.split("\t")
        checked.add(method)
        s, p = (BYTE_INPUTS[int(i)], None) if method.startswith("decode_") else (INPUTS[int(i)], PATTERNS[int(j)])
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
