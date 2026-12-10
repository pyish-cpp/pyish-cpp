# time

Python's `time` module: clocks, `struct_time`, conversions between seconds and calendar time,
`strftime`, and the local time zone.

```cpp
#include <pyish/time.h>        // CMake: target_link_libraries(app PRIVATE pyish::time)
```

The header is `<pyish/time.h>` rather than `<time.h>`, which would hide the C library's. Seconds are
`double` and nanoseconds `std::int64_t`, as Python's `float` and `int` are; everything is in
`pyish::time`.

## Clocks

<!-- example: examples/time_examples.cpp#clocks -->
```cpp
double start = time::perf_counter();
time::sleep(0.05);
double elapsed = time::perf_counter() - start;
print("slept at least 50 ms:", elapsed >= 0.05);

std::int64_t now_ns = time::time_ns();            // since the epoch, like time.time_ns()
print("after 2020:", time::time() > 1.58e9, now_ns > 1580000000000000000LL);
```

<!-- output: examples/time_examples.cpp#clocks -->
```text
slept at least 50 ms: True
after 2020: True True
```

`monotonic()`/`monotonic_ns()` and `perf_counter()`/`perf_counter_ns()` never go back;
`process_time()`/`process_time_ns()` is the CPU time of this process. `sleep` resumes after
interruptions until the time has passed.

## struct_time

Fields as Python's: months 1-12, `tm_wday` 0 for Monday, `tm_yday` from 1, and `tm_zone` and
`tm_gmtoff` from `gmtime` and `localtime`. Fractions of a second are dropped, rounding down.

<!-- example: examples/time_examples.cpp#struct-times -->
```cpp
time::struct_time t = time::gmtime(1700000000);
print(t);
print(t.tm_year, t.tm_mon, t.tm_mday, t.tm_wday, t.tm_yday, *t.tm_zone);
print(time::mktime(time::localtime(1700000000)));  // TZ=UTC here
```

<!-- output: examples/time_examples.cpp#struct-times -->
```text
time.struct_time(tm_year=2023, tm_mon=11, tm_mday=14, tm_hour=22, tm_min=13, tm_sec=20, tm_wday=1, tm_yday=318, tm_isdst=0)
2023 11 14 1 318 UTC
1700000000.0
```

## Formatting

`strftime` uses the platform's, as Python's does; `asctime` and `ctime` use Python's own format.

<!-- example: examples/time_examples.cpp#formatting -->
```cpp
time::struct_time t = time::gmtime(1700000000.75);
print(time::strftime("%Y-%m-%d %H:%M:%S %Z", t));
print(time::strftime("%A, %d %B %Y (day %j, week %U)", t));
print(time::asctime(t));
print(time::ctime(0));
```

<!-- output: examples/time_examples.cpp#formatting -->
```text
2023-11-14 22:13:20 UTC
Tuesday, 14 November 2023 (day 318, week 46)
Tue Nov 14 22:13:20 2023
Thu Jan  1 00:00:00 1970
```

## The local time zone

Python's module attributes are functions here: `timezone()` and `altzone()` (seconds west of UTC,
without and with daylight saving time), `daylight()` and `tzname()`. `tzset()` rereads `TZ`.

<!-- example: examples/time_examples.cpp#zones -->
```cpp
auto [standard, daylight_name] = time::tzname();
print(time::timezone(), time::altzone(), time::daylight(), standard, daylight_name);
```

<!-- output: examples/time_examples.cpp#zones -->
```text
0 0 0 UTC UTC
```

## Errors

Python's exceptions and messages: `ValueError` for NaN, a field out of range or a negative sleep,
`OverflowError` for a time too far away, `OSError` when the platform refuses.

<!-- example: examples/time_examples.cpp#errors -->
```cpp
try {
    time::gmtime(NAN);
} catch (const ValueError& e) {
    print(str(e.what()));
}
time::struct_time bad;
bad.tm_mon = 13;
try {
    time::strftime("%Y", bad);
} catch (const ValueError& e) {
    print(str(e.what()));
}
try {
    time::sleep(-1);
} catch (const ValueError& e) {
    print(str(e.what()));
}
```

<!-- output: examples/time_examples.cpp#errors -->
```text
Invalid value NaN (not a number)
month out of range
sleep length must be non-negative
```

## Tests

`tests/check_time.py` runs every function, every `strftime` directive and the error cases under
seven `TZ` settings (daylight saving time, half-hour and 45-minute offsets, the southern
hemisphere, a POSIX rule) and compares each result with CPython's.

## Not yet

`strptime`, `get_clock_info`, `thread_time`, `clock_gettime` and friends, and building a
`struct_time` from a 9-tuple (set the fields instead).
