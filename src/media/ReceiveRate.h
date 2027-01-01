#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

namespace xv {

// Average of media payload delivered by the bridge (not network interface
// traffic). Use a monotonic clock and discard long gaps between observations,
// so a hidden grid or a suspended computer never shows a stale average.
class ReceiveRate {
public:
    using Clock = std::chrono::steady_clock;

    std::optional<double> observe(uint64_t bytes, Clock::time_point now, bool live) {
        const auto elapsed = now - sampledAt_;
        if (!live || !initialized_ || bytes < previous_ ||
            elapsed < Clock::duration::zero() || elapsed > std::chrono::seconds(6)) {
            initialized_ = live;
            previous_ = bytes;
            sampledAt_ = now;
            rate_.reset();
        } else if (elapsed >= std::chrono::seconds(2)) {
            rate_ = static_cast<double>(bytes - previous_) /
                    (1024.0 * std::chrono::duration<double>(elapsed).count());
            previous_ = bytes;
            sampledAt_ = now;
        }
        return rate_;
    }

private:
    bool initialized_ = false;
    uint64_t previous_ = 0;
    Clock::time_point sampledAt_{};
    std::optional<double> rate_;
};

} // namespace xv
