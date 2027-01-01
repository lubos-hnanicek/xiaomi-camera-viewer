#pragma once
#include <string_view>
#include <string>
#include <cstddef>

namespace xv::recording {

// The unique ordinal prevents collisions for duplicate camera names or names
// which become identical after sanitising. Keep UTF-8 intact when truncating.
inline std::string separateFileName(std::size_t ordinal, std::string_view title) {
    std::string name(title);
    for (char& c : name) {
        if (static_cast<unsigned char>(c) < 0x20 ||
            std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos) c = '-';
    }
    if (name.size() > 120) {
        std::size_t n = 120;
        while (n > 0 && (static_cast<unsigned char>(name[n]) & 0xc0) == 0x80) --n;
        name.resize(n);
    }
    if (name.empty()) name = "Camera";
    return (ordinal < 10 ? "0" : "") + std::to_string(ordinal) + " - " + name + ".mkv";
}

}
