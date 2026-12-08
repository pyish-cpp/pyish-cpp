// The examples in modules/time/README.md, kept true by scripts/check_examples.py (which runs
// them with TZ=UTC).
#include <pyish/time.h>

#include <cmath>

using namespace pyish;

namespace {

void clocks() {
    // [example: clocks]
    double start = time::perf_counter();
    time::sleep(0.05);
    double elapsed = time::perf_counter() - start;
    print("slept at least 50 ms:", elapsed >= 0.05);

    std::int64_t now_ns = time::time_ns();            // since the epoch, like time.time_ns()
    print("after 2020:", time::time() > 1.58e9, now_ns > 1580000000000000000LL);
    // [end]
}

void struct_times() {
    // [example: struct-times]
    time::struct_time t = time::gmtime(1700000000);
    print(t);
    print(t.tm_year, t.tm_mon, t.tm_mday, t.tm_wday, t.tm_yday, *t.tm_zone);
    print(time::mktime(time::localtime(1700000000)));  // TZ=UTC here
    // [end]
}

void formatting() {
    // [example: formatting]
    time::struct_time t = time::gmtime(1700000000.75);
    print(time::strftime("%Y-%m-%d %H:%M:%S %Z", t));
    print(time::strftime("%A, %d %B %Y (day %j, week %U)", t));
    print(time::asctime(t));
    print(time::ctime(0));
    // [end]
}

void zones() {
    // [example: zones]
    auto [standard, daylight_name] = time::tzname();
    print(time::timezone(), time::altzone(), time::daylight(), standard, daylight_name);
    // [end]
}

void errors() {
    // [example: errors]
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
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

} // namespace

int main() {
    section("clocks", clocks);
    section("struct-times", struct_times);
    section("formatting", formatting);
    section("zones", zones);
    section("errors", errors);
    return 0;
}
