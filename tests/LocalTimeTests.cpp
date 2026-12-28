#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>

#include "util/LocalTime.h"

int main() {
    using namespace xv::wallclock;

    std::printf("%s\n", describe().c_str());

    // 2025-01-01 to 2027-01-01 in six-hour steps, so both clock changes of a
    // zone that has them fall inside.
    constexpr int64_t kFrom = 1'735'689'600;
    constexpr int64_t kUntil = 1'798'761'600;
    for (int64_t t = kFrom; t < kUntil; t += 6 * 60 * 60) {
        const Span windows = windowsSpanAt(t);
        assert(windows.begin <= t && t < windows.end);

        const Span span = spanAt(t);
        assert(span.begin <= t && t < span.end);
        assert(offsetAt(t) == span.offset);

        // Windows and the database must agree on the offset, or the viewer
        // shows different times depending on which one it found.
        if (hasZoneDatabase()) {
            assert(windows.offset == span.offset);
        }

        assert(windowsToEpoch(t + windows.offset) == t);
        assert(toEpoch(t + span.offset) == t);
    }

    // The Windows path on days a clock changes, against the database, for zones
    // the build machine is not in: the CI runner is on UTC, which has none.
    struct Zone {
        const wchar_t* windows;
        const char* iana;
    };
    bool mismatch = false;
    if (hasZoneDatabase()) {
        for (const Zone& z : {Zone{L"Pacific Standard Time", "America/Los_Angeles"},
                              Zone{L"W. Europe Standard Time", "Europe/Berlin"},
                              Zone{L"Newfoundland Standard Time", "America/St_Johns"},
                              Zone{L"AUS Eastern Standard Time", "Australia/Sydney"},
                              Zone{L"SA Pacific Standard Time", "America/Bogota"}}) {
            const auto* zone = std::chrono::locate_zone(z.iana);
            const auto expected = [&](int64_t t) {
                return zone->get_info(std::chrono::sys_seconds{std::chrono::seconds{t}})
                    .offset.count();
            };
            const auto check = [&](int64_t t) {
                const Span s = windowsSpanAt(t, z.windows);
                assert(s.begin <= t && t < s.end);
                if (s.offset != expected(t)) {
                    std::printf("%s at %lld: Windows %lld, database %lld\n", z.iana,
                                static_cast<long long>(t), static_cast<long long>(s.offset),
                                static_cast<long long>(expected(t)));
                    mismatch = true;
                }
            };

            int transitions = 0;
            for (int64_t t = kFrom; t < kUntil; t += 6 * 60 * 60) {
                check(t);
                assert(windowsToEpoch(t + expected(t), z.windows) == t);
            }
            for (int64_t t = kFrom;;) {
                const auto info =
                    zone->get_info(std::chrono::sys_seconds{std::chrono::seconds{t}});
                const int64_t end = info.end.time_since_epoch().count();
                if (end >= kUntil) {
                    break;
                }
                for (const int64_t d : {-3600, -901, -900, -1, 0, 1, 899, 900, 3600}) {
                    check(end + d);
                }
                ++transitions;
                t = end;
            }
            std::printf("%s: %d clock changes checked\n", z.iana, transitions);
        }
    }
    assert(!mismatch);

    // format applies the offset and nothing else.
    const int64_t t = 1'798'396'141; // 2026-12-27 18:29:01 UTC
    const std::string expected = [&] {
        const int64_t local = t + offsetAt(t);
        const int64_t secondOfDay = ((local % 86'400) + 86'400) % 86'400;
        char text[16];
        std::snprintf(text, sizeof text, "%02lld:%02lld:%02lld",
                      static_cast<long long>(secondOfDay / 3600),
                      static_cast<long long>(secondOfDay / 60 % 60),
                      static_cast<long long>(secondOfDay % 60));
        return std::string(text);
    }();
    assert(format("{:%H:%M:%S}", t) == expected);
    assert(!zoneLabel(t).empty());

    std::printf("local time tests passed\n");
    return 0;
}
