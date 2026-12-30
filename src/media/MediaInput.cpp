#include "MediaInput.h"

#include "Markers.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/error.h>
#include <libavutil/mathematics.h>
}

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

namespace svc {

namespace {

int interruptCallback(void *opaque) {
    return static_cast<const std::atomic_bool *>(opaque)->load() ? 1 : 0;
}

bool isProgramStream(const AVFormatContext *context) {
    return std::strcmp(context->iformat->name, "mpeg") == 0;
}

} // namespace

void InputDeleter::operator()(AVFormatContext *context) const {
    avformat_close_input(&context);
}

QString ffmpegError(int code) {
    char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, buffer, sizeof buffer);

    return QString::fromUtf8(buffer);
}

InputContext openInput(const QString &path, const std::atomic_bool *cancel, QString *error) {
    AVFormatContext *context = avformat_alloc_context();

    if (cancel) {
        context->interrupt_callback.callback = interruptCallback;
        context->interrupt_callback.opaque = const_cast<std::atomic_bool *>(cancel);
    }

    // FFmpeg expects UTF-8 paths on all platforms; it frees the context on failure.
    int result = avformat_open_input(&context, path.toUtf8().constData(), nullptr, nullptr);

    if (result < 0) {
        *error = ffmpegError(result);

        return {};
    }

    InputContext input(context);
    result = avformat_find_stream_info(context, nullptr);

    if (result < 0) {
        *error = ffmpegError(result);

        return {};
    }

    return input;
}

int mainVideoStream(const AVFormatContext *context) {
    // The decoder is not requested: the type of that argument differs between FFmpeg versions.
    const int index =
        av_find_best_stream(const_cast<AVFormatContext *>(context), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);

    if (index < 0 || (context->streams[index]->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0) {
        return -1;
    }

    return index;
}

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

double fileStartSeconds(const AVFormatContext *context) {
    return context->start_time == AV_NOPTS_VALUE ? 0 : double(context->start_time) / AV_TIME_BASE;
}

std::optional<double> packetSeconds(const AVPacket *packet, const AVStream *stream) {
    const std::int64_t time = packet->pts != AV_NOPTS_VALUE ? packet->pts : packet->dts;

    if (time == AV_NOPTS_VALUE) {
        return std::nullopt;
    }

    return double(time) * av_q2d(stream->time_base);
}

std::optional<double> keyframeSeconds(const AVFormatContext *context, const AVPacket *packet, const AVStream *stream) {
    const std::optional<double> time = packetSeconds(packet, stream);

    return time || !isProgramStream(context) ? time : fileStartSeconds(context);
}

int keyframesBeforeTimesSettle(const AVFormatContext *context, double seekTime) {
    return isProgramStream(context) && seekTime >= fileStartSeconds(context) ? 1 : 0;
}

bool seekBackward(AVFormatContext *context, int streamIndex, double seconds) {
    // The start time is the first presentation time, and a seek to it lands past the first keyframe, which is decoded
    // before that time.
    if (isProgramStream(context) && seconds < fileStartSeconds(context)) {
        return av_seek_frame(context, -1, 0, AVSEEK_FLAG_BYTE) >= 0;
    }

    const AVStream *stream = context->streams[streamIndex];
    const auto time = static_cast<std::int64_t>(std::llround(seconds / av_q2d(stream->time_base)));

    if (avformat_seek_file(context, streamIndex, std::numeric_limits<std::int64_t>::min(), time, time, 0) >= 0) {
        return true;
    }

    // The time is before the first point of the index.
    return avformat_seek_file(context, -1, std::numeric_limits<std::int64_t>::min(), context->start_time,
                              std::numeric_limits<std::int64_t>::max(), 0) >= 0;
}

bool seekToKeyframeBefore(AVFormatContext *context, int streamIndex, double seconds) {
    const AVStream *stream = context->streams[streamIndex];
    const double fileStart = fileStartSeconds(context);
    std::unique_ptr<AVPacket, void (*)(AVPacket *)> packetHolder(av_packet_alloc(), [](AVPacket *packet) {
        av_packet_free(&packet);
    });
    AVPacket *packet = packetHolder.get();

    for (double window = 0;; window = window == 0 ? firstSearchWindow : window * 2) {
        const double seekTime = seconds - window;

        if (!seekBackward(context, streamIndex, seekTime)) {
            return false;
        }

        int keyframesToSkip = keyframesBeforeTimesSettle(context, seekTime);
        std::optional<double> firstKeyframe;

        while (!firstKeyframe && av_read_frame(context, packet) >= 0) {
            if (packet->stream_index == streamIndex && (packet->flags & AV_PKT_FLAG_KEY) != 0) {
                if (keyframesToSkip > 0) {
                    --keyframesToSkip;
                } else {
                    firstKeyframe = keyframeSeconds(context, packet, stream);
                }
            }

            av_packet_unref(packet);
        }

        if ((firstKeyframe && *firstKeyframe <= seconds + timeTolerance) || seekTime < fileStart) {
            return seekBackward(context, streamIndex, seekTime);
        }
    }
}

} // namespace svc
