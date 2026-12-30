#include "VideoCropper.h"

#include "MediaInput.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/dict.h>
#include <libavutil/intreadwrite.h>
#include <libavutil/mathematics.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

#include <QObject>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace svc {

namespace {

struct EncoderChoice {
    AVCodecID codec;
    const char *name;
    // Constant quality, close to that of the source: the size follows from the picture.
    const char *options;
};

// Encoders with a scale of quality of their own, in order of preference.
constexpr EncoderChoice encoderChoices[] = {
    {AV_CODEC_ID_H264, "libx264", "preset=medium,crf=18,forced-idr=1"},
    {AV_CODEC_ID_HEVC, "libx265", "preset=fast,crf=20,forced-idr=1,x265-params=log-level=error:open-gop=0"},
    {AV_CODEC_ID_AV1, "libsvtav1", "preset=8,crf=24"},
    {AV_CODEC_ID_AV1, "libaom-av1", "cpu-used=6,crf=24,row-mt=1"},
    {AV_CODEC_ID_VP9, "libvpx-vp9", "deadline=good,cpu-used=4,crf=24,row-mt=1"},
    // The quality of VP8 is limited by the bit rate too.
    {AV_CODEC_ID_VP8, "libvpx", "deadline=good,cpu-used=4,crf=8,b=50M"},
    // The scale of Theora goes up to 10 (best), in units of FF_QP2LAMBDA.
    {AV_CODEC_ID_THEORA, "libtheora", "flags=+qscale,global_quality=944"},
    {AV_CODEC_ID_PRORES, "prores_ks", ""},
};

// For the other codecs FFmpeg has encoders of its own (MPEG-2, MPEG-4 and so on) with a common scale, from 1 (best) to
// 31.
constexpr int nativeQuality = 3;

// The codec for a source whose own codec has no encoder.
constexpr AVCodecID fallbackCodec = AV_CODEC_ID_H264;

QString decodeError(int code) {
    return QObject::tr("Cannot decode the video: %1").arg(ffmpegError(code));
}

QString encodeError(int code) {
    return QObject::tr("Cannot encode the video: %1").arg(ffmpegError(code));
}

// Ends with AV_PIX_FMT_NONE; null when the encoder does not say.
const AVPixelFormat *supportedFormats(const AVCodec *encoder) {
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(61, 13, 100)
    const void *formats = nullptr;
    avcodec_get_supported_config(nullptr, encoder, AV_CODEC_CONFIG_PIX_FORMAT, 0, &formats, nullptr);

    return static_cast<const AVPixelFormat *>(formats);
#else
    return encoder->pix_fmts;
#endif
}

AVPixelFormat encoderFormat(const AVCodec *encoder, AVPixelFormat source) {
    const AVPixelFormat *formats = supportedFormats(encoder);

    return formats ? avcodec_find_best_pix_fmt_of_list(formats, source, 0, nullptr) : source;
}

bool isRgb(AVPixelFormat format) {
    const AVPixFmtDescriptor *description = av_pix_fmt_desc_get(format);

    return description && (description->flags & AV_PIX_FMT_FLAG_RGB) != 0;
}

// The deprecated formats that mean full-range YUV.
bool isFullRangeFormat(AVPixelFormat format) {
    return format == AV_PIX_FMT_YUVJ420P || format == AV_PIX_FMT_YUVJ422P || format == AV_PIX_FMT_YUVJ444P ||
           format == AV_PIX_FMT_YUVJ440P || format == AV_PIX_FMT_YUVJ411P;
}

bool isInterlaced(AVFieldOrder order) {
    return order != AV_FIELD_UNKNOWN && order != AV_FIELD_PROGRESSIVE;
}

bool isKeyframe(const AVFrame *frame) {
#if LIBAVUTIL_VERSION_INT >= AV_VERSION_INT(58, 7, 100)
    return (frame->flags & AV_FRAME_FLAG_KEY) != 0;
#else
    return frame->key_frame != 0;
#endif
}

// The borders that the container tells the player to hide, as Matroska can. The decoder leaves them in the picture.
PixelArea shownPicture(const AVCodecParameters *parameters) {
    PixelArea shown{0, 0, parameters->width, parameters->height};

#if LIBAVCODEC_VERSION_MAJOR >= 61
    const AVPacketSideData *cropping = av_packet_side_data_get(
        parameters->coded_side_data, parameters->nb_coded_side_data, AV_PKT_DATA_FRAME_CROPPING);

    if (cropping && cropping->size >= 4 * sizeof(std::uint32_t)) {
        const std::int64_t top = AV_RL32(cropping->data);
        const std::int64_t bottom = AV_RL32(cropping->data + 4);
        const std::int64_t left = AV_RL32(cropping->data + 8);
        const std::int64_t right = AV_RL32(cropping->data + 12);

        if (left + right < parameters->width && top + bottom < parameters->height) {
            shown = {int(left), int(top), int(parameters->width - left - right),
                     int(parameters->height - top - bottom)};
        }
    }
#endif

    return shown;
}

// Rotation, HDR metadata and so on describe the new video as well. Since FFmpeg 6.1 they are a part of the codec
// parameters, which come from the encoder; before, they are in the stream and have been copied with it.
bool copySideData([[maybe_unused]] const AVCodecParameters *from, [[maybe_unused]] AVCodecParameters *to) {
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(60, 30, 100)
    for (int i = 0; i < from->nb_coded_side_data; ++i) {
        const AVPacketSideData &sideData = from->coded_side_data[i];
        // These belong to the old stream: its buffer sizes, and Dolby Vision data that the new one does not have.
        bool isObsolete = sideData.type == AV_PKT_DATA_CPB_PROPERTIES || sideData.type == AV_PKT_DATA_DOVI_CONF;
#if LIBAVCODEC_VERSION_MAJOR >= 61
        isObsolete = isObsolete || sideData.type == AV_PKT_DATA_FRAME_CROPPING;
#endif

        if (isObsolete) {
            continue;
        }

        AVPacketSideData *copy = av_packet_side_data_new(&to->coded_side_data, &to->nb_coded_side_data, sideData.type,
                                                         sideData.size, 0);

        if (!copy) {
            return false;
        }

        std::memcpy(copy->data, sideData.data, sideData.size);
    }
#endif

    return true;
}

} // namespace

struct VideoCropper::Private {
    AVCodecContext *decoder = nullptr;
    AVCodecContext *encoder = nullptr;
    SwsContext *scaler = nullptr;
    AVFrame *decoded = nullptr;
    AVFrame *cropped = nullptr;
    AVPacket *encoded = nullptr;
    // The size of the pictures of the input, and the area in them.
    int sourceWidth = 0;
    int sourceHeight = 0;
    PixelArea area;
    AVRational inputTimeBase{0, 1};
    // The encoder counts from the first picture, so that a coarse time base does not move the video against the sound.
    std::int64_t firstTime = 0;
    std::int64_t lastTime = AV_NOPTS_VALUE;

    ~Private() {
        av_packet_free(&encoded);
        av_frame_free(&cropped);
        av_frame_free(&decoded);
        sws_freeContext(scaler);
        avcodec_free_context(&encoder);
        avcodec_free_context(&decoder);
    }

    QString openDecoder(const AVCodecParameters *parameters) {
        const AVCodec *codec = avcodec_find_decoder(parameters->codec_id);

        if (!codec) {
            return decodeError(AVERROR_DECODER_NOT_FOUND);
        }

        decoder = avcodec_alloc_context3(codec);

        if (!decoder) {
            return decodeError(AVERROR(ENOMEM));
        }

        int result = avcodec_parameters_to_context(decoder, parameters);

        if (result >= 0) {
            decoder->pkt_timebase = inputTimeBase;
            // As many threads as there are processor cores.
            decoder->thread_count = 0;
            result = avcodec_open2(decoder, codec, nullptr);
        }

        return result < 0 ? decodeError(result) : QString();
    }

    // The error is that of the last encoder tried.
    int openEncoder(AVCodecID codec, const AVCodecParameters *source, AVRational sampleAspect, AVRational frameRate,
                    const AVFormatContext *output) {
        if (avformat_query_codec(output->oformat, codec, FF_COMPLIANCE_NORMAL) == 0) {
            return AVERROR_ENCODER_NOT_FOUND;
        }

        int result = AVERROR_ENCODER_NOT_FOUND;
        bool hasChoice = false;

        for (const EncoderChoice &choice : encoderChoices) {
            if (choice.codec != codec) {
                continue;
            }

            hasChoice = true;

            if (const AVCodec *found = avcodec_find_encoder_by_name(choice.name)) {
                result = tryEncoder(found, choice.options, source, sampleAspect, frameRate, output);

                if (result >= 0) {
                    return result;
                }
            }
        }

        const AVCodec *native = hasChoice ? nullptr : avcodec_find_encoder(codec);

        // The encoder of another library may not know the common scale and encode with a low default bit rate.
        if (native && native->wrapper_name) {
            native = nullptr;
        }

        return native ? tryEncoder(native, nullptr, source, sampleAspect, frameRate, output) : result;
    }

    // Without options the encoder is one with the common scale of quality.
    int tryEncoder(const AVCodec *codec, const char *options, const AVCodecParameters *source, AVRational sampleAspect,
                   AVRational frameRate, const AVFormatContext *output) {
        const auto sourceFormat = AVPixelFormat(source->format);
        const AVPixelFormat format = encoderFormat(codec, sourceFormat);
        AVCodecContext *context = avcodec_alloc_context3(codec);

        if (!context) {
            return AVERROR(ENOMEM);
        }

        context->width = area.width;
        context->height = area.height;
        context->sample_aspect_ratio = sampleAspect.num > 0 && sampleAspect.den > 0 ? sampleAspect : AVRational{1, 1};

        // MPEG-1 and MPEG-2 know only a few shapes of the whole picture: pixels that are not square would get a wrong
        // shape after cropping.
        if ((codec->id == AV_CODEC_ID_MPEG1VIDEO || codec->id == AV_CODEC_ID_MPEG2VIDEO) &&
            av_cmp_q(context->sample_aspect_ratio, AVRational{1, 1}) != 0) {
            context->width = std::max(2 * int(std::lround(area.width * av_q2d(context->sample_aspect_ratio) / 2)), 2);
            context->sample_aspect_ratio = AVRational{1, 1};
        }

        context->pix_fmt = format;
        context->framerate = frameRate;
        context->time_base = options ? inputTimeBase : av_inv_q(frameRate);
        context->color_range = source->color_range;
        context->color_primaries = source->color_primaries;
        context->color_trc = source->color_trc;
        context->colorspace = source->color_space;
        context->chroma_sample_location = source->chroma_location;

        // libswscale converts these to limited range, and RGB with the BT.601 coefficients.
        if (isRgb(sourceFormat) && !isRgb(format)) {
            context->color_range = AVCOL_RANGE_MPEG;
            context->colorspace = AVCOL_SPC_SMPTE170M;
        } else if (isFullRangeFormat(sourceFormat) && !isFullRangeFormat(format)) {
            context->color_range = AVCOL_RANGE_MPEG;
        }

        if (isInterlaced(source->field_order)) {
            context->field_order = source->field_order;
            context->flags |= AV_CODEC_FLAG_INTERLACED_DCT | AV_CODEC_FLAG_INTERLACED_ME;
        }

        if ((output->oformat->flags & AVFMT_GLOBALHEADER) != 0) {
            context->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        }

        context->thread_count = 0;
        context->strict_std_compliance = FF_COMPLIANCE_UNOFFICIAL;
        AVDictionary *dictionary = nullptr;

        if (options) {
            context->bit_rate = 0;
            av_dict_parse_string(&dictionary, options, "=", ",", 0);
        } else {
            context->flags |= AV_CODEC_FLAG_QSCALE;
            context->global_quality = FF_QP2LAMBDA * nativeQuality;
        }

        int result = avcodec_open2(context, codec, &dictionary);

        // An old version without one of the options would encode with an arbitrary quality.
        if (result >= 0 && av_dict_count(dictionary) > 0) {
            result = AVERROR_OPTION_NOT_FOUND;
        }

        av_dict_free(&dictionary);

        if (result < 0) {
            avcodec_free_context(&context);
        } else {
            encoder = context;
        }

        return result;
    }

    // Puts the area of the decoded picture into `cropped`, in the format and the size of the encoder.
    int crop() {
        // The size of the picture can change in the middle of a stream; the area keeps its place in it.
        const double ratioX = double(decoded->width) / sourceWidth;
        const double ratioY = double(decoded->height) / sourceHeight;
        const bool isResized = decoded->width != sourceWidth || decoded->height != sourceHeight;
        const auto scaled = [](int value, double ratio) { return int(value * ratio) / 2 * 2; };
        const PixelArea from = isResized ? PixelArea{scaled(area.x, ratioX), scaled(area.y, ratioY),
                                                     std::max(scaled(area.width, ratioX), 2),
                                                     std::max(scaled(area.height, ratioY), 2)}
                                         : area;

        if (from.x + from.width > decoded->width || from.y + from.height > decoded->height) {
            return AVERROR_INVALIDDATA;
        }

        decoded->crop_left = size_t(from.x);
        decoded->crop_top = size_t(from.y);
        decoded->crop_right = size_t(decoded->width - from.x - from.width);
        decoded->crop_bottom = size_t(decoded->height - from.y - from.height);
        int result = av_frame_apply_cropping(decoded, AV_FRAME_CROP_UNALIGNED);

        if (result < 0) {
            return result;
        }

        // Always a copy: encoders may expect aligned rows, which the area does not have.
        av_frame_unref(cropped);
        cropped->format = encoder->pix_fmt;
        cropped->width = encoder->width;
        cropped->height = encoder->height;
        result = av_frame_get_buffer(cropped, 0);

        if (result < 0) {
            return result;
        }

        if (decoded->format == cropped->format && decoded->width == cropped->width &&
            decoded->height == cropped->height) {
            result = av_frame_copy(cropped, decoded);
        } else {
            scaler = sws_getCachedContext(scaler, decoded->width, decoded->height, AVPixelFormat(decoded->format),
                                          cropped->width, cropped->height, encoder->pix_fmt, SWS_BICUBIC, nullptr,
                                          nullptr, nullptr);
            result = scaler ? sws_scale(scaler, decoded->data, decoded->linesize, 0, decoded->height, cropped->data,
                                        cropped->linesize)
                            : AVERROR(ENOMEM);
        }

        return result < 0 ? result : av_frame_copy_props(cropped, decoded);
    }

    void setFrameTime(std::int64_t inputTime) {
        const AVRational timeBase = encoder->time_base;

        if (lastTime == AV_NOPTS_VALUE && inputTime != AV_NOPTS_VALUE) {
            firstTime = inputTime;
        }

        // A picture without a time follows the last one, and an encoder accepts no time twice.
        const std::int64_t frameDuration =
            std::max<std::int64_t>(av_rescale_q(1, av_inv_q(encoder->framerate), timeBase), 1);
        const std::int64_t next = lastTime == AV_NOPTS_VALUE ? 0 : lastTime + 1;
        const std::int64_t expected = lastTime == AV_NOPTS_VALUE ? 0 : lastTime + frameDuration;
        lastTime = inputTime == AV_NOPTS_VALUE
                       ? expected
                       : std::max(av_rescale_q(inputTime - firstTime, inputTimeBase, timeBase), next);
        cropped->pts = lastTime;
    }

    QString encodeFrame(const PacketSink &sink) {
        const std::int64_t time = decoded->best_effort_timestamp;
        const bool isKey = isKeyframe(decoded);

        if (const int result = crop(); result < 0) {
            return encodeError(result);
        }

        setFrameTime(time);
        // The keyframes of the source stay keyframes, so that the fragment can be cut at the same places.
        cropped->pict_type = isKey ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
        cropped->quality = encoder->global_quality;
        cropped->color_range = encoder->color_range;
        cropped->colorspace = encoder->colorspace;
        cropped->sample_aspect_ratio = encoder->sample_aspect_ratio;

        if (const int result = avcodec_send_frame(encoder, cropped); result < 0) {
            return encodeError(result);
        }

        return takePackets(sink);
    }

    QString takePackets(const PacketSink &sink) {
        for (;;) {
            const int result = avcodec_receive_packet(encoder, encoded);

            if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) {
                return {};
            }

            if (result < 0) {
                return encodeError(result);
            }

            // Not every encoder gives a duration, and the last packet of a track needs one.
            if (encoded->duration <= 0) {
                encoded->duration = av_rescale_q(1, av_inv_q(encoder->framerate), encoder->time_base);
            }

            av_packet_rescale_ts(encoded, encoder->time_base, inputTimeBase);

            if (encoded->pts != AV_NOPTS_VALUE) {
                encoded->pts += firstTime;
            }

            if (encoded->dts != AV_NOPTS_VALUE) {
                encoded->dts += firstTime;
            }

            const QString error = sink(encoded);
            av_packet_unref(encoded);

            if (!error.isEmpty()) {
                return error;
            }
        }
    }

    QString takeFrames(const PacketSink &sink) {
        // A picture that cannot be decoded is skipped.
        while (avcodec_receive_frame(decoder, decoded) == 0) {
            const QString error = encodeFrame(sink);
            av_frame_unref(decoded);

            if (!error.isEmpty()) {
                return error;
            }
        }

        return {};
    }
};

VideoCropper::VideoCropper() : d(std::make_unique<Private>()) {
}

VideoCropper::~VideoCropper() = default;

QString VideoCropper::open(AVFormatContext *input, int streamIndex, const CropArea &area, double start,
                           const AVFormatContext *output) {
    AVStream *stream = input->streams[streamIndex];
    const AVCodecParameters *parameters = stream->codecpar;
    const AVPixFmtDescriptor *format = av_pix_fmt_desc_get(AVPixelFormat(parameters->format));
    d->inputTimeBase = stream->time_base;
    d->firstTime = std::llround(start / av_q2d(stream->time_base));

    if (!format || parameters->width <= 0 || parameters->height <= 0) {
        return decodeError(AVERROR_INVALIDDATA);
    }

    if (const QString error = d->openDecoder(parameters); !error.isEmpty()) {
        return error;
    }

    d->decoded = av_frame_alloc();
    d->cropped = av_frame_alloc();
    d->encoded = av_packet_alloc();

    if (!d->decoded || !d->cropped || !d->encoded) {
        return decodeError(AVERROR(ENOMEM));
    }

    // Encoders want an even size; a row of colour covers two rows of each field of an interlaced picture.
    const int stepX = std::max(1 << format->log2_chroma_w, 2);
    const int stepY = std::max(1 << format->log2_chroma_h, 2) * (isInterlaced(parameters->field_order) ? 2 : 1);
    const PixelArea shown = shownPicture(parameters);
    d->sourceWidth = parameters->width;
    d->sourceHeight = parameters->height;
    d->area = storedArea(area, shown.width, shown.height, displayRotation(stream), stepX, stepY);
    d->area.x += shown.x / stepX * stepX;
    d->area.y += shown.y / stepY * stepY;

    const AVRational sampleAspect = av_guess_sample_aspect_ratio(input, stream, nullptr);
    const AVRational guessedRate = av_guess_frame_rate(input, stream, nullptr);
    const AVRational frameRate = guessedRate.num > 0 && guessedRate.den > 0 ? guessedRate : AVRational{25, 1};
    int result = d->openEncoder(parameters->codec_id, parameters, sampleAspect, frameRate, output);

    if (result < 0 && parameters->codec_id != fallbackCodec) {
        const int fallbackResult = d->openEncoder(fallbackCodec, parameters, sampleAspect, frameRate, output);
        result = fallbackResult >= 0 ? fallbackResult : result;
    }

    if (result == AVERROR_ENCODER_NOT_FOUND) {
        return QObject::tr("An area of the picture cannot be saved: there is no encoder for %1 video.")
            .arg(QString::fromLatin1(avcodec_get_name(parameters->codec_id)));
    }

    return result < 0 ? encodeError(result) : QString();
}

QString VideoCropper::describe(const AVStream *from, const AVFormatContext *output, AVStream *to) const {
    AVCodecParameters *parameters = to->codecpar;
    const int result = avcodec_parameters_from_context(parameters, d->encoder);

    if (result < 0 || !copySideData(from->codecpar, parameters)) {
        return encodeError(result < 0 ? result : AVERROR(ENOMEM));
    }

    // In MP4 and MOV the players of Apple take HEVC only with this tag, and the muxer would choose another one.
    constexpr unsigned int appleTag = MKTAG('h', 'v', 'c', '1');

    if (parameters->codec_id == AV_CODEC_ID_HEVC &&
        av_codec_get_id(output->oformat->codec_tag, appleTag) == AV_CODEC_ID_HEVC) {
        parameters->codec_tag = appleTag;
    }

    to->sample_aspect_ratio = parameters->sample_aspect_ratio;

    return {};
}

QString VideoCropper::process(const AVPacket *packet, const PacketSink &sink) {
    const int result = avcodec_send_packet(d->decoder, packet);

    // Every frame is taken after each packet, so the decoder is never full. A damaged packet is skipped.
    if (result == AVERROR(ENOMEM)) {
        return decodeError(result);
    }

    return d->takeFrames(sink);
}

QString VideoCropper::finish(const PacketSink &sink) {
    avcodec_send_packet(d->decoder, nullptr);

    if (const QString error = d->takeFrames(sink); !error.isEmpty()) {
        return error;
    }

    if (d->lastTime == AV_NOPTS_VALUE) {
        return decodeError(AVERROR_INVALIDDATA);
    }

    const int result = avcodec_send_frame(d->encoder, nullptr);

    return result < 0 ? encodeError(result) : d->takePackets(sink);
}

} // namespace svc
