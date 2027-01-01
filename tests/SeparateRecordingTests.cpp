#include "media/GlobalRecorder.h"
#include "media/RecordingPolicy.h"
#include "xmbridge.h"
#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>
#include <vector>
using namespace xv;

int main(int argc, char** argv) {
    assert(argc == 3);
    using recording::separateFileName;
    assert(separateFileName(1, "A/B:C") == "01 - A-B-C.mkv");
    assert(separateFileName(1, "CON") != "CON.mkv");
    assert(separateFileName(1, "same") != separateFileName(2, "same"));
    assert(separateFileName(1, "") == "01 - Camera.mkv");
    assert(separateFileName(1, std::string(119, 'a') + "\xc3\xa9").size() == 5 + 119 + 4);
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<uint8_t> v{std::istreambuf_iterator<char>(in), {}};
    assert(!v.empty());
    const std::filesystem::path dir(argv[2]);
    assert(std::filesystem::create_directory(dir));
    GlobalRecorder a, b, stalled, invalid;
    std::string err;
    assert(!invalid.start(dir, {{"bad","test","bad","",false}}, err, "../bad.mkv"));
    assert(a.start(dir, {{"one","dual","left","mic",true}}, err, "01 - left.mkv"));
    assert(b.start(dir, {{"two","dual","right","mic",false}}, err, "02 - right.mkv"));
    assert(stalled.start(dir, {{"three","missing","stalled","",false}}, err, "03 - stalled.mkv"));
    a.declareAudioFormat("dual", XMB_CODEC_PCMA, 16000);
    std::vector<uint8_t> silence(320, 0xd5);
    for (int i=0;i<30;++i) {
        a.submitVideo("one",v.data(),v.size(),XMB_CODEC_H264,320,192,i*40,true);
        b.submitVideo("two",v.data(),v.size(),XMB_CODEC_H264,320,192,i*40,true);
        a.submitAudio("dual",silence.data(),silence.size(),XMB_CODEC_PCMA,16000,i*40);
        a.submitAudio("dual",silence.data(),silence.size(),XMB_CODEC_PCMA,16000,i*40+20);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    for(int i=0;i<100 && (a.status().state==GlobalRecorder::State::Preparing ||
                           b.status().state==GlobalRecorder::State::Preparing);++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    assert(a.status().state==GlobalRecorder::State::Recording);
    assert(b.status().state==GlobalRecorder::State::Recording);
    assert(stalled.status().state==GlobalRecorder::State::Preparing);
    a.stop(); b.stop(); stalled.stop();
    assert(std::filesystem::file_size(dir/"01 - left.mkv") > 0);
    assert(std::filesystem::file_size(dir/"02 - right.mkv") > 0);
    assert(!std::filesystem::exists(dir/"03 - stalled.mkv"));
    std::cout << "Separate MKVs, audio opt-in, safe names and isolated stalled view OK\n";
}
