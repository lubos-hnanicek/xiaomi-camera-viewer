#include "render/D3D11Context.h"
#include <cstdio>

// Standalone Windows smoke test. No network, camera, account or viewer settings.
int main() {
    xv::D3D11Context gpu;
    if (gpu.resize(0, 0) || SUCCEEDED(gpu.present(false))) return 1;
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC",
        L"Viewer surface test", WS_POPUP, -20000, -20000, 640, 480,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) { std::printf("Window unavailable: %lu\n", GetLastError()); return 2; }
    std::string error;
    if (!gpu.initialize(window, error)) {
        std::puts(error.c_str());
        DestroyWindow(window);
        return 3;
    }
    constexpr float clear[] = {0.06f, 0.07f, 0.08f, 1.0f};
    // Holding a backbuffer reference makes DXGI reject ResizeBuffers.
    // Releasing it must let a retry at the original size acquire a valid target.
    gpu.beginFrame(clear);
    xv::ComPtr<ID3D11RenderTargetView> retained;
    gpu.context()->OMGetRenderTargets(1, retained.GetAddressOf(), nullptr);
    if (!retained || gpu.resize(700, 500, true)) return 10;
    retained.Reset();
    if (!gpu.resize(640, 480)) return 11;
    gpu.beginFrame(clear);
    if (FAILED(gpu.present(false))) return 12;
    std::puts("Recovered from forced ResizeBuffers failure.");
    RECT before{}, after{};
    if (!GetClientRect(window, &before)) return 13;
    for (UINT width : {1920u, 1919u, 1920u, 1480u, 1479u, 1480u}) {
        if (!gpu.resize(width, 1032, width == 1920)) return 14;
        gpu.beginFrame(clear);
        {
            xv::ComPtr<ID3D11RenderTargetView> view;
            gpu.context()->OMGetRenderTargets(1, view.GetAddressOf(), nullptr);
            if (!view) return 15;
            xv::ComPtr<ID3D11Resource> resource;
            view->GetResource(resource.GetAddressOf());
            xv::ComPtr<ID3D11Texture2D> texture;
            if (FAILED(resource.As(&texture))) return 16;
            D3D11_TEXTURE2D_DESC desc{};
            texture->GetDesc(&desc);
            if (desc.Width != width || desc.Height != 1032) return 17;
        }
        if (FAILED(gpu.present(false))) return 18;
        if (!GetClientRect(window, &after) || !EqualRect(&before, &after)) return 19;
    }
    std::puts("Intermediate and native render sizes verified with unchanged client area.");
    for (int pass = 0; pass < 20; ++pass) {
        const UINT w = (pass / 2) % 2 ? 800 : 640;
        if (gpu.resize(0, 480, true) || gpu.resize(w, 0, true)) return 4;
        if (!gpu.resize(w, 480, true)) return 5;
        gpu.beginFrame(clear);
        if (FAILED(gpu.present(false))) return 6;
        // Also exercise a resize with the old target still bound.
        gpu.beginFrame(clear);
        if (!gpu.resize(w + 1, 481)) return 7;
        if (!gpu.resize(w, 480)) return 8;
        gpu.beginFrame(clear);
        if (FAILED(gpu.present(false))) return 9;
    }
    gpu.shutdown();
    DestroyWindow(window);
    std::puts("20 restore cycles passed, including bound and same-size backbuffers.");
    return 0;
}
