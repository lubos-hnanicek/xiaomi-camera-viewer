#include "media/ReceiveRate.h"

#include <cassert>
#include <chrono>
#include <cstdio>

int main() {
    using namespace std::chrono_literals;
    using xv::ReceiveRate;
    const ReceiveRate::Clock::time_point t{};
    ReceiveRate r;

    // No false rate while offline or warming up.
    assert(!r.observe(0, t, false));
    assert(!r.observe(1024, t + 1s, true));
    assert(!r.observe(4096, t + 2s, true));
    assert(r.observe(1024 + 204800, t + 3s, true) == 100.0);
    // Keep the last complete sample until the next window is ready.
    assert(r.observe(220000, t + 4s, true) == 100.0);
    assert(r.observe(1024 + 204800 + 40960, t + 5s, true) == 20.0);
    assert(r.observe(1024 + 204800 + 40960, t + 7s, true) == 0.0);

    // Counter reset, elapsed time (not fixed frame count), and long gaps.
    assert(!r.observe(100, t + 8s, true));
    assert(r.observe(100 + 15360, t + 11s, true) == 5.0);
    assert(!r.observe(100 + 15360, t + 18s, true));
    assert(r.observe(100 + 15360 + 6144, t + 24s, true) == 1.0);
    assert(!r.observe(90000, t + 23s, true));

    // Reconnect even when a cumulative counter never goes backwards.
    assert(!r.observe(100000, t + 25s, false));
    assert(!r.observe(200000, t + 26s, true));
    assert(r.observe(220480, t + 28s, true) == 10.0);
    r = {}; // explicit worker/session reset
    assert(!r.observe(300000, t + 29s, true));
    assert(r.observe(301024, t + 31s, true) == 0.5);

    // Independent lenses/workers and full-width integer counters.
    ReceiveRate other;
    const uint64_t large = uint64_t{1} << 53;
    assert(!other.observe(large, t + 30s, true));
    assert(other.observe(large + 4096, t + 32s, true) == 2.0);
    assert(r.observe(301024, t + 32s, true) == 0.5);
    std::puts("Receive rate tests passed.");
}
