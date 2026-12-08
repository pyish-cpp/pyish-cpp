#!/usr/bin/env python3
"""CPython counterpart of re.b.cpp: the same calls, ns per call, best of 7."""
import re
import sys
import timeit


def prose(accented):
    words = ["the", "quick", "brown", "fox", "jumps", "over", "lazy", "dog,", "and", "then", "runs",
             "away", "from", "a", "small", "cat.", "Pack", "my", "box", "with", "five", "dozen",
             "liquor", "jugs"]
    accented_words = ["le", "café", "très", "naïve", "élève", "où", "garçon", "déjà", "fiancée",
                      "crème", "brûlée", "façade", "Noël", "über", "straße", "señor"]
    out = ""
    i = 0
    while len(out.encode()) < 4000:
        out += (accented_words[(i * 7) % 16] if accented else words[(i * 7) % 24]) + " "
        i += 1
    return out


text = prose(False)
accented = prose(True)
line = "contact: alice.smith@example.com, phone 555-0100"
date = "2024-01-15"
csv = "alpha, beta,gamma,  delta, epsilon"
needle_last = prose(False) + "NEEDLE"

email = re.compile(r"(\w+(?:\.\w+)*)@(\w+(?:\.\w+)+)")
iso = re.compile(r"(\d{4})-(\d{2})-(\d{2})")
word = re.compile(r"\w+")
spaces = re.compile(r"\s+")
comma = re.compile(r",\s*")
fox = re.compile(r"\bfox\b")
absent = re.compile("zebra")
caseless = re.compile("needle", re.I)
m = iso.match(date)


def finditer_groups():
    t = 0
    for x in word.finditer(text):
        t += len(x.group())
    return t


def compile_purged():
    re.purge()
    return re.compile(r"(?P<user>[\w.+-]+)@(?P<host>[\w-]+\.[\w.-]+)").groups


rows = [
    ("re.search(pattern, line) (cached)", lambda: re.search(r"\w+@\w+", line), 200000),
    ("compiled.search(line), email", lambda: email.search(line).end(), 200000),
    ("compiled.match(date)", lambda: iso.match(date).end(), 500000),
    ("compiled.fullmatch(date)", lambda: iso.fullmatch(date).end(), 500000),
    ("m.group(1) + m.groups()", lambda: len(m.group(1)) + len(m.groups()), 500000),
    ("search, no match, 4 KB", lambda: absent.search(text), 20000),
    ("search IGNORECASE, at end of 4 KB", lambda: caseless.search(needle_last).start(), 20000),
    ("search \\bfox\\b in 4 KB", lambda: fox.search(text).start(), 200000),
    ("findall(\\w+), 4 KB ASCII", lambda: len(word.findall(text)), 2000),
    ("findall(\\w+), 4 KB accented", lambda: len(word.findall(accented)), 2000),
    ("finditer(\\w+) + group(), 4 KB", finditer_groups, 2000),
    ("sub(\\s+, ' '), 4 KB", lambda: len(spaces.sub(" ", text)), 2000),
    ("split(,\\s*) of a short line", lambda: len(comma.split(csv)), 200000),
    ("compile (cache purged)", compile_purged, 2000),
]

print(f"re (Python {sys.version.split()[0]})")
for name, fn, number in rows:
    number = max(number // 10, 100)
    best = min(timeit.repeat(fn, number=number, repeat=7)) / number * 1e9
    print(f"  {name:<38} {best:10.1f} ns")
