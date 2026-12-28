cmake_minimum_required(VERSION 3.25)

project(XiaomiViewer
    VERSION 0.7.13
    DESCRIPTION "Native Windows viewer and controller for Xiaomi cameras"
    LANGUAGES CXX RC)

if(NOT WIN32)
    message(FATAL_ERROR "XiaomiViewer targets Windows only.")
endif()

set(XV_ARCHITECTURE "x64" CACHE STRING "Target architecture (x64 or arm64)")
set_property(CACHE XV_ARCHITECTURE PROPERTY STRINGS x64 arm64)
if(XV_ARCHITECTURE STREQUAL "x64")
    set(XV_PROCESSOR_ARCHITECTURE "amd64")
elseif(XV_ARCHITECTURE STREQUAL "arm64")
    set(XV_PROCESSOR_ARCHITECTURE "arm64")
else()
    message(FATAL_ERROR "XV_ARCHITECTURE must be x64 or arm64, got '${XV_ARCHITECTURE}'.")
endif()

set(XV_GIT_COMMIT "unknown")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${CMAKE_SOURCE_DIR}" rev-parse HEAD
        OUTPUT_VARIABLE XV_GIT_COMMIT
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE XV_GIT_RESULT)
    if(NOT XV_GIT_RESULT EQUAL 0 OR NOT XV_GIT_COMMIT MATCHES "^[0-9a-fA-F]+$")
        set(XV_GIT_COMMIT "unknown")
    endif()
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT, because the app ships as a zip that is unpacked and run: a missing
# or too-old Visual C++ redistributable would otherwise stop it starting, and
# the toolset is new enough that "some redistributable is installed" is not
# enough. Safe because no CRT object crosses a module boundary -- the bridge ABI
# passes only caller-owned buffers, and FFmpeg memory is always released through
# FFmpeg's own allocators -- so the private heap is never shared.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# --- Version and publisher metadata -----------------------------------------
# Keep the project version above as the only hand-written version in the tree,
# and feed it to the executable, manifest and Go bridge so Explorer and crash
# reports identify every binary in a release consistently.
set(XV_PRODUCT_NAME "Xiaomi Camera Viewer")
set(XV_PUBLISHER "Xiaomi Camera Viewer contributors")
set(XV_COPYRIGHT "Copyright (c) 2026 ${XV_PUBLISHER}")
set(XV_VERSION_FULL "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}.0")

set(GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(VERSION_HEADER "${GENERATED_DIR}/app/Version.h")
set(APP_MANIFEST "${GENERATED_DIR}/app.manifest")

set(BRIDGE_VERSION_RC "${GENERATED_DIR}/xmbridge.rc")

configure_file(cmake/Version.h.in "${VERSION_HEADER}" @ONLY)
configure_file(src/app/app.manifest.in "${APP_MANIFEST}" @ONLY)
configure_file(bridge/versioninfo.rc.in "${BRIDGE_VERSION_RC}" @ONLY)

set(THIRD_PARTY "${CMAKE_CURRENT_SOURCE_DIR}/third_party")
set(FFMPEG_DIR "${THIRD_PARTY}/ffmpeg/${XV_ARCHITECTURE}")
set(UI_FONT_VECTOR_FILE "${THIRD_PARTY}/proggyvector/ProggyVector-Regular.ttf")

if(NOT EXISTS "${THIRD_PARTY}/imgui/imgui.h")
    message(FATAL_ERROR "Dependencies are missing. Run scripts/fetch-deps.ps1 first.")
endif()
if(NOT EXISTS "${FFMPEG_DIR}/include/libavcodec/avcodec.h")
    message(FATAL_ERROR "FFmpeg is missing. Run scripts/fetch-deps.ps1 first.")
endif()
if(NOT EXISTS "${UI_FONT_VECTOR_FILE}")
    message(FATAL_ERROR "ProggyVector is missing. Run scripts/fetch-deps.ps1 first.")
endif()

# --- Dear ImGui -------------------------------------------------------------
add_library(imgui STATIC
    "${THIRD_PARTY}/imgui/imgui.cpp"
    "${THIRD_PARTY}/imgui/imgui_draw.cpp"
    "${THIRD_PARTY}/imgui/imgui_tables.cpp"
    "${THIRD_PARTY}/imgui/imgui_widgets.cpp"
    "${THIRD_PARTY}/imgui/backends/imgui_impl_win32.cpp"
    "${THIRD_PARTY}/imgui/backends/imgui_impl_dx11.cpp")

target_include_directories(imgui SYSTEM PUBLIC
    "${THIRD_PARTY}/imgui"
    "${THIRD_PARTY}/imgui/backends")

target_compile_definitions(imgui PUBLIC
    IMGUI_DISABLE_OBSOLETE_FUNCTIONS
    UNICODE _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX)

target_link_libraries(imgui PUBLIC d3d11 dxgi d3dcompiler dwmapi)

# --- FFmpeg (prebuilt LGPL shared) ------------------------------------------
add_library(ffmpeg INTERFACE)
target_include_directories(ffmpeg SYSTEM INTERFACE "${FFMPEG_DIR}/include")
target_link_libraries(ffmpeg INTERFACE
    "${FFMPEG_DIR}/lib/avcodec.lib"
    "${FFMPEG_DIR}/lib/avformat.lib"  # the Matroska muxer, for recording
    "${FFMPEG_DIR}/lib/avutil.lib"
    "${FFMPEG_DIR}/lib/swresample.lib")

# --- nlohmann/json ----------------------------------------------------------
add_library(nlohmann_json INTERFACE)
target_include_directories(nlohmann_json SYSTEM INTERFACE "${THIRD_PARTY}")

# --- Go bridge DLL ----------------------------------------------------------
# cgo cannot use MSVC, so the bridge is built by its own script with mingw-w64
# and consumed here as a prebuilt import library.
set(BRIDGE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/bridge")
if(XV_ARCHITECTURE STREQUAL "x64")
    set(BRIDGE_OUT "${CMAKE_CURRENT_SOURCE_DIR}/build/bridge")
else()
    set(BRIDGE_OUT "${CMAKE_CURRENT_SOURCE_DIR}/build/bridge-arm64")
endif()
set(BRIDGE_DLL "${BRIDGE_OUT}/xmbridge.dll")

# Every Go source is a dependency, not just the cgo entry point: listing only
# bridge.go silently skips the rebuild when the protocol code underneath changes.
file(GLOB_RECURSE BRIDGE_SOURCES CONFIGURE_DEPENDS "${BRIDGE_DIR}/*.go")
list(APPEND BRIDGE_SOURCES
    "${BRIDGE_DIR}/go.mod"
    "${BRIDGE_VERSION_RC}"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/xmbridge_types.h")

add_custom_command(
    OUTPUT "${BRIDGE_DLL}"
    COMMAND powershell -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/build-bridge.ps1"
            -OutputDir "${BRIDGE_OUT}"
            -Version "${PROJECT_VERSION}"
            -VersionInfoRc "${BRIDGE_VERSION_RC}"
            -Architecture "${XV_ARCHITECTURE}"
    WORKING_DIRECTORY "${BRIDGE_DIR}"
    DEPENDS ${BRIDGE_SOURCES}
    COMMENT "Building Go bridge DLL (xmbridge.dll)"
    VERBATIM)

add_custom_target(bridge DEPENDS "${BRIDGE_DLL}")

# --- Application ------------------------------------------------------------
add_executable(XiaomiViewer WIN32
    src/main.cpp
    src/app/App.cpp
    src/app/CameraDiagnostics.cpp
    src/app/Frameless.cpp
    src/app/Log.cpp
    src/app/ProgramUpdate.cpp
    src/app/SingleInstance.cpp
    src/app/Theme.cpp
    src/bridge/Bridge.cpp
    src/cloud/Miot.cpp
    src/config/Config.cpp
    src/media/AudioDecoder.cpp
    src/media/AudioFormat.cpp
    src/media/AudioPlayer.cpp
    src/media/GlobalRecorder.cpp
    src/media/MatroskaMuxer.cpp
    src/media/RawVideoCapture.cpp
    src/media/RawVideoAnalysis.cpp
    src/media/RecordingPlayer.cpp
    src/media/Recorder.cpp
    src/media/SdPlayer.cpp
    src/media/StreamWorker.cpp
    src/media/VideoDecoder.cpp
    src/render/D3D11Context.cpp
    src/render/VideoFrameTexture.cpp
    src/ui/CamerasView.cpp
    src/ui/ConfigurationDialog.cpp
    src/ui/DiagnosticsView.cpp
    src/ui/GridView.cpp
    src/ui/HelpView.cpp
    src/ui/LoginView.cpp
    src/ui/PlaybackView.cpp
    src/ui/PtzOverlay.cpp
    src/ui/SdCardView.cpp
    src/ui/SettingsView.cpp
    src/updater/ProgramInstaller.cpp
    src/util/Encoding.cpp
    src/util/FileDialog.cpp
    "${APP_MANIFEST}"
    src/app/app.rc)

add_dependencies(XiaomiViewer bridge)

add_executable(XiaomiViewerUpdater WIN32
    src/updater/Updater.cpp
    src/updater/ProgramInstaller.cpp
    src/updater/updater.rc)
target_include_directories(XiaomiViewerUpdater PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${GENERATED_DIR}")
target_link_libraries(XiaomiViewerUpdater PRIVATE shell32)
target_compile_definitions(XiaomiViewerUpdater PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
    target_compile_options(XiaomiViewerUpdater PRIVATE /W4 /permissive- /EHsc /utf-8)
    target_link_options(XiaomiViewerUpdater PRIVATE /SUBSYSTEM:WINDOWS)
endif()
add_dependencies(XiaomiViewer XiaomiViewerUpdater)

# rc.exe cannot report what a script pulled in, so the icon and the generated
# version header have to be named as dependencies by hand, or a regenerated icon
# and a bumped version never reach the executable.
set_source_files_properties(src/app/app.rc PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/app/XiaomiViewer.ico;${VERSION_HEADER}")
set_source_files_properties(src/updater/updater.rc PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/app/XiaomiViewer.ico;${VERSION_HEADER}")

target_include_directories(XiaomiViewer PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${GENERATED_DIR}")

target_link_libraries(XiaomiViewer PRIVATE
    imgui
    ffmpeg
    nlohmann_json
    crypt32        # DPAPI, for the account token at rest
    advapi32       # Windows font catalog registry
    windowscodecs  # WIC, to decode the sign-in captcha
    ole32          # WASAPI, to play the camera's audio
    shlwapi
    shell32)

target_compile_definitions(XiaomiViewer PRIVATE
    UNICODE _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX)

if(MSVC)
    # No /MP here: Ninja already runs one cl.exe per source, and adding /MP on
    # top multiplies the process count.
    # /external:W0 keeps /W4 meaningful: FFmpeg's headers alone emit dozens of
    # conversion warnings that would otherwise bury our own.
    target_compile_options(XiaomiViewer PRIVATE /W4 /permissive- /EHsc /utf-8 /external:W0)
    target_compile_options(imgui PRIVATE /utf-8 /external:W0)
    # The app is a windowed process but keeps a console attach path for -console.
    target_link_options(XiaomiViewer PRIVATE /SUBSYSTEM:WINDOWS)
endif()

# --- Runtime layout ---------------------------------------------------------
# Everything the exe needs at runtime lands next to it so the build directory is
# directly runnable and can be zipped as-is.
#
# Two copies, because each rebuild path misses the other:
# POST_BUILD fires when the exe relinks, including `cmake --build --target
# XiaomiViewer`. stage_runtime fires when only the Go DLL changed, which
# POST_BUILD would skip. Without both, the app loads a stale xmbridge.dll and
# every new stream command looks like "unknown".
add_custom_command(TARGET XiaomiViewer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:XiaomiViewerUpdater>" "$<TARGET_FILE_DIR:XiaomiViewer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${BRIDGE_DLL}" "$<TARGET_FILE_DIR:XiaomiViewer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${UI_FONT_VECTOR_FILE}" "$<TARGET_FILE_DIR:XiaomiViewer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/collect-camera-diagnostics.ps1" "$<TARGET_FILE_DIR:XiaomiViewer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/update-program.ps1" "$<TARGET_FILE_DIR:XiaomiViewer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/camera-diagnostics.md" "$<TARGET_FILE_DIR:XiaomiViewer>"
    COMMENT "Staging runtime dependencies next to XiaomiViewer")

set(STAGE_COMMANDS
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:XiaomiViewerUpdater>" "$<TARGET_FILE_DIR:XiaomiViewer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${BRIDGE_DLL}" "$<TARGET_FILE_DIR:XiaomiViewer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${UI_FONT_VECTOR_FILE}" "$<TARGET_FILE_DIR:XiaomiViewer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/collect-camera-diagnostics.ps1" "$<TARGET_FILE_DIR:XiaomiViewer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/update-program.ps1" "$<TARGET_FILE_DIR:XiaomiViewer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/camera-diagnostics.md" "$<TARGET_FILE_DIR:XiaomiViewer>")

foreach(dll avcodec-63 avformat-63 avutil-61 swresample-7)
    list(APPEND STAGE_COMMANDS
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${FFMPEG_DIR}/bin/${dll}.dll" "$<TARGET_FILE_DIR:XiaomiViewer>")
endforeach()

add_custom_target(stage_runtime ALL
    ${STAGE_COMMANDS}
    DEPENDS "${BRIDGE_DLL}" "${UI_FONT_VECTOR_FILE}"
        XiaomiViewerUpdater
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/collect-camera-diagnostics.ps1"
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/update-program.ps1"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/camera-diagnostics.md"
    COMMENT "Staging runtime dependencies")

add_dependencies(stage_runtime XiaomiViewer)

# --- Hardware-independent tests --------------------------------------------
include(CTest)
if(BUILD_TESTING)
    # Enable assertions in test sources without conflicting /D and /U flags.
    if(MSVC)
        add_compile_options("/FI${CMAKE_CURRENT_SOURCE_DIR}/tests/EnableAssertions.h")
    else()
        add_compile_options("SHELL:-include \"${CMAKE_CURRENT_SOURCE_DIR}/tests/EnableAssertions.h\"")
    endif()

    add_executable(camera_diagnostics_tests
        tests/CameraDiagnosticsTests.cpp
        src/app/CameraDiagnostics.cpp
        src/util/Encoding.cpp)
    target_include_directories(camera_diagnostics_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(camera_diagnostics_tests PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(camera_diagnostics_tests PRIVATE nlohmann_json ole32 crypt32)
    if(MSVC)
        target_compile_options(camera_diagnostics_tests PRIVATE /W4 /permissive- /EHsc /utf-8)
    endif()
    add_test(NAME camera_diagnostics COMMAND camera_diagnostics_tests
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/collect-camera-diagnostics.ps1")

    add_test(NAME program_update COMMAND powershell -NoProfile -NonInteractive
        -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/tests/ProgramUpdateTests.ps1"
        -HelperScript "${CMAKE_CURRENT_SOURCE_DIR}/scripts/update-program.ps1")

    add_executable(program_installer_tests
        tests/ProgramInstallerTests.cpp
        src/updater/ProgramInstaller.cpp)
    target_include_directories(program_installer_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(program_installer_tests PRIVATE shell32)
    target_compile_definitions(program_installer_tests PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    if(MSVC)
        target_compile_options(program_installer_tests PRIVATE /W4 /permissive- /EHsc /utf-8)
    endif()
    add_test(NAME program_installer COMMAND program_installer_tests)

    add_executable(program_update_native_tests
        tests/ProgramUpdateNativeTests.cpp
        src/app/ProgramUpdate.cpp
        src/app/Log.cpp
        src/updater/ProgramInstaller.cpp
        src/util/Encoding.cpp)
    target_include_directories(program_update_native_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${GENERATED_DIR}")
    target_link_libraries(program_update_native_tests PRIVATE nlohmann_json crypt32 shell32 ole32)
    target_compile_definitions(program_update_native_tests PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    if(MSVC)
        target_compile_options(program_update_native_tests PRIVATE /W4 /permissive- /EHsc /utf-8)
    endif()
    add_custom_command(TARGET program_update_native_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/scripts/update-program.ps1"
            "$<TARGET_FILE_DIR:program_update_native_tests>")
    add_test(NAME program_update_native COMMAND program_update_native_tests)

    add_executable(recording_timeline_tests
        tests/RecordingTimelineTests.cpp)
    target_include_directories(recording_timeline_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    if(MSVC)
        target_compile_options(recording_timeline_tests PRIVATE /W4 /permissive- /EHsc /utf-8)
    endif()
    add_test(NAME recording_timeline COMMAND recording_timeline_tests)

    add_executable(raw_video_capture_tests
        tests/RawVideoCaptureTests.cpp
        src/media/RawVideoCapture.cpp
        src/media/RawVideoAnalysis.cpp)
    target_include_directories(raw_video_capture_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(raw_video_capture_tests PRIVATE ffmpeg)
    if(MSVC)
        target_compile_options(raw_video_capture_tests PRIVATE /W4 /permissive- /EHsc /utf-8)
    endif()
    foreach(dll avcodec-63 avformat-63 avutil-61 swresample-7)
        add_custom_command(TARGET raw_video_capture_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${FFMPEG_DIR}/bin/${dll}.dll" "$<TARGET_FILE_DIR:raw_video_capture_tests>")
    endforeach()
    add_test(NAME raw_video_capture COMMAND raw_video_capture_tests)

    # Config.cpp brings its own dependencies rather than the whole app: the
    # channel mapping under test is model knowledge, and worth pinning because
    # asking for the wrong channel fails silently.
    add_executable(camera_channel_tests
        tests/CameraChannelTests.cpp
        src/config/Config.cpp
        src/app/Log.cpp
        src/util/Encoding.cpp)
    target_include_directories(camera_channel_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(camera_channel_tests PRIVATE nlohmann_json crypt32 shell32)
    if(MSVC)
        target_compile_options(camera_channel_tests PRIVATE /W4 /permissive- /EHsc /utf-8)
    endif()
    add_test(NAME camera_channel COMMAND camera_channel_tests)

    add_executable(always_on_top_tests
        tests/AlwaysOnTopTests.cpp
        src/app/Frameless.cpp
        src/config/Config.cpp
        src/app/Log.cpp
        src/util/Encoding.cpp)
    target_include_directories(always_on_top_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(always_on_top_tests PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(always_on_top_tests PRIVATE nlohmann_json crypt32 shell32 user32)
    if(MSVC)
        target_compile_options(always_on_top_tests PRIVATE /W4 /permissive- /EHsc /utf-8)
    endif()
    add_test(NAME always_on_top COMMAND always_on_top_tests)

    # These smoke tests need an interactive Windows desktop and the D3D11
    # video interfaces required by the viewer. Keep them opt-in on CI.
    option(XV_DISPLAY_SMOKE_TESTS "Build Windows monitor and D3D11 restore smoke tests" OFF)
    if(XV_DISPLAY_SMOKE_TESTS)
        add_executable(monitor_restore_tests
            tests/MonitorRestoreTests.cpp
            src/app/Frameless.cpp)
        target_include_directories(monitor_restore_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_compile_definitions(monitor_restore_tests PRIVATE
            UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
        target_link_libraries(monitor_restore_tests PRIVATE user32 shell32)
        add_test(NAME monitor_restore COMMAND monitor_restore_tests)

        add_executable(restore_display_tests
            tests/RestoreDisplayTests.cpp
            src/render/D3D11Context.cpp
            src/app/Log.cpp)
        target_include_directories(restore_display_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_compile_definitions(restore_display_tests PRIVATE
            UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
        target_link_libraries(restore_display_tests PRIVATE d3d11 dxgi user32)
        add_test(NAME restore_display COMMAND restore_display_tests)
    endif()

    add_executable(miot_model_tests
        tests/MiotModelTests.cpp
        src/cloud/Miot.cpp
        src/bridge/Bridge.cpp
        src/config/Config.cpp
        src/app/Log.cpp
        src/util/Encoding.cpp)
    target_include_directories(miot_model_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_definitions(miot_model_tests PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(miot_model_tests PRIVATE nlohmann_json crypt32 shell32)
    if(MSVC)
        target_compile_options(miot_model_tests PRIVATE /W4 /permissive- /EHsc /utf-8)
    endif()
    add_test(NAME miot_models COMMAND miot_model_tests)
endif()
