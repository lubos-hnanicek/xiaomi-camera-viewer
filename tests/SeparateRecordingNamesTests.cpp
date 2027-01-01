#include "media/RecordingPolicy.h"
#include <cassert>
int main() {
    using xv::recording::separateFileName;
    assert(separateFileName(1, "A/B:C") == "01 - A-B-C.mkv");
    assert(separateFileName(1, "CON") != "CON.mkv");
    assert(separateFileName(1, "same") != separateFileName(2, "same"));
    assert(separateFileName(1, "") == "01 - Camera.mkv");
    assert(separateFileName(1, std::string(119, 'a') + "\xc3\xa9").size() == 5 + 119 + 4);
}
