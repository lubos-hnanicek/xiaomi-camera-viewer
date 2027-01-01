#include "app/ProcessMetrics.h"

#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <system_error>
#include <vector>

namespace xv::metrics {
namespace {

uint64_t ticks(FILETIME value) {
    return (uint64_t(value.dwHighDateTime) << 32) + value.dwLowDateTime;
}

struct Query {
    PDH_HQUERY handle = nullptr;
    ~Query() {
        if (handle) {
            PdhCloseQuery(handle);
        }
    }
};

} // namespace

double cpuPercent(uint64_t deltaTicks, double deltaMs, unsigned processors) {
    if (deltaMs <= 0 || !std::isfinite(deltaMs) || !processors) {
        return -1;
    }
    // Process times are 100 ns units; divide by wall time and all logical CPUs.
    return std::clamp(double(deltaTicks) / (100.0 * deltaMs * processors), 0.0, 100.0);
}

bool ownEngine(std::wstring_view instance, std::wstring_view prefix) {
    return !prefix.empty() && instance.starts_with(prefix);
}

double busiest(double previous, double value) {
    if (!std::isfinite(value) || value < 0) {
        return previous;
    }
    return std::max(previous, std::min(value, 100.0));
}

std::string statusText(const Sample& sample) {
    const auto pct = [](double value) {
        return value >= 0 ? std::format("{:.1f}%", value) : std::string("--");
    };
    const auto ram = sample.ramMiB >= 0 ? std::format("{:.0f} MiB", sample.ramMiB) : "--";
    return std::format("CPU {} | RAM {} | GPU {}", pct(sample.cpu), ram, pct(sample.gpu));
}

BarLayout barLayout(float dragFrom, float right, float summaryWidth, float metricsWidth) {
    constexpr float minDrag = 12.0f;
    constexpr float gap = 18.0f;
    BarLayout layout;
    layout.dragTo = std::max(dragFrom, right);
    if (summaryWidth > 0) {
        const float start = right - summaryWidth;
        if (start < dragFrom + minDrag) {
            return layout;
        }
        layout.summaryStart = start;
        layout.dragTo = start;
        right = start - gap;
    }
    const float start = right - metricsWidth;
    if (metricsWidth > 0 && start >= dragFrom + minDrag) {
        layout.metricsStart = start;
        layout.dragTo = start;
    }
    return layout;
}

Sampler::~Sampler() {
    stop();
}

void Sampler::start() {
    if (thread_.joinable()) {
        return;
    }
    {
        std::scoped_lock lock(mutex_);
        sample_ = {};
    }
    // Metrics are optional and must not stop the viewer from opening.
    try {
        thread_ = std::jthread([this](std::stop_token stopToken) {
            try {
                run(stopToken);
            } catch (const std::exception&) {
                std::scoped_lock lock(mutex_);
                sample_ = {};
            }
        });
    } catch (const std::system_error&) {
        // Leave the sample unavailable if the thread cannot be created.
    }
}

void Sampler::stop() {
    if (thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
}

Sample Sampler::snapshot() const {
    std::scoped_lock lock(mutex_);
    return sample_;
}

void Sampler::run(std::stop_token stop) {
    Query query;
    PDH_HCOUNTER engine = nullptr;
    const std::wstring prefix = L"pid_" + std::to_wstring(GetCurrentProcessId()) + L"_";
    // English counter names work on localized Windows installations. Only
    // use instances belonging to this process; never report system-wide GPU.
    if (PdhOpenQueryW(nullptr, 0, &query.handle) == ERROR_SUCCESS) {
        if (PdhAddEnglishCounterW(query.handle, L"\\GPU Engine(*)\\Utilization Percentage",
                                  0, &engine) != ERROR_SUCCESS) {
            engine = nullptr;
        }
    }

    using Clock = std::chrono::steady_clock;
    Clock::time_point lastTime{};
    uint64_t lastCpu = 0;
    bool cpuPrimed = false;
    bool gpuPrimed = false;
    constexpr double mib = 1024.0 * 1024.0;
    // Keep storage suitably aligned for PDH_FMT_COUNTERVALUE_ITEM_W and reuse
    // it across samples. Bound the allocation even on busy systems.
    std::vector<std::max_align_t> storage;
    const unsigned processors = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);

    while (!stop.stop_requested()) {
        Sample next;
        const auto now = Clock::now();
        FILETIME create{}, exit{}, kernel{}, user{};
        if (GetProcessTimes(GetCurrentProcess(), &create, &exit, &kernel, &user)) {
            const uint64_t used = ticks(kernel) + ticks(user);
            if (cpuPrimed && used >= lastCpu) {
                const double elapsed = std::chrono::duration<double, std::milli>(now - lastTime).count();
                next.cpu = cpuPercent(used - lastCpu, elapsed, processors);
            }
            lastCpu = used;
            lastTime = now;
            cpuPrimed = true;
        } else {
            cpuPrimed = false;
        }

        PROCESS_MEMORY_COUNTERS counters{};
        counters.cb = sizeof(counters);
        if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) {
            next.ramMiB = double(counters.WorkingSetSize) / mib;
        }

        if (engine && PdhCollectQueryData(query.handle) == ERROR_SUCCESS) {
            if (gpuPrimed) {
                DWORD bytes = 0, count = 0;
                const auto rc = PdhGetFormattedCounterArrayW(engine, PDH_FMT_DOUBLE,
                                                             &bytes, &count, nullptr);
                if (rc == PDH_MORE_DATA && bytes && bytes <= 16 * 1024 * 1024) {
                    storage.resize((bytes + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
                    auto* values = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(storage.data());
                    if (PdhGetFormattedCounterArrayW(engine, PDH_FMT_DOUBLE,
                                                     &bytes, &count, values) == ERROR_SUCCESS) {
                        for (DWORD i = 0; i < count; ++i) {
                            const auto& item = values[i];
                            if (item.szName && ownEngine(item.szName, prefix) &&
                                (item.FmtValue.CStatus == PDH_CSTATUS_VALID_DATA ||
                                 item.FmtValue.CStatus == PDH_CSTATUS_NEW_DATA)) {
                                next.gpu = busiest(next.gpu, item.FmtValue.doubleValue);
                            }
                        }
                    }
                }
            }
            gpuPrimed = true;
        } else {
            gpuPrimed = false;
        }

        {
            std::scoped_lock lock(mutex_);
            sample_ = next;
        }
        std::unique_lock lock(waitMutex_);
        wake_.wait_for(lock, stop, std::chrono::seconds(1), [] { return false; });
    }
}

} // namespace xv::metrics
