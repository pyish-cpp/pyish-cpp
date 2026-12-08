"""Compare pyish's time module with Python's. Usage: check_time.py <time_harness>

For several TZ settings: random and chosen timestamps (DST changes, negative, fractional,
far years, out of range) through gmtime, localtime, mktime, ctime, asctime and strftime with
every directive; struct_times with fields out of range; the zone attributes."""
import math
import os
import random
import subprocess
import sys
import tempfile
import time

ZONES = ["UTC", "America/New_York", "Europe/London", "Asia/Kolkata", "Australia/Lord_Howe", "Pacific/Chatham",
         "EST5EDT,M3.2.0,M11.1.0"]
DIRECTIVES = "aAbBcdHIjmMpSUwWxXyYzZ%"
FORMATS = ["%" + d for d in DIRECTIVES] + ["%Y-%m-%d %H:%M:%S", "%c|%x|%X", "plain", "é %d ü", "%%Y", "%"]


def stamps():
    rng = random.Random(9)
    fixed = [0.0, -1.0, -1.5, 1.5, 0.999, 1710054000.0, 1710054000.0 - 1, 1730613600.0, 1e9, 2 ** 31, -2 ** 31,
             -62135596800.0, 253402300799.0, 1e12, -1e12, 1e18, 1e300, -1e300, float("nan")]
    return fixed + [rng.uniform(-3e9, 5e9) for _ in range(150)]


def full(t):
    return f"{t!r} zone={t.tm_zone} gmtoff={t.tm_gmtoff}"


def run(fn):
    try:
        return fn()
    except (OverflowError, ValueError, OSError) as e:
        kind = "OSError" if type(e) not in (OverflowError, ValueError) else type(e).__name__
        return f"EXC:{kind}: {e}"


def expected(values, formats):
    out = [("zone", f"{time.timezone} {time.altzone} {time.daylight} {time.tzname[0]} {time.tzname[1]}")]
    for i, s in enumerate(values):
        k = str(i)
        out.append((f"{k} gmtime", run(lambda: full(time.gmtime(s)))))
        out.append((f"{k} localtime", run(lambda: full(time.localtime(s)))))
        out.append((f"{k} mktime", run(lambda: str(int(time.mktime(time.localtime(s)))))))
        out.append((f"{k} ctime", run(lambda: time.ctime(s))))
        out.append((f"{k} asctime", run(lambda: time.asctime(time.gmtime(s)))))
        for f, fmt in enumerate(formats):
            out.append((f"{k} strftime local {f}", run(lambda: time.strftime(fmt, time.localtime(s)).encode().hex())))
            out.append((f"{k} strftime utc {f}", run(lambda: time.strftime(fmt, time.gmtime(s)).encode().hex())))
    made = [(2024, 13, 1, 0, 0, 0, 0, 1, 0), (2024, 0, 0, 0, 0, 0, 0, 0, -1), (2024, 1, 32, 0, 0, 0, 0, 1, 0),
            (2024, 1, 1, 24, 0, 0, 0, 1, 0), (2024, 1, 1, 0, 60, 0, 0, 1, 0), (2024, 1, 1, 0, 0, 62, 0, 1, 0),
            (2024, 1, 1, 0, 0, 61, -2, 1, 0), (2024, 1, 1, 0, 0, 0, 0, 367, 0), (2024, 3, 10, 2, 30, 0, 6, 70, -1),
            (2024, 7, 4, 12, 0, 0, 3, 186, 5), (1, 1, 1, 0, 0, 0, 0, 1, 0), (9999, 12, 31, 23, 59, 59, 4, 365, 0)]
    for i, fields in enumerate(made):
        t = time.struct_time(fields)
        out.append((f"made {i} strftime", run(lambda: time.strftime("%Y-%m-%d %H:%M:%S %a %b %j %U %w", t).encode().hex())))
        out.append((f"made {i} asctime", run(lambda: time.asctime(t))))
        out.append((f"made {i} mktime", run(lambda: str(int(time.mktime(t))))))
    out.append(("sleep -1", run(lambda: time.sleep(-1) or "ok")))
    out.append(("sleep nan", run(lambda: time.sleep(float("nan")) or "ok")))
    return out


def main():
    if len(sys.argv) == 3:  # child: compute Python's results under the TZ the parent set
        values = [float(x) for x in open(sys.argv[1]).read().split()]
        formats = [bytes.fromhex(x).decode() for x in open(sys.argv[2]).read().split()]
        time.tzset()
        for key, value in expected(values, formats):
            print(f"{key}\t{value}")
        return 0
    failures = 0
    total = 0
    with tempfile.TemporaryDirectory() as tmp:
        stamp_path = os.path.join(tmp, "stamps")
        format_path = os.path.join(tmp, "formats")
        with open(stamp_path, "w") as f:
            f.writelines(("nan" if math.isnan(s) else repr(s)) + "\n" for s in stamps())
        with open(format_path, "w") as f:
            f.writelines(fmt.encode().hex() + "\n" for fmt in FORMATS)
        for zone in ZONES:
            env = dict(os.environ, TZ=zone)
            got = subprocess.run([sys.argv[1], stamp_path, format_path], env=env, capture_output=True, text=True,
                                 check=True).stdout.splitlines()
            want = subprocess.run([sys.executable, "-I", __file__, stamp_path, format_path], env=env, capture_output=True,
                                  text=True, check=True).stdout.splitlines()
            total += len(got)
            if len(got) != len(want):
                print(f"FAIL {zone}: {len(got)} results, expected {len(want)}")
                failures += 1
            bad = [(g, w) for g, w in zip(got, want) if g != w]
            for g, w in bad[:5]:
                print(f"FAIL {zone}:\n  got  {g}\n  want {w}")
            failures += len(bad)
    print(f"{total} results across {len(ZONES)} zones; {failures} differ")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
