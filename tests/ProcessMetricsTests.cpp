#include "app/ProcessMetrics.h"

#include <cassert>
#include <chrono>
#include <limits>
#include <thread>

using namespace xv::metrics;
using namespace std::chrono_literals;

int main() {
    assert(cpuPercent(10000000, 1000, 4) == 25.0);
    assert(cpuPercent(40000000, 1000, 4) == 100.0);
    assert(cpuPercent(50000000, 1000, 4) == 100.0);
    assert(cpuPercent(0, 1000, 4) == 0.0);
    assert(cpuPercent(1, 0, 4) == -1.0);
    assert(cpuPercent(1, 1000, 0) == -1.0);
    assert(ownEngine(L"pid_12_eng_0", L"pid_12_"));
    assert(!ownEngine(L"pid_123_eng_0", L"pid_12_"));
    assert(!ownEngine(L"pid_12_eng_0", L""));
    assert(busiest(-1.0, 0.0) == 0.0);
    assert(busiest(30.0, 20.0) == 30.0);
    assert(busiest(30.0, 90.0) == 90.0);
    assert(busiest(30.0, 101.0) == 100.0);
    assert(busiest(-1.0, -2.0) == -1.0);
    assert(busiest(30.0, std::numeric_limits<double>::quiet_NaN()) == 30.0);
    assert(statusText({}) == "CPU -- | RAM -- | GPU --");
    assert(statusText({12.5, 256, 42.0}) == "CPU 12.5% | RAM 256 MiB | GPU 42.0%");

    const auto wide = barLayout(100, 800, 100, 280);
    assert(wide.summaryStart == 700 && wide.metricsStart == 402 && wide.dragTo == 402);
    const auto narrow = barLayout(100, 450, 100, 280);
    assert(narrow.summaryStart == 350 && narrow.metricsStart == -1 && narrow.dragTo == 350);
    const auto signedOut = barLayout(100, 800, 0, 280);
    assert(signedOut.summaryStart == -1 && signedOut.metricsStart == 520);
    const auto tooNarrow = barLayout(100, 180, 100, 280);
    assert(tooNarrow.summaryStart == -1 && tooNarrow.metricsStart == -1);
    const auto collapsed = barLayout(200, 180, 100, 280);
    assert(collapsed.dragTo == 200);

    // CPU and RAM sampling work without a GPU, account, camera or network.
    // GPU can legitimately remain unavailable on CI and software renderers.
    Sampler sampler;
    assert(sampler.snapshot().cpu == -1.0);
    sampler.start();
    sampler.start();
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    Sample sample;
    do {
        std::this_thread::sleep_for(100ms);
        sample = sampler.snapshot();
    } while ((sample.cpu < 0 || sample.ramMiB <= 0) &&
             std::chrono::steady_clock::now() < deadline);
    sampler.stop();
    sampler.stop();
    assert(sample.cpu >= 0 && sample.cpu <= 100);
    assert(sample.ramMiB > 0);
    assert(sample.gpu == -1 || (sample.gpu >= 0 && sample.gpu <= 100));
    // Restart and immediate cancellation should also be safe.
    sampler.start();
    sampler.stop();
}
