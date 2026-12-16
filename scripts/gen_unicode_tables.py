#!/usr/bin/env python3
"""Generate src/unicode_tables.cpp: the Unicode properties and case mappings pyish::str uses.

Usage: gen_unicode_tables.py [--ucd DIR] [--version 16.0.0] [--output src/unicode_tables.cpp]

Reads the Unicode Character Database files below from DIR, downloading any that are missing
from unicode.org. Each property follows the rule CPython's Tools/unicode/makeunicodedata.py
uses for str methods, so pyish matches Python by construction; tests/differential/
check_unicode.py checks every code point against a Python with the same Unicode version.

The output is committed: building pyish never runs this script.
"""
import argparse
import os
import sys
import urllib.request

FILES = ["UnicodeData.txt", "SpecialCasing.txt", "CaseFolding.txt", "DerivedCoreProperties.txt",
         "extracted/DerivedNumericType.txt"]

# Keep in step with include/pyish/detail/unicode.h.
ALPHA, DECIMAL, DIGIT, NUMERIC = 1 << 0, 1 << 1, 1 << 2, 1 << 3
LOWER, UPPER, TITLE, CASED = 1 << 4, 1 << 5, 1 << 6, 1 << 7
CASE_IGNORABLE, SPACE, PRINTABLE = 1 << 8, 1 << 9, 1 << 10
XID_START, XID_CONTINUE = 1 << 11, 1 << 12

MAX_CP = 0x110000


def fetch(ucd, version):
    os.makedirs(ucd, exist_ok=True)
    for name in FILES:
        path = os.path.join(ucd, os.path.basename(name))
        if not os.path.exists(path):
            url = f"https://www.unicode.org/Public/{version}/ucd/{name}"
            print(f"downloading {url}", file=sys.stderr)
            urllib.request.urlretrieve(url, path)
    with open(os.path.join(ucd, "DerivedCoreProperties.txt"), encoding="utf-8") as f:
        header = f.readline()
    if f"-{version}.txt" not in header:
        sys.exit(f"{ucd} does not hold Unicode {version} data: {header.strip()}")


def data_lines(path):
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.split("#", 1)[0].strip()
            if line:
                yield [field.strip() for field in line.split(";")]


def code_range(text):
    first, _, last = text.partition("..")
    return range(int(first, 16), int(last or first, 16) + 1)


def load(ucd):
    category = ["Cn"] * MAX_CP
    bidi = [""] * MAX_CP
    upper = list(range(MAX_CP))
    lower = list(range(MAX_CP))
    title = list(range(MAX_CP))
    numeric_type = [""] * MAX_CP
    decimal_value = {}
    first = None
    for fields in data_lines(os.path.join(ucd, "UnicodeData.txt")):
        cp, name = int(fields[0], 16), fields[1]
        if name.endswith(", First>"):
            first = cp
            continue
        cps = range(first, cp + 1) if name.endswith(", Last>") else [cp]
        for c in cps:
            category[c], bidi[c] = fields[2], fields[4]
            if fields[6]:
                decimal_value[c] = int(fields[6])
            if fields[12]:
                upper[c] = int(fields[12], 16)
            if fields[13]:
                lower[c] = int(fields[13], 16)
            # An empty titlecase mapping means the uppercase mapping.
            title[c] = int(fields[14], 16) if fields[14] else upper[c]

    upper = [[c] for c in upper]
    lower = [[c] for c in lower]
    title = [[c] for c in title]
    # Unconditional special casings replace the simple mappings; conditional ones (final
    # sigma, locale-specific) are not table data. Python handles final sigma in code, as
    # pyish does.
    for fields in data_lines(os.path.join(ucd, "SpecialCasing.txt")):
        if len(fields) > 4 and fields[4]:
            continue
        cp = int(fields[0], 16)
        lower[cp], title[cp], upper[cp] = ([int(x, 16) for x in f.split()] for f in fields[1:4])

    # Python's casefold: the full (C and F) folding; a character without one folds to itself
    # (not to its lowercase: Cherokee capitals have a lowercase but fold to themselves).
    fold = [[c] for c in range(MAX_CP)]
    for fields in data_lines(os.path.join(ucd, "CaseFolding.txt")):
        if fields[1] in ("C", "F"):
            fold[int(fields[0], 16)] = [int(x, 16) for x in fields[2].split()]

    properties = [set() for _ in range(MAX_CP)]
    wanted = {"Lowercase", "Uppercase", "Cased", "Case_Ignorable", "XID_Start", "XID_Continue"}
    for fields in data_lines(os.path.join(ucd, "DerivedCoreProperties.txt")):
        if fields[1] in wanted:
            for c in code_range(fields[0]):
                properties[c].add(fields[1])

    for fields in data_lines(os.path.join(ucd, "DerivedNumericType.txt")):
        for c in code_range(fields[0]):
            numeric_type[c] = fields[1]

    flags = [0] * MAX_CP
    for c in range(MAX_CP):
        cat, props, f = category[c], properties[c], 0
        if cat in ("Lu", "Ll", "Lt", "Lm", "Lo"):
            f |= ALPHA
        if numeric_type[c] == "Decimal":
            f |= DECIMAL
        if numeric_type[c] in ("Decimal", "Digit"):
            f |= DIGIT
        if numeric_type[c] in ("Decimal", "Digit", "Numeric"):
            f |= NUMERIC
        if "Lowercase" in props:
            f |= LOWER
        if "Uppercase" in props:
            f |= UPPER
        if cat == "Lt":
            f |= TITLE
        if "Cased" in props:
            f |= CASED
        if "Case_Ignorable" in props:
            f |= CASE_IGNORABLE
        if cat == "Zs" or bidi[c] in ("WS", "B", "S"):
            f |= SPACE
        if c == 0x20 or cat[0] not in ("C", "Z"):
            f |= PRINTABLE
        if "XID_Start" in props:
            f |= XID_START
        if "XID_Continue" in props:
            f |= XID_CONTINUE
        flags[c] = f

    # The decimal digits come in runs of ten, 0 to 9 in order: the table is each run's zero.
    zeros = sorted(c for c, v in decimal_value.items() if v == 0)
    for c in range(MAX_CP):
        assert (numeric_type[c] == "Decimal") == (c in decimal_value), hex(c)
    for c, v in decimal_value.items():
        assert c - v in zeros and 0 <= v <= 9, hex(c)
    return flags, upper, lower, title, fold, zeros


def encode_mappings(cp, mappings, extended, extended_index):
    """A mapping to one code point is stored as (delta << 1); a longer one as an index into
    the extended table: (offset << 3) | ((length - 1) << 1) | 1."""
    out = []
    for m in mappings:
        if len(m) == 1:
            out.append((m[0] - cp) << 1)
            continue
        key = tuple(m)
        if key not in extended_index:
            extended_index[key] = len(extended)
            extended.extend(m)
        assert len(m) <= 4
        out.append((extended_index[key] << 3) | ((len(m) - 1) << 1) | 1)
    return tuple(out)


def split_bins(values, shift):
    """Two-stage table: index1[c >> shift] selects a deduplicated block of index2."""
    size = 1 << shift
    blocks, index1, index2 = {}, [], []
    for start in range(0, len(values), size):
        block = tuple(values[start:start + size])
        if block not in blocks:
            blocks[block] = len(index2) >> shift
            index2.extend(block)
        index1.append(blocks[block])
    return index1, index2


def c_array(type_, name, values, per_line=16):
    lines = [f"extern const {type_} {name}[{len(values)}] = {{"]
    for i in range(0, len(values), per_line):
        lines.append("    " + ", ".join(str(v) for v in values[i:i + per_line]) + ",")
    lines.append("};")
    return "\n".join(lines)


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    parser = argparse.ArgumentParser()
    parser.add_argument("--version", default="16.0.0")
    parser.add_argument("--ucd", help="directory of UCD files (default: a cache under build/)")
    parser.add_argument("--output", default=os.path.join(root, "src", "unicode_tables.cpp"))
    args = parser.parse_args()
    ucd = args.ucd or os.path.join(root, "build", "ucd", args.version)
    fetch(ucd, args.version)

    flags, upper, lower, title, fold, zeros = load(ucd)
    extended, extended_index = [], {}
    records, record_index, per_cp = [], {}, []
    for c in range(MAX_CP):
        record = (flags[c],) + encode_mappings(c, (upper[c], lower[c], title[c], fold[c]),
                                               extended, extended_index)
        if record not in record_index:
            record_index[record] = len(records)
            records.append(record)
        per_cp.append(record_index[record])
    assert len(records) < 1 << 16 and records[0] == (0, 0, 0, 0, 0)

    shift = min(range(4, 11), key=lambda s: sum(map(len, split_bins(per_cp, s))) * 2)
    index1, index2 = split_bins(per_cp, shift)
    assert max(index1) < 1 << 16

    record_lines = ",\n".join(f"    {{{r[0]}, {r[1]}, {r[2]}, {r[3]}, {r[4]}}}" for r in records)
    size = 2 * (len(index1) + len(index2)) + 20 * len(records) + 4 * len(extended) + 4 * len(zeros)
    text = f"""// Generated by scripts/gen_unicode_tables.py from Unicode {args.version}: do not edit.
// {len(records)} records, {len(extended)} extended code points, {size} bytes of tables.
#include "pyish/detail/unicode.h"

namespace pyish::detail::unicode {{

static_assert(shift == {shift}, "regenerate the tables: unicode.h and the tables disagree");

extern const char version[] = "{args.version}";

{c_array("std::uint16_t", "index1", index1)}

{c_array("std::uint16_t", "index2", index2)}

extern const record records[{len(records)}] = {{
{record_lines},
}};

{c_array("char32_t", "extended", extended or [0])}

extern const std::size_t decimal_zero_count = {len(zeros)};

{c_array("char32_t", "decimal_zeros", zeros)}

}} // namespace pyish::detail::unicode
"""
    with open(args.output, "w", encoding="utf-8") as f:
        f.write(text)
    print(f"wrote {args.output}: shift {shift}, {len(records)} records, {size} bytes", file=sys.stderr)


if __name__ == "__main__":
    main()
