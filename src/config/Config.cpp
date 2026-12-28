#include "config/Config.h"

#include <windows.h>

#include <dpapi.h>
#include <shlobj.h>

#include <cmath>
#include <fstream>

#include <nlohmann/json.hpp>

#include "app/Log.h"
#include "util/Encoding.h"

namespace xv {
namespace {

using Json = nlohmann::json;
using encoding::base64Decode;
using encoding::base64Encode;

constexpr const char* kTokenPrefix = "dpapi:";

// Config format version. It exists to tell a value the user chose from one the
// app merely wrote, which only matters when a default changes.
//
//   1  audio is requested by default, so an "audio": false written by an
//      earlier build -- which had no way to write anything else -- is history
//      rather than a preference.
//   2  the UI font and its configurable vector-font size were added.
//   3  an omitted UI font uses the Windows Verdana fallback again.
//   4  an omitted UI font uses ProggyVector again; Windows is explicit-only.
//   5  other ui_font values are Windows system font names, not aliases.
constexpr int kConfigVersion = 5;
constexpr int kAudioVersion = 1;
constexpr float kDefaultUiFontSize = 15.0f;
constexpr float kMinimumUiFontSize = 6.0f;
constexpr float kMaximumUiFontSize = 48.0f;

// The token is protected with the current user's DPAPI key, so the config file
// is useless if copied to another machine or read by another account. That is
// the right bar here: it is a convenience cache, not a secret store.
std::string protectToken(const std::string& plaintext) {
    if (plaintext.empty()) {
        return {};
    }

    DATA_BLOB in{static_cast<DWORD>(plaintext.size()),
                 reinterpret_cast<BYTE*>(const_cast<char*>(plaintext.data()))};
    DATA_BLOB out{};

    if (!::CryptProtectData(&in, L"XiaomiViewer account token", nullptr, nullptr, nullptr, 0, &out)) {
        XV_WARN("could not encrypt the account token (error {}); it will not be saved", ::GetLastError());
        return {};
    }

    std::vector<uint8_t> bytes(out.pbData, out.pbData + out.cbData);
    ::LocalFree(out.pbData);

    return std::string(kTokenPrefix) + base64Encode(bytes);
}

std::string unprotectToken(const std::string& stored) {
    if (stored.empty()) {
        return {};
    }
    if (!stored.starts_with(kTokenPrefix)) {
        // A hand-edited plaintext token still works; it just gets re-encrypted
        // on the next save.
        return stored;
    }

    std::vector<uint8_t> bytes = base64Decode(stored.substr(std::strlen(kTokenPrefix)));
    if (bytes.empty()) {
        return {};
    }

    DATA_BLOB in{static_cast<DWORD>(bytes.size()), bytes.data()};
    DATA_BLOB out{};

    if (!::CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, 0, &out)) {
        XV_WARN("saved account token could not be decrypted; you will need to sign in again");
        return {};
    }

    std::string plaintext(reinterpret_cast<char*>(out.pbData), out.cbData);
    ::LocalFree(out.pbData);
    return plaintext;
}

GridLayout layoutFromInt(int value) {
    switch (value) {
    case 0: return GridLayout::One;
    case 1: return GridLayout::TwoByTwo;
    case 2: return GridLayout::ThreeByThree;
    case 4: return GridLayout::OneByTwo;
    case 5: return GridLayout::TwoByOne;
    default: return GridLayout::Auto;
    }
}

UiFont uiFontFromName(const std::string& value) {
    if (value == "ProggyClean") {
        return UiFont::ProggyClean;
    }
    if (value.empty() || value == "ProggyVector") {
        return UiFont::ProggyVector;
    }
    return UiFont::Windows;
}

} // namespace

std::string CameraConfig::label() const {
    std::string base = name.empty() ? model : name;
    if (base.empty()) {
        base = did;
    }
    // Channel 0 is the first lens, so the human-facing number is one higher.
    // Any non-zero channel selects the secondary lens on the models that have
    // one, which is why this does not try to be cleverer than "lens 2".
    if (!channel.empty() && channel != "0") {
        base += " (lens 2)";
    }
    return base;
}

bool isDualLens(const std::string& model) {
    return model.find(".hlmax") != std::string::npos ||
           model.find("cw500") != std::string::npos ||
           model.find("500dh") != std::string::npos ||
           model.find("cw501d") != std::string::npos ||
           model == "mxiang.camera.c500os" ||
           // Mi Home's plugin asks the EC6 Dual Pro for both lenses with
           // videoquality and videoquality2 in one video-start command, as the
           // CW500 is asked, and its fixed lens records on channel 10.
           isEc6Dual(model);
}

uint32_t sdRecordingChannel(const std::string& model, const std::string& channel) {
    const bool secondary = !channel.empty() && channel != "0";
    if (!secondary) {
        return 0;
    }
    // Only the dual-lens models have a second recording channel at all, and
    // 10 is the one this firmware family uses. Anything else keeps channel 0
    // rather than inventing a number: a channel the camera does not record to
    // has an empty index, which reads as a card with nothing on it.
    return isDualLens(model) ? 10 : 0;
}

bool isCw300(const std::string& model) {
    // moc001 is the Chinese model and moc006 is the global/EU revision. Their
    // published MIoT specifications describe the same 2560x1440 single-lens
    // camera, with only a few regional property ids differing.
    return model == "mxiang.camera.moc001" || model == "mxiang.camera.moc006";
}

bool isC400(const std::string& model) {
    return model == "chuangmi.camera.039a04";
}

bool isC301(const std::string& model) {
    return model == "mxiang.camera.c301";
}

bool isC701(const std::string& model) {
    return model == "chuangmi.camera.079ae2";
}

bool isPtz2kPro(const std::string& model) {
    return model == "chuangmi.camera.021a04";
}

bool isEc6Dual(const std::string& model) {
    return model == "chuangmi.camera.068ac1";
}

bool supportsSdPlayback(const std::string& model) {
    return model.find("hlc8a") != std::string::npos ||
           model.find("500dh") != std::string::npos ||
           model.find("cw501d") != std::string::npos ||
           model == "mxiang.camera.moc006" ||
           isC400(model) || isC301(model) || isC701(model) || isPtz2kPro(model) ||
           isEc6Dual(model);
}

SdPlaybackQuirks sdPlaybackQuirks(const std::string& model) {
    SdPlaybackQuirks quirks;
    if (isPtz2kPro(model)) {
        // Measured on firmware served to a Taiwan-region account in 2026-12:
        // the punch is answered with the UDP ready message only, a request
        // with autoswitchtolive 1 draws no answer at all, offset seeks to the
        // keyframe before the asked second, and the zero-timestamp stop leaves
        // the session silent until a media stop and start. Mi Home's camera
        // plugin sends this same shape.
        quirks.transport.clear();
        quirks.autoSwitchToLive = false;
        quirks.seeksInClip = true;
        quirks.resumeLiveOnStop = true;
        quirks.eventKinds = true;
        quirks.fastSpeeds = true;
    } else if (isEc6Dual(model)) {
        // Its card's index reads over TCP on channel 0 (issue #19's
        // diagnostics: about 10,400 clips there and as many on the fixed
        // lens's channel 10), and Mi Home's plugin plays the pan-tilt lens with
        // autoswitchtolive 0, offset, speed and avchannelmerge 1, as it does
        // the 2K Pro; Go to, 4x and 16x were confirmed on a camera in #19. The
        // plugin reads detections from the cloud, person, vehicle and
        // non-motor vehicle among them, each naming its lens.
        quirks.autoSwitchToLive = false;
        quirks.seeksInClip = true;
        quirks.fastSpeeds = true;
        quirks.cloudEvents = true;
    }
    return quirks;
}

bool isC500(const std::string& model) {
    return model == "chuangmi.camera.061a03" || model == "mxiang.camera.c500cn" ||
           model == "mxiang.camera.c500en" ||
           model == "mxiang.camera.c500s" || model == "mxiang.camera.c500du" ||
           model == "mxiang.camera.c500ch" || model == "mxiang.camera.c500os" ||
           model == "mxiang.camera.c500bt" || model == "xiaomi.camera.c500a";
}

bool isCw700s(const std::string& model) {
    return model == "isa.camera.700sa";
}

bool hasMotor(const std::string& model) {
    // Every model here exposes pan/tilt in its MIoT specification. The CW400
    // and CW500 have been verified against MISS command 0x112. CW300 and
    // CW700S use the same provisional command until tested on hardware;
    // scripts/probe-ptz.ps1 is the verification path.
    return model.find("hlc8") != std::string::npos ||  // CW400
           model.find("500dh") != std::string::npos || // CW500
           model.find("cw500") != std::string::npos ||
            model.find("cw501d") != std::string::npos ||
           model.find(".hlmax") != std::string::npos ||
           isCw300(model) ||
           isC400(model) ||
           // MISS 0x112 measured on the 2K Pro PTZ: operation 1 turns the view
           // left and 2 right, each answered 0x113 with the new angle.
           isPtz2kPro(model) ||
           // The EC6 Dual Pro's pan-tilt lens: Mi Home's plugin sends it the
           // same 0x112 {"operation": n} as the 2K Pro. Not yet measured.
           isEc6Dual(model) ||
           isC500(model) ||
           isCw700s(model) ||
           // Xiaomi identifies this as the motorized C302, but its MISS PTZ
           // command has not yet been verified against hardware.
           model == "xiaomi.camera.c302o";
}

int ptzRepeatMs(const std::string& model) {
    return isPtz2kPro(model) ? 200 : 300;
}

bool CameraConfig::motorised() const {
    if (!hasMotor(model)) {
        return false;
    }
    // On a dual-lens model the motor turns the dome; the second lens is bolted
    // in place and pointing it is not something the camera can do.
    return !isDualLens(model) || channel.empty() || channel == "0";
}

std::filesystem::path AppConfig::directory() {
    PWSTR roaming = nullptr;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming))) {
        std::filesystem::path path(roaming);
        ::CoTaskMemFree(roaming);
        return path / L"XiaomiViewer";
    }
    return std::filesystem::current_path();
}

std::filesystem::path AppConfig::configPath() {
    return directory() / L"config.json";
}

std::filesystem::path AppConfig::recordingsDirectory() const {
    if (!recordingsDir.empty()) {
        return std::filesystem::path(std::u8string(
            reinterpret_cast<const char8_t*>(recordingsDir.data()), recordingsDir.size()));
    }

    PWSTR videos = nullptr;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &videos))) {
        std::filesystem::path path(videos);
        ::CoTaskMemFree(videos);
        return path / L"XiaomiViewer";
    }
    return directory() / L"Recordings";
}

std::filesystem::path AppConfig::logPath() {
    return directory() / L"xiaomi-viewer.log";
}

AppConfig AppConfig::load(const std::filesystem::path& path) {
    AppConfig config;

    std::ifstream file(path);
    if (!file.is_open()) {
        return config;
    }

    Json root = Json::parse(file, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        XV_WARN("{} is not valid JSON; starting from defaults", path.string());
        return config;
    }

    // A file written before audio existed says audio is off for every camera,
    // because that was the only value the app ever wrote. Reading it as a
    // decision would leave every existing installation silent forever, so the
    // version says which stored values carry intent and which are just history.
    const int version = root.value("version", 0);

    if (const auto it = root.find("account"); it != root.end() && it->is_object()) {
        config.account.userId = it->value("user_id", std::string{});
        config.account.region = it->value("region", std::string{});
        config.account.token = unprotectToken(it->value("token", std::string{}));
    }

    if (const auto it = root.find("cameras"); it != root.end() && it->is_array()) {
        for (const auto& entry : *it) {
            if (!entry.is_object()) {
                continue;
            }
            CameraConfig camera;
            camera.did = entry.value("did", std::string{});
            camera.model = entry.value("model", std::string{});
            camera.name = entry.value("name", std::string{});
            camera.ip = entry.value("ip", std::string{});
            camera.channel = entry.value("channel", std::string{});
            camera.quality = entry.value("quality", std::string{});
            camera.transport = entry.value("transport", std::string{});
            camera.enabled = entry.value("enabled", true);
            camera.audio = version >= kAudioVersion ? entry.value("audio", true) : true;
            if (!camera.did.empty()) {
                config.cameras.push_back(std::move(camera));
            }
        }
    }

    if (const auto it = root.find("window"); it != root.end() && it->is_object()) {
        config.window.x = it->value("x", 0);
        config.window.y = it->value("y", 0);
        config.window.width = it->value("width", 0);
        config.window.height = it->value("height", 0);
        config.window.maximized = it->value("maximized", false);
    }

    config.layout = layoutFromInt(root.value("layout", 3));
    config.showCameraControls = root.value("show_camera_controls", true);
    config.alwaysOnTop = root.value("always_on_top", false);
    config.uiScale = root.value("ui_scale", 1.0f);
    const std::string uiFontNameValue = root.value("ui_font", std::string{"ProggyVector"});
    config.uiFontName = uiFontNameValue;
    config.uiFont = uiFontFromName(uiFontNameValue);
    config.uiFontSize = root.value("ui_font_size", kDefaultUiFontSize);
    if (!std::isfinite(config.uiFontSize) || config.uiFontSize < kMinimumUiFontSize ||
        config.uiFontSize > kMaximumUiFontSize) {
        XV_WARN("ui_font_size must be between {} and {}; using {}", kMinimumUiFontSize,
                kMaximumUiFontSize, kDefaultUiFontSize);
        config.uiFontSize = kDefaultUiFontSize;
    }
    config.uiChinese = root.value("ui_chinese", false);
    config.autoUpdateCheck = root.value("auto_update_check", true);
    config.liveViewZoom = root.value("live_view_zoom", 2.0f);
    if (!std::isfinite(config.liveViewZoom) || config.liveViewZoom < 1.0f) {
        XV_WARN("live_view_zoom must be at least 1.0; using the default 2.0");
        config.liveViewZoom = 2.0f;
    }
    config.recordingsDir = root.value("recordings_dir", std::string{});

    XV_INFO("loaded config with {} camera(s) from {}", config.cameras.size(), path.string());

    // Written back at once rather than on the next change, so the migration
    // happens once and a later edit of the file is read as intended.
    if (version < kConfigVersion) {
        XV_INFO("upgrading the config from version {} to {}", version, kConfigVersion);
        config.save(path);
    }

    return config;
}

bool AppConfig::save(const std::filesystem::path& path) const {
    Json root;

    root["account"] = Json{
        {"user_id", account.userId},
        {"region", account.region},
        {"token", protectToken(account.token)},
    };

    Json list = Json::array();
    for (const auto& camera : cameras) {
        list.push_back(Json{
            {"did", camera.did},
            {"model", camera.model},
            {"name", camera.name},
            {"ip", camera.ip},
            {"channel", camera.channel},
            {"quality", camera.quality},
            {"transport", camera.transport},
            {"enabled", camera.enabled},
            {"audio", camera.audio},
        });
    }
    root["cameras"] = std::move(list);
    root["version"] = kConfigVersion;
    root["layout"] = static_cast<int>(layout);
    root["show_camera_controls"] = showCameraControls;
    root["always_on_top"] = alwaysOnTop;
    root["ui_scale"] = uiScale;
    root["ui_font"] = uiFontName;
    root["ui_font_size"] = uiFontSize;
    root["ui_chinese"] = uiChinese;
    root["auto_update_check"] = autoUpdateCheck;
    root["live_view_zoom"] = liveViewZoom;

    // Only written when it has been changed from the default, so the default can
    // still move with the user's Videos folder.
    if (!recordingsDir.empty()) {
        root["recordings_dir"] = recordingsDir;
    }

    // Left out entirely until there is a position worth restoring, so a config
    // written before the window ever opened does not claim a zero-sized one.
    if (window.valid()) {
        root["window"] = Json{
            {"x", window.x},
            {"y", window.y},
            {"width", window.width},
            {"height", window.height},
            {"maximized", window.maximized},
        };
    }

    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);

    // Write beside the target and rename, so an interrupted save cannot leave a
    // truncated config behind.
    const auto temporary = std::filesystem::path(path).concat(L".tmp");
    {
        std::ofstream file(temporary, std::ios::out | std::ios::trunc);
        if (!file.is_open()) {
            XV_ERROR("could not write {}", temporary.string());
            return false;
        }
        file << root.dump(2) << '\n';
    }

    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        XV_ERROR("could not replace {}: {}", path.string(), ec.message());
        return false;
    }

    return true;
}

CameraConfig* AppConfig::findCamera(const std::string& did, const std::string& channel) {
    for (auto& camera : cameras) {
        if (camera.did == did && camera.channel == channel) {
            return &camera;
        }
    }
    return nullptr;
}

} // namespace xv
