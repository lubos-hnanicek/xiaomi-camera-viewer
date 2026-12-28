#include <cassert>
#include <string_view>
#include <vector>

#include "cloud/Miot.h"

namespace {

const xv::MiotProperty* property(const std::vector<xv::MiotProperty>& properties,
                                 std::string_view key) {
    for (const auto& candidate : properties) {
        if (key == candidate.key) {
            return &candidate;
        }
    }
    return nullptr;
}

const xv::MiotAction* action(const std::vector<xv::MiotAction>& actions, std::string_view key) {
    for (const auto& candidate : actions) {
        if (key == candidate.key) {
            return &candidate;
        }
    }
    return nullptr;
}

} // namespace

int main() {
    using namespace xv;

    std::string error;
    assert(miotSetResultOk(
        Json{{"result", Json::array({Json{{"siid", 2}, {"piid", 3}, {"code", 0}}})}},
        2, 3, error));
    assert(!miotSetResultOk(
        Json{{"result", Json::array({Json{{"siid", 2}, {"piid", 3}, {"code", 23}}})}},
        2, 3, error));
    assert(error.find("23") != std::string::npos);
    assert(!miotSetResultOk(Json{{"result", Json::array()}}, 2, 3, error));

    const auto& c400 = cameraProperties("chuangmi.camera.039a04");
    const MiotProperty* c400Night = property(c400, "night-shot");
    assert(c400Night != nullptr && c400Night->siid == 2 && c400Night->piid == 3);
    const MiotProperty* c400Total = property(c400, "sd-total");
    assert(c400Total != nullptr && c400Total->siid == 4 && c400Total->piid == 2);
    assert(c400Total->unit == MiotUnit::Bytes);
    assert(property(c400, "baby-wake-switch")->siid == 7);
    assert(action(cameraActions("chuangmi.camera.039a04"), "sd-format")->aiid == 1);

    const auto& c500Cn = cameraProperties("mxiang.camera.c500cn");
    assert(property(c500Cn, "recording-mode")->piid == 7);
    assert(property(c500Cn, "sd-total")->siid == 4);
    assert(action(cameraActions("mxiang.camera.c500en"), "sd-format")->siid == 4);

    const auto& c500Pro = cameraProperties("chuangmi.camera.061a03");
    assert(isC500("chuangmi.camera.061a03"));
    assert(property(c500Pro, "recording-mode")->piid == 7);
    assert(property(c500Pro, "human-tracking")->piid == 11);
    assert(property(c500Pro, "sd-total")->siid == 4);
    assert(property(c500Pro, "cruise-mode")->siid == 11);
    assert(property(c500Pro, "motion-tracking") == nullptr);
    assert(action(cameraActions("chuangmi.camera.061a03"), "sd-format")->aiid == 1);

    const auto& c500Global = cameraProperties("mxiang.camera.c500os");
    assert(property(c500Global, "recording-mode")->piid == 11);
    assert(property(c500Global, "sd-total")->siid == 3);
    assert(property(c500Global, "human-detection")->piid == 6);
    assert(action(cameraActions("mxiang.camera.c500s"), "sd-format")->siid == 3);

    const auto& c500a = cameraProperties("xiaomi.camera.c500a");
    assert(property(c500a, "ai-detection-sensitivity")->piid == 28);

    const auto& cw501d = cameraProperties("isa.camera.cw501d");
    const MiotProperty* cw501dNight = property(cw501d, "night-shot");
    assert(cw501dNight != nullptr && cw501dNight->siid == 2 && cw501dNight->piid == 3);
    assert(cw501dNight->options.size() == 6);
    assert(cw501dNight->options[5].value == 5);
    assert(property(cw501d, "recording-mode")->options[0].label == std::string_view("Off"));
    const MiotProperty* cw501dSensitivity = property(cw501d, "detection-sensitivity");
    assert(cw501dSensitivity != nullptr && cw501dSensitivity->siid == 5 &&
           cw501dSensitivity->piid == 3);
    assert(cw501dSensitivity->options[0].value == 0);
    assert(property(cw501d, "box-dome-linkage")->siid == 2);
    assert(property(cw501d, "hl-filllight-switch")->siid == 21);
    assert(property(cw501d, "hl-filllight-lum")->piid == 2);
    assert(property(cw501d, "sd-total")->siid == 4);
    assert(property(cw501d, "box-switch") == nullptr);
    assert(action(cameraActions("isa.camera.cw501d"), "sd-format")->siid == 4);
    assert(property(cameraProperties("isa.camera.500dh"), "box-switch") != nullptr);

    {
        // The 2K Pro PTZ has its own table: night vision counts 0 as on, the
        // storage is in KB, and there is no pan-and-tilt service to list.
        const auto& pro = cameraProperties("chuangmi.camera.021a04");
        assert(!pro.empty());
        const MiotProperty* night = property(pro, "night-shot");
        assert(night != nullptr && night->siid == 2 && night->piid == 3);
        assert(night->options.size() == 3 && night->options[0].value == 0 &&
               std::string_view(night->options[0].label) == "On");
        const MiotProperty* total = property(pro, "sd-total");
        assert(total != nullptr && total->unit == MiotUnit::Kibibytes);
        assert(property(pro, "hl-get-location") == nullptr);
        assert(action(cameraActions("chuangmi.camera.021a04"), "sd-format") != nullptr);
    }

    assert(cameraProperties("xiaomi.camera.unverified").empty());
    const auto& dual = cameraProperties("chuangmi.camera.072ae2");
    assert(dual.size() == 19);
    assert(property(dual, "image-rollover")->piid == 4);
    assert(property(dual, "recording-mode")->piid == 11);
    assert(std::string_view(property(dual, "recording-mode")->options.at(2).label) == "Continuous");
    assert(property(dual, "detection-sensitivity")->options.size() == 3);
    assert(property(dual, "indicator-light")->siid == 4);
    assert(property(dual, "sd-total")->siid == 3 && !property(dual, "sd-total")->writable);
    assert(cameraActions("chuangmi.camera.072ae2").empty());
    const auto& outdoor = cameraProperties("chuangmi.camera.075ae1");
    assert(outdoor.size() == 17 && cameraActions("chuangmi.camera.075ae1").empty());
    assert(std::string_view(property(outdoor, "night-shot")->options.at(0).label) == "Off");
    assert(std::string_view(property(dual, "night-shot")->options.at(0).label) == "On");
    for (const auto* table : {&dual, &outdoor}) {
        for (const auto& a : *table) {
            for (const auto& b : *table) {
                if (&a == &b) continue;
                assert(a.siid != b.siid || a.piid != b.piid);
                assert(std::string_view(a.key) != b.key);
            }
        }
    }
    assert(cameraActions("xiaomi.camera.unverified").empty());
    return 0;
}
