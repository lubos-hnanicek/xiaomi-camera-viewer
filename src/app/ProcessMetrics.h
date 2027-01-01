#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace xv::metrics {

struct Sample {
    // Negative means unavailable (including the first CPU/GPU sample).
    double cpu = -1;
    double ramMiB = -1;
    double gpu = -1;
};

double cpuPercent(uint64_t deltaTicks, double deltaMs, unsigned processors);
bool ownEngine(std::wstring_view instance, std::wstring_view prefix);
double busiest(double previous, double value);
std::string statusText(const Sample& sample);

struct BarLayout {
    float metricsStart = -1;
    float summaryStart = -1;
    float dragTo = 0;
};

// Coordinates are local to the menu bar. Prefer the existing live/recording
// summary when there is too little space for both.
BarLayout barLayout(float dragFrom, float right, float summaryWidth, float metricsWidth);

class Sampler {
public:
    ~Sampler();
    void start();
    void stop();
    [[nodiscard]] Sample snapshot() const;

private:
    void run(std::stop_token stop);

    mutable std::mutex mutex_;
    std::mutex waitMutex_;
    std::condition_variable_any wake_;
    Sample sample_;
    std::jthread thread_;
};

} // namespace xv::metrics
