#pragma once

#include <cstdint>
#include <string>
#include <string_view>

// The wall clock of this PC, for showing and naming recordings.
//
// std::chrono's time zone database is built on the ICU that Windows ships from
// Windows 10 version 1903. Without it current_zone() throws, and every time the
// viewer shows used to fall back to UTC, hours off for anyone not in it. These
// ask Windows for the offset instead when the database is not there.
namespace xv::wallclock {

// A stretch of Unix seconds [begin, end) with one UTC offset, in seconds.
struct Span {
    int64_t begin = 0;
    int64_t end = 0;
    int64_t offset = 0;
};

[[nodiscard]] bool hasZoneDatabase();

[[nodiscard]] Span spanAt(int64_t epoch);
[[nodiscard]] int64_t offsetAt(int64_t epoch);

// Local wall-clock seconds back to Unix seconds. The earlier reading is taken
// in an hour a clock change repeats.
[[nodiscard]] int64_t toEpoch(int64_t localSeconds);

// Formats the wall clock at epoch. fmt takes one std::chrono::sys_seconds that
// already holds local time, so it must not use %Z; see zoneLabel.
[[nodiscard]] std::string format(std::string_view fmt, int64_t epoch);

// The zone's abbreviation at epoch, or its offset ("UTC-05:00") when it comes
// from Windows.
[[nodiscard]] std::string zoneLabel(int64_t epoch);

// One line for the log: which zone, what offset, and where it came from.
[[nodiscard]] std::string describe();

// The Windows answers on their own, whether or not the database is there, so
// tests can hold them against it. zoneKey names a zone under the registry's
// Time Zones key ("Pacific Standard Time"); empty means this PC's own.
[[nodiscard]] Span windowsSpanAt(int64_t epoch, std::wstring_view zoneKey = {});
[[nodiscard]] int64_t windowsToEpoch(int64_t localSeconds, std::wstring_view zoneKey = {});

} // namespace xv::wallclock
