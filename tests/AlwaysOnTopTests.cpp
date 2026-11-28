#include <windows.h>

#include <cassert>
#include <filesystem>
#include <fstream>

#include <nlohmann/json.hpp>

#include "app/Frameless.h"
#include "config/Config.h"

int main() {
    wchar_t temporaryDirectory[MAX_PATH]{};
    const DWORD length = ::GetTempPathW(MAX_PATH, temporaryDirectory);
    assert(length > 0 && length < MAX_PATH);
    wchar_t temporaryFile[MAX_PATH]{};
    assert(::GetTempFileNameW(temporaryDirectory, L"xvt", 0, temporaryFile) != 0);
    const std::filesystem::path configPath(temporaryFile);

    {
        std::ofstream file(configPath);
        file << R"({"version":5})";
        assert(file.good());
    }
    auto config = xv::AppConfig::load(configPath);
    assert(!config.alwaysOnTop);

    config.alwaysOnTop = true;
    assert(config.save(configPath));
    {
        std::ifstream file(configPath);
        const auto saved = nlohmann::json::parse(file);
        assert(saved.at("always_on_top").is_boolean());
        assert(saved.at("always_on_top").get<bool>());
    }
    const auto enabled = xv::AppConfig::load(configPath);
    assert(enabled.alwaysOnTop);

    const HINSTANCE instance = ::GetModuleHandleW(nullptr);
    constexpr const wchar_t* className = L"XiaomiViewerAlwaysOnTopTests";
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = ::DefWindowProcW;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = className;
    assert(::RegisterClassW(&windowClass) != 0);
    const HWND window = ::CreateWindowExW(0, className, L"Always on top test", WS_OVERLAPPEDWINDOW,
                                          123, 234, 640, 480, nullptr, nullptr, instance, nullptr);
    assert(window != nullptr);
    RECT original{};
    assert(::GetWindowRect(window, &original) != 0);
    const HWND activeWindow = ::GetActiveWindow();

    assert(xv::frameless::setAlwaysOnTop(window, enabled.alwaysOnTop));
    assert((::GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
    RECT current{};
    assert(::GetWindowRect(window, &current) != 0);
    assert(::EqualRect(&original, &current));
    assert(::GetActiveWindow() == activeWindow);
    assert(!::IsWindowVisible(window));

    config.alwaysOnTop = false;
    assert(config.save(configPath));
    const auto disabled = xv::AppConfig::load(configPath);
    assert(!disabled.alwaysOnTop);
    assert(xv::frameless::setAlwaysOnTop(window, disabled.alwaysOnTop));
    assert((::GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0);
    assert(::GetWindowRect(window, &current) != 0);
    assert(::EqualRect(&original, &current));
    assert(::GetActiveWindow() == activeWindow);
    assert(!::IsWindowVisible(window));

    ::SetLastError(ERROR_SUCCESS);
    assert(!xv::frameless::setAlwaysOnTop(nullptr, true));
    assert(::GetLastError() != ERROR_SUCCESS);

    assert(::DestroyWindow(window));
    assert(::UnregisterClassW(className, instance));
    assert(std::filesystem::remove(configPath));
    return 0;
}
