// Runs pyish's time functions for check_time.py, which runs Python's with the same TZ and
// compares. Usage: time_harness <timestamps> <formats hex>. Prints "<key>\t<value>" lines;
// an exception as "EXC:<type>: <message>".
#include <pyish/time.h>

#include <cmath>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

using namespace pyish;

namespace {

std::string unhex(const std::string& text) {
    std::string out;
    for (std::size_t i = 0; i + 1 < text.size(); i += 2) out.push_back(static_cast<char>(std::stoi(text.substr(i, 2), nullptr, 16)));
    return out;
}

std::string hex(const std::string& bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (unsigned char c : bytes) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

std::string full(const time::struct_time& t) {
    return t.__repr__().utf8() + " zone=" + (t.tm_zone ? t.tm_zone->utf8() : "None") +
        " gmtoff=" + (t.tm_gmtoff ? std::to_string(*t.tm_gmtoff) : "None");
}

void emit(const std::string& key, const std::function<std::string()>& fn) {
    std::string value;
    try {
        value = fn();
    } catch (const OverflowError& e) {
        value = std::string("EXC:OverflowError: ") + e.what();
    } catch (const ValueError& e) {
        value = std::string("EXC:ValueError: ") + e.what();
    } catch (const OSError& e) {
        value = std::string("EXC:OSError: ") + e.what();
    }
    std::cout << key << '\t' << value << '\n';
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "usage: time_harness <timestamps> <formats>\n";
        return 2;
    }
    std::vector<double> stamps;
    std::ifstream stamp_file(argv[1]);
    for (std::string line; std::getline(stamp_file, line);) stamps.push_back(line == "nan" ? NAN : std::stod(line));
    std::vector<std::string> formats;
    std::ifstream format_file(argv[2]);
    for (std::string line; std::getline(format_file, line);) formats.push_back(unhex(line));

    emit("zone", [] {
        const auto [standard, dst] = time::tzname();
        return std::to_string(time::timezone()) + " " + std::to_string(time::altzone()) + " " +
            std::to_string(time::daylight()) + " " + standard.utf8() + " " + dst.utf8();
    });
    for (std::size_t i = 0; i < stamps.size(); ++i) {
        const double s = stamps[i];
        const std::string k = std::to_string(i);
        emit(k + " gmtime", [&] { return full(time::gmtime(s)); });
        emit(k + " localtime", [&] { return full(time::localtime(s)); });
        emit(k + " mktime", [&] { return std::to_string(static_cast<long long>(time::mktime(time::localtime(s)))); });
        emit(k + " ctime", [&] { return time::ctime(s).utf8(); });
        emit(k + " asctime", [&] { return time::asctime(time::gmtime(s)).utf8(); });
        for (std::size_t f = 0; f < formats.size(); ++f) {
            emit(k + " strftime local " + std::to_string(f), [&] { return hex(time::strftime(str(formats[f]), time::localtime(s)).utf8()); });
            emit(k + " strftime utc " + std::to_string(f), [&] { return hex(time::strftime(str(formats[f]), time::gmtime(s)).utf8()); });
        }
    }
    // A struct_time made by hand (no zone): fields out of range, 0 for 1, and mktime.
    const int fields[][9] = {
        {2024, 13, 1, 0, 0, 0, 0, 1, 0}, {2024, 0, 0, 0, 0, 0, 0, 0, -1}, {2024, 1, 32, 0, 0, 0, 0, 1, 0},
        {2024, 1, 1, 24, 0, 0, 0, 1, 0}, {2024, 1, 1, 0, 60, 0, 0, 1, 0}, {2024, 1, 1, 0, 0, 62, 0, 1, 0},
        {2024, 1, 1, 0, 0, 61, -2, 1, 0}, {2024, 1, 1, 0, 0, 0, 0, 367, 0}, {2024, 3, 10, 2, 30, 0, 6, 70, -1},
        {2024, 7, 4, 12, 0, 0, 3, 186, 5}, {1, 1, 1, 0, 0, 0, 0, 1, 0}, {9999, 12, 31, 23, 59, 59, 4, 365, 0},
    };
    for (std::size_t i = 0; i < std::size(fields); ++i) {
        time::struct_time t;
        const int* f = fields[i];
        t.tm_year = f[0]; t.tm_mon = f[1]; t.tm_mday = f[2]; t.tm_hour = f[3]; t.tm_min = f[4];
        t.tm_sec = f[5]; t.tm_wday = f[6]; t.tm_yday = f[7]; t.tm_isdst = f[8];
        const std::string k = "made " + std::to_string(i);
        emit(k + " strftime", [&] { return hex(time::strftime(str("%Y-%m-%d %H:%M:%S %a %b %j %U %w"), t).utf8()); });
        emit(k + " asctime", [&] { return time::asctime(t).utf8(); });
        emit(k + " mktime", [&] { return std::to_string(static_cast<long long>(time::mktime(t))); });
    }
    emit("sleep -1", [] { time::sleep(-1); return std::string("ok"); });
    emit("sleep nan", [] { time::sleep(NAN); return std::string("ok"); });
    return 0;
}
