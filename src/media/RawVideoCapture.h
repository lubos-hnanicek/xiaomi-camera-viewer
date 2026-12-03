#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace xv {

class RawVideoCapture {
public:
    RawVideoCapture() = default;
    ~RawVideoCapture();

    RawVideoCapture(const RawVideoCapture&) = delete;
    RawVideoCapture& operator=(const RawVideoCapture&) = delete;

    bool open(const std::filesystem::path& path, std::string& error);
    bool write(const uint8_t* data, size_t size, std::string& error);
    bool close(std::string& error);

    [[nodiscard]] bool isOpen() const { return file_.is_open(); }
    [[nodiscard]] uint64_t bytesWritten() const { return bytesWritten_; }

private:
    std::ofstream file_;
    uint64_t bytesWritten_ = 0;
};

} // namespace xv
