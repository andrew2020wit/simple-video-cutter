#include "FrameGrabber.h"

#include "Markers.h"
#include "MediaInput.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace svc {

namespace {

// The clockwise turn of the picture, as the player shows it: 0, 90, 180 or 270 degrees.
int displayRotation(const AVStream *stream) {
    const std::int32_t *matrix = nullptr;

#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(60, 30, 100)
    const AVCodecParameters *parameters = stream->codecpar;
    const AVPacketSideData *sideData = av_packet_side_data_get(
        parameters->coded_side_data, parameters->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX);

    if (sideData && sideData->size >= 9 * sizeof(std::int32_t)) {
        matrix = reinterpret_cast<const std::int32_t *>(sideData->data);
    }
#else
    // Before FFmpeg 6.1 the side data is in the stream. The type of the size argument changed in FFmpeg 5; the display
    // matrix always has 9 elements.
    matrix = reinterpret_cast<const std::int32_t *>(
        av_stream_get_side_data(stream, AV_PKT_DATA_DISPLAYMATRIX, nullptr));
#endif

    if (!matrix) {
        return 0;
    }

    // The matrix turns the picture counterclockwise.
    const double degrees = -av_display_rotation_get(matrix);

    if (std::isnan(degrees)) {
        return 0;
    }

    const int quarterTurns = int(std::lround(degrees / 90)) % 4;

    return (quarterTurns + 4) % 4 * 90;
}

VideoFrame turned(const VideoFrame &source, int degrees) {
    if (degrees == 0) {
        return source;
    }

    const bool sideways = degrees != 180;
    VideoFrame result;
    result.width = sideways ? source.height : source.width;
    result.height = sideways ? source.width : source.height;
    result.pixels.resize(source.pixels.size());
    const auto *from = reinterpret_cast<const std::uint32_t *>(source.pixels.constData());
    auto *to = reinterpret_cast<std::uint32_t *>(result.pixels.data());

    for (int y = 0; y < source.height; ++y) {
        for (int x = 0; x < source.width; ++x) {
            int toX = 0;
            int toY = 0;

            switch (degrees) {
            case 90:
                toX = source.height - 1 - y;
                toY = x;

                break;
            case 180:
                toX = source.width - 1 - x;
                toY = source.height - 1 - y;

                break;
            default:
                toX = y;
                toY = source.width - 1 - x;

                break;
            }

            to[qsizetype(toY) * result.width + toX] = from[qsizetype(y) * source.width + x];
        }
    }

    return result;
}

} // namespace

struct FrameGrabber::Private {
    QString path;
    bool opened = false;
    InputContext input;
    int videoStream = -1;
    int rotation = 0;
    AVCodecContext *codec = nullptr;
    SwsContext *scaler = nullptr;
    AVPacket *packet = nullptr;
    // The keyframe to decode.
    AVPacket *keyframe = nullptr;
    AVFrame *frame = nullptr;

    ~Private() {
        sws_freeContext(scaler);
        av_frame_free(&frame);
        av_packet_free(&keyframe);
        av_packet_free(&packet);
        avcodec_free_context(&codec);
    }

    // Opens the file and the decoder of its main video stream on first use.
    bool open() {
        if (opened) {
            return codec != nullptr;
        }

        opened = true;
        QString error;
        input = openInput(path, nullptr, &error);

        if (!input) {
            return false;
        }

        videoStream = mainVideoStream(input.get());

        if (videoStream < 0) {
            return false;
        }

        for (unsigned int i = 0; i < input->nb_streams; ++i) {
            if (int(i) != videoStream) {
                input->streams[i]->discard = AVDISCARD_ALL;
            }
        }

        const AVStream *stream = input->streams[videoStream];
        const AVCodec *decoder = avcodec_find_decoder(stream->codecpar->codec_id);
        packet = av_packet_alloc();
        keyframe = av_packet_alloc();
        frame = av_frame_alloc();
        AVCodecContext *context = decoder ? avcodec_alloc_context3(decoder) : nullptr;

        if (!context || !packet || !keyframe || !frame || avcodec_parameters_to_context(context, stream->codecpar) < 0) {
            avcodec_free_context(&context);

            return false;
        }

        // Frame threading would only add threads: one packet is decoded at a time.
        context->thread_count = 0;
        context->thread_type = FF_THREAD_SLICE;

        if (avcodec_open2(context, decoder, nullptr) < 0) {
            avcodec_free_context(&context);

            return false;
        }

        codec = context;
        rotation = displayRotation(stream);

        return true;
    }

    // Reads the last keyframe at or before the time into `keyframe`, or the first one after it when there is none.
    bool readKeyframe(double seconds) {
        AVFormatContext *context = input.get();
        const AVStream *stream = context->streams[videoStream];
        const double offset = fileStartSeconds(context);
        const double target = seconds + offset;

        for (double window = 0;; window = window == 0 ? firstSearchWindow : window * 2) {
            const double seekTime = target - window;

            if (!seekBackward(context, videoStream, seekTime)) {
                return false;
            }

            int keyframesToSkip = keyframesBeforeTimesSettle(context, seekTime);
            bool before = false;
            bool done = false;
            av_packet_unref(keyframe);

            while (!done && av_read_frame(context, packet) >= 0) {
                const bool isKey = (packet->flags & AV_PKT_FLAG_KEY) != 0;
                const std::optional<double> time =
                    isKey ? keyframeSeconds(context, packet, stream) : packetSeconds(packet, stream);

                if (packet->stream_index == videoStream && time) {
                    if (keyframesToSkip > 0) {
                        keyframesToSkip -= isKey ? 1 : 0;
                    } else if (*time <= target + timeTolerance) {
                        if (isKey) {
                            av_packet_unref(keyframe);
                            av_packet_move_ref(keyframe, packet);
                            before = true;
                        }
                    } else if (before) {
                        // Packets are in decoding order: after a frame later than the time no keyframe is at or
                        // before it, and the group of pictures need not be read to its end.
                        done = true;
                    } else if (isKey) {
                        av_packet_move_ref(keyframe, packet);
                        done = true;
                    }
                }

                av_packet_unref(packet);
            }

            // Nothing before the time: the index point was after it, or it really is before the first keyframe.
            if (before || seekTime < offset) {
                return keyframe->data != nullptr;
            }
        }
    }

    // A keyframe needs no other frames: decoding it alone and then draining the decoder gives its picture at once.
    bool decodeKeyframe() {
        avcodec_flush_buffers(codec);

        if (avcodec_send_packet(codec, keyframe) < 0 || avcodec_send_packet(codec, nullptr) < 0) {
            return false;
        }

        return avcodec_receive_frame(codec, frame) == 0;
    }

    VideoFrame scale(int size) {
        if (frame->width <= 0 || frame->height <= 0) {
            return {};
        }

        const AVRational sampleAspect = av_guess_sample_aspect_ratio(input.get(), input->streams[videoStream], frame);
        const double pixelAspect = sampleAspect.num > 0 && sampleAspect.den > 0 ? av_q2d(sampleAspect) : 1.0;
        const double displayWidth = frame->width * pixelAspect;
        const double displayHeight = frame->height;
        // A square stays a square when turned.
        const double ratio = size / std::max(displayWidth, displayHeight);
        const int width = std::max(1, int(std::lround(displayWidth * ratio)));
        const int height = std::max(1, int(std::lround(displayHeight * ratio)));

        scaler = sws_getCachedContext(scaler, frame->width, frame->height, AVPixelFormat(frame->format), width, height,
                                      AV_PIX_FMT_RGB32, SWS_BILINEAR, nullptr, nullptr, nullptr);

        if (!scaler) {
            return {};
        }

        VideoFrame result;
        result.width = width;
        result.height = height;
        result.pixels.resize(qsizetype(width) * height * 4);
        std::uint8_t *destination[4] = {reinterpret_cast<std::uint8_t *>(result.pixels.data()), nullptr, nullptr,
                                        nullptr};
        const int destinationStride[4] = {width * 4, 0, 0, 0};

        if (sws_scale(scaler, frame->data, frame->linesize, 0, frame->height, destination, destinationStride) <= 0) {
            return {};
        }

        return turned(result, rotation);
    }
};

FrameGrabber::FrameGrabber(const QString &path) : d(std::make_unique<Private>()) {
    d->path = path;
}

FrameGrabber::~FrameGrabber() = default;

VideoFrame FrameGrabber::grab(double seconds, int size) {
    if (size <= 0 || !d->open() || !d->readKeyframe(seconds) || !d->decodeKeyframe()) {
        return {};
    }

    VideoFrame result = d->scale(size);
    av_frame_unref(d->frame);

    return result;
}

} // namespace svc
