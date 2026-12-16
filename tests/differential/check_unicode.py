"""Compare pyish's str predicates and case mappings with Python's on every code point, and
str's predicates that take a code point with the str methods of the
one-character string, surrogates included.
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


def expected_by_code_point(c):
    flags = "".join("1" if f else "0" for f in (
        c.isalpha(), c.isdecimal(), c.isdigit(), c.isnumeric(), c.islower(),
        c.isupper(), c.istitle(), c.isspace(), c.isprintable(), c.isalnum()))
    return f"{flags}\t{unicodedata.decimal(c, -1)}"


def main():
    out = subprocess.run([sys.argv[1]], capture_output=True, text=True, check=True).stdout.splitlines()
    version = out[0]
    if version != unicodedata.unidata_version:
        print(f"SKIP: the tables are Unicode {version}, this Python ({sys.version.split()[0]}) "
              f"has {unicodedata.unidata_version}")
        return SKIP
    names = "isalpha isdecimal isdigit isnumeric islower isupper istitle isspace isprintable isidentifier".split()
    by_code_point = [line for line in out[1:] if line.startswith("P\t")]
    out = [line for line in out if not line.startswith("P\t")]
    mismatches = 0
    for line in by_code_point:
        _, cp_hex, got = line.split("\t", 2)
        want = expected_by_code_point(chr(int(cp_hex, 16)))
        if got != want:
            mismatches += 1
            if mismatches <= 10:
                print(f"FAIL U+{int(cp_hex, 16):04X} by code point: got {got!r} want {want!r}")
    if len(by_code_point) != 0x110000:
        print(f"FAIL: {len(by_code_point)} code points by code point, not {0x110000}")
        mismatches += 1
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
