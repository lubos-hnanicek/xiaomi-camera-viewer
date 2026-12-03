#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace xv {

struct RawVideoAnalysisResult {
    bool complete = false;
    std::string error;
    std::string codecName;
    std::string profile;
    int width = 0;
    int height = 0;
    int level = -1;
    uint64_t packetsRead = 0;
    uint64_t keyframes = 0;
    uint64_t decodedFrames = 0;
    uint64_t decodeErrors = 0;
    std::string firstDecodeError;
};

[[nodiscard]] RawVideoAnalysisResult analyzeRawVideoFile(const std::filesystem::path& path);
[[nodiscard]] std::string rawVideoAnalysisReport(const RawVideoAnalysisResult& result);

} // namespace xv
