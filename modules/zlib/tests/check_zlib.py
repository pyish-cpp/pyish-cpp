"""Compare pyish's zlib.crc32 with CPython's. Usage: check_zlib.py <zlib_harness>

Data of every length from 0 to 1100 (past three of the short blocks that are computed side by
side), lengths around the multiples of the long blocks, the text of word shapes as
zlib.crc32(shape.encode()), all with running values 0, chosen and random. For each, the harness
gives the result four ways (the function, the portable implementation, the Bytes overload, and
the data in two parts with a running value): all four must be CPython's."""
import random
import subprocess
import sys
import zlib


def main():
    harness = sys.argv[1]
    rng = random.Random(32)
    values = [0, 1, 0xFFFFFFFF, 0x80000000, 0xEDB88320, 0x04C11DB7]
    cases = []

    def add(data, value=None):
        cases.append((rng.choice(values) if value is None else value, data))

    for n in range(1101):
        add(rng.randbytes(n), 0)
        add(rng.randbytes(n), rng.getrandbits(32))
    for base in (768, 4096, 8192, 12288, 24576, 36864, 49152, 100000):
        for delta in range(-9, 10):
            add(rng.randbytes(base + delta), rng.getrandbits(32))
    for byte in (0x00, 0xFF, 0x55):
        for n in (1, 7, 8, 9, 767, 768, 12288, 40000):
            add(bytes([byte]) * n)
    for value in values:
        add(b"", value)
        add(b"123456789", value)
        add(b"The quick brown fox jumps over the lazy dog", value)
    for shape in ["Xxxx", "xxxx", "XXXX", "dddd", "Xx.", "x-x", "dd/dd/dddd", "Xxxxx-Xxxxx", "x'x", "", "é", "Ññ", "数字", "𝒳𝓍"]:
        add(shape.encode(), 0)
    for _ in range(20000):
        add(rng.randbytes(rng.randint(0, 64)), rng.choice([0, rng.getrandbits(32)]))
    add(rng.randbytes(3 << 20), 0)

    request = "".join(f"{value} {data.hex()}\n" for value, data in cases)
    result = subprocess.run([harness], input=request, capture_output=True, text=True)
    if result.returncode:
        print(result.stderr)
        return 1
    got = result.stdout.split("\n")
    differ = 0
    for (value, data), line in zip(cases, got):
        want = " ".join([str(zlib.crc32(data, value))] * 4)
        if line != want:
            differ += 1
            if differ <= 25:
                shown = data.hex() if len(data) <= 32 else f"{data[:32].hex()}... ({len(data)} bytes)"
                print(f"crc32({shown}, {value})\n  python: {want}\n  pyish:  {line}")
    if len(got) - 1 != len(cases):
        print(f"harness printed {len(got) - 1} lines for {len(cases)} cases")
        differ += 1
    print(f"{len(cases)} cases, {differ} differ")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
