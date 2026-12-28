#pragma once

#include <algorithm>
#include <cmath>
#include <imgui.h>

#include "config/Config.h"

namespace xv::panorama {

inline bool supported(const CameraConfig& camera) {
    return camera.model == "chuangmi.camera.075ae1" && !camera.did.empty();
}

inline bool primary(const CameraConfig& camera) {
    return camera.channel.empty() || camera.channel == "0";
}

// Pair the left and right lenses of the same physical camera, never by name,
// IP address, or position in the grid.
inline bool pair(const CameraConfig& left, const CameraConfig& right) {
    return supported(left) && supported(right) && left.did == right.did &&
           primary(left) && right.channel == "1" && left.enabled && right.enabled;
}

struct Settings {
    bool enabled = false;
    int overlap = 50;
    int shift = 0;
    int blend = 12; // All measurements are thousandths of a single lens.
    float width() const { return 2.0f - overlap * 0.001f; }
    float height() const { return 1.0f - std::abs(shift) * 0.001f; }
    float seam() const { return width() * 0.5f; }
    float fade() const { return std::min(blend, overlap) * 0.001f; }
};

// Each texture occupies one unit of width. Crop to the shared vertical
// extent and blend the right image over the left at the seam. uv0/uv1 are
// the existing live-view zoom rectangle, in panorama coordinates.
inline void compose(ImDrawList* draw, ImTextureID left, ImTextureID right,
                    ImVec2 pos, ImVec2 size, const Settings& settings,
                    ImVec2 uv0 = {0, 0}, ImVec2 uv1 = {1, 1}) {
    const float x0 = uv0.x * settings.width();
    const float span = (uv1.x - uv0.x) * settings.width();
    if (span <= 0.0f || uv1.y <= uv0.y || size.x <= 0.0f || size.y <= 0.0f) {
        return;
    }
    const float edge = settings.seam() - settings.fade() * 0.5f;
    const float end = settings.seam() + settings.fade() * 0.5f;
    const auto x = [&](float t) { return pos.x + (t - x0) * size.x / span; };
    const auto part = [&](bool rightLens, float a, float b, bool ramp) {
        a = std::max(a, x0);
        b = std::min(b, x0 + span);
        if (b <= a) {
            return;
        }
        const float u = rightLens ? settings.width() - 1.0f : 0.0f;
        const float v = std::max(0, rightLens ? -settings.shift : settings.shift) * 0.001f;
        const int before = draw->VtxBuffer.Size;
        draw->AddImage(rightLens ? right : left, {x(a), pos.y}, {x(b), pos.y + size.y},
                       {std::clamp(a - u, 0.0f, 1.0f), v + uv0.y * settings.height()},
                       {std::clamp(b - u, 0.0f, 1.0f),
                        std::min(1.0f, v + uv1.y * settings.height())});
        if (ramp) {
            for (int i = before; i < draw->VtxBuffer.Size; ++i) {
                auto& vertex = draw->VtxBuffer[i];
                const float alpha = std::clamp((vertex.pos.x - x(edge)) /
                                                  (x(end) - x(edge)), 0.0f, 1.0f);
                vertex.col = IM_COL32(255, 255, 255, int(alpha * 255.0f + 0.5f));
            }
        }
    };
    part(false, 0.0f, end, false);
    if (end > edge) {
        part(true, edge, end, true);
    }
    part(true, end, settings.width(), false);
}

} // namespace xv::panorama
