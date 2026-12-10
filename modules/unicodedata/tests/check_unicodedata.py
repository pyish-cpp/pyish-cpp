"""Compare pyish's unicodedata with CPython's. Usage: check_unicodedata.py <unicodedata_harness>
[NormalizationTest.txt]

Every code point (but the surrogates) alone, then random sequences of the code points where
normalization is subtle (combining marks of many classes, Hangul jamo and syllables,
singletons, composition exclusions, compatibility characters, starters that compose with what
follows), then, if given, the lines of Unicode's NormalizationTest.txt: all four forms,
is_normalized for each, and combining() and decomposition() of single code points. Exits 77
(skipped) if this Python's Unicode version is not the tables' (16.0.0)."""
import random
import subprocess
import sys
import unicodedata as u

if u.unidata_version != "16.0.0":
    print(f"skipped: Python's Unicode is {u.unidata_version}, the tables' 16.0.0")
    sys.exit(77)


def hexs(s):
    return " ".join(f"{ord(c):04X}" for c in s)


def expected(s):
    out = "|".join(hexs(u.normalize(f, s)) for f in ("NFC", "NFD", "NFKC", "NFKD")) + "|"
    out += "".join("1" if u.is_normalized(f, s) else "0" for f in ("NFC", "NFD", "NFKC", "NFKD"))
    if len(s) == 1:
        out += f"|{u.combining(s)}|{u.decomposition(s)}"
    return out


def interesting():
    pool = set()
    for c in range(0x110000):
        if 0xD800 <= c < 0xE000:
            continue
        ch = chr(c)
        if u.combining(ch) or u.decomposition(ch) or u.normalize("NFC", ch) != ch:
            pool.add(c)
    pool |= set(range(0x1100, 0x1113)) | set(range(0x1161, 0x1176)) | set(range(0x11A7, 0x11C3))
    pool |= {0xAC00, 0xAC01, 0xAC1C, 0xD7A3, 0xD788, 0x0041, 0x0061, 0x0065, 0x0020, 0x00E9, 0x0915, 0x0B47}
    return sorted(pool)


def main():
    harness = sys.argv[1]
    rng = random.Random(16)
    pool = interesting()
    seqs = []
    for _ in range(300000):
        n = rng.randint(1, 7)
        seqs.append("".join(chr(rng.choice(pool)) for _ in range(n)))
    if len(sys.argv) > 2:
        for line in open(sys.argv[2], encoding="utf-8"):
            line = line.split("#")[0].strip()
            if not line or line.startswith("@"):
                continue
            for column in line.split(";")[:5]:
                seqs.append("".join(chr(int(h, 16)) for h in column.split()))
    singles = [chr(c) for c in range(0x110000) if not 0xD800 <= c < 0xE000]
    request = "ALL\n" + "\n".join(hexs(s) for s in seqs) + "\n"
    result = subprocess.run([harness], input=request, capture_output=True, text=True)
    if result.returncode:
        print(result.stderr)
        return 1
    got = result.stdout.split("\n")
    differ = 0
    for s, line in zip(singles + seqs, got):
        want = expected(s)
        if line != want:
            differ += 1
            if differ <= 25:
                print(f"{hexs(s)}\n  python: {want}\n  pyish:  {line}")
    total = len(singles) + len(seqs)
    if len(got) - 1 != total:
        print(f"harness printed {len(got) - 1} lines for {total} cases")
        differ += 1
    print(f"{total} cases ({len(singles)} code points, {len(seqs)} sequences), {differ} differ")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
