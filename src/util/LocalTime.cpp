#include "util/LocalTime.h"

#include <windows.h>

#include <chrono>
#include <exception>
#include <format>

namespace xv::wallclock {
namespace {

constexpr int64_t kFileTimeEpoch = 11'644'473'600LL; // 1601-01-01 to 1970-01-01
constexpr int64_t kTicksPerSecond = 10'000'000LL;
constexpr int64_t kDay = 24 * 60 * 60;
// Every zone Windows knows changes its clock on a quarter hour.
constexpr int64_t kQuarterHour = 15 * 60;

struct Database {
    bool present = false;
    std::string error;
};

// Asked once: without ICU every call throws, and the SD card browser asks for
// thousands of clips.
const Database& database() {
    static const Database db = [] {
        Database d;
        try {
            (void)std::chrono::current_zone();
            d.present = true;
        } catch (const std::exception& e) {
            d.error = e.what();
        }
        return d;
    }();
    return db;
}

std::chrono::sys_seconds instant(int64_t seconds) {
    return std::chrono::sys_seconds{std::chrono::seconds{seconds}};
}

int64_t floorTo(int64_t value, int64_t unit) {
    return (value >= 0 ? value / unit : (value - unit + 1) / unit) * unit;
}

SYSTEMTIME toSystemTime(int64_t seconds) {
    ULARGE_INTEGER ticks{};
    ticks.QuadPart = static_cast<ULONGLONG>((seconds + kFileTimeEpoch) * kTicksPerSecond);
    const FILETIME file{ticks.LowPart, ticks.HighPart};
    SYSTEMTIME system{};
    FileTimeToSystemTime(&file, &system);
    return system;
}

int64_t fromSystemTime(const SYSTEMTIME& system) {
    FILETIME file{};
    SystemTimeToFileTime(&system, &file);
    ULARGE_INTEGER ticks{};
    ticks.LowPart = file.dwLowDateTime;
    ticks.HighPart = file.dwHighDateTime;
    return static_cast<int64_t>(ticks.QuadPart / kTicksPerSecond) - kFileTimeEpoch;
}

// The dynamic form carries the zone's rules year by year, so a recording from
// before a change in the law still gets the offset it was made under.
bool currentZone(DYNAMIC_TIME_ZONE_INFORMATION& zone) {
    zone = {};
    return GetDynamicTimeZoneInformation(&zone) != TIME_ZONE_ID_INVALID;
}

// Only tests name a zone. The last one found is kept, since finding it walks
// the registry's whole list.
bool namedZone(std::wstring_view key, DYNAMIC_TIME_ZONE_INFORMATION& zone) {
    if (key.empty()) {
        return currentZone(zone);
    }
    thread_local DYNAMIC_TIME_ZONE_INFORMATION found{};
    if (key == found.TimeZoneKeyName) {
        zone = found;
        return true;
    }
    for (DWORD i = 0;; ++i) {
        zone = {};
        if (EnumDynamicTimeZoneInformation(i, &zone) != ERROR_SUCCESS) {
            return false;
        }
        if (key == zone.TimeZoneKeyName) {
            found = zone;
            return true;
        }
    }
}

int64_t windowsOffsetAt(int64_t epoch, std::wstring_view key) {
    DYNAMIC_TIME_ZONE_INFORMATION zone;
    if (!namedZone(key, zone)) {
        return 0;
    }
    const SYSTEMTIME utc = toSystemTime(epoch);
    SYSTEMTIME local{};
    if (!SystemTimeToTzSpecificLocalTimeEx(&zone, &utc, &local)) {
        return 0;
    }
    return fromSystemTime(local) - epoch;
}

std::string offsetLabel(int64_t offset) {
    const int64_t minutes = (offset < 0 ? -offset : offset) / 60;
    return std::format("UTC{}{:02}:{:02}", offset < 0 ? '-' : '+', minutes / 60, minutes % 60);
}

std::string narrow(const wchar_t* text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) {
        return {};
    }
    std::string out(static_cast<size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    return out;
}

} // namespace

bool hasZoneDatabase() {
    return database().present;
}

Span windowsSpanAt(int64_t epoch, std::wstring_view key) {
    // A zone changes its clock at most twice a year, so the same answer at both
    // ends of the day holds for all of it. Narrow to the quarter hour only on
    // the day of a change.
    const int64_t day = floorTo(epoch, kDay);
    const int64_t offset = windowsOffsetAt(day, key);
    if (windowsOffsetAt(day + kDay - 1, key) == offset) {
        return {day, day + kDay, offset};
    }
    const int64_t quarter = floorTo(epoch, kQuarterHour);
    return {quarter, quarter + kQuarterHour, windowsOffsetAt(quarter, key)};
}

Span spanAt(int64_t epoch) {
    if (database().present) {
        try {
            const auto info = std::chrono::current_zone()->get_info(instant(epoch));
            return {info.begin.time_since_epoch().count(), info.end.time_since_epoch().count(),
                    info.offset.count()};
        } catch (const std::exception&) {
        }
    }
    return windowsSpanAt(epoch);
}

int64_t offsetAt(int64_t epoch) {
    return spanAt(epoch).offset;
}

int64_t windowsToEpoch(int64_t localSeconds, std::wstring_view key) {
    DYNAMIC_TIME_ZONE_INFORMATION zone;
    if (!namedZone(key, zone)) {
        return localSeconds;
    }
    const SYSTEMTIME local = toSystemTime(localSeconds);
    SYSTEMTIME utc{};
    if (!TzSpecificLocalTimeToSystemTimeEx(&zone, &local, &utc)) {
        return localSeconds;
    }
    return fromSystemTime(utc);
}

int64_t toEpoch(int64_t localSeconds) {
    if (database().present) {
        try {
            const auto sys = std::chrono::current_zone()->to_sys(
                std::chrono::local_seconds{std::chrono::seconds{localSeconds}},
                std::chrono::choose::earliest);
            return sys.time_since_epoch().count();
        } catch (const std::exception&) {
        }
    }
    return windowsToEpoch(localSeconds);
}

std::string format(std::string_view fmt, int64_t epoch) {
    const auto local = instant(epoch + offsetAt(epoch));
    return std::vformat(fmt, std::make_format_args(local));
}

std::string zoneLabel(int64_t epoch) {
    if (database().present) {
        try {
            return std::chrono::current_zone()->get_info(instant(epoch)).abbrev;
        } catch (const std::exception&) {
        }
    }
    return offsetLabel(windowsSpanAt(epoch).offset);
}

std::string describe() {
    const int64_t now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())
                            .time_since_epoch()
                            .count();
    if (database().present) {
        try {
            return std::format("{} ({}), from the time zone database",
                               std::chrono::current_zone()->name(), offsetLabel(offsetAt(now)));
        } catch (const std::exception&) {
        }
    }
    DYNAMIC_TIME_ZONE_INFORMATION zone;
    const std::string name = currentZone(zone) ? narrow(zone.TimeZoneKeyName) : "unknown";
    return std::format("{} ({}), from Windows; the time zone database is unavailable: {}", name,
                       offsetLabel(windowsSpanAt(now).offset), database().error);
}

} // namespace xv::wallclock
