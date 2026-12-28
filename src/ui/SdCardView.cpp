#include "ui/Views.h"

#include <imgui.h>
#include <imgui_impl_dx11.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <format>
#include <iterator>
#include <string>
#include <unordered_set>
#include <vector>

#include "app/App.h"
#include "app/Theme.h"
#include "ui/Locale.h"

namespace xv {
namespace {

// LocalClock turns the camera's Unix seconds into local wall-clock seconds.
//
// The offset is cached rather than looked up per clip: a fortnight of footage is
// twenty thousand clips, and a zone lookup each would be felt on every frame
// that rebuilds the browser. The cache is bounded by the range the zone itself
// reports, so a summer-time change inside the catalogue is still honoured.
class LocalClock {
public:
    [[nodiscard]] int64_t toLocal(int64_t epoch) {
        return epoch + offsetFor(epoch);
    }

private:
    [[nodiscard]] int64_t offsetFor(int64_t epoch) {
        const auto instant = std::chrono::sys_seconds{std::chrono::seconds{epoch}};
        if (valid_ && instant >= begin_ && instant < end_) {
            return offset_;
        }

        try {
            const auto* zone = std::chrono::current_zone();
            const auto info = zone->get_info(instant);
            begin_ = info.begin;
            end_ = info.end;
            offset_ = info.offset.count();
            valid_ = true;
        } catch (const std::exception&) {
            // Without a time zone database the only honest thing to show is
            // UTC, which is at least consistent with itself.
            begin_ = std::chrono::sys_seconds::min();
            end_ = std::chrono::sys_seconds::max();
            offset_ = 0;
            valid_ = true;
        }
        return offset_;
    }

    std::chrono::sys_seconds begin_{};
    std::chrono::sys_seconds end_{};
    int64_t offset_ = 0;
    bool valid_ = false;
};

// Formats local wall-clock seconds. The offset is already applied, so this
// deliberately formats them as if they were UTC.
std::string formatLocal(int64_t localSeconds, const char* pattern) {
    const auto point = std::chrono::sys_seconds{std::chrono::seconds{localSeconds}};
    if (std::string_view(pattern) == "date") {
        return std::format("{:%Y/%m/%d}", point);
    }
    if (std::string_view(pattern) == "hour") {
        return std::format("{:%H:00}", point);
    }
    if (std::string_view(pattern) == "minute") {
        return std::format("{:%H:%M:%S}", point);
    }
    if (std::string_view(pattern) == "hm") {
        return std::format("{:%H:%M}", point);
    }
    return std::format("{:%Y-%m-%d %H:%M:%S}", point);
}

constexpr int64_t kDay = 24 * 60 * 60;
constexpr int64_t kHour = 60 * 60;

int64_t floorTo(int64_t value, int64_t unit) {
    return (value >= 0 ? value / unit : (value - unit + 1) / unit) * unit;
}

int64_t ceilTo(int64_t value, int64_t unit) {
    return floorTo(value + unit - 1, unit);
}

// The catalogue, arranged the way it is chosen from: a day, then an hour within
// it, then the clips in that hour. Mi Home presents the same three steps, and
// twenty thousand clips cannot be presented as one list.
struct Hour {
    int64_t localStart = 0;
    std::vector<size_t> clips;
    // Clips in the hour that hold a detection, by either index.
    size_t events = 0;
};

struct Day {
    int64_t localStart = 0;
    std::string label;
    std::vector<Hour> hours;
    size_t clips = 0;
};

struct Browser {
    // Which catalogue this was built from. Counting clips would not do: two
    // cameras can hold the same number, and the browser would then still be
    // showing the first camera's days after the second one was opened.
    uint64_t version = 0;
    // Which event kinds the clips carry. These arrive after the catalogue and
    // refresh the labels without resetting what is picked.
    uint64_t eventsVersion = 0;

    std::vector<SdClip> clips;
    std::vector<Day> days;

    int day = -1;
    int hour = -1;

    // Clip starts the user has marked for Save. Kept as starts rather than
    // list indexes because the same clip can appear after a catalogue refresh
    // with a different index.
    std::unordered_set<int64_t> selected;
    int64_t selectAnchor = 0;
};

Browser& browser() {
    static Browser state;
    return state;
}

void rebuild(Browser& state, SdPlayer& player) {
    state.clips = player.clips();
    state.days.clear();
    state.day = -1;
    state.hour = -1;
    state.selected.clear();
    state.selectAnchor = 0;

    LocalClock clock;
    for (size_t i = 0; i < state.clips.size(); ++i) {
        const int64_t local = clock.toLocal(state.clips[i].start);
        const int64_t day = floorTo(local, kDay);
        const int64_t hour = floorTo(local, kHour);

        if (state.days.empty() || state.days.back().localStart != day) {
            state.days.push_back(Day{day, formatLocal(day, "date"), {}, 0});
        }
        Day& current = state.days.back();
        if (current.hours.empty() || current.hours.back().localStart != hour) {
            current.hours.push_back(Hour{hour, {}});
        }
        current.hours.back().clips.push_back(i);
        if (state.clips[i].hasEvent()) {
            current.hours.back().events++;
        }
        current.clips++;
    }

    // Newest first. Someone opening a camera's card almost always wants what
    // happened recently, and scrolling a fortnight to reach it is a chore.
    std::reverse(state.days.begin(), state.days.end());
    for (Day& day : state.days) {
        std::reverse(day.hours.begin(), day.hours.end());
    }

    if (!state.days.empty()) {
        state.day = 0;
        if (!state.days[0].hours.empty()) {
            state.hour = 0;
        }
    }
}

void syncBrowser(App& app) {
    Browser& state = browser();
    SdPlayer& player = app.sdPlayer();

    const uint64_t version = player.catalogueVersion();
    const uint64_t eventsVersion = player.eventsVersion();
    if (state.version != version) {
        state.version = version;
        state.eventsVersion = eventsVersion;
        rebuild(state, player);
        return;
    }
    if (state.eventsVersion == eventsVersion) {
        return;
    }

    // Same catalogue, new kinds: the clips keep their places, so only the
    // labels and the per-hour counts change.
    state.eventsVersion = eventsVersion;
    std::vector<SdClip> clips = player.clips();
    if (clips.size() != state.clips.size()) {
        rebuild(state, player);
        return;
    }
    state.clips = std::move(clips);
    for (Day& day : state.days) {
        for (Hour& hour : day.hours) {
            hour.events = 0;
            for (const size_t index : hour.clips) {
                if (state.clips[index].hasEvent()) {
                    hour.events++;
                }
            }
        }
    }
}

// How a detection is named and coloured in the clip list. The colours are
// Mi Home's own, so the two read alike side by side.
struct KindLabel {
    const char* text = nullptr;
    ImVec4 color;
};

ImVec4 hexColor(uint32_t rgb) {
    return ImVec4(((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f,
                  (rgb & 0xFF) / 255.0f, 1.0f);
}

// How far before a detection playback starts when jumping to it, so the
// thing that moved is seen arriving rather than already there.
constexpr int64_t kEventLeadIn = 3;

KindLabel kindLabel(int32_t kind, bool plainEvent) {
    switch (kind) {
    case kSdKindMotion: return {i18n::tr("Motion"), hexColor(0xFDC541)};
    case kSdKindPerson: return {i18n::tr("Person moving"), hexColor(0x44CECA)};
    case kSdKindCat:
    case kSdKindDog: return {i18n::tr("Pet"), hexColor(0x75DF6E)};
    case kSdKindFace: return {i18n::tr("Face"), hexColor(0x2DB0FF)};
    case kSdKindKnownFace: return {i18n::tr("Known face"), hexColor(0x2DB0FF)};
    case kSdKindBabyCry: return {i18n::tr("Baby crying"), hexColor(0x9B91FF)};
    case kSdKindCalling: return {i18n::tr("Call"), hexColor(0x6395FF)};
    case kSdKindAbnormalSound:
    case kSdKindLoudSound: return {i18n::tr("Abnormal sound"), hexColor(0xF29E60)};
    case kSdKindVehicle: return {i18n::tr("Vehicle"), hexColor(0x4195EA)};
    case kSdKindNonMotor: return {i18n::tr("Non-motor vehicle"), hexColor(0x8881E2)};
    case kSdKindNone:
        if (!plainEvent) {
            return {};
        }
        [[fallthrough]];
    default: return {i18n::tr("Event"), theme::kAccent};
    }
}

KindLabel kindLabel(const SdClip& clip) {
    return kindLabel(clip.kind, clip.event);
}

const char* stateLabel(const SdPlayer::Status& status) {
    switch (status.state) {
    case SdState::Idle: return i18n::tr("Idle");
    case SdState::Connecting: return i18n::tr("Connecting");
    case SdState::Loading: return i18n::tr("Reading card");
    case SdState::Ready: return status.filePlayback ? i18n::tr("Ready") : i18n::tr("Live");
    case SdState::Playing: return i18n::tr("Playing");
    case SdState::Paused: return i18n::tr("Paused");
    case SdState::Failed: return i18n::tr("Failed");
    }
    return "";
}

ImVec4 stateColor(SdState state) {
    switch (state) {
    case SdState::Playing: return theme::kAccent;
    case SdState::Paused: return theme::kPending;
    case SdState::Ready: return theme::kLive;
    case SdState::Failed: return theme::kFailed;
    default: return theme::kPending;
    }
}

void drawToolbar(App& app) {
    SdPlayer& player = app.sdPlayer();
    const SdPlayer::Status status = player.status();

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 8));
    if (ImGui::BeginChild("##sd-toolbar", ImVec2(0, 0),
                          ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders)) {
        ImGui::TextUnformatted(player.camera().label().c_str());
        ImGui::SameLine();

        ImGui::TextColored(stateColor(status.state), "%s", stateLabel(status));
        ImGui::SameLine();

        // Reconnecting can take a while; leaving must not wait for it.
        ImGui::BeginDisabled(status.state == SdState::Connecting && status.clips == 0);
        if (ImGui::Button(i18n::tr("Back to live"))) {
            app.closeSdPlayback();
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip(i18n::tr("Closes the card and returns to the live grid."));
        ImGui::SameLine();

        bool audible = status.audible;
        if (ImGui::Checkbox(i18n::tr("Sound"), &audible)) {
            app.toggleSdListening();
        }
        ImGui::SameLine();

        // The moment on screen, which is the whole point of the screen: a
        // recording without a time on it is just video.
        if (status.position > 0) {
            LocalClock clock;
            ImGui::TextColored(theme::kAccent, "%s",
                               formatLocal(clock.toLocal(status.position), "full").c_str());
        } else if (status.state == SdState::Playing && !status.message.empty()) {
            ImGui::TextDisabled("%s", status.message.c_str());
        } else if (status.clips > 0) {
            LocalClock clock;
            ImGui::TextDisabled(i18n::tr("%zu clips, %s to %s"), status.clips,
                                formatLocal(clock.toLocal(status.oldest), "full").c_str(),
                                formatLocal(clock.toLocal(status.newest), "full").c_str());
        } else {
            ImGui::TextDisabled("%s", status.message.c_str());
        }

        if (!status.saveMessage.empty()) {
            ImGui::SameLine();
            if (i18n::chinese && status.saveMessage.starts_with("Saving ")) {
                ImGui::TextDisabled("正在處理 %zu / %zu 段影片", status.saveDone, status.saveTotal);
            } else if (i18n::chinese && status.saveMessage.starts_with("Saved ")) {
                ImGui::TextDisabled("已處理 %zu / %zu 段影片（%s）", status.saveDone, status.saveTotal, status.saveMessage.c_str());
            } else {
                ImGui::TextDisabled("%s", i18n::tr(status.saveMessage.c_str()));
            }
        }

        if (!status.error.empty()) {
            ImGui::TextColored(theme::kFailed, "%s", status.error.c_str());
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

// How tall the day and hour lists are. Dragged by the bars under them; zero
// means not yet sized, so the first frame picks a default from the font.
struct BrowserLayout {
    float days = 0.0f;
    float hours = 0.0f;
    // Hours are kept newest first; this only changes the order they are shown
    // in, so what is picked stays picked when it is flipped.
    bool hoursOldestFirst = false;
    // Clips within an hour are kept oldest first; the same display-only flip.
    bool clipsNewestFirst = false;
};

// A small button at the right end of a list's label that flips its order.
void orderToggle(const char* id, float rowRight, bool& flipped, bool flippedIsOldestFirst,
                 const char* tooltip) {
    const bool oldestFirst = flippedIsOldestFirst ? flipped : !flipped;
    const char* order = oldestFirst ? i18n::tr("Oldest first") : i18n::tr("Newest first");
    const std::string label = std::format("{}##{}", order, id);
    const float width = ImGui::CalcTextSize(order).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), rowRight - width));
    if (ImGui::SmallButton(label.c_str())) {
        flipped = !flipped;
    }
    ImGui::SetItemTooltip("%s", tooltip);
}

BrowserLayout& browserLayout() {
    static BrowserLayout layout;
    return layout;
}

// A thin bar under a list that drags the list's height.
void heightSplitter(const char* id, float& height, float minHeight, float maxHeight) {
    ImGui::InvisibleButton(id, ImVec2(std::max(ImGui::GetContentRegionAvail().x, 1.0f), 6.0f));
    const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
    if (hot) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    }
    const ImVec2 a = ImGui::GetItemRectMin();
    const ImVec2 b = ImGui::GetItemRectMax();
    const float y = (a.y + b.y) * 0.5f;
    ImGui::GetWindowDrawList()->AddLine(
        ImVec2(a.x, y), ImVec2(b.x, y),
        ImGui::GetColorU32(hot ? ImGuiCol_SeparatorHovered : ImGuiCol_Separator), hot ? 2.0f : 1.0f);
    if (ImGui::IsItemActive()) {
        height += ImGui::GetIO().MouseDelta.y;
    }
    height = std::clamp(height, minHeight, std::max(minHeight, maxHeight));
}

// The three-step chooser. Returns the instant to play, or zero.
int64_t drawBrowser(App& app, float height) {
    Browser& state = browser();
    const SdPlayer::Status status = app.sdPlayer().status();

    int64_t chosen = 0;

    if (ImGui::BeginChild("##sd-browser", ImVec2(280, height), ImGuiChildFlags_Borders)) {
        if (state.days.empty()) {
            ui::centeredNote(status.state == SdState::Loading ? i18n::tr("Reading the card...")
                                                             : i18n::tr("Nothing on the card"),
                             ImGui::GetContentRegionAvail().x, 80.0f);
            ImGui::EndChild();
            return 0;
        }

        // Rows, not pixels, so the defaults follow the font size.
        BrowserLayout& layout = browserLayout();
        const float row = ImGui::GetTextLineHeightWithSpacing();
        const float listPad = ImGui::GetStyle().FramePadding.y * 2.0f;
        const float minList = row * 3.0f + listPad;
        // The clip list keeps at least this much, below a label and a bar.
        const float clipReserve = row * 5.0f + listPad + ImGui::GetTextLineHeightWithSpacing() + 8.0f;
        if (layout.days <= 0.0f) {
            layout.days = row * 5.0f + listPad;
        }
        if (layout.hours <= 0.0f) {
            layout.hours = row * 12.0f + listPad;
        }

        ImGui::TextDisabled(i18n::tr("Day"));
        if (ImGui::BeginListBox("##sd-days", ImVec2(-FLT_MIN, layout.days))) {
            for (int i = 0; i < static_cast<int>(state.days.size()); ++i) {
                const Day& day = state.days[static_cast<size_t>(i)];
                const std::string label = std::format("{}  ({})", day.label, day.clips);
                if (ImGui::Selectable(label.c_str(), state.day == i)) {
                    state.day = i;
                    state.hour = day.hours.empty() ? -1 : 0;
                }
            }
            ImGui::EndListBox();
        }
        heightSplitter("##sd-days-split", layout.days, minList,
                       ImGui::GetContentRegionAvail().y - minList - clipReserve -
                           ImGui::GetTextLineHeightWithSpacing() - 8.0f);

        if (state.day < 0 || state.day >= static_cast<int>(state.days.size())) {
            ImGui::EndChild();
            return 0;
        }
        const Day& day = state.days[static_cast<size_t>(state.day)];

        const float rowRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled(i18n::tr("Hour"));
        orderToggle("sd-hours-order", rowRight, layout.hoursOldestFirst, true,
                    i18n::tr("Click to reverse the order of the hours."));
        // Never taller than the clip list leaves room for.
        layout.hours = std::clamp(layout.hours, minList,
                                  std::max(minList, ImGui::GetContentRegionAvail().y - clipReserve));
        if (ImGui::BeginListBox("##sd-hours", ImVec2(-FLT_MIN, layout.hours))) {
            const int count = static_cast<int>(day.hours.size());
            for (int shown = 0; shown < count; ++shown) {
                const int i = layout.hoursOldestFirst ? count - 1 - shown : shown;
                const Hour& hour = day.hours[static_cast<size_t>(i)];
                std::string label = std::format("{}  ({})", formatLocal(hour.localStart, "hour"),
                                                hour.clips.size());
                if (hour.events > 0) {
                    label += i18n::chinese ? std::format("  事件 {}", hour.events)
                                           : std::format("  {} events", hour.events);
                }
                if (ImGui::Selectable(label.c_str(), state.hour == i)) {
                    state.hour = i;
                }
            }
            ImGui::EndListBox();
        }
        heightSplitter("##sd-hours-split", layout.hours, minList,
                       layout.hours + ImGui::GetContentRegionAvail().y - clipReserve + 8.0f);

        if (state.hour < 0 || state.hour >= static_cast<int>(day.hours.size())) {
            ImGui::EndChild();
            return 0;
        }
        const Hour& hour = day.hours[static_cast<size_t>(state.hour)];

        const float clipRowRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled(i18n::tr("Clip"));
        orderToggle("sd-clips-order", clipRowRight, layout.clipsNewestFirst, false,
                    i18n::tr("Click to reverse the order of the clips."));
        if (ImGui::BeginListBox("##sd-clips", ImVec2(-FLT_MIN, -FLT_MIN))) {
            LocalClock clock;
            bool openMenu = false;
            const size_t clipCount = hour.clips.size();
            for (size_t clipRow = 0; clipRow < clipCount; ++clipRow) {
                const size_t index =
                    hour.clips[layout.clipsNewestFirst ? clipCount - 1 - clipRow : clipRow];
                const SdClip& clip = state.clips[index];
                // The clip that is playing is marked, which is how the list
                // stays meaningful once the camera has run on past the one that
                // was actually asked for.
                const bool playing = status.position >= clip.start && status.position < clip.end();
                const bool marked = state.selected.contains(clip.start);
                const std::string shown =
                    std::format("{}  {}s", formatLocal(clock.toLocal(clip.start), "minute"),
                                clip.duration);
                const std::string label = std::format("{}##{}", shown, clip.start);
                const KindLabel kind = kindLabel(clip);
                const float rowX = ImGui::GetCursorPosX();

                if (playing) {
                    ImGui::PushStyleColor(ImGuiCol_Text, theme::kAccent);
                }
                if (ImGui::Selectable(label.c_str(), marked)) {
                    ImGuiIO& io = ImGui::GetIO();
                    if (io.KeyShift && state.selectAnchor != 0) {
                        int from = -1;
                        int to = -1;
                        for (int i = 0; i < static_cast<int>(hour.clips.size()); ++i) {
                            const int64_t start = state.clips[hour.clips[static_cast<size_t>(i)]].start;
                            if (start == state.selectAnchor) {
                                from = i;
                            }
                            if (start == clip.start) {
                                to = i;
                            }
                        }
                        if (from >= 0 && to >= 0) {
                            if (from > to) {
                                std::swap(from, to);
                            }
                            if (!io.KeyCtrl) {
                                state.selected.clear();
                            }
                            for (int i = from; i <= to; ++i) {
                                state.selected.insert(
                                    state.clips[hour.clips[static_cast<size_t>(i)]].start);
                            }
                        } else {
                            if (!io.KeyCtrl) {
                                state.selected.clear();
                            }
                            state.selected.insert(clip.start);
                        }
                    } else if (io.KeyCtrl) {
                        if (marked) {
                            state.selected.erase(clip.start);
                        } else {
                            state.selected.insert(clip.start);
                        }
                        state.selectAnchor = clip.start;
                    } else {
                        state.selected.clear();
                        state.selected.insert(clip.start);
                        state.selectAnchor = clip.start;
                        chosen = clip.start;
                        // Straight to what was detected, where the camera can
                        // start inside a clip; a minute is long to search by eye.
                        if (app.sdPlayer().seeksInClip()) {
                            const int64_t first = app.sdPlayer().firstEvent(clip.start, clip.end() - 1);
                            if (first > 0) {
                                chosen = std::max(clip.start, first - kEventLeadIn);
                            }
                        }
                    }
                }
                if (playing) {
                    ImGui::PopStyleColor();
                }
                const bool rightClicked = ImGui::IsItemClicked(ImGuiMouseButton_Right);
                if (kind.text != nullptr && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                    const std::vector<SdEvent> found = app.sdPlayer().events(clip.start, clip.end() - 1);
                    if (!found.empty()) {
                        constexpr size_t kListed = 12;
                        ImGui::BeginTooltip();
                        for (size_t i = 0; i < found.size() && i < kListed; ++i) {
                            const KindLabel what = kindLabel(found[i].kind, true);
                            ImGui::TextUnformatted(formatLocal(clock.toLocal(found[i].at), "minute").c_str());
                            ImGui::SameLine();
                            ImGui::TextColored(what.color, "%s", what.text);
                        }
                        if (found.size() > kListed) {
                            ImGui::TextDisabled(i18n::tr("and %zu more"), found.size() - kListed);
                        }
                        if (app.sdPlayer().seeksInClip()) {
                            ImGui::TextDisabled("%s", i18n::tr("Clicking plays from just before the first one."));
                        }
                        ImGui::EndTooltip();
                    }
                }
                if (kind.text != nullptr) {
                    // Drawn over the row rather than inside its label, so the
                    // kind can carry its own colour.
                    ImGui::SameLine(rowX + ImGui::CalcTextSize(shown.c_str()).x +
                                    ImGui::GetStyle().ItemSpacing.x * 2.0f);
                    ImGui::TextColored(kind.color, "%s", kind.text);
                }
                if (rightClicked) {
                    if (!marked) {
                        state.selected.clear();
                        state.selected.insert(clip.start);
                        state.selectAnchor = clip.start;
                    }
                    openMenu = true;
                }
            }
            ImGui::EndListBox();

            if (openMenu) {
                ImGui::OpenPopup("##sd-clip-menu");
            }
            if (ImGui::BeginPopup("##sd-clip-menu")) {
                const size_t count = state.selected.size();
                const std::string item =
                    count <= 1 ? std::string(i18n::tr("Save clip"))
                               : (i18n::chinese ? std::format("儲存 {} 段影片", count) : std::format("Save {} clips", count));
                if (ImGui::MenuItem(item.c_str(), nullptr, false, count > 0)) {
                    std::vector<SdClip> clips;
                    clips.reserve(count);
                    for (const SdClip& clip : state.clips) {
                        if (state.selected.contains(clip.start)) {
                            clips.push_back(clip);
                        }
                    }
                    app.sdPlayer().saveClips(std::move(clips),
                                            app.config().recordingsDirectory());
                }
                ImGui::EndPopup();
            }
        }
    }
    ImGui::EndChild();

    return chosen;
}

void letterbox(float boxWidth, float boxHeight, float contentWidth, float contentHeight,
               ImVec2& size, ImVec2& offset) {
    if (contentWidth <= 0.0f || contentHeight <= 0.0f) {
        size = ImVec2(boxWidth, boxHeight);
        offset = ImVec2(0, 0);
        return;
    }

    const float scale = std::min(boxWidth / contentWidth, boxHeight / contentHeight);
    size = ImVec2(contentWidth * scale, contentHeight * scale);
    offset = ImVec2((boxWidth - size.x) * 0.5f, (boxHeight - size.y) * 0.5f);
}

void useMipSampler(const ImDrawList*, const ImDrawCmd* command) {
    auto* renderState =
        static_cast<ImGui_ImplDX11_RenderState*>(ImGui::GetPlatformIO().Renderer_RenderState);
    auto* sampler = static_cast<ID3D11SamplerState*>(command->UserCallbackData);
    if (renderState != nullptr && sampler != nullptr) {
        renderState->DeviceContext->PSSetSamplers(0, 1, &sampler);
    }
}

struct SdZoomState {
    bool active = false;
    ImVec2 center = ImVec2(0.5f, 0.5f);
};

SdZoomState& sdZoomState() {
    static SdZoomState state;
    return state;
}

struct SdSeekState {
    bool dragging = false;
    int64_t preview = 0;
    // The stretch of the selected day the bar shows: all of it until the wheel
    // zooms in. Kept against the day's range, so another day opens whole.
    int64_t dayBegin = 0;
    int64_t dayEnd = 0;
    int64_t viewBegin = 0;
    int64_t viewEnd = 0;
    // Where playback was last frame, to tell a recording running off a zoomed
    // bar, or a jump, from browsing elsewhere on it.
    int64_t lastAt = 0;
    int64_t lastRequested = 0;
};

// Padding inside the seek bar's frame, shared with the room reserved for it.
constexpr ImVec2 kSeekPadding{12.0f, 8.0f};

SdSeekState& sdSeekState() {
    static SdSeekState state;
    return state;
}

// The narrowest the bar zooms to, about two clips.
constexpr int64_t kMinBarSpan = 120;

// Where instants fall on the bar. It follows ImGui's own placement of an
// integer slider's grab, including the wider grab a short range gets, so the
// marks and ticks sit where the grab would. Read from the slider just drawn.
struct BarMap {
    float left = 0.0f;
    float usable = 0.0f;
    int64_t begin = 0;
    int64_t end = 0;

    [[nodiscard]] bool valid() const { return usable > 0.0f && end > begin; }
    [[nodiscard]] float xAt(int64_t instant) const {
        return left + static_cast<float>(static_cast<double>(instant - begin) /
                                         static_cast<double>(end - begin)) *
                          usable;
    }
    [[nodiscard]] int64_t instantAt(float x) const {
        const double t = std::clamp(static_cast<double>((x - left) / usable), 0.0, 1.0);
        return begin + static_cast<int64_t>(t * static_cast<double>(end - begin) + 0.5);
    }
};

BarMap barMap(int64_t begin, int64_t end) {
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    constexpr float kGrabPadding = 2.0f; // ImGui's slider inset
    const float slider = (max.x - min.x) - kGrabPadding * 2.0f;
    const float units = static_cast<float>(end - begin) + 1.0f;
    const float grab = std::min(std::max(slider / units, ImGui::GetStyle().GrabMinSize), slider);
    return {min.x + kGrabPadding + grab * 0.5f, slider - grab, begin, end};
}

// Keeps the bar's view inside the day and no narrower than kMinBarSpan,
// holding its width where it can.
void clampView(SdSeekState& s) {
    const int64_t day = s.dayEnd - s.dayBegin;
    const int64_t span = std::clamp(s.viewEnd - s.viewBegin, std::min(kMinBarSpan, day), day);
    const int64_t from = std::clamp(s.viewBegin, s.dayBegin, s.dayEnd - span);
    s.viewBegin = from;
    s.viewEnd = from + span;
}

// Follows the selected day: another day opens whole, and a day that grows while
// it is shown whole stays whole.
void syncView(SdSeekState& s, int64_t begin, int64_t end) {
    if (s.dayBegin != begin) {
        s.dayBegin = begin;
        s.dayEnd = end;
        s.viewBegin = begin;
        s.viewEnd = end;
        return;
    }
    if (s.dayEnd != end) {
        const bool whole = s.viewBegin == s.dayBegin && s.viewEnd == s.dayEnd;
        s.dayEnd = end;
        if (whole) {
            s.viewEnd = end;
        }
        clampView(s);
    }
}

// Moves a zoomed bar with playback when the recording plays on past its edge
// or a jump lands outside it. Looking elsewhere on a zoomed bar while the
// recording stays put is left alone.
void followPlayback(SdSeekState& s, int64_t at, int64_t requested) {
    const bool jumped = requested != s.lastRequested;
    const bool wasShown = s.lastAt >= s.viewBegin && s.lastAt <= s.viewEnd;
    s.lastRequested = requested;
    s.lastAt = at;
    if (at <= 0 || (at >= s.viewBegin && at <= s.viewEnd) || !(jumped || wasShown)) {
        return;
    }
    const int64_t span = s.viewEnd - s.viewBegin;
    s.viewBegin = at - span / 5;
    s.viewEnd = s.viewBegin + span;
    clampView(s);
}

// The wheel over the bar zooms it about the pointer, and Shift+wheel, Ctrl+wheel
// or a sideways wheel moves along it. Both keys move it, since some mouse
// software turns one of them into the other. A right click shows the whole day
// again.
void handleBarWheel(SdSeekState& s, const BarMap& map) {
    if (!ImGui::IsItemHovered()) {
        return;
    }
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelX);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        s.viewBegin = s.dayBegin;
        s.viewEnd = s.dayEnd;
        return;
    }
    const ImGuiIO& io = ImGui::GetIO();
    const int64_t span = s.viewEnd - s.viewBegin;
    const bool along = io.KeyShift || io.KeyCtrl;
    const float zoom = along ? 0.0f : io.MouseWheel;
    const float pan = io.MouseWheelH + (along ? io.MouseWheel : 0.0f);
    if (zoom != 0.0f && map.valid() && span > 0) {
        const int64_t day = s.dayEnd - s.dayBegin;
        const int64_t anchor = map.instantAt(io.MousePos.x);
        const auto wanted = static_cast<int64_t>(static_cast<double>(span) * std::pow(0.75, zoom) + 0.5);
        const int64_t next = std::clamp(wanted, std::min(kMinBarSpan, day), day);
        s.viewBegin = anchor - static_cast<int64_t>(static_cast<double>(anchor - s.viewBegin) *
                                                    static_cast<double>(next) /
                                                    static_cast<double>(span));
        s.viewEnd = s.viewBegin + next;
        clampView(s);
    }
    if (pan != 0.0f && span > 0) {
        const auto step = static_cast<int64_t>(static_cast<double>(span) * 0.15 * pan);
        s.viewBegin -= step;
        s.viewEnd -= step;
        clampView(s);
    }
}

// Time labels under the bar, at the widest round step that leaves room for
// each: a minute when zoomed right in, up to every few hours for a whole day.
void drawBarTicks(const BarMap& map, LocalClock& clock) {
    const ImVec2 row = ImGui::GetCursorScreenPos();
    constexpr float kTick = 3.0f;
    ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, ImGui::GetTextLineHeight() + kTick));
    if (!map.valid()) {
        return;
    }
    constexpr int64_t kSteps[] = {60, 120, 300, 600, 900, 1800, 3600, 7200, 10800, 21600, 43200};
    const float room = ImGui::CalcTextSize("00:00").x + 16.0f;
    const double perSecond = map.usable / static_cast<double>(map.end - map.begin);
    int64_t step = kSteps[std::size(kSteps) - 1];
    for (const int64_t candidate : kSteps) {
        if (static_cast<double>(candidate) * perSecond >= room) {
            step = candidate;
            break;
        }
    }
    const int64_t offset = clock.toLocal(map.begin) - map.begin;
    const float right = map.left + map.usable;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 color = ImGui::GetColorU32(theme::kMuted);
    for (int64_t local = ceilTo(map.begin + offset, step); local - offset <= map.end; local += step) {
        const float x = map.xAt(local - offset);
        draw->AddLine(ImVec2(x, row.y), ImVec2(x, row.y + kTick), color);
        const std::string text = formatLocal(local, "hm");
        const float width = ImGui::CalcTextSize(text.c_str()).x;
        const float at = std::clamp(x - width * 0.5f, map.left - width * 0.5f, right - width * 0.5f);
        draw->AddText(ImVec2(at, row.y + kTick), color, text.c_str());
    }
}

bool dayRange(const Browser& state, int64_t& begin, int64_t& end) {
    if (state.day < 0 || state.day >= static_cast<int>(state.days.size())) {
        return false;
    }
    const Day& day = state.days[static_cast<size_t>(state.day)];
    begin = 0;
    end = 0;
    for (const Hour& hour : day.hours) {
        for (const size_t index : hour.clips) {
            if (index >= state.clips.size()) {
                continue;
            }
            const SdClip& clip = state.clips[index];
            if (begin == 0 || clip.start < begin) {
                begin = clip.start;
            }
            if (clip.end() > end) {
                end = clip.end();
            }
        }
    }
    return end > begin;
}

void revealInstant(Browser& state, int64_t instant) {
    LocalClock clock;
    const int64_t local = clock.toLocal(instant);
    const int64_t dayStart = floorTo(local, kDay);
    const int64_t hourStart = floorTo(local, kHour);
    for (int i = 0; i < static_cast<int>(state.days.size()); ++i) {
        if (state.days[static_cast<size_t>(i)].localStart != dayStart) {
            continue;
        }
        state.day = i;
        const Day& day = state.days[static_cast<size_t>(i)];
        for (int j = 0; j < static_cast<int>(day.hours.size()); ++j) {
            if (day.hours[static_cast<size_t>(j)].localStart == hourStart) {
                state.hour = j;
                return;
            }
        }
        state.hour = day.hours.empty() ? -1 : 0;
        return;
    }
}

// Local wall-clock seconds back to Unix seconds, the inverse of LocalClock. The
// earlier of two readings is taken in an hour a clock change repeats.
int64_t localToEpoch(int64_t localSeconds) {
    try {
        const auto* zone = std::chrono::current_zone();
        const auto sys = zone->to_sys(
            std::chrono::local_seconds{std::chrono::seconds{localSeconds}},
            std::chrono::choose::earliest);
        return sys.time_since_epoch().count();
    } catch (const std::exception&) {
        return localSeconds; // as LocalClock: no zone database means UTC
    }
}

// Reads a moment typed into Go to: "14:30", "14:30:15", "12-24 14:30" or
// "2026-12-24 14:30[:15]" ('/' and '.' also separate the date). A time alone
// is on the day picked in the browser, or today when none is.
bool parseGoTo(std::string text, const Browser& state, int64_t& epoch) {
    for (char& c : text) {
        if (c == '/' || c == '.') {
            c = '-';
        }
    }

    int y = 0;
    int mo = 0;
    int d = 0;
    int h = 0;
    int mi = 0;
    int s = 0;
    char tail = 0;
    bool haveDate = false;
    bool haveYear = false;

    int n = sscanf_s(text.c_str(), " %d-%d-%d %d:%d:%d %c", &y, &mo, &d, &h, &mi, &s, &tail, 1u);
    if (n == 5 || n == 6) {
        haveDate = haveYear = true;
    } else {
        s = 0;
        n = sscanf_s(text.c_str(), " %d-%d %d:%d:%d %c", &mo, &d, &h, &mi, &s, &tail, 1u);
        if (n == 4 || n == 5) {
            haveDate = true;
        } else {
            s = 0;
            n = sscanf_s(text.c_str(), " %d:%d:%d %c", &h, &mi, &s, &tail, 1u);
            if (n != 2 && n != 3) {
                return false;
            }
        }
    }
    if (h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 59) {
        return false;
    }

    // The day the browser shows, or today, as local wall-clock seconds.
    int64_t baseDay = 0;
    if (state.day >= 0 && state.day < static_cast<int>(state.days.size())) {
        baseDay = state.days[static_cast<size_t>(state.day)].localStart;
    } else {
        LocalClock clock;
        baseDay = floorTo(clock.toLocal(std::chrono::duration_cast<std::chrono::seconds>(
                                            std::chrono::system_clock::now().time_since_epoch())
                                            .count()),
                          kDay);
    }

    int64_t dayLocal = baseDay;
    if (haveDate) {
        if (!haveYear) {
            const std::chrono::year_month_day base{
                std::chrono::sys_days{std::chrono::days{floorTo(baseDay, kDay) / kDay}}};
            y = static_cast<int>(base.year());
        }
        const std::chrono::year_month_day ymd{std::chrono::year{y},
                                              std::chrono::month{static_cast<unsigned>(mo)},
                                              std::chrono::day{static_cast<unsigned>(d)}};
        if (mo < 1 || d < 1 || !ymd.ok()) {
            return false;
        }
        dayLocal = std::chrono::sys_days{ymd}.time_since_epoch().count() * kDay;
    }

    epoch = localToEpoch(dayLocal + h * kHour + mi * 60 + s);
    return true;
}

struct SdGoToState {
    char text[40] = {};
    bool invalid = false;
};

SdGoToState& sdGoToState() {
    static SdGoToState state;
    return state;
}

// Plays from just before the next (direction > 0) or previous run of
// detections, measured from the moment on screen -- or from the selected day's
// start or end when nothing has played yet. Returns false if there is none.
bool jumpToEventRun(App& app, int direction) {
    SdPlayer& player = app.sdPlayer();
    const SdPlayer::Status status = player.status();
    int64_t at = status.position > 0 ? status.position : status.requested;
    if (at <= 0) {
        int64_t begin = 0;
        int64_t end = 0;
        if (!dayRange(browser(), begin, end)) {
            return false;
        }
        at = direction > 0 ? begin - kSdEventRunGap : end + kSdEventRunGap;
    }
    const int64_t run = direction > 0 ? player.nextEventRun(at) : player.previousEventRun(at);
    if (run <= 0) {
        return false;
    }
    const int64_t target = run - kEventLeadIn;
    player.play(target);
    revealInstant(browser(), target);
    return true;
}

// Marks each detection the bar shows, drawn just after the slider, in the
// kind's colour.
void drawEventMarks(App& app, const BarMap& map) {
    if (!map.valid()) {
        return;
    }
    const std::vector<SdEvent> marks = app.sdPlayer().events(map.begin, map.end);
    if (marks.empty()) {
        return;
    }
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float top = min.y + (max.y - min.y) * 0.55f;
    const float bottom = max.y - 2.0f;
    for (const SdEvent& mark : marks) {
        const float x = map.xAt(mark.at);
        draw->AddRectFilled(ImVec2(x - 1.0f, top), ImVec2(x + 1.0f, bottom),
                            ImGui::GetColorU32(kindLabel(mark.kind, true).color));
    }
}

void handleSeekKeys(App& app) {
    if (ImGui::GetIO().WantTextInput ||
        ImGui::IsPopupOpen(nullptr,
                           ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) ||
        sdSeekState().dragging) {
        return;
    }

    // Space holds and carries on, as in the recording player.
    if (ImGui::IsKeyPressed(ImGuiKey_Space, false) && app.sdPlayer().seeksInClip()) {
        app.sdPlayer().togglePause();
        return;
    }

    // Ctrl jumps between runs of detections, on a camera that keeps an event
    // index and can start playback inside a clip.
    if (ImGui::GetIO().KeyCtrl && app.sdPlayer().seeksInClip()) {
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false)) {
            jumpToEventRun(app, -1);
        } else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, false)) {
            jumpToEventRun(app, 1);
        }
        return;
    }

    // Shift steps ten seconds instead of a clip, on a camera that can start
    // playback inside one.
    if (ImGui::GetIO().KeyShift && app.sdPlayer().seeksInClip()) {
        int64_t step = 0;
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false)) {
            step = -10;
        } else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, false)) {
            step = 10;
        }
        if (step != 0) {
            const int64_t at = app.sdPlayer().seekBy(step);
            if (at > 0) {
                revealInstant(browser(), at);
            }
        }
        return;
    }

    int delta = 0;
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false)) {
        delta = -1;
    } else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, false)) {
        delta = 1;
    }
    if (delta == 0) {
        return;
    }

    Browser& state = browser();
    const SdPlayer::Status status = app.sdPlayer().status();
    int64_t start = 0;
    if (status.position == 0 && status.requested == 0) {
        if (state.day < 0 || state.hour < 0 ||
            state.day >= static_cast<int>(state.days.size())) {
            return;
        }
        const Day& day = state.days[static_cast<size_t>(state.day)];
        if (state.hour >= static_cast<int>(day.hours.size())) {
            return;
        }
        const Hour& hour = day.hours[static_cast<size_t>(state.hour)];
        if (hour.clips.empty()) {
            return;
        }
        const size_t index = delta > 0 ? hour.clips.front() : hour.clips.back();
        if (index < state.clips.size()) {
            start = state.clips[index].start;
            app.sdPlayer().play(start);
        }
    } else {
        start = app.sdPlayer().skipClip(delta);
    }
    if (start > 0) {
        revealInstant(state, start);
    }
}

void drawSeekBar(App& app) {
    Browser& state = browser();
    const SdPlayer::Status status = app.sdPlayer().status();
    SdSeekState& seeking = sdSeekState();

    int64_t begin = 0;
    int64_t end = 0;
    const bool haveRange = dayRange(state, begin, end);
    if (!haveRange) {
        seeking = {};
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, kSeekPadding);
    if (ImGui::BeginChild("##sd-seek", ImVec2(0, 0),
                          ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders)) {
        // Hold the picture and carry on from it, where the camera can start a
        // recording part-way through a clip; that is what carrying on is.
        if (app.sdPlayer().seeksInClip()) {
            const bool paused = status.state == SdState::Paused;
            ImGui::BeginDisabled(!paused && status.state != SdState::Playing);
            if (ImGui::Button(paused ? i18n::tr("Continue") : i18n::tr("Pause"),
                              ImVec2(ImGui::CalcTextSize(i18n::tr("Continue")).x +
                                         ImGui::CalcTextSize(i18n::tr("Pause")).x,
                                     0))) {
                app.sdPlayer().togglePause();
            }
            ImGui::SetItemTooltip("%s", i18n::tr("Space pauses and continues."));
            ImGui::EndDisabled();
            ImGui::SameLine();
        }

        // Playback rate, as Mi Home offers it for the model.
        if (sdPlaybackQuirks(app.sdPlayer().camera().model).fastSpeeds) {
            const int current = app.sdPlayer().speed();
            for (const int speed : {1, 4, 16}) {
                const std::string label = std::format("{}x##sd-speed{}", speed, speed);
                const bool active = speed == current;
                if (active) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
                }
                if (ImGui::Button(label.c_str())) {
                    app.sdPlayer().setSpeed(speed);
                }
                if (active) {
                    ImGui::PopStyleColor();
                }
                ImGui::SetItemTooltip("%s", i18n::tr("Playback speed. The camera sends no sound "
                                                     "above 1x and fewer frames at 16x."));
                ImGui::SameLine();
            }
            ImGui::Dummy(ImVec2(8.0f, 0.0f));
            ImGui::SameLine();
        }

        // Straight to a moment, rather than through day, hour and clip.
        SdGoToState& goTo = sdGoToState();
        const bool canGo = !state.days.empty();
        ImGui::BeginDisabled(!canGo);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(i18n::tr("Go to"));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(220.0f);
        bool go = ImGui::InputTextWithHint("##sd-goto", i18n::tr("HH:MM:SS or YYYY-MM-DD HH:MM"),
                                           goTo.text, sizeof(goTo.text),
                                           ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SetItemTooltip("%s", i18n::tr("A time alone is on the day picked on the left. "
                                             "Enter plays from there."));
        ImGui::SameLine();
        go = ImGui::Button(i18n::tr("Go")) || go;
        if (go) {
            int64_t target = 0;
            goTo.invalid = !parseGoTo(goTo.text, state, target);
            if (!goTo.invalid) {
                app.sdPlayer().play(target);
                revealInstant(state, target);
            }
        }

        // Relative steps, only where the camera can start inside a clip:
        // elsewhere every one of them would land back on the clip's start.
        if (app.sdPlayer().seeksInClip()) {
            const bool playing = (status.position > 0 || status.requested > 0) &&
                                 (status.state == SdState::Playing ||
                                  status.state == SdState::Paused);
            ImGui::BeginDisabled(!playing);
            constexpr struct {
                const char* label;
                int64_t seconds;
            } kSteps[] = {{"-1 min", -60}, {"-10 s", -10}, {"+10 s", 10}, {"+1 min", 60}};
            for (const auto& step : kSteps) {
                ImGui::SameLine();
                if (ImGui::Button(i18n::tr(step.label))) {
                    const int64_t at = app.sdPlayer().seekBy(step.seconds);
                    if (at > 0) {
                        revealInstant(state, at);
                    }
                }
            }
            ImGui::EndDisabled();

            if (sdPlaybackQuirks(app.sdPlayer().camera().model).knowsEventKinds()) {
                ImGui::SameLine();
                ImGui::Dummy(ImVec2(8.0f, 0.0f));
                ImGui::SameLine();
                if (ImGui::Button(i18n::tr("Previous event"))) {
                    jumpToEventRun(app, -1);
                }
                ImGui::SetItemTooltip("%s", i18n::tr("Plays from just before the detections before this "
                                                     "moment (Ctrl+Left)."));
                ImGui::SameLine();
                if (ImGui::Button(i18n::tr("Next event"))) {
                    jumpToEventRun(app, 1);
                }
                ImGui::SetItemTooltip("%s", i18n::tr("Plays from just before the next detections "
                                                     "(Ctrl+Right)."));
            }
        }
        ImGui::EndDisabled();
        if (goTo.invalid) {
            ImGui::SameLine();
            ImGui::TextColored(theme::kFailed, "%s",
                               i18n::tr("Enter a time such as 14:30, 14:30:15 or 2026-12-24 14:30."));
        }

        ImGui::BeginDisabled(!haveRange);
        LocalClock clock;
        const int64_t shown = seeking.dragging ? seeking.preview
                            : (status.position > 0 ? status.position
                               : (status.requested > 0 ? status.requested : begin));
        if (haveRange) {
            ImGui::TextUnformatted(formatLocal(clock.toLocal(shown), "full").c_str());
            ImGui::SameLine();
        }

        // The part of the day on the bar, which the wheel narrows.
        int64_t viewBegin = begin;
        int64_t viewEnd = end;
        if (haveRange) {
            syncView(seeking, begin, end);
            if (!seeking.dragging &&
                (status.state == SdState::Playing || status.state == SdState::Paused)) {
                followPlayback(seeking, status.position > 0 ? status.position : status.requested,
                               status.requested);
            }
            viewBegin = seeking.viewBegin;
            viewEnd = seeking.viewEnd;
        }

        int64_t position = haveRange ? std::clamp(shown, viewBegin, viewEnd) : 0;
        ImGui::SetNextItemWidth(-1.0f);
        if (haveRange &&
            ImGui::SliderScalar("##sd-position", ImGuiDataType_S64, &position, &viewBegin, &viewEnd,
                                "", ImGuiSliderFlags_NoInput)) {
            seeking.dragging = true;
            seeking.preview = position;
        }
        if (seeking.dragging && ImGui::IsItemDeactivatedAfterEdit()) {
            seeking.dragging = false;
            app.sdPlayer().play(position);
            revealInstant(state, position);
        }
        if (haveRange) {
            const BarMap map = barMap(viewBegin, viewEnd);
            handleBarWheel(seeking, map);
            drawEventMarks(app, map);
            ImGui::SetItemTooltip(
                "%s\n%s",
                app.sdPlayer().seeksInClip()
                    ? i18n::tr("Plays from this moment. Left and Right skip a clip; "
                               "Shift+Left and Shift+Right step 10 seconds.")
                    : i18n::tr("The camera plays from the start of the clip covering this "
                               "moment. Left and Right skip a clip."),
                i18n::tr("The wheel zooms the bar and Shift+wheel or Ctrl+wheel moves "
                         "along it. Right-click shows the whole day."));
            drawBarTicks(map, clock);
        }
        ImGui::EndDisabled();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void drawPicture(App& app, float height) {
    SdPlayer& player = app.sdPlayer();
    const SdPlayer::Status status = player.status();

    if (!ImGui::IsMouseDown(ImGuiMouseButton_Right) ||
        ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        sdZoomState().active = false;
    }

    if (ImGui::BeginChild("##sd-picture", ImVec2(0, height), ImGuiChildFlags_Borders)) {
        const ImVec2 tileOrigin = ImGui::GetCursorScreenPos();
        const ImVec2 area = ImGui::GetContentRegionAvail();

        player.present(app.gpu(), app.sdTexture());
        ID3D11ShaderResourceView* view = app.sdTexture().view();
        bool zoomActive = false;

        if (view == nullptr) {
            const char* note = i18n::tr("Waiting for the camera");
            if (!status.error.empty()) {
                note = status.error.c_str();
            } else if (status.filePlayback && status.state == SdState::Playing) {
                note = status.message.empty() ? i18n::tr("Fetching the recording") : status.message.c_str();
            } else if (status.filePlayback) {
                note = i18n::tr("Pick a clip to play this lens");
            }
            ui::centeredNote(note, area.x, area.y);
        } else {
            const float contentWidth = static_cast<float>(std::max(status.width, 1));
            const float contentHeight = static_cast<float>(std::max(status.height, 1));
            ImVec2 drawSize;
            ImVec2 offset;
            letterbox(area.x, area.y, contentWidth, contentHeight, drawSize, offset);

            const ImVec2 imageOrigin(tileOrigin.x + offset.x, tileOrigin.y + offset.y);
            const ImVec2 imageEnd(imageOrigin.x + drawSize.x, imageOrigin.y + drawSize.y);
            const bool imageHovered = ImGui::IsMouseHoveringRect(imageOrigin, imageEnd);
            ImGuiIO& io = ImGui::GetIO();
            SdZoomState& zoom = sdZoomState();

            const float factor = app.config().liveViewZoom;
            const float visibleSpan = 1.0f / factor;
            const float halfSpan = visibleSpan * 0.5f;

            if (imageHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && factor > 1.0f) {
                zoom.active = true;
                const float pointerX =
                    std::clamp((io.MousePos.x - imageOrigin.x) / drawSize.x, 0.0f, 1.0f);
                const float pointerY =
                    std::clamp((io.MousePos.y - imageOrigin.y) / drawSize.y, 0.0f, 1.0f);
                zoom.center.x = pointerX + (0.5f - pointerX) * visibleSpan;
                zoom.center.y = pointerY + (0.5f - pointerY) * visibleSpan;
            }

            zoomActive = zoom.active && ImGui::IsMouseDown(ImGuiMouseButton_Right);
            if (zoomActive) {
                if (!ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                    zoom.center.x -= io.MouseDelta.x * visibleSpan / drawSize.x;
                    zoom.center.y -= io.MouseDelta.y * visibleSpan / drawSize.y;
                }
                zoom.center.x = std::clamp(zoom.center.x, halfSpan, 1.0f - halfSpan);
                zoom.center.y = std::clamp(zoom.center.y, halfSpan, 1.0f - halfSpan);
            }

            const ImVec2 uv0 = zoomActive
                                   ? ImVec2(zoom.center.x - halfSpan, zoom.center.y - halfSpan)
                                   : ImVec2(0.0f, 0.0f);
            const ImVec2 uv1 = zoomActive
                                   ? ImVec2(zoom.center.x + halfSpan, zoom.center.y + halfSpan)
                                   : ImVec2(1.0f, 1.0f);

            ImGui::SetCursorScreenPos(imageOrigin);
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            drawList->AddCallback(useMipSampler, app.gpu().mipSampler());
            ImGui::Image(reinterpret_cast<ImTextureID>(view), drawSize, uv0, uv1);
            drawList->AddCallback(ImGui::GetPlatformIO().DrawCallback_ResetRenderState, nullptr);

            if (imageHovered) {
                ImGui::SetMouseCursor(zoomActive ? ImGuiMouseCursor_ResizeAll
                                                 : ImGuiMouseCursor_Hand);
            }
        }
    }
    ImGui::EndChild();
}

} // namespace

void drawSdCardView(App& app) {
    syncBrowser(app);
    handleSeekKeys(app);

    drawToolbar(app);
    ImGui::Spacing();

    // Room for the seek bar below: its two rows (Go to, then the day's slider),
    // the time labels under the slider, the padding and border around them, and
    // the gap above. Measured from the style rather than fixed, so a larger
    // font or UI scale does not push the slider off the bottom of the window.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float seekReserve = 2.0f * ImGui::GetFrameHeight() + 3.0f * style.ItemSpacing.y +
                              ImGui::GetTextLineHeight() + 3.0f + 2.0f * kSeekPadding.y +
                              2.0f * style.ChildBorderSize;
    const float height = std::max(80.0f, ImGui::GetContentRegionAvail().y - seekReserve);

    const int64_t chosen = drawBrowser(app, height);
    ImGui::SameLine();
    drawPicture(app, height);

    if (chosen > 0) {
        app.sdPlayer().play(chosen);
    }

    drawSeekBar(app);
}

} // namespace xv
