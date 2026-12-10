#!/usr/bin/env python3
"""CPython counterpart of unicodedata.b.cpp: the same work, best of 7."""
import time
import unicodedata as u


def best(runs, fn):
    b = float("inf")
    for _ in range(runs):
        start = time.perf_counter()
        fn()
        b = min(b, time.perf_counter() - start)
    return b


def repeat(unit, size):
    n = size // len(unit.encode()) + 1
    return unit * n


big = 64 << 20
ascii = repeat("The quick brown fox jumps over the lazy dog. ", big)
french = repeat("Le cœur déçu mais l'âme plutôt naïve, Louÿs rêva de crapaüter en canoë. ", big)
chinese = repeat("中文测试文本，", big)
print(f"unicodedata {u.unidata_version}")
for name, text, form in [("is_normalized NFC, ASCII, 64 MiB", ascii, "NFC"),
                         ("is_normalized NFC, French (NFC), 64 MiB", french, "NFC"),
                         ("is_normalized NFC, Chinese, 64 MiB", chinese, "NFC"),
                         ("is_normalized NFD, French (NFC: no), 64 MiB", french, "NFD")]:
    s = best(7, lambda: u.is_normalized(form, text))
    print(f"  {name:<46} {len(text.encode()) / s / 1e9:8.2f} GB/s")

quote_nfc = repeat("Le cœur déçu mais l'âme plutôt naïve. ", 4096)
quote_nfd = u.normalize("NFD", quote_nfc)
for name, text, form in [("normalize NFC, 4 KiB already NFC", quote_nfc, "NFC"),
                         ("normalize NFC, 4 KiB from NFD", quote_nfd, "NFC"),
                         ("normalize NFD, 4 KiB", quote_nfc, "NFD"),
                         ("normalize NFKC, 4 KiB from NFD", quote_nfd, "NFKC")]:
    s = best(7, lambda: [u.normalize(form, text) for _ in range(2000)])
    print(f"  {name:<46} {s / 2000 * 1e6:8.2f} us")
