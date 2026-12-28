#include "ui/Views.h"

#include <windows.h>

#include <shellapi.h>

#include <imgui.h>

#include <array>
#include <cfloat>
#include <cstring>
#include <span>

#include "app/App.h"
#include "app/Theme.h"
#include "app/Version.h"
#include "bridge/Bridge.h"
#include "config/Config.h"
#include "ui/Locale.h"

namespace xv {
namespace {

// One row of a controls table: what to press, and what happens.
struct Binding {
    const char* input;
    const char* effect;
};

void bindings(const char* id, std::span<const Binding> rows) {
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        return;
    }
    ImGui::TableSetupColumn("##input", ImGuiTableColumnFlags_WidthStretch, 0.34f);
    ImGui::TableSetupColumn("##effect", ImGuiTableColumnFlags_WidthStretch, 0.66f);

    for (const Binding& row : rows) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextColored(theme::kAccent, "%s", row.input);
        ImGui::TableSetColumnIndex(1);
        ImGui::TextWrapped("%s", row.effect);
    }

    ImGui::EndTable();
    ImGui::Dummy(ImVec2(0, 10));
}

void paragraph(const char* text) {
    ImGui::TextWrapped("%s", text);
    ImGui::Dummy(ImVec2(0, 8));
}

void bullet(const char* text) {
    ImGui::Bullet();
    ImGui::SameLine();
    ImGui::TextWrapped("%s", text);
}

// A note in the muted colour, for the exceptions that would otherwise read as
// part of the instruction above them.
void aside(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, theme::kMuted);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, 8));
}

void drawGettingStarted() {
    if (i18n::chinese) {
        paragraph("使用原本的米家帳號登入，伺服器地區必須與手機米家 App 一致；選錯地區時裝置清單會是空的，而不會顯示錯誤。");
        paragraph("開啟「管理攝影機」，按「更新帳號裝置」，將攝影機或各鏡頭加入監看。程式會自動開始串流並記住排列。");
        paragraph("影像與聲音經區域網路傳輸；小米雲端只用於登入、裝置清單、金鑰與設定。電腦及攝影機必須位於同一子網路。");
        paragraph("上方「語言」可切換繁體中文與英文。拖曳選單列空白處可移動視窗，F11 切換全螢幕。");
        return;
    }
    paragraph("Sign in with your Mi account and pick the region your cameras are in. It has to be "
              "the region the Mi Home app uses: the wrong one gives an empty device list rather "
              "than an error, because Xiaomi keeps accounts in per-region shards.");
    paragraph("Then open Cameras, press Refresh from account, and add what you want to watch. "
              "This includes cameras shared with the signed-in Mi account. A dual-lens CW500 "
              "offers each of its lenses separately. The grid starts streaming as soon as a "
              "camera is added, and picks it up again by itself every time the app starts.");

    ImGui::SeparatorText(i18n::tr("Where the picture comes from"));

    paragraph("Video and sound travel straight from the camera to this PC over the local network. "
              "Xiaomi's cloud is only used to sign in, list the devices, exchange the per-session "
              "keys and read or write camera settings.");
    paragraph("That also means the PC has to be on the same subnet as the cameras: they refuse "
              "peer-to-peer connections from anywhere else, and the discovery broadcast does not "
              "cross routers. A VPN or a routed VLAN will not do.");

    ImGui::SeparatorText(i18n::tr("Around the window"));

    paragraph("There is no Windows title bar. The menu bar is the title bar, with minimize, "
              "maximize and close at its right end, and dragging the empty part of it moves the "
              "window. Everything Windows does with a normal frame still works.");
    paragraph("The window opens where it was closed. Only one copy runs at a time: starting it "
              "again brings the running one to the front rather than opening a second that would "
              "compete for the cameras.");
    paragraph("This window and the log are not trapped inside it. Drag either one by its title "
              "bar past the edge of the application and it becomes a window of its own, which can "
              "be put beside the picture or on another monitor entirely. Dragging it back inside "
              "makes it part of the application again.");
    paragraph("One that has been let out stays above the application rather than disappearing "
              "behind it when the picture is clicked, and it minimizes and comes back with it. "
              "The application underneath goes on working normally while it is open.");
}

void drawControls() {
    if (i18n::chinese) {
        ImGui::SeparatorText("即時監看");
        paragraph("Tab／Shift+Tab：切換鏡頭；F 或雙擊：放大單一鏡頭；Esc：返回多宮格；F11：全螢幕。");
        paragraph("方向鍵或按住方向按鈕：操作支援的雲台；C：顯示／隱藏控制。Alt + 左鍵拖曳：調整排列。按住右鍵：局部放大。");
        ImGui::SeparatorText("錄影及回放");
        paragraph("R：單一鏡頭錄影；Shift+R：全部畫面錄影；A：監聽或靜音；Ctrl+O：開啟本機錄影；Ctrl+S：儲存設定。");
        paragraph("本機錄影回放：空白鍵暫停／播放，左右方向鍵跳轉五秒；記憶卡回放：左右鍵切換影片片段，Shift+左右鍵跳轉十秒、空白鍵暫停／繼續（雲台版 2K Pro），Esc 返回即時畫面。");
        paragraph("F1：開啟或關閉說明。部分型號的雲台、補光燈或回放功能可能尚未支援。");
        return;
    }
    ImGui::SeparatorText("Keyboard: the live grid");

    static constexpr std::array kGridKeys{
        Binding{"Tab / Shift+Tab", "Select the next or the previous camera, wrapping around"},
        Binding{"Arrow keys", "Pan and tilt the selected camera, moving for as long as the key is "
                              "held. A lens with no motor behind it ignores them."},
        Binding{"F", "Show only the selected camera, and go back"},
        Binding{"C", "Show or hide the selected camera's on-screen controls"},
        Binding{"Esc", "Leave the single-camera view"},
        Binding{"R", "Start or stop recording the selected camera"},
        Binding{"Shift+R", "Start or stop one multi-track recording of all currently live views"},
        Binding{"A", "Listen to the selected camera, or mute it"},
    };
    bindings("##gridkeys", kGridKeys);

    aside("These keys belong to the cameras while the grid is on screen, which is why Tab walks "
          "the tiles here rather than the toolbar. They stand down while a text field has the "
          "keyboard or a dropdown is open, and they do nothing on the other screens.");

    ImGui::SeparatorText("Keyboard: recording playback");

    static constexpr std::array kPlaybackKeys{
        Binding{"Space", "Play or pause"},
        Binding{"Left / Right", "Seek backward or forward five seconds"},
        Binding{"Tab / Shift+Tab", "Select the next or previous video track"},
        Binding{"F", "Focus the selected video track, and go back"},
        Binding{"Esc", "Leave the focused-track view"},
    };
    bindings("##playbackkeys", kPlaybackKeys);

    ImGui::SeparatorText("Keyboard: the camera's SD card");

    static constexpr std::array kSdKeys{
        Binding{"Left / Right", "Play the previous or next clip"},
        Binding{"Esc", "Close the card and return to the live grid"},
    };
    bindings("##sdkeys", kSdKeys);

    ImGui::SeparatorText("Keyboard: anywhere");

    static constexpr std::array kGlobalKeys{
        Binding{"F1", "Open or close this help"},
        Binding{"F11", "Enter or leave fullscreen: the window covers the whole monitor, edge to "
                       "edge, with no menu bar. The grid or focused camera stays as it was. Esc "
                       "also leaves it."},
        Binding{"Ctrl+O", "Open a local MKV recording in the built-in player"},
        Binding{"Ctrl+S", "Save the configuration"},
        Binding{"Alt+F4", "Exit"},
        Binding{"Alt+Space", "The window menu Windows draws"},
        Binding{"Win + arrows", "Snap the window, as with any other window"},
    };
    bindings("##globalkeys", kGlobalKeys);

    aside("On the login, Cameras and Settings screens, Tab and Shift+Tab move between the fields "
          "and Space or Enter presses whatever is focused.");

    ImGui::SeparatorText("Mouse: live grid, recording playback and the SD card picture");

    static constexpr std::array kGridMouse{
        Binding{"Left click a tile", "Select that camera or recording track"},
        Binding{"Double-click a tile", "Show only that camera or track, and go back"},
        Binding{"Alt + left-drag a tile", "Change its position in the grid; the order is saved and restored"},
        Binding{"Hold the right button", "Magnify the picture around the pointer"},
        Binding{"Move while holding it", "Pan around the magnified picture"},
        Binding{"Release the right button", "Back to the whole picture"},
    };
    bindings("##gridmouse", kGridMouse);

    aside("Magnification is 2x by default. File > Configuration changes the factor, and 1.0 turns "
          "it off; the right button then only selects the tile. The same hold-to-magnify works on "
          "a camera's SD card picture.");

    ImGui::SeparatorText("Mouse: the control pad");

    static constexpr std::array kPadMouse{
        Binding{"Hold an arrow", "Repeat a pan or tilt step for as long as it is held"},
        Binding{"Alarm", "Sound the camera's own siren, or stop it"},
        Binding{"LED", "Switch the fill light on or off"},
        Binding{"Night vision", "Pick a mode: the buttons are the ones the camera offers"},
        Binding{"Record / Listen", "The same as R and A"},
    };
    bindings("##padmouse", kPadMouse);

    aside("The pad belongs to the selected tile, and is left out of a tile too small to hold it "
          "without covering the picture. A camera that does not offer one of these settings does "
          "not show its button.");

    ImGui::SeparatorText("Mouse: the window");

    static constexpr std::array kWindowMouse{
        Binding{"Drag the empty menu bar", "Move the window"},
        Binding{"Double-click it", "Maximize, or restore"},
        Binding{"Drag an edge or corner", "Resize"},
        Binding{"Rest on maximize", "The Windows 11 snap layouts flyout"},
    };
    bindings("##windowmouse", kWindowMouse);
}

void drawRecordingAndSound(App& app) {
    if (i18n::chinese) {
        ImGui::SeparatorText("本機錄影");
        paragraph("按 R 或控制面板的「錄影」開始／停止；Shift+R 可將多鏡頭及聲音錄成同步 MKV。錄影資料夾可在偏好設定變更。");
        if (ImGui::Button("開啟錄影資料夾")) app.openRecordingsFolder();
        paragraph("在「檔案 → 開啟錄影」可播放本機 MKV。");
        ImGui::SeparatorText("記憶卡回放");
        paragraph("在「檢視 → 攝影機記憶卡」選擇支援的鏡頭，再選日期、小時、影片片段。Ctrl 或 Shift 搭配滑鼠可多選，按右鍵儲存原始 MP4。");
        paragraph("下方「跳至」可直接輸入時間（例如 14:30:15，或 2026-12-24 14:30），只輸入時間時以左側選取的日期為準。");
        paragraph("雲台版 2K Pro（chuangmi.camera.021a04）可從片段中任意秒數開始播放，拖曳時間軸、「跳至」及 ±10 秒／±1 分按鈕都會精確定位到該秒前最近的關鍵影格。其他型號限制從片段開頭播放；副鏡頭可能逐段下載後播放。");
        paragraph("雲台版 2K Pro 另可暫停／繼續播放（「暫停」按鈕或空白鍵）、切換 1x／4x／16x 倍速（倍速時攝影機不傳送聲音，16x 會抽格），並會讀取攝影機的事件索引：小時欄顯示該小時的事件片段數，片段依米家的分類標示畫面變動、有人移動等類型。事件類型在目錄讀完後逐日補上，期間仍可播放。");
        paragraph("點選有事件的片段會從第一筆偵測的前 3 秒開始播放，滑鼠移到片段上可看到每筆偵測的時間與類型。下方時間軸以事件顏色標示當天每次偵測的位置；「上一個事件」「下一個事件」或 Ctrl+左右方向鍵可直接跳到前後一段偵測（相隔 30 秒以上算不同段）。");
        ImGui::SeparatorText("聲音");
        paragraph("A 或「監聽」播放選取攝影機的聲音，一次只能監聽一台。");
        return;
    }
    ImGui::SeparatorText(i18n::tr("Recording"));

    paragraph("R, or Record on the pad, writes the selected camera's stream to a Matroska file in "
              "Videos\\XiaomiViewer. Streams -> Open recordings folder goes there; File > "
              "Configuration can choose a different folder.");
    paragraph("Nothing is re-encoded: the camera's own video and audio packets go into the "
              "container as they arrive. A recording is therefore exactly what the camera sent, at "
              "its own quality, and it costs a few percent of one core rather than a GPU encoder.");
    paragraph("Record all live, or Shift+R, creates one Matroska file with a selectable video track "
              "for every view that is live when the button is pressed. A dual-lens camera contributes "
              "two video tracks but only one copy of its microphone audio. Players normally show one "
              "video and audio track at a time; this is not a mosaic or a mixed soundtrack.");
    paragraph("That track list is fixed by the Matroska header. A camera that becomes live later "
              "waits for the next global recording, while a snapshotted camera keeps its tracks "
              "through reconnect gaps. If a camera had not delivered audio before the header was "
              "written, its entry is video-only.");
    paragraph("File -> Open recording opens the built-in player. It shows every video track in a "
              "synchronised grid, can focus one track by double-clicking it, and plays one selected "
              "camera microphone at a time. The timeline seeks to the previous keyframe when the "
              "slider is released; arrow keys still jump five seconds. New recordings also show "
              "their UTC recording time converted to this PC's local time zone. Returning to the "
              "live grid reconnects the cameras.");

    paragraph("Three things follow from recording the stream rather than a re-encode of it:");
    bullet("A file can only begin on a keyframe, so recording starts a second or two after being "
           "asked. The pad says starting until it does.");
    bullet("A selected-camera recording ends its file on a dropped session and opens another after "
           "reconnection. A global recording instead keeps the fixed track and leaves a real-time "
           "gap.");
    bullet("The audio track has to be declared when the file is created, so a recording started "
           "before the camera's first audio packet arrives is video only.");
    ImGui::Dummy(ImVec2(0, 8));

    ImGui::SeparatorText("The camera's own SD card");

    paragraph("View -> Camera SD card plays what is on the card inside a camera, without Mi Home. "
              "Pick a day, an hour and a clip; the camera plays that clip and carries on through "
              "the ones after it, in real time. Tick Sound to hear it as well. Hold the right "
              "button over the picture to magnify it, the same as on the live grid. Back to live, "
              "or Escape, closes the card and returns to the live grid.");
    paragraph("Opening a card stops the live grid first, and leaving the screen brings it back. A "
              "camera serves one peer-to-peer session comfortably, and a second one would only "
              "argue with the first over the same link.");

    paragraph("A few of its habits are the camera's rules rather than this program's:");
    bullet("A clip can only be played from its own first second. Recording runs in clips of about "
           "a minute, but each begins where the last ended rather than on the minute, so their "
           "starts look arbitrary. The bar under the picture jumps to the clip covering the "
           "moment you choose; the camera then plays that clip from its beginning. Left and "
           "Right skip a whole clip.");
    bullet("A two-lens CW500 keeps a separate catalogue per lens, so Camera SD card lists both "
           "tiles and each plays its own picture. Their clips do not line up: each lens starts "
           "a new file where its own last one ended, so the same moment sits at different "
           "starts on the two lists.");
    bullet("The second lens is fetched clip by clip rather than streamed, so it pauses a moment "
           "before each minute while the file arrives. That is deliberate: the camera will "
           "stream that picture only intermittently, while it hands the file over every time.");
        bullet("The 2K Pro PTZ (chuangmi.camera.021a04) is offered as well. It offers UDP only, so "
            "the bridge reorders the RDT channel itself, and it starts playback inside a clip: on "
            "that model the bar, Go to and the step buttons land on the second asked for, and "
            "Shift+Left and Shift+Right step 10 seconds. Its request shape matches Mi Home's camera "
            "plugin and was measured against a real camera.");
        bullet("On the 2K Pro, Pause or Space holds the picture and Continue plays on from that "
            "second. 1x, 4x and 16x set the playback rate; the camera sends no sound above 1x and "
            "thins 16x towards keyframes. Its per-day event index is read after the catalogue, a day at a time, so the "
            "hour list counts the clips with a detection and each clip is labelled with what was "
            "seen -- motion, a person moving and so on -- the way Mi Home labels them.");
        bullet("A clip with detections plays from 3 seconds before the first one, and hovering it lists "
            "each detection's time and kind. The day's slider marks every detection in its kind's colour, "
            "and Previous event, Next event, Ctrl+Left and Ctrl+Right jump to the run of detections "
            "before or after the moment on screen (detections more than 30 seconds apart are separate runs).");
        bullet("The CW400, C400, C301, C701, CW500 and global CW300 are offered. The requests were recovered from "
            "published firmware for the CW400 and CW500. C400 follows the same playback path in this "
            "build but its hardware coverage is model-specific; C301 and C701 were measured against real "
            "cameras. A camera that reads the "
            "requests differently says nothing at all rather than refusing, so the rest are "
            "greyed out instead of being left blank.");
    aside("Minutes the camera marked as containing a detection are labelled event. "
          "They are still one-minute files; the mark was packed into the same number as "
          "the length, which is why they once appeared as 316-second clips. "
          "Click a clip to play it. Ctrl-click and Shift-click mark more than one. "
          "Right-click the list and choose Save to download the marked clips as the "
          "camera stored them, into the same folder as live recordings.");
    ImGui::Dummy(ImVec2(0, 8));

    ImGui::SeparatorText(i18n::tr("Listening"));

    paragraph("A, or Listen on the pad, plays the selected camera's microphone. One camera is "
              "audible at a time: pressing A on another moves the sound rather than adding to it, "
              "because several cameras at once is noise nobody can pick a sound out of.");
    paragraph("The audible tile is marked AUDIO in its footer, so it can be found without going "
              "tile to tile. The volume belongs to the Windows volume mixer, where this app "
              "appears as its own session.");
    aside("Sound is recorded whether or not anyone is listening, since it is the same packets "
          "either way. Talking back is not implemented.");
}

void drawCameras() {
    if (i18n::chinese) {
        paragraph("「管理攝影機」可更新帳號裝置、加入或移除鏡頭，以及重新連線。每台可設定畫質與傳輸方式；通常使用自動，UDP 被封鎖時可試 TCP。");
        paragraph("「攝影機設定」依型號顯示其支援的夜視、人形追蹤、變焦、錄影及儲存相關項目。未支援的項目不會顯示。");
        paragraph("畫質選單中的「測試各畫質等級」可逐一測試等級 0 到 5，量測解碼尺寸、編碼與傳輸方式；「擷取」會把原始 H.265 存到錄影資料夾的 Raw captures。擷取檔可能包含私人影像，請勿上傳，只分享複製的文字結果。");
        paragraph("格式化記憶卡將清除所有錄影，請謹慎操作。");
        return;
    }
    ImGui::SeparatorText(i18n::tr("The Cameras screen"));

    paragraph("Refresh from account lists what the account can see. Adding a camera puts a tile on "
              "the grid and starts streaming it; removing one takes the tile away and leaves the "
              "camera alone.");
    paragraph("Quality is per camera. High picks the profile that means the full resolution on "
              "that model, which is not the same number on every model. If a camera gives no "
              "picture, or a small one, on High, pick a numbered profile under Override instead.");
    paragraph("Test numbered profiles in the Quality menu to compare profiles 0 through 5 one at "
              "a time. Each test restarts only that camera's stream and reports decoded size, "
              "codec and negotiated transport. Close and restore returns to the original quality; "
              "Use saves a measured profile.");
    paragraph("Capture saves up to 10 seconds or 32 MiB of raw H.265 from a fresh stream, waiting "
              "up to 30 seconds for video to arrive. Files are kept under the recordings folder in "
              "Raw captures. The app analyzes each capture locally with FFmpeg and includes the "
              "probe and decode results in Copy results.");
    aside("A raw capture may contain private camera video. It stays on this PC; never upload the "
          ".h265 file. Share only the copied text output.");
    aside("Reported sizes come from decoded frames and may reflect incorrect H.265 SPS data.");
    aside("Transport can be forced to UDP or TCP for a network that mishandles one of them. Auto "
          "prefers UDP for HLC7; an explicit choice wins.");

    ImGui::SeparatorText(i18n::tr("The Settings screen"));

    paragraph("What is shown here is the camera's own MIoT specification: night vision, HDR, image "
              "flip, motion detection and its sensitivity, tracking, the fill light, the siren, "
              "the indicator LED, recording mode and SD card status. A camera that does not report "
              "a setting does not show it, and the (?) beside a name explains what it does.");
    paragraph("Every read and write is a round trip to Xiaomi's cloud, so the panel reads once "
              "when it is opened rather than polling, the controls are disabled while a write is "
              "in flight, and a write is followed by a read so what you see is what the camera "
              "accepted rather than what it was asked for.");
    aside("Refresh reads it all again. Actions that cannot be undone, such as formatting the SD "
          "card, ask first.");

    ImGui::SeparatorText("The grid");

    paragraph("Layout picks 1, 4 or 9 tiles, or Auto, which fits the cameras that are configured. "
              "In a fixed layout too small for the list, the cameras that do not fit are not drawn "
              "and cannot be selected; a larger layout brings them back.");
    paragraph("Each tile's footer carries its name and state, its resolution and how much has been "
              "received, REC with a timer while it is recording, and AUDIO when it is the camera "
              "being heard. A camera that drops is reconnected automatically, backing off between "
              "attempts.");
}

void drawTroubleshooting(App& app) {
    if (i18n::chinese) {
        paragraph("無法連線時，先確認攝影機在線、電腦與攝影機同一子網路，並允許 Windows 防火牆的程式通訊。");
        paragraph("裝置清單為空：確認米家地區與帳號一致，重新整理清單。");
        paragraph("雲台無法轉動：先關閉手機米家即時監看，再確認型號是否支援；必要時重新連線並收集診斷。");
        paragraph("程式紀錄與錄影資料夾可協助確認問題。");
        if (ImGui::Button("開啟錄影資料夾")) app.openRecordingsFolder();
        return;
    }
    ImGui::SeparatorText(i18n::tr("Nothing connects at all"));

    paragraph("Windows Firewall has to let this app receive UDP. Discovery and the handshake both "
              "send from an ephemeral port and get their answer from a different port on the "
              "camera, which Windows has no outbound conversation to match and therefore drops as "
              "unsolicited.");
    paragraph("Windows normally asks on the first run, and allowing it there is enough -- provided "
              "the profile allowed is the one the camera network uses. A Wi-Fi network set to "
              "Public is not covered by a rule that allows only Private. If that prompt was "
              "dismissed, Windows recorded the refusal as a block rule, and a block rule beats an "
              "allow rule added afterwards, so that one has to be deleted first.");

    ImGui::SeparatorText(i18n::tr("One camera will not connect"));

    bullet("The log tells a camera that is switched off from replies being dropped: nothing "
           "answering at all reads as nothing on the subnet answering, while a camera that has "
           "moved or is off reads as other devices answering and that one not.");
    bullet("A camera on another subnet cannot be reached, whatever the firewall says.");
    bullet("Cameras that negotiate an older transport than CS2 are rejected with a message saying "
           "so, rather than failing silently.");
    ImGui::Dummy(ImVec2(0, 8));

    ImGui::SeparatorText(i18n::tr("The camera will not move"));

    paragraph("With another session open to the same camera, the Mi Home app for instance, motor "
              "commands are accepted and then ignored. The picture keeps arriving, so this looks "
              "like broken pan and tilt rather than a camera that is busy. Closing the other "
              "viewer fixes it.");
    aside("Movement is stepwise because the camera only accepts move one step, and how far a step "
          "goes is the camera's decision: roughly 16 degrees on a CW400 against under 2 on a "
          "CW500. On a dual-lens camera only the primary lens has a motor.");

    ImGui::SeparatorText(i18n::tr("The device list is empty"));

    paragraph("Almost always the wrong region. Xiaomi keeps accounts in per-region shards and "
              "answers a query to the wrong one with an empty list rather than an error, so pick "
              "the region the Mi Home app uses and refresh again.");

    ImGui::SeparatorText(i18n::tr("Where to look"));

    paragraph("View -> Log shows what the app is doing as it happens, and the same lines are "
              "written to xiaomi-viewer.log in %APPDATA%\\XiaomiViewer, beside config.json. That "
              "log is the first thing to read when a camera will not connect, and the first thing "
              "to attach to a bug report.");
    paragraph("File -> Configuration is available from any screen. It sets the UI scale, font and "
              "font size, live-view magnification and recording folder; changes are saved in "
              "config.json and font changes apply immediately.");
    paragraph("View -> Always on top keeps the viewer above other windows. It applies immediately "
              "and is available even before signing in. It is off by default, and your "
              "choice is remembered on the next launch.");

    if (ImGui::Button(i18n::tr("Open configuration folder"), ImVec2(230, 0))) {
        ::ShellExecuteW(nullptr, L"open", AppConfig::directory().c_str(), nullptr, nullptr,
                        SW_SHOWNORMAL);
    }
    ImGui::SameLine();
    if (ImGui::Button(i18n::tr("Open recordings folder"), ImVec2(230, 0))) {
        app.openRecordingsFolder();
    }
}

void drawDiagnosticsHelp(App& app) {
    if (i18n::chinese) {
        paragraph("從「說明 → 攝影機診斷」選取要測試的攝影機。勾選記憶卡影片索引可讀取儲存通道；不會下載影音或格式化記憶卡。");
        paragraph("診斷時會暫停該攝影機串流。輸出資料不會自動上傳；分享前請檢查並移除個人資訊。");
        paragraph("提供型號、韌體版本以及診斷結果，有助於研究新攝影機的控制及回放相容性。");
        return;
    }
    ImGui::SeparatorText(i18n::tr("Collecting for an unsupported camera"));
    paragraph("Help -> Camera diagnostics opens the camera list from the signed-in Xiaomi account, "
              "including unsupported models and cameras not added to the grid. Refresh the list, "
              "select a camera and choose Collect diagnostics. The region must match Mi Home.");
    paragraph("Close Mi Home live view first. This camera's running live tiles pause during collection "
              "and resume afterwards; other cameras are left running. Stop recordings for the "
              "selected camera and close SD playback before collecting. Cancellation waits for "
              "the current network request to finish. Closing this app also requests cancellation.");
    ImGui::BeginDisabled(!app.signedIn());
    if (ImGui::Button(i18n::tr("Open camera diagnostics"))) {
        app.openCameraDiagnostics();
    }
    ImGui::EndDisabled();

    ImGui::SeparatorText(i18n::tr("Privacy and sharing"));
    paragraph("The ZIP contains model/specification data, read-only property results, transport "
              "negotiation, command/RDT observations and bounded media headers. It does not "
              "contain the configuration, account credentials, session keys or video/audio payloads. "
              "Microphone packets are requested but are not played or saved. Nothing is uploaded.");
    paragraph("SD catalogue summaries, firmware URL queries and the application log are opt-in. "
              "Storage replies can reveal recording activity and the log can describe other cameras. "
              "Automatic redaction can miss undocumented fields, free-form text or signed URLs. "
              "Review every file before sharing and use a private channel for sensitive evidence.");
    paragraph("Open bundle folder after collection, fill in owner-report.txt, and re-zip the folder "
              "to include the edits. Reports are stored under %APPDATA%\\XiaomiViewer\\Diagnostics. "
              "A partial report is useful even when the camera cannot connect.");
    ImGui::SeparatorText(i18n::tr("When more evidence is needed"));
    paragraph("This is a viewer-side capture, not a PCAP of Mi Home. A different transport, "
              "undecodable framing or a missing reply may need an official firmware image, an "
              "authorised plugin package or a focused owner-controlled phone/network capture. "
              "The packaged camera-diagnostics.md guide describes these follow-up steps. "
              "Do not send credentials or disable TLS; silence alone does not prove a command "
              "is unsupported.");
}

void drawAbout() {
    if (i18n::chinese) paragraph("以下作者、授權與技術資訊保留英文原文。");
    ImGui::SeparatorText("Xiaomi Camera Viewer");

    ImGui::Text(i18n::tr("Version %s"), XV_VERSION);
    ImGui::Text(i18n::tr("Architecture %s"), XV_ARCHITECTURE);
    ImGui::Text(i18n::tr("Commit %s"), XV_GIT_COMMIT);
    ImGui::TextColored(theme::kMuted, "Bridge %s", Bridge::instance().version().c_str());
    ImGui::TextColored(theme::kMuted, "Dear ImGui %s", ImGui::GetVersion());
    ImGui::TextLinkOpenURL("GitHub project", "https://github.com/lubos-hnanicek/xiaomi-camera-viewer");
    ImGui::Dummy(ImVec2(0, 10));

    paragraph("A native Windows viewer for Xiaomi CW400 and CW500 cameras, with provisional "
              "support for the CW300, C301, C701 and CW700S. One executable, no Docker, no WSL, no "
              "browser.");

    ImGui::SeparatorText(i18n::tr("Privacy"));

    bullet("Signing in, listing cameras and reading or writing settings go to Xiaomi's servers in "
           "the region you pick, and are handled by Xiaomi under their privacy policy.");
    bullet("Video and audio travel directly between the cameras and this PC.");
    bullet("There is no telemetry or crash reporting. By default, the app checks GitHub for a "
           "newer stable release after launch and shows an update button if one is available. "
           "This can be disabled in File -> Configuration; manual checks still work. No "
           "package is downloaded until you confirm.");
    bullet("The account token is stored on this PC only, encrypted with your Windows account key "
           "so another account cannot read it.");
    ImGui::Dummy(ImVec2(0, 10));

    ImGui::SeparatorText(i18n::tr("Credits"));

    paragraph("The Xiaomi protocol implementation is derived from go2rtc by Alexey Khit, under the "
              "MIT license. This project would not exist without that reverse-engineering work. "
              "THIRD-PARTY-NOTICES.md beside the executable lists every dependency and its "
              "license.");

    ImGui::TextLinkOpenURL("go2rtc", "https://github.com/AlexxIT/go2rtc");
    ImGui::SameLine();
    ImGui::TextColored(theme::kMuted, "|");
    ImGui::SameLine();
    ImGui::TextLinkOpenURL("Xiaomi's privacy policy", "https://privacy.mi.com/all/en_US");
    ImGui::Dummy(ImVec2(0, 10));

    aside("Not affiliated with, endorsed by, or supported by Xiaomi.");
}

} // namespace

void drawHelpWindow(App& app, bool& open, const char*& tab) {
    // Sized in text rather than in pixels, so the page holds the same number of
    // words per line on a scaled display as it does on an unscaled one. Nothing
    // about the window layout is persisted between runs, so the help also opens
    // centred over the picture rather than wherever ImGui would cascade it.
    const float unit = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetWorkCenter(), ImGuiCond_FirstUseEver,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(unit * 64.0f, unit * 48.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(unit * 34.0f, unit * 24.0f),
                                        ImVec2(FLT_MAX, FLT_MAX));

    if (!ImGui::Begin(i18n::tr("Help"), &open)) {
        ImGui::End();
        return;
    }

    // A page asked for by the menu is brought to the front once; after that the
    // window remembers whichever page was last read, which is what someone
    // pressing F1 twice in a row expects.
    const auto flagsFor = [&tab](const char* name) -> ImGuiTabItemFlags {
        return tab != nullptr && std::strcmp(tab, name) == 0 ? ImGuiTabItemFlags_SetSelected : 0;
    };

    // Each page scrolls on its own, so moving between them does not carry one
    // page's scroll position onto another.
    const auto page = [](const char* id) {
        return ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_None);
    };

    if (ImGui::BeginTabBar("##helptabs", ImGuiTabBarFlags_None)) {
        if (ImGui::BeginTabItem(i18n::tr(kHelpTabStart), nullptr, flagsFor(kHelpTabStart))) {
            if (page("##start")) {
                drawGettingStarted();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem(i18n::tr(kHelpTabControls), nullptr, flagsFor(kHelpTabControls))) {
            if (page("##controls")) {
                drawControls();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem(i18n::tr(kHelpTabRecording), nullptr, flagsFor(kHelpTabRecording))) {
            if (page("##recording")) {
                drawRecordingAndSound(app);
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem(i18n::tr(kHelpTabCameras), nullptr, flagsFor(kHelpTabCameras))) {
            if (page("##cameras")) {
                drawCameras();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem(i18n::tr(kHelpTabTrouble), nullptr, flagsFor(kHelpTabTrouble))) {
            if (page("##trouble")) {
                drawTroubleshooting(app);
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem(i18n::tr(kHelpTabDiagnostics), nullptr, flagsFor(kHelpTabDiagnostics))) {
            if (page("##diagnosticshelp")) {
                drawDiagnosticsHelp(app);
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem(i18n::tr(kHelpTabAbout), nullptr, flagsFor(kHelpTabAbout))) {
            if (page("##about")) {
                drawAbout();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    tab = nullptr;
    ImGui::End();
}

void drawProgramUpdateDialog(App& app, bool& open) {
    auto& update = app.programUpdate();
    const auto& status = update.status();
    using State = ProgramUpdate::State;
    if (!ImGui::IsPopupOpen(i18n::tr("Program update"))) {
        ImGui::OpenPopup(i18n::tr("Program update"));
    }
    const float unit = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetWorkCenter(), ImGuiCond_Appearing,
                           ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(unit * 48, unit * 30), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(unit * 48, unit * 30),
                                        ImVec2(unit * 48, unit * 30));
    if (!ImGui::BeginPopupModal(i18n::tr("Program update"), nullptr, ImGuiWindowFlags_NoResize)) {
        return;
    }
    ImGui::Text(i18n::tr("Installed version: %s (%s)"), XV_VERSION, XV_ARCHITECTURE);
    if (!status.version.empty()) {
        ImGui::Text(i18n::tr("Latest stable version: %s"), status.version.c_str());
    }
    if (status.state == State::Available) {
        ImGui::SeparatorText(i18n::tr("Changelog"));
        if (ImGui::BeginChild("##updatechangelog", ImVec2(0, unit * 17), ImGuiChildFlags_Borders)) {
            ImGui::TextWrapped("%s", status.changelog.empty() ?
                "This release has no changelog." : status.changelog.c_str());
        }
        ImGui::EndChild();
        ImGui::TextWrapped(i18n::tr("Download %s and update this application folder? The viewer will close "
                                    "and restart, stopping active recordings. Your account, settings and "
                                    "recordings are preserved."), ui::humanBytes(status.total).c_str());
        if (ImGui::Button(i18n::tr("Download and update"))) {
            update.confirm();
        }
        ImGui::SameLine();
        if (ImGui::Button(i18n::tr("Not now"))) {
            update.cancel();
            open = false;
            ImGui::CloseCurrentPopup();
        }
    } else if (status.state == State::Checking || status.state == State::Downloading ||
               status.state == State::Ready || status.state == State::Installing) {
        ImGui::TextWrapped("%s", status.step.c_str());
        const float progress = status.state == State::Checking || status.total == 0 ?
            -static_cast<float>(ImGui::GetTime()) :
            static_cast<float>(static_cast<double>(status.downloaded) / static_cast<double>(status.total));
        ImGui::ProgressBar(progress, ImVec2(-1, 0));
        if (status.state != State::Checking) {
            ImGui::Text("%s / %s", ui::humanBytes(status.downloaded).c_str(),
                        ui::humanBytes(status.total).c_str());
        }
        ImGui::BeginDisabled(status.state == State::Installing);
        if (ImGui::Button(i18n::tr("Cancel"))) {
            update.cancel();
            open = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
    } else {
        if (status.state == State::Failed) {
            ImGui::PushStyleColor(ImGuiCol_Text, theme::kFailed);
            ImGui::TextWrapped("%s", status.error.c_str());
            ImGui::PopStyleColor();
        } else {
            ImGui::TextWrapped("%s", status.step.c_str());
        }
        if (ImGui::Button(i18n::tr("Close"))) {
            open = false;
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::EndPopup();
}

} // namespace xv
