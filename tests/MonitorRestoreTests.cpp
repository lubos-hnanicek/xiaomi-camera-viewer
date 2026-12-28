#include "app/Frameless.h"
#include <cstdio>
#include <vector>

static BOOL CALLBACK collectMonitor(HMONITOR handle, HDC, LPRECT, LPARAM data) {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(handle, &info))
        reinterpret_cast<std::vector<RECT>*>(data)->push_back(info.rcWork);
    return TRUE;
}

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::vector<RECT> work;
    EnumDisplayMonitors(nullptr, nullptr, collectMonitor, reinterpret_cast<LPARAM>(&work));
    std::printf("Displays: %zu\n", work.size());
    if (work.empty()) return 1;
    unsigned failed = 0;
    auto startingRects = work;
    // Include the offscreen position Windows can assign during minimization.
    startingRects.push_back(RECT{-32050,-32050,-31000,-31000});
    for (auto from : startingRects) {
        HWND hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC",
            L"Test", WS_OVERLAPPEDWINDOW, from.left + 50, from.top + 50, 550, 350,
            nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!hwnd) return 2;
        SetWindowLongPtrW(hwnd, GWL_STYLE, GetWindowLongPtrW(hwnd, GWL_STYLE) | WS_MAXIMIZE);
        if (!IsZoomed(hwnd)) return 3;
        for (auto to : work) {
            RECT proposed = to;
            InflateRect(&proposed, 8, 8);
            const auto result = xv::frameless::clientRectFor(hwnd, proposed);
            const bool ok = abs(result.left-to.left)<=1 && abs(result.top-to.top)<=1 &&
                            abs(result.right-to.right)<=1 && abs(result.bottom-to.bottom)<=1;
            std::printf("From %ld,%ld to %ld,%ld -> %ld,%ld %s\n", from.left, from.top,
                        to.left, to.top, result.left, result.top, ok ? "OK" : "FAIL");
            if (!ok) ++failed;
        }
        DestroyWindow(hwnd);
    }
    return failed ? 4 : 0;
}
