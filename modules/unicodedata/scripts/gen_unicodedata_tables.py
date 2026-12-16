"""Writes src/unicodedata_tables.cpp from CPython 3.14's unicodedata (Unicode 16.0.0).
Usage: python3.14 gen_unicodedata_tables.py > ../src/unicodedata_tables.cpp

Per code point (a two-stage table): the canonical combining class, the quick-check values for
NFC, NFKC, NFD and NFKD, and an index into the decompositions. The decompositions are stored
fully decomposed (what NFD and NFKD give for the code point alone), so normalizing needs no
recursion. Hangul syllables are left out: they are decomposed and composed by formula. The
composition pairs are the primary composites: (a, b) -> c where c's canonical decomposition is
a b and NFC(a b) is c.

For category(), a second two-stage table of general categories. For digit() and numeric(), the
characters that have a value and are not decimal digits (those are in the core's tables: runs
of ten), each with its value, in code point order."""
import unicodedata as u

assert u.unidata_version == "16.0.0", u.unidata_version

S_BASE, S_COUNT = 0xAC00, 11172
YES, MAYBE, NO = 0, 1, 2


def is_hangul_syllable(c):
    return S_BASE <= c < S_BASE + S_COUNT


def valid(c):
    return not 0xD800 <= c < 0xE000


pairs = {}  # (a, b) -> c
for c in range(0x110000):
    if not valid(c):
        continue
    d = u.decomposition(chr(c))
    if d and not d.startswith("<"):
        parts = [int(x, 16) for x in d.split()]
        if len(parts) == 2 and u.normalize("NFC", chr(parts[0]) + chr(parts[1])) == chr(c):
            pairs[(parts[0], parts[1])] = c
second = {b for (_, b) in pairs}
second |= set(range(0x1161, 0x1176)) | set(range(0x11A8, 0x11C3))  # Hangul V and T jamo
# A character whose canonical decomposition starts with one that composes with what comes
# before may itself change after such a character (new in Unicode 16.0: Tulu-Tigalari, Kirat
# Rai, ...), so it is "maybe" too.
while True:
    more = {c for c in range(0x110000) if not 0xD800 <= c < 0xE000 and c not in second
            and u.normalize("NFD", chr(c))[0] != chr(c) and ord(u.normalize("NFD", chr(c))[0]) in second}
    if not more:
        break
    second |= more

by_first = {}
for (a, b), c in sorted(pairs.items()):
    by_first.setdefault(a, []).append((b, c))
compose_list = []   # (second, composite), grouped by first
compose_at = {}     # first -> (start, count)
for a in sorted(by_first):
    compose_at[a] = (len(compose_list), len(by_first[a]))
    compose_list.extend(by_first[a])

pool = []          # uint32 code points
pool_index = {}    # tuple -> offset
decomp_strings = []  # Python's decomposition() text
decomp_records = [(0, 0, 0, 0, 0)]  # (canon off, canon len, compat off, compat len, string index)
record_index = {}  # record tuple -> index
records = []       # (ccc, flags, decomp)
cp_records = []


def store(seq):
    key = tuple(seq)
    if key not in pool_index:
        pool_index[key] = len(pool)
        pool.extend(key)
    return pool_index[key]


for c in range(0x110000):
    ch = chr(c) if valid(c) else None
    ccc = u.combining(ch) if ch else 0
    flags = 0
    decomp = 0
    if ch and not is_hangul_syllable(c):
        nfc_qc = NO if u.normalize("NFC", ch) != ch else (MAYBE if c in second else YES)
        nfkc_qc = NO if u.normalize("NFKC", ch) != ch else (MAYBE if c in second else YES)
        nfd = u.normalize("NFD", ch)
        nfkd = u.normalize("NFKD", ch)
        nfd_qc = NO if nfd != ch else YES
        nfkd_qc = NO if nfkd != ch else YES
        flags = nfc_qc | (nfkc_qc << 2) | (nfd_qc << 4) | (nfkd_qc << 6)
        text = u.decomposition(ch)
        if nfd != ch or nfkd != ch or text:
            canon = [ord(x) for x in nfd] if nfd != ch else []
            compat = [ord(x) for x in nfkd] if nfkd != ch else []
            decomp_strings.append(text)
            decomp_records.append((store(canon) if canon else 0, len(canon), store(compat) if compat else 0,
                                   len(compat), len(decomp_strings) - 1))
            decomp = len(decomp_records) - 1
    elif ch:  # a Hangul syllable: NFC and NFKC keep it, NFD and NFKD decompose it
        flags = (NO << 4) | (NO << 6)
    rec = (ccc, flags, decomp) + compose_at.get(c, (0, 0))
    if rec not in record_index:
        record_index[rec] = len(records)
        records.append(rec)
    cp_records.append(record_index[rec])

# Two stages: blocks of 128 code points, shared when equal.
BLOCK = 128
blocks, block_index, stage1 = [], {}, []
for start in range(0, 0x110000, BLOCK):
    block = tuple(cp_records[start:start + BLOCK])
    if block not in block_index:
        block_index[block] = len(blocks)
        blocks.append(block)
    stage1.append(block_index[block])

# Below these, every code point is ccc 0 and quick-check Yes for the form (the cheap path).
def first_nontrivial(shift):
    for c in range(0x110000):
        ccc, flags = records[cp_records[c]][:2]
        if ccc or (flags >> shift) & 3:
            return c


# Per form, a bit per block of 128 code points: set when every one is ccc 0 and quick check yes.
def trivial_blocks(shift):
    words = [0] * ((0x110000 // BLOCK + 63) // 64)
    for i in range(0x110000 // BLOCK):
        if all(records[r][0] == 0 and (records[r][1] >> shift) & 3 == YES for r in cp_records[i * BLOCK:(i + 1) * BLOCK]):
            words[i // 64] |= 1 << (i % 64)
    return words


def emit(name, ctype, values, per_line=16):
    print(f"extern const {ctype} {name}[] = {{")
    for i in range(0, len(values), per_line):
        print("    " + ", ".join(str(v) for v in values[i:i + per_line]) + ",")
    print("};")


print("// Generated by scripts/gen_unicodedata_tables.py from CPython's unicodedata "
      f"{u.unidata_version}. Do not edit.")
print('#include "unicodedata_tables.h"\n')
print("namespace pyish::unicodedata::detail {\n")
print(f"extern const std::uint32_t trivial_below[4] = {{{first_nontrivial(0)}, {first_nontrivial(2)}, "
      f"{first_nontrivial(4)}, {first_nontrivial(6)}}};  // NFC, NFKC, NFD, NFKD\n")
print("extern const std::uint64_t trivial_blocks[4][%d] = {" % ((0x110000 // BLOCK + 63) // 64))
for shift in (0, 2, 4, 6):
    print("    {" + ", ".join(f"0x{w:x}ull" for w in trivial_blocks(shift)) + "},")
print("};")
emit("stage1", "std::uint16_t", stage1)
emit("stage2", "std::uint16_t", [r for b in blocks for r in b])
print("extern const record records[] = {")
for ccc, flags, decomp, start, count in records:
    print(f"    {{{ccc}, {flags}, {decomp}, {start}, {count}}},")
print("};")
print("extern const decomposition decompositions[] = {")
for r in decomp_records:
    print("    {%d, %d, %d, %d, %d}," % r)
print("};")
emit("pool", "std::uint32_t", pool)
print("extern const composition compositions[] = {")
for b, c in compose_list:
    print(f"    {{0x{b:x}, 0x{c:x}}},")
print("};")
print("extern const char* const decomposition_texts[] = {")
for i in range(0, len(decomp_strings), 6):
    print("    " + " ".join(f'"{t}",' for t in decomp_strings[i:i + 6]))
print("};")

# General categories: an index into category_names per code point, in two stages.
names = sorted({u.category(chr(c)) for c in range(0x110000)})
cats = [names.index(u.category(chr(c))) for c in range(0x110000)]
cat_blocks, cat_block_index, cat_stage1 = [], {}, []
for start in range(0, 0x110000, BLOCK):
    block = tuple(cats[start:start + BLOCK])
    if block not in cat_block_index:
        cat_block_index[block] = len(cat_blocks)
        cat_blocks.append(block)
    cat_stage1.append(cat_block_index[block])
print(f"extern const char category_names[{len(names)}][3] = {{" + ", ".join(f'"{n}"' for n in names) + "};")
emit("category_stage1", "std::uint16_t", cat_stage1)
emit("category_stage2", "std::uint8_t", [v for b in cat_blocks for v in b], 32)

# digit() and numeric() beyond the decimal digits, whose three values are the same.
digits, numerics = [], []
for c in range(0x110000):
    ch = chr(c)
    decimal, digit, numeric = u.decimal(ch, None), u.digit(ch, None), u.numeric(ch, None)
    if decimal is not None:
        assert digit == decimal and numeric == decimal, hex(c)
        continue
    if digit is not None:
        assert numeric == digit, hex(c)
        digits.append((c, digit))
    if numeric is not None:
        assert float(repr(numeric)) == numeric
        numerics.append((c, numeric))
print(f"extern const std::size_t digit_count = {len(digits)};")
print("extern const digit_value digits[] = {")
for i in range(0, len(digits), 8):
    print("    " + " ".join(f"{{0x{c:x}, {v}}}," for c, v in digits[i:i + 8]))
print("};")
print(f"extern const std::size_t numeric_count = {len(numerics)};")
print("extern const numeric_value numerics[] = {")
for i in range(0, len(numerics), 6):
    print("    " + " ".join(f"{{0x{c:x}, {v!r}}}," for c, v in numerics[i:i + 6]))
print("};")
print("\n} // namespace pyish::unicodedata::detail")
