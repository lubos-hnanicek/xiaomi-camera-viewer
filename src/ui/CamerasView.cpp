#include "ui/Views.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <format>
#include <string>

#include "app/App.h"
#include "app/Theme.h"

namespace xv {
namespace {

// The cloud reports 0.0.0.0 for a camera it has no address for, which is not an
// address anyone can dial. The bridge finds those by MAC instead, so this only
// decides what to show, not whether the camera can be used.
bool hasAddress(const std::string& ip) {
    return !ip.empty() && ip != "0.0.0.0";
}

// Returns by value: a numeric profile has no static label to point at, and
// returning c_str() of a local would dangle.
std::string qualityLabel(const std::string& quality) {
    if (quality == "sd") return "Standard";
    if (quality == "auto") return "Automatic";
    if (quality.empty() || quality == "hd") return "High";
    return "Profile " + quality;
}

// What "High" resolves to depends on the model, and the table cannot cover
// every camera, so the numeric profiles are offered as a manual override.
constexpr std::array<const char*, 3> kNamedQualities{"hd", "sd", "auto"};
constexpr std::array<const char*, 6> kNumberedQualities{"0", "1", "2", "3", "4", "5"};
constexpr auto kQualityProfileTestDuration = std::chrono::seconds(30);

using QualityProfileTestResult = CameraStream::QualityProfileTestResult;
using QualityProfileTest = CameraStream::QualityProfileTest;

std::string resolutionSummary(const QualityProfileTestResult& result) {
    std::string summary;
    for (const std::string& resolution : result.resolutions) {
        if (!summary.empty()) {
            summary += " -> ";
        }
        summary += resolution;
    }
    return summary;
}

void beginQualityProfileTest(App& app, CameraStream& stream, size_t profile) {
    QualityProfileTest& test = stream.qualityProfileTest;
    if (profile >= test.results.size() || test.activeProfile >= 0) {
        return;
    }

    QualityProfileTestResult& result = test.results[profile];
    result = {};
    result.state = QualityProfileTestResult::State::Testing;
    test.activeProfile = static_cast<int>(profile);
    test.started = true;
    test.error.clear();
    test.copied = false;

    stream.config.quality = kNumberedQualities[profile];
    app.restartStream(stream);
    test.deadline = std::chrono::steady_clock::now() + kQualityProfileTestDuration;
}

void updateQualityProfileTest(CameraStream& stream) {
    QualityProfileTest& test = stream.qualityProfileTest;
    if (test.activeProfile < 0 || !stream.worker) {
        return;
    }

    const StreamWorker::Status status = stream.worker->status();
    QualityProfileTestResult& result =
        test.results[static_cast<size_t>(test.activeProfile)];
    if (!status.codec.empty()) {
        result.codec = status.codec;
    }
    if (!status.protocol.empty()) {
        result.protocol = status.protocol;
    }
    if (status.framesDecoded > 0 && status.width > 0 && status.height > 0) {
        const std::string resolution = std::format("{}x{}", status.width, status.height);
        if (result.resolutions.empty() || result.resolutions.back() != resolution) {
            result.resolutions.push_back(resolution);
        }
    }

    if (std::chrono::steady_clock::now() < test.deadline) {
        return;
    }

    result.state = QualityProfileTestResult::State::Complete;
    if (result.resolutions.empty()) {
        result.message = status.state == StreamState::Failed && !status.message.empty()
                             ? status.message
                             : "No decoded frame in 30 seconds";
    } else {
        result.message = "Measured";
    }
    test.activeProfile = -1;
}

void cancelQualityProfileTest(App& app, CameraStream& stream) {
    QualityProfileTest& test = stream.qualityProfileTest;
    if (test.started && stream.config.quality != test.originalQuality) {
        stream.config.quality = test.originalQuality;
        app.restartStream(stream);
    }
    test = {};
}

bool applyQualityProfile(App& app, CameraStream& stream, size_t profile, std::string& error) {
    if (profile >= kNumberedQualities.size()) {
        error = "The selected profile is invalid.";
        return false;
    }

    CameraConfig* stored =
        app.config().findCamera(stream.config.did, stream.config.channel);
    if (stored == nullptr) {
        error = "This camera is no longer in the saved camera list.";
        return false;
    }

    const std::string quality = kNumberedQualities[profile];
    const std::string previous = stored->quality;
    stored->quality = quality;
    if (!app.config().save()) {
        stored->quality = previous;
        error = "Could not save the selected profile to config.json.";
        return false;
    }

    if (stream.config.quality != quality) {
        stream.config.quality = quality;
        app.restartStream(stream);
    }
    return true;
}

void drawQualityProfileTestPopup(App& app, CameraStream& stream) {
    QualityProfileTest& test = stream.qualityProfileTest;
    if (!test.open) {
        return;
    }

    updateQualityProfileTest(stream);

    bool popupOpen = test.open;
    bool closeRequested = false;
    bool applied = false;
    int profileToApply = -1;
    const bool popupVisible = ImGui::BeginPopupModal(
        "Test quality profiles", &popupOpen, ImGuiWindowFlags_AlwaysAutoResize);
    if (popupVisible) {
        ImGui::TextWrapped(
            "Each numbered profile is tested for up to 30 seconds using the current transport. "
            "Only this camera's stream is restarted. The saved quality is unchanged until you "
            "choose Use.");
        ImGui::TextColored(theme::kMuted,
                           "Sizes come from decoded frames and may reflect incorrect H.265 SPS "
                           "dimensions.");
        ImGui::Separator();

        if (test.activeProfile >= 0) {
            const auto now = std::chrono::steady_clock::now();
            const double total = static_cast<double>(kQualityProfileTestDuration.count());
            const double remaining = std::chrono::duration<double>(test.deadline - now).count();
            const float progress = static_cast<float>(
                std::clamp(1.0 - remaining / total, 0.0, 1.0));
            const StreamWorker::Status status = stream.worker->status();
            ImGui::Text("Testing profile %d: %s", test.activeProfile,
                        status.message.empty() ? streamStateName(status.state)
                                               : status.message.c_str());
            ImGui::ProgressBar(progress, ImVec2(-1, 0));
            if (ImGui::Button("Stop this profile")) {
                QualityProfileTestResult& result =
                    test.results[static_cast<size_t>(test.activeProfile)];
                result.state = QualityProfileTestResult::State::Complete;
                result.message = result.resolutions.empty() ? "Stopped before decoding"
                                                            : "Stopped";
                test.activeProfile = -1;
            }
        } else {
            ImGui::TextUnformatted("Choose a profile to test, then wait for its result.");
        }

        if (ImGui::BeginTable("##qualityProfileResults", 6,
                              ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Profile", ImGuiTableColumnFlags_WidthStretch, 0.12f);
            ImGui::TableSetupColumn("Decoded sizes", ImGuiTableColumnFlags_WidthStretch, 0.28f);
            ImGui::TableSetupColumn("Codec", ImGuiTableColumnFlags_WidthStretch, 0.12f);
            ImGui::TableSetupColumn("Transport", ImGuiTableColumnFlags_WidthStretch, 0.18f);
            ImGui::TableSetupColumn("Result", ImGuiTableColumnFlags_WidthStretch, 0.18f);
            ImGui::TableSetupColumn("##actions", ImGuiTableColumnFlags_WidthStretch, 0.12f);
            ImGui::TableHeadersRow();

            for (size_t i = 0; i < test.results.size(); ++i) {
                const QualityProfileTestResult& result = test.results[i];
                ImGui::TableNextRow();

                ImGui::TableSetColumnIndex(0);
                ImGui::Text("Profile %s", kNumberedQualities[i]);

                ImGui::TableSetColumnIndex(1);
                const std::string resolutions = resolutionSummary(result);
                ImGui::TextUnformatted(resolutions.empty() ? "-" : resolutions.c_str());

                ImGui::TableSetColumnIndex(2);
                ImGui::TextUnformatted(result.codec.empty() ? "-" : result.codec.c_str());

                ImGui::TableSetColumnIndex(3);
                ImGui::TextUnformatted(result.protocol.empty() ? "-" : result.protocol.c_str());

                ImGui::TableSetColumnIndex(4);
                const char* resultLabel = "Not tested";
                if (result.state == QualityProfileTestResult::State::Testing) {
                    resultLabel = "Testing";
                } else if (result.state == QualityProfileTestResult::State::Complete) {
                    resultLabel = result.message.empty() ? "Complete" : result.message.c_str();
                }
                ImGui::TextUnformatted(resultLabel);
                if (!result.message.empty() && result.message != "Measured" &&
                    result.message != "Stopped") {
                    ImGui::SetItemTooltip("%s", result.message.c_str());
                }

                ImGui::TableSetColumnIndex(5);
                ImGui::PushID(static_cast<int>(i));
                ImGui::BeginDisabled(test.activeProfile >= 0);
                if (ImGui::SmallButton("Test")) {
                    beginQualityProfileTest(app, stream, i);
                }
                ImGui::SameLine();
                ImGui::BeginDisabled(result.state != QualityProfileTestResult::State::Complete ||
                                     result.resolutions.empty());
                if (ImGui::SmallButton("Use")) {
                    profileToApply = static_cast<int>(i);
                }
                ImGui::EndDisabled();
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }

        if (profileToApply >= 0) {
            applied = applyQualityProfile(app, stream, static_cast<size_t>(profileToApply),
                                          test.error);
            closeRequested = applied;
        }

        bool hasResult = std::any_of(
            test.results.begin(), test.results.end(), [](const QualityProfileTestResult& result) {
                return result.state == QualityProfileTestResult::State::Complete;
            });
        ImGui::BeginDisabled(!hasResult);
        if (ImGui::Button("Copy results")) {
            std::string report = "Profile\tDecoded sizes\tCodec\tTransport\tResult\n";
            for (size_t i = 0; i < test.results.size(); ++i) {
                const QualityProfileTestResult& result = test.results[i];
                if (result.state != QualityProfileTestResult::State::Complete) {
                    continue;
                }
                const std::string resolutions = resolutionSummary(result);
                report += std::format("{}\t{}\t{}\t{}\t{}\n", kNumberedQualities[i],
                                      resolutions.empty() ? "-" : resolutions,
                                      result.codec.empty() ? "-" : result.codec,
                                      result.protocol.empty() ? "-" : result.protocol,
                                      result.message.empty() ? "Complete" : result.message);
            }
            ImGui::SetClipboardText(report.c_str());
            test.copied = true;
        }
        ImGui::EndDisabled();
        if (test.copied) {
            ImGui::SameLine();
            ImGui::TextColored(theme::kLive, "Copied");
        }

        ImGui::SameLine();
        if (ImGui::Button("Close and restore")) {
            closeRequested = true;
        }
        if (!test.error.empty()) {
            ImGui::TextColored(theme::kFailed, "%s", test.error.c_str());
        }
        if (closeRequested) {
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }

    if (closeRequested || !popupOpen || !popupVisible) {
        if (applied) {
            test = {};
        } else {
            cancelQualityProfileTest(app, stream);
        }
    }
}

void drawConfiguredCameras(App& app) {
    ImGui::SeparatorText("On the grid");

    auto& streams = app.streams();
    if (streams.empty()) {
        ImGui::TextColored(theme::kMuted, "Nothing added yet.");
        return;
    }

    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                       ImGuiTableFlags_SizingStretchProp;

    if (!ImGui::BeginTable("##configured", 6, kFlags)) {
        return;
    }

    ImGui::TableSetupColumn("Camera", ImGuiTableColumnFlags_WidthStretch, 0.30f);
    ImGui::TableSetupColumn("Address", ImGuiTableColumnFlags_WidthStretch, 0.16f);
    ImGui::TableSetupColumn("Quality", ImGuiTableColumnFlags_WidthStretch, 0.16f);
    ImGui::TableSetupColumn("Transport", ImGuiTableColumnFlags_WidthStretch, 0.14f);
    ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthStretch, 0.14f);
    ImGui::TableSetupColumn("##actions", ImGuiTableColumnFlags_WidthStretch, 0.14f);
    ImGui::TableHeadersRow();

    std::optional<size_t> removing;
    const bool qualityProfileTestOpen = std::any_of(
        streams.begin(), streams.end(), [](const auto& stream) {
            return stream->qualityProfileTest.open;
        });

    for (size_t i = 0; i < streams.size(); ++i) {
        CameraStream& stream = *streams[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextRow();

        const StreamWorker::Status status =
            stream.worker ? stream.worker->status() : StreamWorker::Status{};

        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        bool enabled = stream.config.enabled;
        if (ImGui::Checkbox("##enabled", &enabled)) {
            stream.config.enabled = enabled;
            if (CameraConfig* stored =
                    app.config().findCamera(stream.config.did, stream.config.channel)) {
                stored->enabled = enabled;
            }
            app.config().save();
            app.restartStream(stream);
        }
        ImGui::SetItemTooltip("Stream this camera");
        ImGui::SameLine();
        ImGui::TextUnformatted(stream.config.label().c_str());

        ImGui::TableSetColumnIndex(1);
        ImGui::AlignTextToFramePadding();
        if (hasAddress(status.host)) {
            // Found on the network, so this is where it really is.
            ImGui::TextColored(theme::kMuted, "%s", status.host.c_str());
        } else if (hasAddress(stream.config.ip)) {
            ImGui::TextColored(theme::kMuted, "%s", stream.config.ip.c_str());
        } else {
            ImGui::TextColored(theme::kPending, "searching");
            ImGui::SetItemTooltip(
                "Xiaomi does not know this camera's address, so it is found by its "
                "hardware address on the local network.");
        }

        ImGui::TableSetColumnIndex(2);
        ImGui::SetNextItemWidth(-1.0f);
        bool openQualityProfileTest = false;
        if (ImGui::BeginCombo("##quality", qualityLabel(stream.config.quality).c_str())) {
            const auto choose = [&app, &stream](const char* code) {
                if (stream.config.quality == code) {
                    return;
                }
                stream.config.quality = code;
                if (CameraConfig* stored =
                        app.config().findCamera(stream.config.did, stream.config.channel)) {
                    stored->quality = code;
                }
                app.config().save();
                app.restartStream(stream);
            };

            for (const char* code : kNamedQualities) {
                if (ImGui::Selectable(qualityLabel(code).c_str(), stream.config.quality == code)) {
                    choose(code);
                }
            }

            ImGui::SeparatorText("Override");
            ImGui::SetItemTooltip(
                "Use if High gives no picture or the wrong lens on this model");

            for (const char* code : kNumberedQualities) {
                if (ImGui::Selectable(qualityLabel(code).c_str(), stream.config.quality == code)) {
                    choose(code);
                }
            }

            ImGui::Separator();
            const bool canTestProfiles =
                !qualityProfileTestOpen && stream.config.enabled && stream.worker &&
                stream.worker->running() && !app.recording(stream) &&
                !app.globalRecordingActive() && !app.cameraDiagnostics().busy();
            ImGui::BeginDisabled(!canTestProfiles);
            if (ImGui::Selectable("Test numbered profiles...", false)) {
                openQualityProfileTest = true;
            }
            ImGui::EndDisabled();
            if (!canTestProfiles) {
                ImGui::SetItemTooltip(
                    "Enable this camera and stop recordings before testing profiles.");
            }

            ImGui::EndCombo();
        }
        if (openQualityProfileTest) {
            QualityProfileTest& test = stream.qualityProfileTest;
            test = {};
            test.open = true;
            test.originalQuality = stream.config.quality;
            ImGui::OpenPopup("Test quality profiles");
        }

        ImGui::TableSetColumnIndex(3);
        ImGui::SetNextItemWidth(-1.0f);
        constexpr std::array<const char*, 3> kTransports{"", "udp", "tcp"};
        const char* transportLabel =
            stream.config.transport.empty() ? "Automatic" : stream.config.transport.c_str();
        if (ImGui::BeginCombo("##transport", transportLabel)) {
            for (const char* code : kTransports) {
                const bool selected = stream.config.transport == code;
                if (ImGui::Selectable(*code == '\0' ? "Automatic" : code, selected)) {
                    stream.config.transport = code;
                    if (CameraConfig* stored =
                            app.config().findCamera(stream.config.did, stream.config.channel)) {
                        stored->transport = code;
                    }
                    app.config().save();
                    app.restartStream(stream);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("The camera normally picks this. Force TCP if UDP is blocked.");

        ImGui::TableSetColumnIndex(4);
        ImGui::AlignTextToFramePadding();
        ui::statusBadge(streamStateName(status.state), static_cast<int>(status.state));
        if (!status.message.empty()) {
            ImGui::SetItemTooltip("%s", status.message.c_str());
        }

        ImGui::TableSetColumnIndex(5);
        if (ImGui::SmallButton("Reconnect")) {
            app.restartStream(stream);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove")) {
            removing = i;
        }

        drawQualityProfileTestPopup(app, stream);

        ImGui::PopID();
    }

    ImGui::EndTable();

    if (removing.has_value()) {
        app.removeCamera(*removing);
    }
}

void drawDiscoveredDevices(App& app) {
    ImGui::SeparatorText("Found for your account");

    if (app.devicesBusy()) {
        ImGui::TextColored(theme::kPending, "Asking Xiaomi for your devices...");
        return;
    }

    if (!app.deviceError().empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::kFailed);
        ImGui::TextWrapped("%s", app.deviceError().c_str());
        ImGui::PopStyleColor();
        return;
    }

    auto& devices = app.devices();
    if (devices.empty()) {
        ImGui::TextColored(theme::kMuted,
                           "No cameras found. Press Refresh, and check that the region matches "
                           "the one your Mi Home app uses.");
        return;
    }

    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                       ImGuiTableFlags_SizingStretchProp;

    if (!ImGui::BeginTable("##discovered", 4, kFlags)) {
        return;
    }

    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.30f);
    ImGui::TableSetupColumn("Model", ImGuiTableColumnFlags_WidthStretch, 0.26f);
    ImGui::TableSetupColumn("Address", ImGuiTableColumnFlags_WidthStretch, 0.18f);
    ImGui::TableSetupColumn("##add", ImGuiTableColumnFlags_WidthStretch, 0.26f);
    ImGui::TableHeadersRow();

    for (size_t i = 0; i < devices.size(); ++i) {
        const DiscoveredDevice& device = devices[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(device.name.empty() ? device.did.c_str() : device.name.c_str());

        ImGui::TableSetColumnIndex(1);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(theme::kMuted, "%s", device.model.c_str());

        ImGui::TableSetColumnIndex(2);
        ImGui::AlignTextToFramePadding();
        if (hasAddress(device.ip)) {
            ImGui::TextColored(theme::kMuted, "%s", device.ip.c_str());
        } else {
            ImGui::TextColored(theme::kPending, "not reported");
            ImGui::SetItemTooltip(
                "Xiaomi does not know where this camera is. It will be looked up by its "
                "hardware address on the local network when it is opened.");
        }

        ImGui::TableSetColumnIndex(3);

        const bool dual = isDualLens(device.model);
        const bool primaryAdded = app.config().findCamera(device.did, "") != nullptr;

        if (dual) {
            ImGui::BeginDisabled(primaryAdded);
            if (ImGui::SmallButton("Add lens 1")) {
                app.addCamera(device, "");
            }
            ImGui::EndDisabled();

            ImGui::SameLine();
            const bool secondaryAdded = app.config().findCamera(device.did, "1") != nullptr;
            ImGui::BeginDisabled(secondaryAdded);
            if (ImGui::SmallButton("Add lens 2")) {
                app.addCamera(device, "1");
            }
            ImGui::EndDisabled();
        } else {
            ImGui::BeginDisabled(primaryAdded);
            if (ImGui::SmallButton(primaryAdded ? "Added" : "Add to grid")) {
                app.addCamera(device, "");
            }
            ImGui::EndDisabled();
        }

        ImGui::PopID();
    }

    ImGui::EndTable();
}

} // namespace

void drawCamerasView(App& app) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16, 14));
    ImGui::BeginChild("##camerasroot", ImVec2(0, 0), ImGuiChildFlags_None);

    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.35f);
    ImGui::TextUnformatted("Cameras");
    ImGui::PopFont();

    ImGui::SameLine();
    ImGui::Dummy(ImVec2(16, 0));
    ImGui::SameLine();

    ImGui::BeginDisabled(app.devicesBusy());
    if (ImGui::Button("Refresh from account")) {
        app.refreshDevices();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::Button("Back to grid")) {
        app.setScreen(Screen::Grid);
    }

    ImGui::Dummy(ImVec2(0, 10));

    drawConfiguredCameras(app);
    ImGui::Dummy(ImVec2(0, 16));
    drawDiscoveredDevices(app);

    ImGui::Dummy(ImVec2(0, 16));
    ImGui::TextColored(theme::kMuted,
                       "Video travels directly from the camera to this PC over the local network. "
                       "Xiaomi's cloud is only used to sign in, list devices and exchange the "
                       "per-session keys.");

    ImGui::EndChild();
    ImGui::PopStyleVar();
}

} // namespace xv
