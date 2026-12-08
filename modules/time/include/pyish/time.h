#pragma once

// Python's time module: clocks, struct_time, gmtime/localtime/mktime, strftime, asctime/ctime
// and the local time zone. Seconds are double and nanoseconds std::int64_t, as Python's float
// and int. Declarations only; the code is in libpyish-time.
//
//     double start = pyish::time::perf_counter();
//     str stamp = pyish::time::strftime("%Y-%m-%d %H:%M:%S", pyish::time::localtime());

#include <pyish.h>

#include <cstdint>
#include <optional>
#include <utility>

namespace pyish::time {

// Python's time.struct_time. Months are 1-12, tm_wday is 0 for Monday, tm_yday is 1-366 and
// tm_isdst -1, 0 or 1, as in Python. tm_zone and tm_gmtoff are set by gmtime and localtime.
struct struct_time : object<struct_time> {
    int tm_year = 1900;
    int tm_mon = 1;
    int tm_mday = 1;
    int tm_hour = 0;
    int tm_min = 0;
    int tm_sec = 0;
    int tm_wday = 0;
    int tm_yday = 1;
    int tm_isdst = -1;
    std::optional<str> tm_zone;
    std::optional<long> tm_gmtoff;

    str __repr__() const;
    str __str__() const { return __repr__(); }
    // As Python's: the nine fields (not the zone) decide equality.
    bool operator==(const struct_time& other) const;
};

// Seconds (or nanoseconds) since the epoch.
double time();
std::int64_t time_ns();
// Clocks for measuring intervals: monotonic and perf_counter never go back; process_time is
// the CPU time of this process.
double monotonic();
std::int64_t monotonic_ns();
double perf_counter();
std::int64_t perf_counter_ns();
double process_time();
std::int64_t process_time_ns();
void sleep(double seconds);

// secs defaults to time(); fractions of a second are dropped (rounding down, as Python).
struct_time gmtime(std::optional<double> secs = std::nullopt);
struct_time localtime(std::optional<double> secs = std::nullopt);
double mktime(const struct_time& t);

str strftime(const str& format, const struct_time& t);
str strftime(const str& format);  // of localtime()
str asctime(const struct_time& t);
str asctime();
str ctime(std::optional<double> secs = std::nullopt);

// The local time zone, as Python's module attributes: offsets west of UTC in seconds, without
// and with daylight saving time, whether the zone has it, and the two zone names. tzset()
// rereads the TZ environment variable.
long timezone();
long altzone();
int daylight();
std::pair<str, str> tzname();
void tzset();

} // namespace pyish::time
