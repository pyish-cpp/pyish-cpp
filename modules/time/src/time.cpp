// Python's time module for pyish, following CPython's Modules/timemodule.c: the same
// conversions between struct_time and C's struct tm, range checks and messages, and the same
// platform calls (gmtime_r, localtime_r, mktime, strftime), so results match CPython's on the
// same system. tests/check_time.py compares them.
#include <pyish/time.h>

#include <cerrno>
#include <cmath>
#include <cstring>
#include <ctime>
#include <limits>
#include <mutex>
#include <string>
#include <vector>

namespace pyish::time {

namespace {

[[noreturn]] void raise_errno(int err) {
    throw OSError("[Errno " + std::to_string(err) + "] " + std::strerror(err));
}

// Seconds as a time_t, rounding down, as CPython's _PyTime_ObjectToTime_t(..., ROUND_FLOOR).
std::time_t to_time_t(double secs) {
    if (std::isnan(secs)) throw ValueError("Invalid value NaN (not a number)");
    const double whole = std::floor(secs);
    if (!(whole >= static_cast<double>(std::numeric_limits<std::time_t>::min()) &&
          whole < -static_cast<double>(std::numeric_limits<std::time_t>::min()))) {
        throw OverflowError("timestamp out of range for platform time_t");
    }
    return static_cast<std::time_t>(whole);
}

struct_time from_tm(const std::tm& tm) {
    struct_time t;
    t.tm_year = tm.tm_year + 1900;
    t.tm_mon = tm.tm_mon + 1;
    t.tm_mday = tm.tm_mday;
    t.tm_hour = tm.tm_hour;
    t.tm_min = tm.tm_min;
    t.tm_sec = tm.tm_sec;
    t.tm_wday = (tm.tm_wday + 6) % 7;  // Monday is 0
    t.tm_yday = tm.tm_yday + 1;
    t.tm_isdst = tm.tm_isdst;
    if (tm.tm_zone) t.tm_zone = str(tm.tm_zone);
    t.tm_gmtoff = tm.tm_gmtoff;
    return t;
}

// CPython's gettmarg: struct_time to struct tm. zone keeps tm_zone's bytes alive.
std::tm to_tm(const struct_time& t, std::string& zone) {
    std::tm tm{};
    if (t.tm_year < std::numeric_limits<int>::min() + 1900) throw OverflowError("year out of range");
    tm.tm_year = t.tm_year - 1900;
    tm.tm_mon = t.tm_mon - 1;
    tm.tm_mday = t.tm_mday;
    tm.tm_hour = t.tm_hour;
    tm.tm_min = t.tm_min;
    tm.tm_sec = t.tm_sec;
    tm.tm_wday = (t.tm_wday + 1) % 7;  // C's: Sunday is 0 (and C's %, as CPython)
    tm.tm_yday = t.tm_yday - 1;
    tm.tm_isdst = t.tm_isdst;
    if (t.tm_zone) {
        zone = t.tm_zone->utf8();
        tm.tm_zone = zone.data();
    }
    if (t.tm_gmtoff) tm.tm_gmtoff = *t.tm_gmtoff;
    return tm;
}

// CPython's checktm, for strftime and asctime: 0 stands for 1 in some fields.
void check_tm(std::tm& tm) {
    if (tm.tm_mon == -1) tm.tm_mon = 0;
    else if (tm.tm_mon < 0 || tm.tm_mon > 11) throw ValueError("month out of range");
    if (tm.tm_mday == 0) tm.tm_mday = 1;
    else if (tm.tm_mday < 0 || tm.tm_mday > 31) throw ValueError("day of month out of range");
    if (tm.tm_hour < 0 || tm.tm_hour > 23) throw ValueError("hour out of range");
    if (tm.tm_min < 0 || tm.tm_min > 59) throw ValueError("minute out of range");
    if (tm.tm_sec < 0 || tm.tm_sec > 61) throw ValueError("seconds out of range");
    if (tm.tm_wday < 0) throw ValueError("day of week out of range");
    if (tm.tm_yday == -1) tm.tm_yday = 0;
    else if (tm.tm_yday < 0 || tm.tm_yday > 365) throw ValueError("day of year out of range");
}

std::int64_t clock_ns(clockid_t clock) {
    timespec ts{};
    if (::clock_gettime(clock, &ts) != 0) raise_errno(errno);
    return static_cast<std::int64_t>(ts.tv_sec) * 1000000000 + ts.tv_nsec;
}

// As CPython's _PyTime_AsSecondsDouble.
double ns_to_seconds(std::int64_t ns) {
    if (ns % 1000000000 == 0) return static_cast<double>(ns / 1000000000);
    return static_cast<double>(ns) / 1e9;
}

str asctime_of(const std::tm& tm) {
    static const char* const days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char* const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char buffer[96];
    std::snprintf(buffer, sizeof buffer, "%s %s%3d %.2d:%.2d:%.2d %d", days[tm.tm_wday], months[tm.tm_mon], tm.tm_mday,
        tm.tm_hour, tm.tm_min, tm.tm_sec, 1900 + tm.tm_year);
    return str(buffer);
}

// The local time zone, as CPython's init_timezone works it out: the offsets in January and
// July of this year, with the southern hemisphere's order swapped.
struct zone_info {
    long timezone = 0;
    long altzone = 0;
    int daylight = 0;
    std::string std_name;
    std::string dst_name;
};

std::mutex zone_mutex;

zone_info compute_zone() {
    constexpr std::time_t year = (365 * 24 + 6) * 3600;
    std::time_t t = (std::time(nullptr) / year) * year;
    std::tm jan{};
    ::localtime_r(&t, &jan);
    const long jan_zone = -jan.tm_gmtoff;
    const std::string jan_name = jan.tm_zone ? jan.tm_zone : "";
    t += year / 2;
    std::tm jul{};
    ::localtime_r(&t, &jul);
    const long jul_zone = -jul.tm_gmtoff;
    const std::string jul_name = jul.tm_zone ? jul.tm_zone : "";
    zone_info z;
    z.daylight = jan_zone != jul_zone;
    if (jan_zone < jul_zone) {  // DST is reversed in the southern hemisphere
        z.timezone = jul_zone;
        z.altzone = jan_zone;
        z.std_name = jul_name;
        z.dst_name = jan_name;
    } else {
        z.timezone = jan_zone;
        z.altzone = jul_zone;
        z.std_name = jan_name;
        z.dst_name = jul_name;
    }
    return z;
}

zone_info& zone() {
    static zone_info z = [] {
        ::tzset();
        return compute_zone();
    }();
    return z;
}

} // namespace

str struct_time::__repr__() const {
    char buffer[256];
    std::snprintf(buffer, sizeof buffer,
        "time.struct_time(tm_year=%d, tm_mon=%d, tm_mday=%d, tm_hour=%d, tm_min=%d, tm_sec=%d, tm_wday=%d, "
        "tm_yday=%d, tm_isdst=%d)",
        tm_year, tm_mon, tm_mday, tm_hour, tm_min, tm_sec, tm_wday, tm_yday, tm_isdst);
    return str(buffer);
}

bool struct_time::operator==(const struct_time& other) const {
    return tm_year == other.tm_year && tm_mon == other.tm_mon && tm_mday == other.tm_mday && tm_hour == other.tm_hour &&
        tm_min == other.tm_min && tm_sec == other.tm_sec && tm_wday == other.tm_wday && tm_yday == other.tm_yday &&
        tm_isdst == other.tm_isdst;
}

std::int64_t time_ns() { return clock_ns(CLOCK_REALTIME); }
double time() { return ns_to_seconds(time_ns()); }
std::int64_t monotonic_ns() { return clock_ns(CLOCK_MONOTONIC); }
double monotonic() { return ns_to_seconds(monotonic_ns()); }
std::int64_t perf_counter_ns() { return monotonic_ns(); }
double perf_counter() { return monotonic(); }
std::int64_t process_time_ns() { return clock_ns(CLOCK_PROCESS_CPUTIME_ID); }
double process_time() { return ns_to_seconds(process_time_ns()); }

void sleep(double seconds) {
    if (std::isnan(seconds)) throw ValueError("Invalid value NaN (not a number)");
    if (seconds < 0) throw ValueError("sleep length must be non-negative");
    // Sleeps until a deadline, so that interruptions (EINTR) resume rather than restart.
    const std::int64_t deadline = monotonic_ns() + static_cast<std::int64_t>(seconds * 1e9);
    for (;;) {
        const std::int64_t left = deadline - monotonic_ns();
        if (left <= 0) return;
        timespec ts{static_cast<std::time_t>(left / 1000000000), static_cast<long>(left % 1000000000)};
        if (::nanosleep(&ts, nullptr) == 0) return;
        if (errno != EINTR) raise_errno(errno);
    }
}

struct_time gmtime(std::optional<double> secs) {
    const std::time_t t = secs ? to_time_t(*secs) : std::time(nullptr);
    std::tm tm{};
    errno = 0;
    if (!::gmtime_r(&t, &tm)) raise_errno(errno ? errno : EINVAL);
    return from_tm(tm);
}

struct_time localtime(std::optional<double> secs) {
    const std::time_t t = secs ? to_time_t(*secs) : std::time(nullptr);
    std::tm tm{};
    errno = 0;
    if (!::localtime_r(&t, &tm)) raise_errno(errno ? errno : EINVAL);
    return from_tm(tm);
}

double mktime(const struct_time& t) {
    std::string zone_bytes;
    std::tm tm = to_tm(t, zone_bytes);
    tm.tm_wday = -1;  // mktime sets it on success: -1 left means failure, not the time -1
    const std::time_t result = std::mktime(&tm);
    if (result == static_cast<std::time_t>(-1) && tm.tm_wday == -1) throw OverflowError("mktime argument out of range");
    return static_cast<double>(result);
}

str strftime(const str& format, const struct_time& t) {
    std::string zone_bytes;
    std::tm tm = to_tm(t, zone_bytes);
    check_tm(tm);
    if (tm.tm_isdst < -1) tm.tm_isdst = -1;
    else if (tm.tm_isdst > 1) tm.tm_isdst = 1;
    const std::string& fmt = format.utf8_ref();
    if (fmt.empty()) return str();
    // As CPython: an empty result may mean the buffer was too small, so it grows, up to 256
    // bytes per format byte; then the result really is empty.
    std::vector<char> buffer(1024);
    for (;;) {
        const std::size_t n = std::strftime(buffer.data(), buffer.size(), fmt.c_str(), &tm);
        if (n > 0 || buffer.size() >= 256 * fmt.size()) return str::decode(std::string_view(buffer.data(), n), "utf-8", "replace");
        buffer.resize(buffer.size() * 2);
    }
}

str strftime(const str& format) { return strftime(format, localtime()); }

str asctime(const struct_time& t) {
    std::string zone_bytes;
    std::tm tm = to_tm(t, zone_bytes);
    check_tm(tm);
    return asctime_of(tm);
}

str asctime() { return asctime(localtime()); }

str ctime(std::optional<double> secs) {
    const std::time_t t = secs ? to_time_t(*secs) : std::time(nullptr);
    std::tm tm{};
    errno = 0;
    if (!::localtime_r(&t, &tm)) raise_errno(errno ? errno : EINVAL);
    return asctime_of(tm);
}

long timezone() {
    std::lock_guard<std::mutex> lock(zone_mutex);
    return zone().timezone;
}

long altzone() {
    std::lock_guard<std::mutex> lock(zone_mutex);
    return zone().altzone;
}

int daylight() {
    std::lock_guard<std::mutex> lock(zone_mutex);
    return zone().daylight;
}

std::pair<str, str> tzname() {
    std::lock_guard<std::mutex> lock(zone_mutex);
    return {str(zone().std_name), str(zone().dst_name)};
}

void tzset() {
    std::lock_guard<std::mutex> lock(zone_mutex);
    ::tzset();
    zone() = compute_zone();
}

} // namespace pyish::time
