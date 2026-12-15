# zlib

Python's `zlib`, the checksum part: `crc32`.

```cpp
#include <pyish/zlib.h>  // CMake: target_link_libraries(app PRIVATE pyish::zlib)
```

It is in `pyish::zlib`, and needs no zlib library: the CRC is computed here.
`tests/check_zlib.py` compares it with CPython's `zlib.crc32` on data of every length from 0 to
1100 bytes, lengths around the sizes where the method changes, 20,000 short random inputs and a
3 MiB one, with running values of 0 and others; each is computed four ways (the function, the
implementation for processors without CRC instructions, the `Bytes` overload, and in two parts
with a running value). None differ.

## The checksum

`crc32(data)` is Python's `zlib.crc32(data)`: the CRC-32 of zlib, gzip, PNG and zip (and of
`binascii.crc32`), as an unsigned 32-bit value. `data` is bytes: a `Bytes`, a `ByteArray`, or a
`std::string_view` of them, which is what `str::encode` returns, so Python's
`zlib.crc32(s.encode())` is written the same way.

<!-- example: examples/zlib_examples.cpp#checksum -->
```cpp
print(zlib::crc32("hello world"));
print(zlib::crc32(Bytes{0x00, 0xff, 0x10}));

// Python: zlib.crc32(shape.encode()) % 1000
str shape("dd/dd/dddd");
print(zlib::crc32(shape.encode()) % 1000);
```

<!-- output: examples/zlib_examples.cpp#checksum -->
```text
222957957
1909601284
659
```

## A running value

The second argument continues a checksum: `crc32(b, crc32(a))` is `crc32(a + b)`, so data can be
checksummed as it arrives.

<!-- example: examples/zlib_examples.cpp#running -->
```cpp
std::uint32_t crc = zlib::crc32("hello");
crc = zlib::crc32(" world", crc);
print(crc, crc == zlib::crc32("hello world"));
```

<!-- output: examples/zlib_examples.cpp#running -->
```text
222957957 True
```

## Speed

On an Apple M3 Ultra (`benchmarks/zlib.b.cpp` and `benchmarks/python_zlib.py`; CPython 3.14
with the system's zlib 1.2.12):

| | pyish | CPython 3.14 |
|---|---:|---:|
| `crc32`, 64 MiB | 58 GB/s | 39 GB/s |
| `crc32`, 1024 bytes | 18 ns | 78 ns |
| `crc32`, 64 bytes | 4.0 ns | 41 ns |
| `crc32`, 10 bytes | 1.9 ns | 53 ns |
| `crc32(shape.encode()) % 4096`, 8 characters | 15 ns | 67 ns |

On ARMv8 with the CRC32 instructions, data is checksummed 8 bytes an instruction; from 256 bytes,
where there is also the carry-less multiplication (PMULL), 128 bytes are folded at a time.
Both are there when the compiler is told the processor has them (always on Apple silicon;
`-march=armv8-a+crc+aes` or `-mcpu=native` elsewhere). Without them, and on x86-64, it is 8 bytes
at a time through tables (2 GB/s on the same machine), as in zlib itself.

## Differences from Python

- Present: `crc32`. Not yet: `adler32`, `compress`, `decompress`, `compressobj`,
  `decompressobj` and the constants.
- The result and the running value are `std::uint32_t`. Python accepts any `int` as the running
  value and uses its low 32 bits; here a wider value must be narrowed by the caller.
- A string literal is bytes up to its first NUL: for data with NUL bytes, pass a `Bytes` or a
  `std::string_view` with its length.
- A `str` is not bytes: Python raises `TypeError`, and here `crc32(some_str)` does not compile.
  Encode it first.
