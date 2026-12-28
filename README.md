# Xiaomi Camera Viewer

A native Windows application for watching and controlling Xiaomi CW400 and CW500
cameras, with provisional support for the CW501D, CW300, C301, C701, CW700S and
the IMILAB EC6 Dual Pro.
One executable, no Docker, no WSL, no browser.

Video travels straight from the camera to your PC over the local network.
Xiaomi's cloud is used only to sign in, list your devices, exchange the
per-session encryption keys, and read or write camera settings.

![Four cameras in the automatic grid](docs/screenshot.jpg)

Four cameras in the automatic grid, with the control pad on the selected tile.
The pictures in the tiles are stand-ins rather than real camera output.

## Downloads

Download the latest application package for your Windows architecture:

- [x64 application package](https://github.com/lubos-hnanicek/xiaomi-camera-viewer/releases/latest/download/XiaomiViewer-win-x64.zip)
- [ARM64 application package](https://github.com/lubos-hnanicek/xiaomi-camera-viewer/releases/latest/download/XiaomiViewer-win-arm64.zip)

These links contain the application package only. Matching symbol archives are
attached separately to each release for debugging.

### Updating

Open **Help -> Check for updates** to check GitHub for a newer stable
release. The confirmation dialog shows its changelog and download size. No
application package is downloaded until you choose **Download and update**.
By default, the app also checks once after launch. When a newer stable release is
available, an **Update available** button appears in the main menu bar and opens
the same confirmation dialog. This startup check can be disabled in
**File -> Configuration** with **Check for updates after launch**; manual checks
through **Help** remain available.

The dialog shows download progress and supports cancellation before installation.
The package is checked against GitHub's SHA-256 digest, and its version and
architecture are validated. The standalone updater executable replaces the files
and requests administrator approval only when the current application folder
is not writable. The viewer then closes and the updater restarts it. Active
recordings stop cleanly; your account, configuration
and recordings are preserved. Unrelated files in the application folder are left
alone. If replacement or restart fails, the helper attempts to restore the
original files and reports the error. Failed updates retain their temporary
files and backups for recovery.

The startup check is silent and contacts GitHub only to read release metadata.
Windows PowerShell, included with Windows, performs the update; no developer
tools are needed. Administrator approval is requested only when the application
folder is not writable.

## Features

- Live view of several cameras at once, in a 1x1, 1x2, 2x1, 2x2, 3x3 or
  automatic grid
- Hardware HEVC and H.264 decoding through Direct3D 11 video acceleration
- Pan and tilt with a hold-to-move pad
- Listening to a camera's microphone, one camera at a time
- Recording to Matroska (`.mkv`) files, picture and sound both remuxed rather
  than re-encoded, so a recording is the camera's own stream at its own quality
  and costs no CPU
- Global recording into one synchronized multi-track MKV, plus a built-in player
  that shows every video track in a grid and plays one selected microphone
- Camera settings selected from model-specific MIoT tables: night vision, HDR,
  image flip, motion detection and sensitivity, tracking, fill light, siren,
  indicator LED, recording mode and SD card status
- Playback of the footage on a camera's own SD card, browsed by day, hour and
  clip, on the CW400, C400, C301, C701, global CW300, 2K Pro PTZ, both lenses
  of the CW500 and the EC6 Dual Pro; on the 2K Pro PTZ also seeking inside a clip, pause, 1x/4x/16x
  playback and Mi Home's event labels
- Both lenses of a dual-lens CW500, CW501D or EC6 Dual Pro as independent tiles
  over one camera session
- Automatic reconnection with backoff when a camera drops the session
- Sign-in handles captchas and two-step verification; the resulting token is
  stored encrypted with your Windows account key
- An English or Traditional Chinese (Taiwan) interface, switched from the
  Language menu

Out of scope for now: two-way audio. Talking back needs an encoder and the
return channel worked out; listening does not, and is implemented.

Playback from the camera's SD card was out of scope for a long time, and the
reasoning was wrong. MISS names a playback request and response (0x10D, 0x10E),
no payload for either is documented, no public implementation sends one, and a
CW400 and a CW500 answered fourteen candidate payloads with complete silence.
Since the cameras never reject anything, a wrong payload and an unsupported
command looked identical, which left nothing to search against.

What broke the deadlock was reading the firmware instead of guessing at it.
IMILAB, who make these boards for Xiaomi, publish their images; the handler for
0x10D is in there, and it names every field it insists on. The silence was a
request missing a field, not a camera refusing to discuss playback -- the
firmware abandons a request it cannot parse without answering, so an incomplete
request and an unsupported command really do look the same from outside.

Two discoveries followed from that. A playback request is answered only for a
clip's exact first second, which is why every earlier candidate would have
failed even with the right fields: those instants are arbitrary and are written
down in only one place. That place is the second discovery -- a catalogue of
every clip on the card, which the camera sends over RDT, the file-transfer
channel this bridge had never opened. Channel 1 had looked idle because it
answers only what it recognises, and it wants its own framing rather than a MISS
command.

`scripts/probe-rdt.ps1` and `scripts/probe-playback.ps1` are the experiments that
worked it out, kept because they are how the next model will be worked out.
`scripts/probe-sdcard.ps1` is the different thing: it exercises the finished API
against a camera, and is the check that what was learnt survived into the code.

## Requirements

- Windows 10 1809 or newer, x64 or ARM64
- A GPU supporting Direct3D 11 feature level 11.0 with video acceleration.
  Any Intel, AMD or NVIDIA GPU from roughly 2014 onward qualifies.
- Cameras on the same local network as the PC. Xiaomi cameras refuse
  connections from another subnet, so a VPN or a routed VLAN will not work.
- A Mi account, with the correct server region for your cameras
- Windows Firewall has to let the app receive UDP, or nothing will connect. See
  [Windows Firewall](#windows-firewall).

## Getting started

Run `XiaomiViewer.exe`, sign in with your Mi account, and pick your region. The
region must match the one the Mi Home app uses; the wrong one produces an empty
device list rather than an error, because Xiaomi shards accounts by region.

Then open **Cameras**, press **Refresh from account**, and add the cameras you
want. This includes cameras shared with the signed-in Mi account. A dual-lens
CW500 offers both lenses separately. The grid starts streaming as soon as a
camera is added.

Click a tile to select it, or walk through them with `Tab` and `Shift+Tab`.
Double-click a tile, or press `F`, to focus a single camera; `Esc` goes back. The
grid order can be changed by holding `Alt` and dragging a tile with the left
mouse button. The order is saved in `%APPDATA%\XiaomiViewer\config.json` and
restored when the app starts. The
arrow keys pan and tilt the selected camera, holding the movement for as long as
the key is down, `R` starts or stops recording it, and `A` listens to it. Hold
the right mouse button over live video to magnify it, then move the mouse while
holding to pan around the image. The default is 2x; **File -> Configuration**
changes the factor, and `1.0` disables magnification. While the live grid is on
screen these keys belong to the cameras,
so Tab does not walk the toolbar there the way it does on the other screens.
`F11` goes fullscreen: the window covers the whole monitor, edge to edge, with
no menu bar. What it shows is unchanged, so the grid stays a grid and a focused
camera stays focused, and `F` still switches between the two. `Esc` or `F11`
again leaves fullscreen.

All of this is in the app as well. **Help -> Contents**, or `F1`, opens a window
with every key and mouse button it answers to, what recording and listening do,
and what to check when a camera will not connect.

The focused tile gets a control pad in its bottom-left corner. Its arrows pan and
tilt, and they are left out for a lens with no motor behind it, which the fixed
second lens of a CW500 is. Under them are the three settings worth reaching
without leaving the picture -- the audible alarm, the fill light (the `LED`
button) and night vision -- and a camera that does not offer one of them does not
show it. Everything else lives in the settings panel.

## Listening

`Listen` on the pad, or `A`, plays the selected camera's microphone. One camera
is audible at a time: pressing `A` on another moves the sound rather than adding
to it, because four cameras at once is noise nobody can pick a sound out of. The
audible tile is marked `AUDIO` in its footer, so it can be found without going
tile to tile, and the level belongs to the Windows volume mixer, where the app
appears as its own session.

Every session asks the camera for audio whether or not anyone is listening,
which is what makes the button instant: it costs a few kilobytes a second next
to the video's megabits, and the alternative is renegotiating the session on
every press. Only the camera being listened to is decoded, so a muted grid costs
nothing at all. `audio: false` for a camera in the configuration file turns the
request off for a model that dislikes being asked; the pad then says the camera
is not sending any audio.

The cameras tested here send Opus at 16 kHz, mono. G.711 and raw PCM are
handled too, since MISS names them, but no camera has been seen to use them.
`scripts/probe-audio.ps1` reports what a camera actually sends, which is how
that was settled and how a model that sends something else would be found.

## Helping support another camera

Sign in, close Mi Home live view, and open **Help -> Camera diagnostics**. Refresh
the account list and select any camera, including an unsupported model that has
never been added to the grid. Choose **Collect diagnostics**. The selected
camera's live tiles pause during collection and resume afterwards; other cameras
keep running. Stop this camera's recordings and close SD playback first.

The dialog shows progress, supports cancellation, and opens the completed bundle
folder and owner report. App-launched reports are saved under
`%APPDATA%\XiaomiViewer\Diagnostics`. No console or developer tools are needed.

The package also includes `collect-camera-diagnostics.ps1` for standalone use.
Close the viewer before running it from PowerShell in the unpacked folder:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\collect-camera-diagnostics.ps1
```

Choose the camera when prompted. Standalone runs put a reviewable folder and ZIP
on your Desktop. Both workflows include model/specification data, read-only property results,
transport negotiation, command replies, RDT observations and media headers. It
also keeps partial results when a camera cannot connect. No developer tools,
administrator rights, camera credentials or manual configuration edits are
needed. The app saves its current configuration automatically before launching
the collector; standalone runs leave the existing configuration unchanged.
The execution-policy override applies only to this PowerShell process.

Fill in the folder's `owner-report.txt`, inspect the files for personal data,
and re-zip the folder before sharing. Account tokens, session keys and media
payloads are excluded; nothing is uploaded automatically. SD catalogue
inspection, viewer logs and firmware URL discovery are opt-in.

See [the camera diagnostics guide](docs/camera-diagnostics.md) for options,
privacy limits, and the next steps when Mi Home/plugin or firmware evidence is
needed. A report helps establish what is missing; it cannot guarantee support
for a different transport or substitute for every hardware experiment.

## Windows Firewall

The app must be allowed to receive UDP. Without that, no camera connects.

Discovery and the CS2 handshake both work the same way: a UDP socket on an
ephemeral local port sends to the camera and to the directed broadcast of its
subnet on port 32108, and the camera answers from a different port than the one
it was asked on. Windows has no outbound conversation to match those replies
against, so it treats them as unsolicited and drops them. The media session may
then run over TCP, but the handshake that negotiates it never does, so the rule
is needed either way.

Windows normally asks on the first run, and allowing it there is enough --
provided the profile it is allowed on is the one the camera network uses. A
Wi-Fi network set to Public is not covered by a rule that allows only Private.
If that prompt was dismissed, Windows records the refusal as a block rule, and a
block rule beats an allow rule added afterwards, so that one has to go before a
new rule will help.

To create the rule by hand, in PowerShell as administrator, with the path
pointing at wherever the executable was unpacked:

```powershell
New-NetFirewallRule -DisplayName "Xiaomi Camera Viewer" -Direction Inbound `
    -Program "C:\Apps\XiaomiViewer\XiaomiViewer.exe" `
    -Protocol UDP -Action Allow -Profile Private,Domain
```

The rule matches the program rather than a port, because the port the app
listens on is a different one every run.

The log separates this from a camera that is not there. When replies are being
dropped nothing arrives at all, which reads `nothing on the subnet answered`. A
camera that is switched off or has moved reads `the camera did not answer,
though N datagram(s) arrived from other devices on the subnet`, because those
other devices' replies did get through.

## Recording

`Record` on the pad, or `R`, writes the focused camera's stream to
`Videos\XiaomiViewer\<camera> <date> <time>.mkv`. **Streams -> Open recordings
folder** goes there, and **File -> Configuration** can choose a different
recording folder.

Nothing is re-encoded: the camera's own H.265 or H.264 access units are put into
a Matroska container as they arrive, and its audio packets go into a second
track beside them, untouched in the same way. A recording is therefore
pixel-identical to what the camera sent, at whatever bitrate and frame rate it
chose, and it costs a few percent of one core rather than a GPU encoder. Sound
is recorded whether or not anyone is listening at the time, since it is the same
packets either way.

`Record all live`, or `Shift+R`, creates one synchronized MKV with one video
track per live view and one audio track per physical camera. The track list is
fixed when recording starts; reconnecting cameras keep their tracks and leave a
real-time gap, while cameras that become live later wait for the next recording.

**File -> Open recording**, or `Ctrl+O`, opens local MKV recordings in the
built-in player. Every video track is shown in a synchronized grid; double-click
a tile or press `F` to focus it. The audio menu plays one camera microphone at a
time or mutes sound. New recordings store their UTC start time, which the player
shows in the PC's current local time zone as playback moves. `Space` pauses, the
arrow keys seek five seconds, and returning to the live grid reconnects the
cameras.

Three consequences of recording the stream rather than a re-encode of it. A file
can only begin on a keyframe, so recording starts within a second or two of
being asked rather than instantly; the pad says `starting` until it does. A
session that drops ends its file and the reconnection opens a new one, because
two sessions do not share a timeline. And the audio track has to be declared
when the file is created, so a recording started before the camera has sent its
first audio packet -- a second or so after connecting -- is video only.

## Playing a camera's SD card

**View -> Camera SD card** picks a camera and plays what is on the card inside
it, without Mi Home. Choose a day, an hour and a clip; the camera plays that clip
and then runs on through the ones after it, in real time. **Back to live**, or
Escape, closes the card and returns to the live grid. Sound plays too if you tick
the box. Hold the right mouse button over the picture to magnify it, the same
way as on the live grid.

The bar under the picture seeks within the selected day. The camera will only
start at a clip's first second, so the thumb jumps to the clip covering that
moment. Left and Right skip a whole clip.

Click a clip to play it. Ctrl-click and Shift-click mark more than one.
Right-click the clip list and choose **Save** to download the marked files as
the camera stored them (MP4) into the recordings folder.

Opening a card stops the live grid first. A camera serves one peer-to-peer
session comfortably and a second one only argues with the first over the same
link, so the grid comes back when you leave the screen.

Two things about the footage are worth knowing, because they are the camera's
rules rather than this program's:

- **A clip can only be played from its own first second.** The camera records in
  clips of about a minute, but it starts each one where the last ended rather
  than on the minute, so their start times look arbitrary. Asking for a round
  minute, or for any instant inside a clip that is not its first, is answered
  "not found" by a camera that plainly holds the footage. The clip list and the
  seek bar both name those catalogue starts: dragging the bar plays the clip
  covering that moment, from its beginning. The 2K Pro PTZ is the exception,
  described below.
- **The catalogue is the whole card.** A fortnight of continuous recording is
  around twenty thousand clips, which the camera hands over in a second or two
  as one table. It is read once when the screen opens. A dual-lens CW500 keeps
  one such catalogue *per lens*, and the two do not line up: each lens starts a
  new file where its own last one ended, so out of some twenty thousand clips
  only about thirteen hundred starts are shared. Each tile browses its own list.
- **The second lens arrives as files, not as a stream.** The main lens is
  streamed in real time; the second is downloaded a clip at a time and decoded
  here, so it pauses for a moment before each minute. That is the camera's
  doing rather than a preference: it will stream that picture only
  intermittently, while it hands the file over every time.

The CW400, C400 (`chuangmi.camera.039a04`), C301 (`mxiang.camera.c301`),
C701 (`chuangmi.camera.079ae2`), CW500 and global/EU CW300
(`mxiang.camera.moc006`) are offered. The requests
were recovered from IMILAB's published firmware for the CW400 and CW500 boards;
C400 follows the same playback path in this build, but its hardware coverage is
model-specific. A model that reads the requests differently does not fail
politely: it says nothing at all. The CW300 was added after
`scripts/probe-sdcard.ps1` showed a real one answering the same requests: a
catalogue of about ten thousand clips in under a second, and `filefound`
followed by frames at real-time rate. Other cameras are listed but greyed out
rather than being allowed to sit on an empty screen.

The C301 and C701 needed no protocol change at all, only their model ids. A
real C301 returned a 3,971-clip index in the same 8-byte records, answered
`0x10D` with `filefound` for an exact clip start, and streamed that clip at
1.05x real time. Its original files download over RDT at 1.1–2.3 MB/s, which
for the 4–8 MB minutes it records is 10–23x real time: a minute of footage
arrives in three to six seconds. A C701 answered identically with 10,460 clips
(seven days of continuous recording, 60-second files) and 4K files of 2.5–11 MB.
Its transfer reaches 2.4–3.7 MB/s, 20–77x real time, even though its 3840x2160
HEVC picture is larger; a transfer still finishes in one to three seconds.
Both send HEVC with Opus audio, and every downloaded file decoded end to end
without an error.

The 2K Pro PTZ (`chuangmi.camera.021a04`) needed a little more, and gives more
back. It answers the punch over UDP only, so the RDT channel that carries the
catalogue is reordered by the bridge, and its playback request has to say
`autoswitchtolive` 0: the same request with 1 draws no answer at all. In
exchange it honours `offset`, the seconds into a clip to start from, landing on
the keyframe at or before that second. On this model the bar, **Go to** (a time
such as `14:30:15` or `2026-12-24 14:30`) and the -1 min, -10 s, +10 s and
+1 min buttons play from the second asked for, and Shift+Left and Shift+Right
step 10 seconds. **Pause** or Space stops the media and **Continue** asks for
playback again at the paused second. 1x, 4x and 16x set the rate; the camera
sends no sound above 1x and thins 16x towards keyframes, and silently ignores
2x and 8x. Its zero-timestamp stop leaves the session silent, so **Back to
live** stops media and starts it again instead, the way Mi Home does.

It also keeps a per-day event index, read over RDT command 11 after the
catalogue, a day at a time. The hour list counts the clips with a detection and
each clip is labelled with the most important thing seen in it, using Mi Home's
names, priority and colours: motion, a person moving, a pet, a face, a baby
crying, an abnormal sound and so on. The index records far more detections than
the event flag in the catalogue does: one real camera returned a catalogue of
more than 26,000 clips and, for a single day, 492 detections. The request shapes
match Mi Home's camera plugin.

C301 files are consistently four bytes short of the size their final `mdat`
declares. FFmpeg decodes them completely, so the missing bytes appear to be
padding rather than lost footage; C701 files have no such shortfall.
`scripts/probe-sdcard.ps1 -Mode download` is the measurement for both.

## Window and configuration

Only one copy runs at a time in the current Windows session. Launching it again brings the
running one to the front rather than starting a second, which would compete with
the first for the cameras.

There is no Windows title bar: the menu bar is the title bar, with minimize,
maximize and close drawn at its right end. Dragging the empty part of it moves
the window and double-clicking maximizes, and everything Windows does with a
normal frame still works — the resize edges, Aero Snap, Win+arrow, Alt+Space,
and the Windows 11 snap layouts flyout when the mouse rests on maximize.

The window opens where it was closed, maximized if it was left maximized. A
saved position is dropped in favour of the default when less than half of the
window would land on a monitor, so unplugging the screen it was on does not
leave it somewhere it cannot be dragged back from.

The help and the log are floating windows that need not stay inside the
application: dragging one by its title bar past the edge of the window gives it a
window of its own, which can sit beside the picture or on another monitor.
Dragging it back inside puts it back. A window that has been let out is owned by
the main one, so it stays above it instead of being buried by a click on the
video, and it minimizes and restores along with it, without blocking anything
underneath the way a dialog would.

Settings and the log live under the **View** menu. **File -> Configuration**
opens the application preferences from any screen. It lets you set UI scale,
choose a font and size, change live-view magnification, and choose the recording
folder. Changes are saved to `%APPDATA%\XiaomiViewer\config.json`; font changes
apply immediately. The configuration file is next to a log file that is worth
reading first if a camera will not connect.

**View -> Always on top** keeps the viewer above other windows. The checkable
menu item applies immediately and is available even before signing in. It is
off by default, and your choice is restored on the next launch.

The Windows font selector uses installed system and per-user TrueType fonts and
displays their friendly names. ProggyClean uses Dear ImGui's embedded 13-pixel
bitmap font and keeps its fixed size.

## Building

You need Visual Studio 2026 with the C++ toolset, plus Go and a mingw-w64
toolchain for the protocol bridge. The default x64 build uses WinLibs:

```powershell
winget install --id GoLang.Go
winget install --id BrechtSanders.WinLibs.POSIX.UCRT
```

Then:

```powershell
.\scripts\fetch-deps.ps1     # Dear ImGui, nlohmann/json, ProggyVector, FFmpeg
.\scripts\build.ps1          # configure and build everything
.\scripts\build.ps1 -Package # ...and write a redistributable zip to dist\
```

For an ARM64 build, install the bridge toolchain from an MSYS2 CLANG64 shell.
The build uses the x64-hosted Clang driver with the ARM64 sysroot, so the
CLANGARM64 shell's compiler alone is not sufficient on an x64 Windows host:

```powershell
pacman -S mingw-w64-clang-aarch64-toolchain mingw-w64-clang-x86_64-clang mingw-w64-clang-x86_64-llvm-tools
```

If MSYS2 is not installed under `%LOCALAPPDATA%\msys2`, point the build at its
installation directory before building:

```powershell
$env:MSYS2_LOCATION = 'C:\msys64'
```

Then select the target explicitly:

```powershell
.\scripts\fetch-deps.ps1 -Architecture arm64
.\scripts\build.ps1 -Architecture arm64 -Package
```

The two targets use separate dependency, build and package directories. Release
archives are named `win-x64` and `win-arm64`.

`build.ps1` finds Visual Studio itself and uses its bundled CMake and Ninja, so
no developer command prompt is needed. It selects the first `cl.exe` in the
developer environment's PATH, keeping ARM64 and x64 toolsets separate. The Go
bridge is built as a dependency of the executable, so a plain `cmake --build`
also works from the IDE.

If a Visual Studio update removes the previously used compiler, `build.ps1`
automatically refreshes CMake's cache and compiler metadata. Existing build
outputs are retained.

Tests:

```powershell
cd bridge; go test ./...          # protocol and dispatch logic
.\scripts\test-bridge-abi.ps1     # the C ABI, against the real DLL
.\scripts\check-metadata.ps1      # version resources, which signing depends on
.\scripts\build.ps1 -TestsOnly    # the four native CTest targets
```

Native tests keep assertions enabled in every configuration, including
RelWithDebInfo and Release.

The version in the `project()` call in `CMakeLists.txt` is the only place a
version is written by hand. The executable's version resource, the application
manifest, the bridge DLL and the names of the zips are all derived from it, so
bumping it is the whole of a version bump.

### Releases

Published releases are built by the
[release workflow](.github/workflows/release.yml), not on a developer machine.
The project binaries are unsigned, so Windows may show an unknown-publisher or
SmartScreen warning when they are first run.

To cut a release, bump `VERSION` in `CMakeLists.txt`, commit it, and push a
matching tag such as `v0.4.0`. The workflow builds and tests that exact source,
uploads the package and symbols, and creates a GitHub release. It initially
creates the release as a draft while uploading the assets, then publishes it.

## How it works

```
XiaomiViewer.exe (MSVC)                     xmbridge.dll (Go)
  Dear ImGui + D3D11  ──── C ABI, JSON ────►  Mi cloud: login, devices, MIoT
  libavcodec HEVC     ◄─── access units ────  MISS protocol over CS2 P2P
  D3D11 video processor                              │
                                                     ▼
                                              camera on the LAN
```

The split exists because the hard part of talking to these cameras is not the
video, it is Xiaomi's account request signing, the Curve25519 key exchange and
the CS2 transport. [go2rtc](https://github.com/AlexxIT/go2rtc) already implements
all of that correctly in about 50 KB of Go, so that code is vendored into a
C-ABI DLL rather than hand-ported. When upstream fixes a protocol change, the
fix can be pulled in as a diff. `bridge/NOTICE.md` records exactly what was
taken and what was changed.

The application above it does UI, decode and render only. Decoding goes through
libavcodec's D3D11VA path rather than Media Foundation, whose HEVC decoder needs
a paid extension from the Microsoft Store. Decoded surfaces stay on the GPU: the
video processor converts them to RGB and scales them without a trip through
system memory.

The control plane is a single JSON-in, JSON-out entry point, so adding features
does not churn the ABI. Video frames get dedicated functions and stay in the
Annex-B form the camera sends, which is exactly what libavcodec's parser wants,
so nothing rewrites bitstreams anywhere along the path.

## Discovery

The CS2 handshake starts with a "LAN search" datagram on UDP 32108. go2rtc sends
it only to the camera's address, but the CW400 family ignores that and answers
only the subnet broadcast, which is why those cameras time out under go2rtc with
nothing at all coming back.

This app therefore sends the search to both the camera and the directed
broadcast of whichever local subnet contains it, and accepts the reply only from
the camera it asked for. Cameras answer from a random high port, not from 32108.

IPv4 destinations use an IPv4 socket, and transient probe-send failures do not
stop handshake retries. Established UDP and TCP sessions send periodic
keepalives even during gaps in media traffic. Closing a session notifies the
camera before closing the socket, so its streaming slot can be released promptly.

Saved camera addresses are not used as connection targets: a DHCP lease can
change without anyone changing the network settings. Each new stream connection
refreshes the camera's cloud device entry and first tries an authenticated
connection to its current address. A successful connection does not require a
separate broadcast discovery step. If the address is missing, 0.0.0.0, or the
CS2 transport connection fails, the app broadcasts the discovery packet and
retries once at the responding camera's address. Cloud and authentication errors
do not trigger rediscovery. Failures are reported rather than falling back to
an old saved address.

Two facts identify it there, because either one alone fails on some network. One
is the address the cloud holds now, which is what the camera itself last
reported and is usually current even when the saved copy is not. The other is
the MAC from the device list, matched against the neighbour table, which is what
covers a camera the cloud has never had an address for. A MAC match needs the
camera's own frames to reach the PC, so it fails behind a repeater or mesh node
that answers ARP with an address of its own; the cloud's address covers that
case, and the search accepts whichever answers first.

## Stream quality

Xiaomi's numeric quality profiles mean different things on different models, and
"High" picks the right one per model. The mapping was measured rather than
guessed:

| Model | Profile 1 | Profile 2 | Profile 3 |
| --- | --- | --- | --- |
| CW400 `isa.camera.hlc8a` | 640x360 | connects, sends nothing | 2560x1440 |
| CW500 `isa.camera.500dh` | 640x360 | 640x360 | 2560x1440 |
| CW300 global/EU `mxiang.camera.moc006` | 848x480 | 848x480 | 2560x1440 |

If a camera not in the table gives no picture or a small one on **High**, pick a
numbered profile under **Override** in the Cameras view. The **Test numbered
profiles...** action in the Quality menu guides through profiles 0-5 one at a
time, reporting decoded sizes, codec and negotiated transport. Tests are
temporary unless **Use** is chosen for a measured result; **Close and restore**
returns to the original quality. Reported dimensions come from decoded frames
and may reflect incorrect H.265 SPS data.

Each profile also has a **Capture** action for a raw H.265 probe. It starts a
fresh stream, waits up to 30 seconds for video, then saves up to 10 seconds or
32 MiB of unchanged video access units under
`<recording folder>\Raw captures`. The app automatically analyzes each capture
locally with FFmpeg and includes probe and decode results in **Copy results**.
Raw captures can contain private camera video and stay on this PC. Never upload
the `.h265` file; share only the copied text output.

`scripts/probe-quality.ps1` can also sweep profiles and compare transports. For
the HLC7, the script finds the camera in the local XiaomiViewer config by model,
so the user does not need to know its DID. If multiple HLC7 cameras are
configured, it prompts for one by name. Compare profiles 2 and 3 over automatic,
UDP and TCP:

```powershell
.\scripts\probe-quality.ps1 -Qualities @('2','3') `
    -Transports @('auto','udp','tcp') -SecondsPerRun 30 -CooldownSeconds 90
```

The report includes the negotiated transport and both output and decoder-surface
sizes, including later changes. It reads viewer logs only; it does not capture
the video payload or inspect the H.265 SPS, so a stable 640x360 result cannot
distinguish a real SD stream from incorrect SPS dimensions. The script disables
audio when the config supports it, backs up and restores the config and existing
log, and waits between sessions so the camera can recover. Use `-ViewerPath` to
point to an installed build; otherwise it uses the local RelWithDebInfo build.

## Experimental CW300 support

The Chinese `mxiang.camera.moc001` and global/EU `mxiang.camera.moc006` CW300
variants are recognised. Their published specifications describe a
single-channel 2560x1440 camera using H.265 and Opus over MISS, and a working
[go2rtc CW300 deployment](https://github.com/justi/xiaomi-cw300-unifi) uses the
normal profile 2.

A hardware sweep against a real global/EU CW300 (`scripts/probe-quality.ps1`,
every profile 0 through 5) found that profiles 0-2 -- including profile 2, the
external deployment's default and what this viewer used to select for
**High** -- give only 848x480. Profiles 3 and 5 give the full 2560x1440 over
the ordinary `cs2+tcp` transport, and profile 4 gives that same 2560x1440 but
negotiates `cs2+udp` instead, which is worth knowing if a network only lets
one of the two through. The viewer now selects profile 3 for **High** on that
model, the same relationship as the CW400 and CW500. The China variant has not
had its own sweep and keeps the old default until it does; the numbered
overrides remain available either way.

The settings panel uses separate MIoT maps transcribed from the
[moc001](https://home.miot-spec.com/spec/mxiang.camera.moc001) and
[moc006](https://home.miot-spec.com/spec/mxiang.camera.moc006) specifications.
This matters because several CW300 property numbers mean something different on
the CW400/CW500 map, and the two CW300 regions even use different property
numbers for AI detection.

Live video and audio are now confirmed against a real global/EU CW300: H.265
at 2560x1440 on profile 3, Opus audio, and a session that holds up over the
same TCP keepalive the CW400 and CW500 rely on. Pan and tilt are still less
certain. The control pad sends the same encrypted MISS `0x112`
`{"operation":N}` steps verified on the CW400 and CW500, but there is no public
CW300 capture confirming that payload, and no hardware run here has exercised
it yet. `scripts/probe-ptz.ps1` is the acceptance test for that. The China
variant has had none of this run against it yet.

## Experimental CW700S support

The global/EU CW700S is recognised as `isa.camera.700sa`. Xiaomi's
[product specification](https://www.mi.com/global/product/xiaomi-outdoor-camera-cw700s/specs/)
documents 2560x1440 H.265 video, and go2rtc's
[camera compatibility list](https://github.com/AlexxIT/go2rtc/issues/1982)
identifies the model as using CS2. The viewer keeps the ordinary MISS profile 2
for **High** until a hardware sweep establishes the numeric profile map; every
number remains available under **Override**.

The settings panel has a dedicated map transcribed from the
[700sa MIoT specification](https://home.miot-spec.com/spec/isa.camera.700sa).
It includes the model's six night-vision modes, detection and tracking,
supplementary light, siren, recording, storage and pan-and-tilt properties
without showing the unrelated CW500-only lens switches.

CW700S contains wide-angle and telephoto sensors, but Xiaomi documents them as
one [hybrid-zoom view](https://www.mi.com/my/support/faq/details/KA-491388/)
that switches focal length along a zoom axis. No public capture shows two
independently selectable MISS channels, so the viewer deliberately offers one
tile and does not reuse the CW500 packet-tag demultiplexer. The zoom-axis command
itself is not implemented because its MISS payload is not public.

No CW700S has been tested with this project yet. Streaming, audio profile, pan
and tilt, presets and quality selection still need the same hardware acceptance
passes used for the other models: `scripts/probe-quality.ps1`,
`scripts/probe-audio.ps1`, `scripts/probe-ptz.ps1` and
`scripts/probe-presets.ps1`.

## IMILAB EC6 Dual Pro

The EC6 Dual Pro (`chuangmi.camera.068ac1`) has a pan-tilt lens, which records
on SD channel 0, and a fixed lens, which records on channel 10. Mi Home's plugin
for it (1018838) belongs to the 2K Pro PTZ's family. It turns the pan-tilt lens
with the same `0x112` payload, and plays one lens from the card with
`autoswitchtolive` 0, `offset`, `speed` and `avchannelmerge` 1.

The viewer opens the pan-tilt lens. It offers pan and tilt, SD playback from
channel 0 over TCP, and profile 3 for **High**, which is what the plugin uses
for the top quality and gives 2880x1620. Its settings come from a table
transcribed from the public
[068ac1 specification](https://home.miot-spec.com/spec/chuangmi.camera.068ac1),
with a power switch for each lens. A user confirmed pan and tilt, the
resolution, the settings and SD playback on a camera (issue #19).

The fixed lens is offered as **Add lens 2**, the way the CW500's second lens is:
both tiles share one session, the plugin's `videoquality2` asks for the fixed
lens's picture, and its SD playback downloads each clip from channel 10. The
same user confirmed both tiles at 2880x1620, pan and tilt with both open, and
the fixed lens's playback. Pausing the pan-tilt lens's playback while the fixed
lens is open holds the picture in the bridge, since stopping the camera's media
would stop the other tile too.

Like Mi Home, the viewer reads the EC6 Dual Pro's detections from the cloud's
alarm event list. Each names its lens, so each tile marks its own, in Mi Home's
colours for a person, a vehicle, a non-motor vehicle and plain motion. The
events and the held pause have not been tested on a camera yet.

## Dual-lens sessions

The CW500 accepts both `videoquality` and `videoquality2` in one video-start
command. It then interleaves both HEVC feeds on the same media channel, and the
bridge has to say which picture each packet belongs to before either tile
decodes it.

The camera answers that itself. Two bits of the flags word in every media header
stay with a lens for as long as it streams and differ between the two, so the
bridge learns the tag of the lens that is already streaming, enables the
combined stream when the second lens joins, and from then on sends each packet
to the tile whose tag it carries. Nothing is inferred, so no packet can land on
the wrong tile.

Only those two bits are compared, because a third one nearby follows the
encoding rather than the lens: it is set for the 2560x1440 profiles and clear
for the 640x360 substream. Overriding one tile's quality would otherwise make
that lens stop matching itself.

This used to be inferred from the sequence counters instead, on the reasoning
that each lens's counter advances by one while the other is thousands away. It was
right for almost every packet and wrong for a handful a minute, and a single
misrouted keyframe leaves the wrong lens on screen until the next real one,
which is what "the tiles are swapped, sometimes" turned out to be.
`scripts/probe-lens-id.ps1` is the measurement: it captures each lens alone to
establish which tag belongs to which, then checks that a combined session puts
nothing but that lens's packets on its tile.

The UI therefore still sees two independent stream handles and can decode or
record each lens separately, while the camera sees only one peer-to-peer
connection. This matters because Xiaomi dual-lens cameras allow only two live
viewers: using two connections for the Windows tiles left no slot for Xiaomi
Home. `scripts/probe-dual-session.ps1` captures the raw interleaving, and
`scripts/verify-lenses.ps1` checks both decoded tiles against the shared remote
endpoint.

The Xiaomi Smart Camera C500 Dual (`mxiang.camera.c500os`) is provisionally
routed through this same path. Its MIoT `Camera Index` entries describe Alexa
and Google streaming services; they do not establish how local CS2 selects its
video feeds. The dual-feed media headers still need hardware acceptance on this
model.

Dual-lens extends to the card, but not at the channel number the live stream
uses. Both a MISS playback (`0x10D`) and an RDT file fetch (command 1) look the
timestamp up in the requested *storage* channel's index, and the two numbering
schemes are not the same: the second lens streams as channel 1 and records to
channel 10.

That is stated plainly in the firmware. `init_mi_local_storage` creates exactly
two recording pipelines, `mi_local_storage_create(v_chn, a_chn)` as `(0, 4)` and
`(10, 14)`, and gates them on the NVM keys `power_ptz` and `power_no_ptz` -- the
motorised main lens and the fixed second one. Channel 1 is a slot the camera
never allocates, so its index is empty; asking for it returns no bytes, which
for a long time was read here as "the camera will not open that picture" rather
than as "we asked for a channel that does not exist". Channel 10's index is a
full fortnight, twenty thousand clips, exactly like channel 0's.

The second lens is fetched as files rather than streamed. `0x10D` does accept
it -- the camera answers `filefound` with `vchn: 10` -- but not dependably:
four attempts against a CW500 gave one clean play, one `filefound` that then
sent no frames, one unanswered request and one dropped session. RDT command 1
answered every time with a complete MP4, so that is the path the second tile
takes. View -> Camera SD card lists both tiles.

Getting the playback request itself right matters as much as the channel. The
firmware has two parsers for `0x10D`: without a `channel` key it reads
`starttime`, `endtime`, `offset` and `speed` as plain numbers, and with one it
requires all five to be arrays, walked together by index, every element an
integer. It abandons the request at the first element that is not, without
replying. This project used to array only `channel`, which is why naming a lens
produced silence -- the same silence an unsupported command produces, which is
what made the limitation look like the camera's.

## Pan and tilt

The camera is pointed over the same peer-to-peer connection the video arrives on,
with MISS command `0x112`. Nothing documents its payload and go2rtc never sends
the command, so the shape was found by trying candidates against a camera and
watching where the lens ended up. What these models accept is
`{"operation":N}`, where 1 and 2 pan and 3 and 4 tilt. The
`{"direction":"left","speed":5}` form that other third-party projects send is
accepted silently and does nothing at all.

One command moves one fixed step and the motor stops on its own, so there is no
stop command and holding a direction simply repeats the step. The camera reports
where it ended up in its reply, which is how the mapping from each arrow to each
motor was checked rather than assumed.

The 2K Pro PTZ and the EC6 Dual Pro's pan-tilt lens take the same payload. The
2K Pro PTZ turns about 2 degrees per step. Holding
a direction repeats the step every 200 ms on that model, the rate Mi Home uses,
which pans it at about 10 degrees a second; other models repeat every 300 ms.

`scripts/probe-ptz.ps1` does all of this against a live camera: `-Mode step`
checks that every arrow moves the axis it claims, and the other modes are there
for working out a model that does not respond to the payload above.

## Known limitations

- **A camera that is switched off cannot be found.** Discovery covers a camera
  that moved, or that the cloud has no address for, but not one that is not on
  the network. The log tells the two apart: it says so explicitly when other
  devices answer the broadcast and the camera being opened does not.
- **Only cameras on the same subnet work.** Xiaomi cameras refuse peer-to-peer
  connections from another subnet, and the discovery broadcast does not cross
  routers either. A VPN or a routed VLAN will not do.
- **Pan and tilt moves in steps, not smoothly.** The camera only accepts "move
  one step", so holding a direction repeats that step. How far one step goes is
  the camera's decision and differs a lot between models: roughly 16 degrees on
  a CW400 against under 2 on a CW500.
- **Another client can take the motor.** With a second session open to the same
  camera, from the Mi Home app for instance, motor commands are accepted and then
  ignored. The picture keeps arriving, so this looks like broken pan and tilt
  rather than a camera that is busy. The app will not run twice for the same
  reason: launching it again brings the running copy to the front instead.
- **CW300 support is provisional.** Stream and audio are confirmed against a
  real global/EU CW300; its motor controls have not been exercised against
  hardware here, and the China variant has had no hardware run of any kind.
- **CW700S support is provisional.** Its model id, transport, codec and settings
  layout come from public sources, but its stream, audio, quality and motor
  controls have not been exercised against hardware here. The viewer exposes
  its hybrid-zoom camera as one tile and cannot select the telephoto sensor yet.
- **C302 pan and tilt are provisional.** Xiaomi identifies
  `xiaomi.camera.c302o` as the C302, whose product specifications describe a
  motorized pan axis. The viewer exposes the existing MISS `0x112` controls for
  it, but that command has not been verified against C302 hardware.
- **SD card playback cannot pause, and cannot seek inside a clip, except on the
  2K Pro PTZ.** The camera streams a recording in real time. The bar under the
  picture and the arrow keys jump to another clip's start; playing from a moment
  part-way through a clip still means playing that clip from its beginning.
- **SD card playback is limited to the CW400, C400, C301, C701, the CW500, the
  global CW300, the 2K Pro PTZ and the EC6 Dual Pro.** The
  requests came from the CW400 and CW500 boards' firmware, and the CW300, C301,
  C701, 2K Pro PTZ and EC6 Dual Pro's pan-tilt lens were confirmed by
  running them against real hardware. C400 (`chuangmi.camera.039a04`) is
  included by the current build, but its hardware coverage is model-specific.
  The China CW300 (`moc001`) and other models are greyed out in the menu rather
  than offered and left blank.
- **C301 downloads may be limited by the camera rather than the link.** Its RDT
  transfer measured 1.1–2.3 MB/s on the one local network tested, well below
  what that link can carry. Whether the cap is firmware, SD-card read speed or
  RDT pacing has not been established. A C701 reached 2.4–3.7 MB/s on the same
  link, which makes a C301-specific limit likely. Playback is streamed at real
  time and cannot go faster.
- **A CW500's second lens plays from downloaded files, so it is not instant.**
  The camera streams that picture only intermittently; it sends the file every
  time. Each minute is fetched before it plays, and the next is fetched while
  the current one runs, so the wait is at the start rather than between clips.
- Cameras negotiating a transport other than CS2 (older TUTK-based models) are
  rejected with a clear message rather than silently failing.
- Audio is mono, and playing it is one-way. There is no talkback.

## Privacy

This program transfers information to networked systems only as needed to do what
it was asked to do, and only to systems you choose:

- Signing in, listing your cameras and reading or writing camera settings go to
  **Xiaomi's servers**, in the region you select. Your Mi account credentials and
  your camera data are handled by Xiaomi under
  [their privacy policy](https://privacy.mi.com/all/en_US), not by this project.
- Video and audio travel **directly between your cameras and your PC** over the
  local network.
- There is no telemetry or crash reporting. By default, the app contacts GitHub
  after launch to check for a newer stable release; this check can be disabled
  in **File -> Configuration**. Only release metadata is requested, and the
  application package is downloaded from GitHub after you explicitly confirm.
- Your account token is stored on your PC only, encrypted with DPAPI so that it
  cannot be read by another Windows account. Recordings are written where you tell
  the app to write them and are never uploaded.

## Credits and licensing

The Xiaomi protocol implementation is derived from
[go2rtc](https://github.com/AlexxIT/go2rtc) by Alexey Khit, under the MIT
license. This project would not exist without that reverse-engineering work.

See [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) for the full list of
dependencies and their licenses.

This project is not affiliated with, endorsed by, or supported by Xiaomi.
