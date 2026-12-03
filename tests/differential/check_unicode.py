"""Compare pyish's str predicates and case mappings with Python's on every code point.
Usage: check_unicode.py <unicode_harness>

Exact only when this Python's Unicode version is the tables' version; otherwise the test is
skipped (exit 77), since properties of existing characters can change between versions.
"""
import subprocess
import sys
import unicodedata

SKIP = 77


def expected(c):
    flags = "".join("1" if f else "0" for f in (
        c.isalpha(), c.isdecimal(), c.isdigit(), c.isnumeric(), c.islower(),
        c.isupper(), c.istitle(), c.isspace(), c.isprintable(), c.isidentifier()))
    fields = [flags]
    for mapped in (c.upper(), c.lower(), c.casefold(), c.title(), c.capitalize(), c.swapcase()):
        fields.append("=" if mapped == c else mapped.encode().hex())
    return "\t".join(fields)


def main():
    out = subprocess.run([sys.argv[1]], capture_output=True, text=True, check=True).stdout.splitlines()
    version = out[0]
    if version != unicodedata.unidata_version:
        print(f"SKIP: the tables are Unicode {version}, this Python ({sys.version.split()[0]}) "
              f"has {unicodedata.unidata_version}")
        return SKIP
    names = "isalpha isdecimal isdigit isnumeric islower isupper istitle isspace isprintable isidentifier".split()
    mismatches = 0
    for line in out[1:]:
        cp_hex, got = line.split("\t", 1)
        want = expected(chr(int(cp_hex, 16)))
        if got != want:
            mismatches += 1
            if mismatches <= 10:
                g, w = got.split("\t"), want.split("\t")
                what = [names[k] for k in range(10) if g[0][k] != w[0][k]]
                what += [m for m, a, b in zip("upper lower casefold title capitalize swapcase".split(), g[1:], w[1:]) if a != b]
                print(f"FAIL U+{int(cp_hex, 16):04X}: {', '.join(what)}: got {got!r} want {want!r}")
    print(f"{len(out) - 1} code points, Unicode {version}; {mismatches} differ from Python")
    return 1 if mismatches else 0


if __name__ == "__main__":
    sys.exit(main())
