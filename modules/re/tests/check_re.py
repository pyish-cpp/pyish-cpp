#!/usr/bin/env python3
"""Differential test: pyish's re against CPython's re.

Usage: check_re.py HARNESS [--seed N] [--random N] [--verbose]

Generates operations (search, match, fullmatch, findall, finditer, split, sub, subn, with str
and bytes patterns, flags, pos and endpos), runs each through CPython's re and through the
harness, and compares the results in a canonical form (spans in code points, group texts,
lastindex, errors with their messages). Besides curated and random patterns it checks every
code point against \\w, \\d, \\s, \\b and their ASCII forms, and every cased character's
IGNORECASE equivalents, which are where PCRE2 and sre differ and the translation has to.

Needs the CPython whose Unicode version pyish follows (3.14: Unicode 16.0).
"""
import random
import re
import subprocess
import sys
import unicodedata
import warnings

import _sre

warnings.simplefilter("ignore")

EXPECTED_UNICODE = "16.0.0"


def hexs(b):
    return b.hex()


def enc(v):
    if v is None:
        return "N"
    if isinstance(v, bool):
        return "i1" if v else "i0"
    if isinstance(v, int):
        return "i" + str(v)
    if isinstance(v, str):
        return "s" + v.encode("utf-8").hex()
    if isinstance(v, bytes):
        return "b" + v.hex()
    if isinstance(v, (list, tuple)):
        return "[" + ",".join(enc(x) for x in v) + "]"
    return "?" + type(v).__name__


def enc_match(m):
    if m is None:
        return "N"
    out = "M"
    for g in range(m.re.groups + 1):
        out += "%d:%d," % m.span(g)
    out += ";" + enc(m.lastindex) + ";" + enc(m.lastgroup) + ";" + enc(m.groups()) + ";" + enc(m.group())
    out += ";%d:%d" % (m.pos, m.endpos)
    return out


def subfn(m):
    g = m.group()
    tag = "<%d:%d>" % m.span()
    if isinstance(g, str):
        return tag + g + "|"
    return tag.encode() + g + b"|"


def python_result(op, kind, flags, pattern, string, a, b, repl):
    try:
        p = re.compile(pattern, flags)
        av = 0 if a is None else a
        bv = sys.maxsize if b is None else b
        if op == "search":
            return enc_match(p.search(string, av, bv))
        if op == "match":
            return enc_match(p.match(string, av, bv))
        if op == "fullmatch":
            return enc_match(p.fullmatch(string, av, bv))
        if op == "findall":
            return enc(p.findall(string, av, bv))
        if op == "finditer":
            return "[" + ",".join(enc_match(m) for m in p.finditer(string, av, bv)) + "]"
        if op == "spans":
            return "[" + ",".join("%d:%d" % m.span() for m in p.finditer(string)) + "]"
        if op == "split":
            return enc(p.split(string, av))
        if op == "sub":
            return enc(p.sub(repl, string, av))
        if op == "subn":
            return enc(list(p.subn(repl, string, av)))
        if op == "subfn":
            return enc(p.sub(subfn, string, av))
        if op == "compile":
            out = "P%d;%d;" % (p.flags, p.groups)
            for k, v in p.groupindex.items():
                out += enc(k) + "=" + enc(v) + ","
            return out
    except re.PatternError as e:
        return "E:PatternError:" + str(e).encode().hex()
    except Exception as e:  # noqa: BLE001 - compared by type name and message
        return "E:" + type(e).__name__ + ":" + str(e).encode().hex()
    return "?op"


def line_for(op, kind, flags, pattern, string, a, b, repl):
    def tob(x):
        return x if isinstance(x, bytes) else x.encode("utf-8")
    return "\t".join([op, kind, str(int(flags)), hexs(tob(pattern)), hexs(tob(string)),
                      "-" if a is None else str(a), "-" if b is None else str(b), hexs(tob(repl))])


# ——— Cases ———

POOL = list("abcABZ09_ -.x\n\t") + ["é", "É", "ß", "i", "I", "İ", "ı", "k", "K", "K", "s", "S",
                                     "ſ", "σ", "ς", "Σ", "µ", "μ", "́", "‿", "½", "٣",
                                     "\x1c", " ", "　", "😀", "\U00010400", "\U00010428",
                                     "ǅ", "Ⅻ"]

SUBJECTS = [
    "", "a", "abc", "aaa", "abcabc", "ab\ncd\n", "\n", "hello world", "Hello, World!",
    "foo123bar45", "  spaced  out  ", "a,b,,c,", "xaxbxcx", "AbCdEf", "İstanbul ıi Iİ",
    "straße STRASSE", "ΣΑΣ σας", "café CAFÉ", "naïve", "日本語テキスト", "😀 emoji 😀😀",
    "x́y z‿w", "٣٤٥ 123 ½", "tab\there\x1cfs　ideo", "Kelvin K k K",
    "long ſ s S", "µ μ Μ", "a\nb\nc", "abab abab", "the cat sat on the mat",
    "2024-01-15 and 1999-12-31", "key=value; k2=v2", "<b>bold</b> <i>it</i>",
    "aAbBcC", "İı", "aéÉ",
]

PATTERNS = [
    "a", "abc", "a|b", "a*", "a+", "a?", "a*?", "a+?", "a??", "a{2}", "a{1,2}", "a{,2}", "a{2,}",
    "a{2,}?", "a*+", "a++", "a?+", "a{1,3}+", "(a)", "(a)(b)?", "(a|b)*", "(?:ab)+", "(a)|b",
    "((a)b)", "(a)()", "(?P<x>a)(?P<y>b)?", "(?P<first>\\w+)\\s+(?P<last>\\w+)", "(\\w+)@(\\w+)",
    ".", ".*", ".+", "^a", "a$", "^$", "^", "$", "\\Aa", "a\\Z", "a\\z", "\\b", "\\B", "\\bcat\\b",
    "\\Bat\\b", "\\w+", "\\W+", "\\d+", "\\D+", "\\s+", "\\S+", "[abc]", "[^abc]", "[a-z]+",
    "[A-Z]", "[^a-z]+", "[\\w.]+", "[\\s\\d]", "[^\\W\\d_]+", "[-a]", "[a-]", "[]a]", "[^]a]",
    "[\\]]", "[\\b]", "[.]", "\\.", "\\\\", "\\x41", "\\u00e9", "\\U0001F600", "\\101", "\\0",
    "\\07", "(a)\\1", "(a)(b)\\2\\1", "(?P<q>['\"]).*?(?P=q)", "(?=a)", "(?=a)a", "(?!a).",
    "(?<=a)b", "(?<!a)b", "(?<=ab)c", "(?<=\\d{2})x", "(?>a+)b", "(?>a|ab)c", "(a)?(?(1)b|c)",
    "(?P<g>a)?(?(g)b|c)", "(?i)abc", "(?i:a)b", "(?-i:a)b", "(?m)^\\w", "(?s).+", "(?x) a b # c",
    "(?a)\\w+", "(?u)\\w+", "(?i)[a-z]+", "(?i)[^a-z]", "(?i)σ", "(?i)Σ+", "(?i)ß", "(?i)i",
    "(?i)I", "(?i)k", "(?i)s", "(?i)\\u212a", "(?i)ſ", "(?i)µ", "(?i)[k-s]", "(?i)[^k]",
    "(?i)[\\u0100-\\u017f]+", "(?i)(a)\\1", "(?i)caf[eé]", "(?ai)[a-z]+", "(?ai)k", "(?ai)é",
    "(?m)$", "(?m)^$", "(?ms)^.*$", "\\d{4}-\\d{2}-\\d{2}", "(\\d+)-(\\d+)-(\\d+)",
    "(\\w+)=(\\w+)", "<(\\w+)>(.*?)</\\1>", "x*", "(x*)", "\\b|x", "|", "a|", "(|a)", "(a|)",
    "a{0}", "(?:)", "()", "(a*)*", "(a*)+", "(a|b)*?c", "[\\d\\D]", "[\\s\\S]+", "[^\\s\\S]",
    "\\w\\b", "\\B\\w", "(?<=\\w)\\b", "a.c", "a\\nb", "[\\n]", "\\$", "\\^", "a{", "a{1", "a{x}",
    "a{}", "{", "}", "]", "a]b", "\\{", "x{2,1}", "\\N", "[\\d-z]", "[a-\\d]",
]

ERROR_PATTERNS = [
    "(", ")", "(a", "a)", "[", "[a", "[a-", "*", "+a", "a**", "a{2}{3}", "\\", "a\\",
    "(?P<1>a)", "(?P<a>a)(?P<a>b)", "(?P=x)", "(?P<x>a)(?P=y)", "(?<=a+)b", "(?<=a|bc)d",
    "(?<!a*)b", "(?Px)", "(?z)", "(?i", "(?-)", "(?i-i:a)", "(?a-u:a)", "(?L)a", "(?au)a",
    "a(?i)b", "\\q", "\\g", "[\\q]", "\\x4", "\\u12", "\\U0011ffff", "\\400", "[\\400]",
    "\\9", "(a)\\2", "[z-a]", "[\\w-a]", "(?(2)a|b)", "(?(0)a)", "(?(x)a)", "(?(1)a|b|c)",
    "(?#unterminated", "(?<x>a)", "(?P", "(?", "(?<", "(?<a", "a{2,1}", "a{99999999999}",
    "x{4294967295}", "(?P<a-b>x)", "(?P<>x)", "(a)(?<=\\1)", "(?<=(a))\\1", "(?<=(?P=x))",
    "(a\n(b", "[\n", "(?x)(\n#c\n", "(?i)(?i)", "\\N", "\\N{", "\\N{}",
]

BYTES_PATTERNS = [b"a", b"a+", b"\\w+", b"\\d", b"\\s+", b"[a-z]+", b"(?i)abc", b"(?i)k",
                  b"\\bx\\b", b"(a)(b)?", b"(?P<n>x)", b"[\\x80-\\xff]+", b"(?L)\\w+", b".",
                  b"\\xe9", b"(?u)a", b"(?a)x", b"\\u0041"]
BYTES_SUBJECTS = [b"", b"abc", b"ABC abc", b"x y\nz", b"\xe9\xc9 caf\xe9", b"k K \xff",
                  b"aab", b"123 4"]

REPLS = ["", "-", "\\1", "\\g<0>", "[\\g<0>]", "\\n", "x\\0y", "\\\\", "\\g<1>\\g<1>",
         "\\q", "\\g<x>", "\\g<99>", "\\9", "\\101", "\\a\\b", "\\-", "\\g<first>", "\\g<", "\\g<1"]


def curated(rng):
    cases = []
    for pattern in PATTERNS:
        for flags in (0, re.I, re.M, re.S, re.A, re.I | re.A, re.X):
            cases.append(("compile", "s", flags, pattern, "", None, None, ""))
            for subject in SUBJECTS:
                for op in ("search", "match", "fullmatch", "findall"):
                    cases.append((op, "s", flags, pattern, subject, None, None, ""))
            for subject in rng.sample(SUBJECTS, 6):
                cases.append(("finditer", "s", flags, pattern, subject, None, None, ""))
                cases.append(("split", "s", flags, pattern, subject, rng.choice([0, 0, 1, 2, -1]), None, ""))
                cases.append(("sub", "s", flags, pattern, subject, rng.choice([0, 0, 1, 2]), None,
                              rng.choice(REPLS)))
                cases.append(("subn", "s", flags, pattern, subject, rng.choice([0, 1]), None, rng.choice(REPLS)))
                cases.append(("subfn", "s", flags, pattern, subject, 0, None, ""))
                n = len(subject)
                pos = rng.randint(-2, n + 2)
                end = rng.randint(-2, n + 3)
                op = rng.choice(["search", "match", "fullmatch", "findall", "finditer"])
                cases.append((op, "s", flags, pattern, subject, pos, end, ""))
    for pattern in ERROR_PATTERNS:
        for flags in (0, re.I):
            cases.append(("compile", "s", flags, pattern, "", None, None, ""))
    for pattern in BYTES_PATTERNS:
        # LOCALE follows the C library's locale for bytes 0x80-0xff; pyish uses the C locale.
        for flags in (0, re.I, re.A, re.L) + ((re.I | re.L,) if pattern != b"[\\x80-\\xff]+" else ()):
            cases.append(("compile", "b", flags, pattern, b"", None, None, b""))
            for subject in BYTES_SUBJECTS:
                for op in ("search", "findall", "finditer", "split"):
                    cases.append((op, "b", flags, pattern, subject, None, None, b""))
                cases.append(("sub", "b", flags, pattern, subject, 0, None, b"<\\g<0>>"))
    for flags in (re.U, re.L, re.A | re.U, re.I | re.L):
        cases.append(("compile", "s", flags, "a", "", None, None, ""))
    cases.append(("compile", "b", re.U, b"a", b"", None, None, b""))
    cases.append(("compile", "b", re.A | re.L, b"a", b"", None, None, b""))
    return cases


ATOMS = ["a", "b", "x", ".", "\\w", "\\W", "\\d", "\\s", "\\S", "[ab]", "[^a]", "[a-z]",
         "[\\w-]", "\\b", "\\B", "^", "$", "\\A", "\\Z", "é", "ß", "σ", "İ", "k", "\\.", " ",
         "[^\\s]", "\\u00e9", "(?i:s)", "[^\\d\\s]"]


def random_pattern(rng, depth=0):
    parts = []
    for _ in range(rng.randint(1, 4)):
        r = rng.random()
        if r < 0.55 or depth > 2:
            item = rng.choice(ATOMS)
        elif r < 0.7:
            item = "(" + random_pattern(rng, depth + 1) + ")"
        elif r < 0.78:
            item = "(?:" + random_pattern(rng, depth + 1) + "|" + random_pattern(rng, depth + 1) + ")"
        elif r < 0.84:
            item = "(?=" + random_pattern(rng, depth + 1) + ")"
        elif r < 0.88:
            item = "(?<=" + rng.choice(["a", "\\w", "ab", "[ab]", "\\d\\d"]) + ")"
        elif r < 0.92:
            item = "(?>" + random_pattern(rng, depth + 1) + ")"
        elif r < 0.96:
            item = "(?P<g%d>" % rng.randint(0, 3) + random_pattern(rng, depth + 1) + ")"
        else:
            item = "\\" + str(rng.randint(1, 3))
        if rng.random() < 0.35 and not item.startswith(("^", "$", "\\b", "\\B", "\\A", "\\Z")):
            item += rng.choice(["*", "+", "?", "*?", "+?", "{1,2}", "{2}", "*+", "{0,3}?"])
        parts.append(item)
    return "".join(parts)


def random_subject(rng):
    return "".join(rng.choice(POOL) for _ in range(rng.randint(0, 14)))


def randomized(rng, count):
    cases = []
    for _ in range(count):
        pattern = random_pattern(rng)
        flags = rng.choice([0, 0, re.I, re.M, re.S, re.A, re.I | re.A, re.I | re.M | re.S])
        subject = random_subject(rng)
        op = rng.choice(["search", "match", "fullmatch", "findall", "finditer", "split", "sub", "subfn"])
        a = b = None
        if op in ("search", "match", "fullmatch", "findall", "finditer") and rng.random() < 0.3:
            a = rng.randint(0, len(subject) + 1)
            b = rng.randint(0, len(subject) + 2)
        if op in ("split", "sub", "subfn"):
            a = rng.choice([0, 0, 1, 3])
        cases.append((op, "s", flags, pattern, subject, a, b, rng.choice(["-", "\\g<0>\\g<0>", ""])))
    return cases


def all_code_points():
    # Characters unassigned in Python's Unicode 16 are left out: PCRE2's \p{L}, \p{N} and
    # \p{Nd} (with which \w and \d are written) follow Unicode 17, which assigned some.
    return [chr(c) for c in range(0x110000)
            if not 0xD800 <= c <= 0xDFFF and unicodedata.category(chr(c)) != "Cn"]


def exhaustive():
    """Every code point against the categories, \\b, and IGNORECASE equivalences."""
    cases = []
    chars = all_code_points()
    chunks = ["".join(chars[i:i + 8192]) for i in range(0, len(chars), 8192)]
    for pattern in ("\\w+", "\\W+", "\\d+", "\\D+", "\\s+", "\\S+", ".+", "[\\w\\s]+", "[^\\w]+"):
        for flags in (0, re.A):
            for chunk in chunks:
                cases.append(("spans", "s", flags, pattern, chunk, None, None, ""))
    # \b around each character: "a" + c, so a boundary falls before c exactly when c is not a
    # word character.
    for flags in (0, re.A):
        for chunk in chunks[:12] + chunks[16:20] + chunks[-4:]:
            cases.append(("spans", "s", flags, "\\b", "".join("a" + c for c in chunk), None, None, ""))
            cases.append(("spans", "s", flags, "\\B", "".join(" " + c for c in chunk), None, None, ""))
    # IGNORECASE: each cased character (and every character with a case partner) against all of them.
    cased = [c for c in chars if _sre.unicode_iscased(ord(c)) or _sre.unicode_tolower(ord(c)) != ord(c)]
    candidates = "".join(cased)
    for c in cased:
        cases.append(("spans", "s", re.I, re.escape(c), candidates, None, None, ""))
    for c in [x for x in cased if x < "\x80"]:
        cases.append(("spans", "s", re.I | re.A, re.escape(c), candidates, None, None, ""))
        cases.append(("spans", "s", re.I | re.A, "[^" + re.escape(c) + "]", candidates[:400], None, None, ""))
    for cls in ("[a-z]", "[A-Z]", "[^a-z]", "[\\u00c0-\\u00ff]", "[\\u0370-\\u03ff]", "[k-s]",
                "[\\u0100-\\u024f]", "[\\U00010400-\\U0001044f]", "[\\u1e00-\\u1fff]", "[\\w]",
                "[^\\W]", "[0-9a-f]", "[\\x00-\\U0010ffff]", "[\\u2100-\\u2200]", "[ſ]", "[^σ]",
                "[\\u00b5\\u0345]", "[\\U00010000-\\U00010fff]", "[\\u0000-\\uffff]", "[\\uff00-\\U00010500]"):
        for flags in (re.I, re.I | re.A):
            cases.append(("spans", "s", flags, cls, candidates, None, None, ""))
    for c in ["k", "s", "i", "σ", "µ", "ß", "İ", "K", "θ", "ǅ"]:
        cases.append(("spans", "s", re.I, "[^" + c + "]", candidates, None, None, ""))
    return cases


def main():
    args = sys.argv[1:]
    if not args:
        sys.exit(__doc__)
    harness = args[0]
    seed = 1
    count = 4000
    verbose = "--verbose" in args
    if "--seed" in args:
        seed = int(args[args.index("--seed") + 1])
    if "--random" in args:
        count = int(args[args.index("--random") + 1])
    if unicodedata.unidata_version != EXPECTED_UNICODE:
        print(f"skipped: this Python has Unicode {unicodedata.unidata_version}, pyish follows {EXPECTED_UNICODE}")
        return 0

    rng = random.Random(seed)
    cases = curated(rng) + randomized(rng, count) + exhaustive()
    lines = "\n".join(line_for(*c) for c in cases) + "\n"
    wanted = [python_result(*c) for c in cases]
    differ = 0
    # Once as patterns are first used (PCRE2's interpreter), once warmed (its JIT).
    for mode in ([], ["--jit"]):
        proc = subprocess.run([harness] + mode, input=lines, capture_output=True, text=True)
        if proc.returncode != 0:
            print(proc.stderr)
            print(f"harness {' '.join(mode)} exited with {proc.returncode}")
            return 1
        got = proc.stdout.split("\n")
        for i, case in enumerate(cases):
            want = wanted[i]
            have = got[i] if i < len(got) else "<missing>"
            if want != have:
                differ += 1
                if differ <= 40 or verbose:
                    op, kind, flags, pattern, string, a, b, repl = case
                    shown = string if len(string) < 60 else string[:57] + "..."
                    print(f"DIFF{' (jit)' if mode else ''} {op} flags={flags!r} pattern={pattern!r} "
                          f"string={shown!r} a={a} b={b} repl={repl!r}")
                    print(f"  python: {decode(want)[:300]}")
                    print(f"  pyish:  {decode(have)[:300]}")
    print(f"{2 * len(cases)} results ({len(cases)} interpreted, {len(cases)} with the JIT), {differ} differ")
    return 1 if differ else 0


def decode(text):
    """Error messages back to text, for reading a difference."""
    if text.startswith("E:"):
        _, kind, message = text.split(":", 2)
        try:
            return f"{kind}: {bytes.fromhex(message).decode()}"
        except ValueError:
            return text
    return text


if __name__ == "__main__":
    sys.exit(main())
