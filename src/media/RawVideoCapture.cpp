#include "media/RawVideoCapture.h"

#include <format>
#include <limits>
#include <system_error>

namespace xv {

RawVideoCapture::~RawVideoCapture() {
    if (file_.is_open()) {
        file_.close();
    }
}

bool RawVideoCapture::open(const std::filesystem::path& path, std::string& error) {
    if (file_.is_open()) {
        error = "a raw video capture is already open";
        return false;
    }
    if (path.empty()) {
        error = "the raw video capture path is empty";
        return false;
    }

    std::error_code ec;
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            error = std::format("could not create the capture folder: {}", ec.message());
            return false;
        }
    }
    if (std::filesystem::exists(path, ec)) {
        error = "the raw video capture file already exists";
        return false;
    }
    if (ec) {
        error = std::format("could not inspect the capture path: {}", ec.message());
        return false;
    }

    file_.open(path, std::ios::binary | std::ios::out | std::ios::trunc);
    if (!file_) {
        error = "could not create the raw video capture file";
        return false;
    }

    bytesWritten_ = 0;
    return true;
}

bool RawVideoCapture::write(const uint8_t* data, size_t size, std::string& error) {
    if (!file_.is_open()) {
        error = "the raw video capture is not open";
        return false;
    }
    if (data == nullptr || size == 0) {
        error = "the raw video access unit is empty";
        return false;
    }
    if (size > static_cast<size_t>(std::numeric_limits<std::streamsize>::max())) {
        error = "the raw video access unit is too large to write";
        return false;
    }

    file_.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    if (!file_) {
        error = "could not write the raw video capture";
        return false;
    }

    bytesWritten_ += size;
    return true;
}

bool RawVideoCapture::close(std::string& error) {
    if (!file_.is_open()) {
        return true;
    }

    file_.flush();
    const bool flushed = file_.good();
    file_.close();
    if (!flushed || file_.fail()) {
        error = "could not finish writing the raw video capture";
        return false;
    }
    return true;
}

} // namespace xv
