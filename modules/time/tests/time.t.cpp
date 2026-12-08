// pyish's time module; tests/check_time.py compares it with CPython in detail.
#include <pyish/time.h>

#include <gtest/gtest.h>

namespace pyish {
namespace {

TEST(TimeTest, ClocksMove) {
    const double wall = time::time();
    EXPECT_GT(wall, 1.7e9);
    EXPECT_NEAR(static_cast<double>(time::time_ns()) / 1e9, wall, 1.0);
    const double start = time::perf_counter();
    time::sleep(0.01);
    EXPECT_GE(time::perf_counter() - start, 0.009);
    EXPECT_LE(time::monotonic(), time::monotonic());
    EXPECT_GE(time::process_time(), 0.0);
}

TEST(TimeTest, StructTime) {
    const auto t = time::gmtime(0.0);
    EXPECT_EQ(t.__repr__().utf8(),
        "time.struct_time(tm_year=1970, tm_mon=1, tm_mday=1, tm_hour=0, tm_min=0, tm_sec=0, tm_wday=3, tm_yday=1, tm_isdst=0)");
    EXPECT_EQ(time::strftime("%Y-%m-%d %H:%M:%S", t).utf8(), "1970-01-01 00:00:00");
    EXPECT_EQ(time::asctime(t).utf8(), "Thu Jan  1 00:00:00 1970");
    EXPECT_EQ(time::gmtime(-1.5).tm_sec, 58);  // rounds down, as Python
    EXPECT_EQ(time::localtime(time::mktime(time::localtime(1e9))), time::localtime(1e9));
    EXPECT_THROW(time::gmtime(NAN), ValueError);
    EXPECT_THROW(time::sleep(-1), ValueError);
}

} // namespace
} // namespace pyish
