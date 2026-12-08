"""Compare pyish's str(float) with Python's repr. Usage: check_float.py <float_harness>

Inputs: special values, the edges of positional and exponent form, short decimals, and
random bit patterns (fixed seed)."""
import os
import random
import struct
import subprocess
import sys
import tempfile


def inputs():
    rng = random.Random(5)
    values = [0.0, -0.0, 1.0, -1.0, 0.1, 0.5, 1 / 3, 2 / 3, 1e16, 1e15, 9999999999999998.0, 1e17, 1e-4, 1e-5,
              0.00012345, 1.5e-7, 123456789012345678.0, 5e-324, 2.2250738585072014e-308, 1.7976931348623157e308,
              float("inf"), float("-inf"), float("nan"), 100.0, 1e22, 1e23, 0.3, 4.35, 2.675]
    values += [10.0 ** k for k in range(-30, 31)] + [-(10.0 ** k) * 1.5 for k in range(-30, 31)]
    values += [round(rng.uniform(-1e6, 1e6), rng.randrange(0, 8)) for _ in range(3000)]
    values += [struct.unpack("<d", struct.pack("<Q", rng.getrandbits(64)))[0] for _ in range(20000)]
    return values


def main():
    values = inputs()
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "floats.hex")
        with open(path, "w") as f:
            f.writelines(f"{struct.unpack('<Q', struct.pack('<d', v))[0]:016x}\n" for v in values)
        got = subprocess.run([sys.argv[1], path], capture_output=True, text=True, check=True).stdout.splitlines()
    bad = [(v, g) for v, g in zip(values, got) if g != repr(v)]
    for v, g in bad[:10]:
        print(f"FAIL {v!r}: got {g}")
    print(f"{len(got)} floats; {len(bad)} differ")
    return 1 if bad or len(got) != len(values) else 0


if __name__ == "__main__":
    sys.exit(main())
