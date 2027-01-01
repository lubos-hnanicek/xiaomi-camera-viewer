#pragma once
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>

namespace xv {
struct VideoCrop {
    float scale = 1.f, x = 0.f, y = 0.f;
    float span() const { return 1.f / scale; }
    void move(float dx, float dy) {
        x = std::clamp(x + dx, 0.f, 1.f - span());
        y = std::clamp(y + dy, 0.f, 1.f - span());
    }
    void focus(float next, float u, float v) {
        const float old = span();
        scale = std::clamp(next, 1.f, 8.f);
        move(u * (old - span()), v * (old - span()));
    }
};

struct VideoZoom {
    VideoCrop crop, temporary;
    bool dragging = false, holding = false, reset = false;
    int lastFrame = -2;
    VideoCrop update(ImVec2 pos, ImVec2 size, float holdScale, bool hovered) {
        const auto& io = ImGui::GetIO();
        const int frame = ImGui::GetFrameCount();
        if (lastFrame + 1 != frame) dragging = holding = false;
        lastFrame = frame;
        reset = false;
        if (size.x <= 0 || size.y <= 0) return crop;
        const float u = std::clamp((io.MousePos.x-pos.x)/size.x,0.f,1.f);
        const float v = std::clamp((io.MousePos.y-pos.y)/size.y,0.f,1.f);
        if (!ImGui::IsMouseDown(0)) dragging = false;
        if (!ImGui::IsMouseDown(1)) holding = false;
        if (hovered && !io.KeyAlt) {
            if (ImGui::IsMouseDoubleClicked(0) && (crop.scale > 1.f || holding)) {
                crop = {};
                dragging = holding = false;
                reset = true;
                return crop;
            }
            if (io.MouseWheel && !holding && !io.KeyCtrl)
                crop.focus(crop.scale * std::pow(1.25f, io.MouseWheel), u, v);
            if (ImGui::IsMouseClicked(1) && holdScale > 1.f) {
                temporary = crop;
                temporary.focus(crop.scale * holdScale, u, v);
                holding = true;
                dragging = false;
            }
            if (ImGui::IsMouseClicked(0) && crop.scale > 1.f && !holding)
                dragging = true;
        }
        auto& current = holding ? temporary : crop;
        if ((dragging || holding) && !io.KeyAlt && !ImGui::IsMouseClicked(holding ? 1 : 0))
            current.move(-io.MouseDelta.x * current.span()/size.x, -io.MouseDelta.y * current.span()/size.y);
        return current;
    }
};

inline VideoCrop videoZoom(const std::string& id, ImVec2 pos, ImVec2 size, float holdScale,
                           bool hovered, bool& reset) {
    static std::unordered_map<std::string, VideoZoom> states;
    auto& state = states[id];
    auto result = state.update(pos, size, holdScale, hovered);
    reset = state.reset;
    return result;
}

inline void zoomBadge(ImVec2 pos, float scale) {
    if (scale <= 1.f) return;
    char text[32];
    std::snprintf(text, sizeof(text), "%.2fx", scale);
    const auto size = ImGui::CalcTextSize(text);
    auto* list = ImGui::GetWindowDrawList();
    list->AddRectFilled({pos.x+6,pos.y+6},{pos.x+size.x+18,pos.y+size.y+14},IM_COL32(0,0,0,190),4);
    list->AddText({pos.x+12,pos.y+10},IM_COL32_WHITE,text);
}
}
