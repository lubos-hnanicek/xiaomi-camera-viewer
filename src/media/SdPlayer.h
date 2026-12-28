#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "bridge/Bridge.h"
#include "config/Config.h"
#include "media/AudioDecoder.h"
#include "media/AudioPlayer.h"
#include "media/VideoDecoder.h"
#include "render/VideoFrameTexture.h"

struct AVFrame;

namespace xv {

// One recording on the camera's card.
//
// The start is the whole of a clip's identity. Clips begin at whatever second
// the one before them ended rather than on the minute, so a start cannot be
// computed from a wall clock -- only read from the camera's catalogue -- and
// asking to play any other instant is refused.
// What a camera detected in a clip, as its event index numbers it. Mi Home's
// camera plugin uses the same values. kSdKindNone means no detection is known;
// kSdKindPlain is one whose kind the camera did not say.
inline constexpr int32_t kSdKindNone = -2;
inline constexpr int32_t kSdKindPlain = -1;
inline constexpr int32_t kSdKindMotion = 0;     // picture changed
inline constexpr int32_t kSdKindPerson = 1;     // a person moved
inline constexpr int32_t kSdKindCat = 2;
inline constexpr int32_t kSdKindDog = 3;
inline constexpr int32_t kSdKindFace = 4;
inline constexpr int32_t kSdKindKnownFace = 5;
inline constexpr int32_t kSdKindBabyCry = 7;
inline constexpr int32_t kSdKindCalling = 8;
inline constexpr int32_t kSdKindAbnormalSound = 9;
inline constexpr int32_t kSdKindLoudSound = 13;
// Named only by the cloud's alarm event list, which Mi Home ranks above every
// kind the cameras number; kept clear of the firmware's values.
inline constexpr int32_t kSdKindVehicle = 100;
inline constexpr int32_t kSdKindNonMotor = 101;

struct SdClip {
    int64_t start = 0; // Unix seconds
    int32_t duration = 0;
    // True when the camera marked this minute as containing a detection. The
    // mark is packed into the index's length word, not a longer file.
    bool event = false;
    // The most telling detection inside the clip, from the event index, on
    // the cameras that keep one; kSdKindNone otherwise.
    int32_t kind = kSdKindNone;

    [[nodiscard]] int64_t end() const { return start + duration; }
    // Whether anything was detected in it, by either index.
    [[nodiscard]] bool hasEvent() const { return event || kind != kSdKindNone; }
};

// One detection from the event index: the second it happened and its kind.
struct SdEvent {
    int64_t at = 0; // Unix seconds
    int32_t kind = kSdKindPlain;
};

// Detections closer together than this belong to one run -- one person
// walking through, say -- which is what jumping between events steps over.
inline constexpr int64_t kSdEventRunGap = 30;

enum class SdState {
    Idle,
    Connecting,
    Loading, // connected, fetching the catalogue
    Ready,   // catalogue in hand, showing the live picture
    Playing,
    Paused,  // a recording held on its last picture
    Failed,
};

// SdPlayer plays the footage on a camera's SD card.
//
// The camera streams the recording over the same socket as the live picture,
// in real time, and the only handle on it is the catalogue of clip start
// times. That is what the CW400 and the CW500's main lens do.
//
// A CW500's second lens keeps its own catalogue, under storage channel 10, and
// is played by downloading each clip over RDT and decoding it here. Streaming
// that channel works only intermittently; the file transfer does not, so the
// second tile takes the slower path and gets the same controls.
//
// What it adds is knowing where in time the picture is. Streamed playback
// restarts its timestamps at zero for every clip, and the moment on screen is
// the catalogue start plus that offset.
class SdPlayer {
public:
    struct Status {
        SdState state = SdState::Idle;
        std::string message;
        // Set when something went wrong that the user has to know about. Kept
        // apart from message, which is ordinary progress.
        std::string error;

        size_t clips = 0;
        // What the card covers, as Unix seconds, both zero when unknown.
        int64_t oldest = 0;
        int64_t newest = 0;

        // The moment the picture on screen was recorded, or zero while the live
        // picture is showing.
        int64_t position = 0;
        // The moment that was asked for, which is where the clip containing it
        // began rather than the instant itself.
        int64_t requested = 0;

        int width = 0;
        int height = 0;
        uint64_t framesDecoded = 0;
        bool audible = false;
        // True while a clip is being played from a downloaded file rather than
        // streamed. Unused: the CW500's second picture cannot be opened locally.
        bool filePlayback = false;

        // Progress of a right-click Save. saveTotal is zero when nothing has
        // been asked for; saveDone catches up as each file lands.
        size_t saveTotal = 0;
        size_t saveDone = 0;
        std::string saveMessage;
    };

    SdPlayer() = default;
    ~SdPlayer();

    SdPlayer(const SdPlayer&) = delete;
    SdPlayer& operator=(const SdPlayer&) = delete;

    // Opens a session with the camera and fetches its catalogue. Returns at
    // once; watch status() for progress.
    void open(D3D11Context& gpu, CameraConfig camera, AccountConfig account);
    void close();

    [[nodiscard]] bool running() const { return running_.load(std::memory_order_acquire); }
    [[nodiscard]] const CameraConfig& camera() const { return camera_; }

    // The catalogue, oldest first. Empty until the state reaches Ready. Copied
    // rather than borrowed: it is read every frame by the UI thread and rebuilt
    // by another, and a fortnight of clips is a few hundred kilobytes.
    [[nodiscard]] std::vector<SdClip> clips() const;
    [[nodiscard]] size_t clipCount() const;

    // Counts updates to the clips' event kinds, which arrive a day at a time
    // after the catalogue. The clips themselves, and their order, stay put.
    [[nodiscard]] uint64_t eventsVersion() const {
        return eventsVersion_.load(std::memory_order_acquire);
    }

    // Counts catalogues, so a view can tell whether the one it arranged into
    // days and hours is still the one in hand. A count of clips would not do:
    // two cameras can hold the same number of them.
    [[nodiscard]] uint64_t catalogueVersion() const {
        return catalogueVersion_.load(std::memory_order_acquire);
    }

    // Plays from the clip covering this instant, and on through the clips that
    // follow it. Nothing happens if no clip covers it. On a camera that
    // seeksInClip() the picture starts at the keyframe before the instant;
    // elsewhere it starts at the clip's beginning.
    void play(int64_t instant);
    void stop();

    // Whether play() lands on the second asked for rather than on the start of
    // the clip covering it, which is what makes relative seeking worth offering.
    // A clip fetched as a file, as a second lens's is, plays from its start
    // whatever the model's streamed playback can do.
    [[nodiscard]] bool seeksInClip() const {
        return !usesFilePlayback() && sdPlaybackQuirks(camera_.model).seeksInClip;
    }

    // Whether 4x and 16x are offered. They are rates of the model's streamed
    // playback, which a clip fetched as a file does not go through.
    [[nodiscard]] bool fastSpeeds() const {
        return !usesFilePlayback() && sdPlaybackQuirks(camera_.model).fastSpeeds;
    }

    // Plays from this many seconds after (or before, when negative) the moment
    // on screen. Returns the instant asked for, or zero if nothing is playing.
    int64_t seekBy(int64_t seconds);

    // Holds the recording on its last picture, and carries on from that moment.
    // Only on a camera that seeksInClip(): the camera has no resume, so going
    // on is a new request from the paused second.
    void pause();
    void resume();
    void togglePause();

    // The playback rate: 1, or 4 and 16 on a camera whose quirks offer them.
    // Changing it while playing asks again from the moment on screen.
    void setSpeed(int speed);
    [[nodiscard]] int speed() const { return speed_.load(std::memory_order_acquire); }

    // Plays the clip before or after the one now on screen (or the one last
    // asked for). Returns the start that was asked for, or zero if there is
    // nowhere to go.
    int64_t skipClip(int delta);

    // Detections from the event index between from and to (inclusive), oldest
    // first. Empty on a camera without one, or before its days are read.
    [[nodiscard]] std::vector<SdEvent> events(int64_t from, int64_t to) const;
    // The first detection in from..to, or zero.
    [[nodiscard]] int64_t firstEvent(int64_t from, int64_t to) const;
    // Where the next run of detections after `at` starts, or the run before
    // it, or zero if there is none. A run that began only moments before `at`
    // counts as the current one, so going back from it reaches the one before.
    [[nodiscard]] int64_t nextEventRun(int64_t at) const;
    [[nodiscard]] int64_t previousEventRun(int64_t at) const;

    // Downloads these clips as the camera stored them (MP4) into directory.
    // Returns at once; watch status().saveMessage for progress. The clips come
    // from this tile's own channel, so a second lens saves its own picture.
    void saveClips(std::vector<SdClip> clips, std::filesystem::path directory);

    // Render-thread side, exactly as StreamWorker's.
    bool present(D3D11Context& gpu, VideoFrameTexture& texture);
    [[nodiscard]] Status status() const;

    void listen(AudioPlayer* speaker);
    void mute();
    [[nodiscard]] bool listening() const {
        return speaker_.load(std::memory_order_acquire) != nullptr;
    }

private:
    struct FileJob {
        std::filesystem::path path;
        SdClip clip;
        size_t index = 0;
    };

    void run(D3D11Context* gpu);
    void commandLoop();
    void fileLoop();
    void saveLoop();
    void saveOne(const SdClip& clip, const std::filesystem::path& directory);

    bool openSession();
    void closeSession();
    // Opens a new session after one has died and carries on where the picture
    // was. False when the camera cannot be reached again.
    bool reconnect();
    [[nodiscard]] std::string sessionEndReason();
    void loadCatalogue();
    void loadEventDay(const std::string& day);
    void requestPlay(int64_t instant, bool keepPicture);

    void onFrame(const uint8_t* data, const XmbFrame& meta, VideoDecoder& decoder,
                 D3D11Context& gpu);
    void onDecodedFrame(const AVFrame* frame);
    void serviceAudio(const uint8_t* data, const XmbFrame& meta);

    // Works out where in time a frame belongs, from the timestamp the camera
    // gave it and the clip boundaries crossed so far. True when the camera has
    // jumped to a different recording (or back to live), which is when the
    // decoder has to be flushed: it cannot continue a GOP across that.
    bool trackPosition(const XmbFrame& meta);

    void setState(SdState state, const std::string& message);
    void setError(const std::string& error);
    void invalidatePicture();

    [[nodiscard]] bool usesFilePlayback() const;
    [[nodiscard]] uint32_t fileChannel() const;
    [[nodiscard]] bool commandInterrupted();
    bool fetchRecordingFile(const SdClip& clip, uint32_t channel, std::filesystem::path& path,
                           std::string& error);
    bool enqueueClip(size_t index, bool reportError);
    void runFilePlayback(int64_t instant);
    void abortFilePlayback();
    void clearFileQueue();
    void playFile(const FileJob& job);

    [[nodiscard]] Bridge::Stream stream() const;

    CameraConfig camera_;
    AccountConfig account_;
    D3D11Context* gpu_ = nullptr;

    std::thread thread_;
    std::thread commandThread_;
    std::thread fileThread_;
    std::thread saveThread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stopping_{false};

    mutable std::mutex statusMutex_;
    Status status_;

    mutable std::mutex clipsMutex_;
    std::vector<SdClip> clips_;
    // Every detection read so far, oldest first; guarded by clipsMutex_.
    std::vector<SdEvent> events_;

    std::mutex frameMutex_;
    AVFrame* pendingFrame_ = nullptr;

    mutable std::mutex streamMutex_;
    Bridge::Stream stream_ = nullptr;

    // Requests for the command thread. Sending playback commands takes a round
    // trip to the camera and the reader thread is blocked waiting for frames,
    // so neither of them can be the thread that asks.
    std::mutex commandMutex_;
    std::condition_variable commandSignal_;
    bool catalogueWanted_ = true;
    // Zero means nothing pending, negative means stop.
    int64_t playWanted_ = 0;
    bool pauseWanted_ = false;
    // Local days, YYYYMMDD, whose event index is still to be read, newest
    // first. Read one at a time between commands so playback is not held up.
    std::deque<std::string> eventDays_;

    // Downloaded clips, played on fileThread_ so the reader can stay blocked
    // in the live socket. Kept for the path that would fetch a second CW500
    // picture; that fetch is refused by the camera, so the thread is not
    // started for any tile this build offers.
    std::mutex fileMutex_;
    std::condition_variable fileSignal_;
    std::deque<FileJob> fileQueue_;
    std::atomic<bool> filePlaying_{false};
    std::atomic<bool> fileAbort_{false};
    std::atomic<bool> fileBusy_{false};
    std::atomic<bool> dropPicture_{false};
    AudioDecoder fileAudioDecoder_;

    // Which clip is on screen, as an index into clips_, and the timestamp of the
    // last frame. Touched only by the reader thread.
    size_t currentClip_ = 0;
    int64_t lastPts_ = -1;
    // Set when a playback request has been accepted but its first frame has not
    // arrived. The camera marks the switch by restarting its timestamps, and
    // that first restart means "playback began" rather than "a clip ended".
    std::atomic<bool> awaitingFirstFrame_{false};
    std::atomic<int64_t> playingFrom_{0};
    // When the camera accepted the pending request, in steady-clock
    // milliseconds, or zero. Starting inside a clip can put the first recorded
    // timestamp right next to the one before it, so a request that has been
    // answered for a while ends the wait at the next keyframe even without a
    // jump to mark the switch.
    std::atomic<int64_t> playAnsweredMs_{0};

    std::atomic<uint64_t> catalogueVersion_{0};
    std::atomic<uint64_t> eventsVersion_{0};
    std::atomic<int> speed_{1};

    std::atomic<AudioPlayer*> speaker_{nullptr};
    AudioDecoder audioDecoder_;

    std::mutex saveMutex_;
    std::condition_variable saveSignal_;
    std::deque<SdClip> saveQueue_;
    std::filesystem::path saveDirectory_;
};

} // namespace xv
