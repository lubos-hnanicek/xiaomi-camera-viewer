#include "media/RawVideoAnalysis.h"

#include <format>
#include <memory>
#include <string>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/frame.h>
}

namespace xv {
namespace {

struct FormatContextDeleter {
    void operator()(AVFormatContext* context) const {
        avformat_close_input(&context);
    }
};

struct CodecContextDeleter {
    void operator()(AVCodecContext* context) const {
        avcodec_free_context(&context);
    }
};

struct PacketDeleter {
    void operator()(AVPacket* packet) const {
        av_packet_free(&packet);
    }
};

struct FrameDeleter {
    void operator()(AVFrame* frame) const {
        av_frame_free(&frame);
    }
};

std::string avError(int code) {
    char text[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(code, text, sizeof(text));
    return text;
}

std::string utf8Of(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

std::string profileName(AVCodecID codec, int profile) {
    if (profile < 0) {
        return {};
    }
    const char* name = avcodec_profile_name(codec, profile);
    return name == nullptr ? std::string{} : std::string{name};
}

} // namespace

RawVideoAnalysisResult analyzeRawVideoFile(const std::filesystem::path& path) {
    RawVideoAnalysisResult result;
    if (path.empty()) {
        result.error = "the raw H.265 capture path is empty";
        return result;
    }

    const AVInputFormat* inputFormat = av_find_input_format("hevc");
    if (inputFormat == nullptr) {
        result.error = "FFmpeg's H.265 demuxer is unavailable";
        return result;
    }

    AVFormatContext* openedFormat = nullptr;
    const std::string filename = utf8Of(path);
    if (const int rc = avformat_open_input(&openedFormat, filename.c_str(), inputFormat, nullptr);
        rc < 0) {
        if (openedFormat != nullptr) {
            avformat_close_input(&openedFormat);
        }
        result.error = std::format("could not open the raw H.265 capture: {}", avError(rc));
        return result;
    }
    std::unique_ptr<AVFormatContext, FormatContextDeleter> format(openedFormat);

    if (const int rc = avformat_find_stream_info(format.get(), nullptr); rc < 0) {
        result.error = std::format("could not inspect the raw H.265 capture: {}", avError(rc));
        return result;
    }

    int videoStreamIndex = -1;
    AVCodecParameters* parameters = nullptr;
    for (unsigned int i = 0; i < format->nb_streams; ++i) {
        AVStream* stream = format->streams[i];
        if (stream->codecpar->codec_id == AV_CODEC_ID_HEVC) {
            videoStreamIndex = static_cast<int>(i);
            parameters = stream->codecpar;
            break;
        }
    }
    if (parameters == nullptr) {
        result.error = "FFmpeg found no H.265 video stream in the capture";
        return result;
    }

    result.codecName = avcodec_get_name(parameters->codec_id);
    result.profile = profileName(parameters->codec_id, parameters->profile);
    result.width = parameters->width;
    result.height = parameters->height;
    if (parameters->level > 0) {
        result.level = parameters->level;
    }

    const AVCodec* codec = avcodec_find_decoder(parameters->codec_id);
    if (codec == nullptr) {
        result.error = "FFmpeg has no H.265 decoder";
        return result;
    }

    std::unique_ptr<AVCodecContext, CodecContextDeleter> decoder(
        avcodec_alloc_context3(codec));
    if (decoder == nullptr) {
        result.error = "could not allocate the FFmpeg H.265 decoder";
        return result;
    }
    if (const int rc = avcodec_parameters_to_context(decoder.get(), parameters); rc < 0) {
        result.error = std::format("could not load the H.265 stream parameters: {}", avError(rc));
        return result;
    }
    decoder->thread_count = 1;
    if (const int rc = avcodec_open2(decoder.get(), codec, nullptr); rc < 0) {
        result.error = std::format("could not open the FFmpeg H.265 decoder: {}", avError(rc));
        return result;
    }

    std::unique_ptr<AVPacket, PacketDeleter> packet(av_packet_alloc());
    std::unique_ptr<AVFrame, FrameDeleter> frame(av_frame_alloc());
    if (packet == nullptr || frame == nullptr) {
        result.error = "could not allocate FFmpeg analysis buffers";
        return result;
    }

    const auto recordDecodeError = [&](int code) {
        ++result.decodeErrors;
        if (result.firstDecodeError.empty()) {
            result.firstDecodeError = avError(code);
        }
    };
    const auto updateDimensions = [&] {
        if (result.width <= 0 && decoder->width > 0) {
            result.width = decoder->width;
        }
        if (result.height <= 0 && decoder->height > 0) {
            result.height = decoder->height;
        }
        if (result.profile.empty()) {
            result.profile = profileName(decoder->codec_id, decoder->profile);
        }
        if (result.level < 0 && decoder->level > 0) {
            result.level = decoder->level;
        }
    };
    const auto drainFrames = [&]() {
        for (;;) {
            const int rc = avcodec_receive_frame(decoder.get(), frame.get());
            if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) {
                return true;
            }
            if (rc == AVERROR_INVALIDDATA) {
                recordDecodeError(rc);
                av_frame_unref(frame.get());
                return true;
            }
            if (rc < 0) {
                result.error = std::format("FFmpeg could not decode an H.265 frame: {}",
                                           avError(rc));
                return false;
            }

            ++result.decodedFrames;
            if (result.width <= 0 && frame->width > 0) {
                result.width = frame->width;
            }
            if (result.height <= 0 && frame->height > 0) {
                result.height = frame->height;
            }
            updateDimensions();
            av_frame_unref(frame.get());
        }
    };
    const auto sendPacket = [&](const AVPacket* inputPacket) {
        int rc = avcodec_send_packet(decoder.get(), inputPacket);
        if (rc == AVERROR(EAGAIN)) {
            if (!drainFrames()) {
                return false;
            }
            rc = avcodec_send_packet(decoder.get(), inputPacket);
        }
        if (rc == AVERROR_INVALIDDATA) {
            recordDecodeError(rc);
            return true;
        }
        if (rc < 0) {
            result.error = std::format("FFmpeg could not read an H.265 access unit: {}",
                                       avError(rc));
            return false;
        }
        return drainFrames();
    };

    for (;;) {
        const int rc = av_read_frame(format.get(), packet.get());
        if (rc == AVERROR_EOF) {
            break;
        }
        if (rc < 0) {
            result.error = std::format("could not read the raw H.265 capture: {}", avError(rc));
            break;
        }

        bool continueReading = true;
        if (packet->stream_index == videoStreamIndex) {
            ++result.packetsRead;
            if ((packet->flags & AV_PKT_FLAG_KEY) != 0) {
                ++result.keyframes;
            }
            continueReading = sendPacket(packet.get());
        }
        av_packet_unref(packet.get());
        if (!continueReading) {
            break;
        }
    }

    if (result.error.empty() && result.packetsRead == 0) {
        result.error = "the capture contains no H.265 access units";
    }
    if (result.error.empty()) {
        int rc = avcodec_send_packet(decoder.get(), nullptr);
        if (rc == AVERROR(EAGAIN)) {
            if (drainFrames()) {
                rc = avcodec_send_packet(decoder.get(), nullptr);
            } else {
                rc = AVERROR_INVALIDDATA;
            }
        }
        if (rc < 0 && rc != AVERROR_EOF) {
            result.error = std::format("FFmpeg could not finish decoding the capture: {}",
                                       avError(rc));
        } else if (result.error.empty()) {
            drainFrames();
        }
    }

    updateDimensions();
    result.complete = result.error.empty();
    return result;
}

std::string rawVideoAnalysisReport(const RawVideoAnalysisResult& result) {
    if (!result.complete) {
        return std::format("FFmpeg analysis failed: {}",
                           result.error.empty() ? "unknown analysis error" : result.error);
    }

    const std::string width = result.width > 0 ? std::to_string(result.width) : "unknown";
    const std::string height = result.height > 0 ? std::to_string(result.height) : "unknown";
    const std::string profile = result.profile.empty() ? "unknown" : result.profile;
    const std::string level = result.level >= 0 ? std::to_string(result.level) : "unknown";
    std::string report = std::format(
        "ffprobe: codec_name={} width={} height={} profile={} level={} nb_read_frames={}\n"
        "ffmpeg: packets={} keyframes={} decoded_frames={} decode_errors={}",
        result.codecName.empty() ? "unknown" : result.codecName, width, height, profile, level,
        result.decodedFrames, result.packetsRead, result.keyframes, result.decodedFrames,
        result.decodeErrors);
    if (!result.firstDecodeError.empty()) {
        report += std::format("\nffmpeg first decode error: {}", result.firstDecodeError);
    }
    return report;
}

} // namespace xv
