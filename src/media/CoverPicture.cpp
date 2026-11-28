#include "CoverPicture.h"

#include "FrameGrabber.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}

#include <QtEndian>

#include <cstdint>
#include <memory>

namespace svc {

namespace {

// The scale of quality of the MJPEG encoder, from 1 (best) to 31.
constexpr int jpegQuality = 2;

// Full-range YUV 4:2:0, which JPEG means. Before FFmpeg 5.0 (libavcodec 59) the encoder takes it only as the
// deprecated "J" format; the planes are the same.
#if LIBAVCODEC_VERSION_MAJOR < 59
constexpr AVPixelFormat jpegPixelFormat = AV_PIX_FMT_YUVJ420P;
#else
constexpr AVPixelFormat jpegPixelFormat = AV_PIX_FMT_YUV420P;
#endif

void appendBigEndian(QByteArray &block, quint32 value) {
    char bytes[4];
    qToBigEndian(value, bytes);
    block.append(bytes, 4);
}

bool isUsableCoverArt(const AVStream *stream) {
    const AVCodecID codec = stream->codecpar->codec_id;

    return (stream->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0 && stream->attached_pic.size > 0 &&
           (codec == AV_CODEC_ID_MJPEG || codec == AV_CODEC_ID_PNG);
}

} // namespace

const char *CoverPicture::mimeType() const {
    return isPng ? "image/png" : "image/jpeg";
}

QByteArray CoverPicture::flacPictureBlock() const {
    const QByteArray mime(mimeType());
    QByteArray block;
    // The front cover.
    appendBigEndian(block, 3);
    appendBigEndian(block, quint32(mime.size()));
    block.append(mime);
    // No description.
    appendBigEndian(block, 0);
    appendBigEndian(block, quint32(width));
    appendBigEndian(block, quint32(height));
    // Bits per pixel; the number of colours of an indexed picture.
    appendBigEndian(block, 24);
    appendBigEndian(block, 0);
    appendBigEndian(block, quint32(data.size()));
    block.append(data);

    return block.toBase64();
}

CoverPicture coverPicture(const AVFormatContext *input, const QString &path, std::optional<double> frameTime,
                          const std::atomic_bool &cancel) {
    for (unsigned int i = 0; i < input->nb_streams; ++i) {
        const AVStream *stream = input->streams[i];

        if (isUsableCoverArt(stream)) {
            const AVPacket &picture = stream->attached_pic;

            return {stream->codecpar->codec_id == AV_CODEC_ID_PNG, stream->codecpar->width, stream->codecpar->height,
                    QByteArray(reinterpret_cast<const char *>(picture.data), picture.size)};
        }
    }

    if (!frameTime) {
        return {};
    }

    const VideoFrame frame = FrameGrabber(path).grabFrame(*frameTime, coverFrameSize, cancel);

    if (frame.isNull()) {
        return {};
    }

    return {false, frame.width, frame.height, encodeJpeg(frame)};
}

QByteArray encodeJpeg(const VideoFrame &picture) {
    const AVCodec *encoder = avcodec_find_encoder(AV_CODEC_ID_MJPEG);

    if (!encoder || picture.isNull()) {
        return {};
    }

    std::unique_ptr<AVCodecContext, void (*)(AVCodecContext *)> context(avcodec_alloc_context3(encoder),
                                                                        [](AVCodecContext *each) {
                                                                            avcodec_free_context(&each);
                                                                        });
    std::unique_ptr<AVFrame, void (*)(AVFrame *)> frame(av_frame_alloc(), [](AVFrame *each) {
        av_frame_free(&each);
    });
    std::unique_ptr<AVPacket, void (*)(AVPacket *)> packet(av_packet_alloc(), [](AVPacket *each) {
        av_packet_free(&each);
    });

    if (!context || !frame || !packet) {
        return {};
    }

    // Full-range YUV is what JPEG means; with a sample aspect ratio the encoder writes the JFIF header.
    context->width = picture.width;
    context->height = picture.height;
    context->pix_fmt = jpegPixelFormat;
    context->color_range = AVCOL_RANGE_JPEG;
    context->time_base = AVRational{1, 1};
    context->sample_aspect_ratio = AVRational{1, 1};
    context->flags |= AV_CODEC_FLAG_QSCALE;
    context->global_quality = FF_QP2LAMBDA * jpegQuality;

    if (avcodec_open2(context.get(), encoder, nullptr) < 0) {
        return {};
    }

    frame->format = jpegPixelFormat;
    frame->width = picture.width;
    frame->height = picture.height;
    frame->color_range = AVCOL_RANGE_JPEG;

    if (av_frame_get_buffer(frame.get(), 0) < 0) {
        return {};
    }

    // The full range is set below, so the converter gets the plain format even where the encoder needs the "J" one.
    SwsContext *converter = sws_getContext(picture.width, picture.height, AV_PIX_FMT_RGB32, picture.width,
                                           picture.height, AV_PIX_FMT_YUV420P, SWS_BICUBIC, nullptr, nullptr, nullptr);

    if (!converter) {
        return {};
    }

    sws_setColorspaceDetails(converter, sws_getCoefficients(SWS_CS_DEFAULT), 1, sws_getCoefficients(SWS_CS_ITU601), 1,
                             0, 1 << 16, 1 << 16);
    const std::uint8_t *source[4] = {reinterpret_cast<const std::uint8_t *>(picture.pixels.constData()), nullptr,
                                     nullptr, nullptr};
    const int sourceStride[4] = {picture.width * 4, 0, 0, 0};
    const int rows = sws_scale(converter, source, sourceStride, 0, picture.height, frame->data, frame->linesize);
    sws_freeContext(converter);

    if (rows <= 0) {
        return {};
    }

    frame->quality = context->global_quality;
    frame->pts = 0;

    if (avcodec_send_frame(context.get(), frame.get()) < 0 || avcodec_send_frame(context.get(), nullptr) < 0 ||
        avcodec_receive_packet(context.get(), packet.get()) < 0) {
        return {};
    }

    return QByteArray(reinterpret_cast<const char *>(packet->data), packet->size);
}

} // namespace svc
