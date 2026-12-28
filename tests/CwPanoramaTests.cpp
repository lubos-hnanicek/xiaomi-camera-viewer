#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>

#include "ui/CwPanorama.h"

int main() {
    using namespace xv;
    CameraConfig left, right;
    left.did = right.did = "synthetic-device";
    left.model = right.model = "chuangmi.camera.075ae1";
    right.channel = "1";
    assert(panorama::pair(left, right));
    left.channel = "0";
    assert(panorama::pair(left, right));
    assert(!panorama::pair(right, left));
    right.enabled = false;
    assert(!panorama::pair(left, right));
    right.enabled = true;
    right.did = "synthetic-other";
    assert(!panorama::pair(left, right));
    right.did = left.did;
    right.model = "chuangmi.camera.072ae2";
    assert(!panorama::pair(left, right));
    right.model = left.model;
    right.channel = "10";
    assert(!panorama::pair(left, right));

    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1920, 1080};
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::NewFrame();
    ImDrawList* draw = ImGui::GetBackgroundDrawList();

    int cases = 0;
    for (int overlap : {0, 1, 50, 300}) {
        for (int shift : {-150, 0, 150}) {
            for (int blend : {0, 12, 60}) {
                for (float scale : {1.0f, 2.0f, 8.0f}) {
                    for (float t : {0.0f, 0.5f, 1.0f}) {
                        const float span = 1.0f / scale;
                        const float start = t * (1.0f - span);
                        const panorama::Settings settings{true, overlap, shift, blend};
                        const int first = draw->VtxBuffer.Size;
                        panorama::compose(draw, ImTextureID(1), ImTextureID(2), {0, 0},
                                          {1700, 420}, settings, {start, start},
                                          {start + span, start + span});
                        float end = 0.0f;
                        assert(draw->VtxBuffer.Size > first);
                        assert((draw->VtxBuffer.Size - first) % 4 == 0);
                        for (int i = first; i < draw->VtxBuffer.Size; i += 4) {
                            const auto& a = draw->VtxBuffer[i];
                            const auto& b = draw->VtxBuffer[i + 2];
                            assert(a.pos.x <= end + 0.01f && b.pos.x <= 1700.01f);
                            assert(a.pos.x >= -0.01f && b.pos.x >= a.pos.x);
                            assert(a.uv.x >= -0.0001f && b.uv.x <= 1.0001f);
                            assert(a.uv.y >= -0.0001f && b.uv.y <= 1.0001f);
                            assert(a.uv.x <= b.uv.x && a.uv.y <= b.uv.y);
                            end = std::max(end, b.pos.x);
                        }
                        assert(end > 1699.99f);
                        ++cases;
                    }
                }
            }
        }
    }

    // A full-width blend draws three quads: opaque left, right alpha ramp,
    // opaque right. When there is no overlap, only two quads are needed.
    const int first = draw->VtxBuffer.Size;
    panorama::compose(draw, ImTextureID(1), ImTextureID(2), {0, 0}, {1700, 420},
                      panorama::Settings{true, 50, 0, 12});
    assert(draw->VtxBuffer.Size == first + 12);
    assert((draw->VtxBuffer[first + 4].col >> IM_COL32_A_SHIFT) == 0);
    assert((draw->VtxBuffer[first + 5].col >> IM_COL32_A_SHIFT) == 255);
    const int noOverlap = draw->VtxBuffer.Size;
    panorama::compose(draw, ImTextureID(1), ImTextureID(2), {0, 0}, {1700, 420},
                      panorama::Settings{true, 0, 0, 12});
    assert(draw->VtxBuffer.Size == noOverlap + 8);

    ImGui::EndFrame();
    ImGui::DestroyContext();
    std::printf("CW100 panorama: %d layouts and pair/alpha tests passed\n", cases);
}
