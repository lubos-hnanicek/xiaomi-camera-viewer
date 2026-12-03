#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "media/RawVideoAnalysis.h"
#include "media/RawVideoCapture.h"

int main() {
    const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto directory =
        std::filesystem::temp_directory_path() / ("xiaomi-viewer-raw-capture-" +
                                                  std::to_string(suffix));
    const auto path = directory / "sample.h265";

    xv::RawVideoCapture capture;
    std::string error;
    assert(capture.open(path, error));

    const uint8_t first[]{0, 0, 0, 1, 0x40, 0x01};
    const uint8_t second[]{0, 0, 1, 0x26, 0x01, 0xAA};
    assert(capture.write(first, sizeof(first), error));
    assert(capture.write(second, sizeof(second), error));
    assert(capture.bytesWritten() == sizeof(first) + sizeof(second));
    assert(capture.close(error));

    std::ifstream input(path, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(input),
                            std::istreambuf_iterator<char>()};
    const std::string expected{reinterpret_cast<const char*>(first), sizeof(first)};
    const std::string secondBytes{reinterpret_cast<const char*>(second), sizeof(second)};
    assert(bytes == expected + secondBytes);
    input.close();

    error.clear();
    assert(!capture.write(first, sizeof(first), error));
    assert(!error.empty());

    error.clear();
    assert(!capture.open(path, error));
    assert(!error.empty());

    const xv::RawVideoAnalysisResult missingCapture =
        xv::analyzeRawVideoFile(directory / "missing.h265");
    assert(!missingCapture.complete);
    assert(!missingCapture.error.empty());
    assert(xv::rawVideoAnalysisReport(missingCapture).find("FFmpeg analysis failed: ") == 0);

    std::filesystem::remove(path);
    std::filesystem::remove(directory);
    return 0;
}
