#include "ui/VideoZoom.h"
#include <cassert>

int main() {
    using namespace xv;
    for (float u : {0.f,.1f,.5f,.9f,1.f}) {
        VideoCrop c;
        c.focus(10.f,u,1.f-u);
        assert(c.scale == 8.f);
        assert(std::abs(c.x + c.span()*u - u) < .00001f);
        assert(std::abs(c.y + c.span()*(1-u) - (1-u)) < .00001f);
        c.move(-2,3);
        assert(c.x == 0 && c.y + c.span() == 1);
        c.focus(.1f,u,u);
        assert(c.scale == 1 && c.x == 0 && c.y == 0);
    }
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {800,600};
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.ConfigInputTrickleEventQueue = false;
    VideoZoom zoom;
    auto frame = [&](bool hovered = true) {
        ImGui::NewFrame();
        VideoCrop c = zoom.update({0,0},{400,200},2.f,hovered);
        ImGui::EndFrame();
        return c;
    };
    io.AddMousePosEvent(200,100);
    frame();
    io.AddMouseWheelEvent(0,1);
    assert(frame(false).scale == 1);
    io.AddMouseWheelEvent(0,1);
    auto c = frame();
    assert(c.scale == 1.25f);
    io.AddMouseButtonEvent(0,true);
    frame();
    io.AddMousePosEvent(220,100);
    auto moved = frame();
    assert(moved.x < c.x);
    io.AddMouseButtonEvent(0,false);
    frame();
    io.AddMouseButtonEvent(1,true);
    assert(frame().scale == 2.5f);
    io.AddMouseButtonEvent(1,false);
    assert(frame().x == moved.x);
    io.AddMouseButtonEvent(0,true);
    frame();
    io.AddMouseButtonEvent(0,false);
    frame();
    io.AddMouseButtonEvent(0,true);
    assert(frame().scale == 1 && zoom.reset);
    ImGui::DestroyContext();
}
