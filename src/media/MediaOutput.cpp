#include "MediaOutput.h"

#include "MediaInput.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavformat/avio.h>
#include <libavutil/mathematics.h>
}

#include <QFile>
#include <QObject>

#include <algorithm>
#include <cstring>
#include <utility>

namespace svc {

namespace {

int interruptCallback(void *opaque) {
    return static_cast<const std::atomic_bool *>(opaque)->load() ? 1 : 0;
}

// Creates an empty file next to the target for the data and returns its path, empty on an error. A file with that name
// can already exist: it may be someone else's, so it is left alone and the next free name is taken (F-26).
QString createTemporaryFile(const QString &targetPath, QString *error) {
    for (int number = 1;; ++number) {
        const QString suffix = number == 1 ? QStringLiteral(".part") : QStringLiteral(".%1.part").arg(number);
        QFile file(targetPath + suffix);

        if (file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            return file.fileName();
        }

        if (!file.exists()) {
            *error = file.errorString();

            return {};
        }
    }
}

void copyCodecTag(const AVStream *from, AVStream *to, const AVFormatContext *output) {
    const unsigned int tag = from->codecpar->codec_tag;
    const AVCodecID codecId = from->codecpar->codec_id;
    unsigned int tagOfCodec = 0;

    // A tag the muxer knows for another codec, or does not accept for this one, is left for the muxer to choose.
    const bool isAccepted = !output->oformat->codec_tag ||
                            av_codec_get_id(output->oformat->codec_tag, tag) == codecId ||
                            !av_codec_get_tag2(output->oformat->codec_tag, codecId, &tagOfCodec);

    to->codecpar->codec_tag = isAccepted ? tag : 0;
}

// Since FFmpeg 6.1 side data, such as rotation, is a part of the codec parameters.
void copySideData([[maybe_unused]] const AVStream *from, [[maybe_unused]] AVStream *to) {
#if LIBAVCODEC_VERSION_INT < AV_VERSION_INT(60, 20, 0)
    for (int i = 0; i < from->nb_side_data; ++i) {
        const AVPacketSideData &sideData = from->side_data[i];
        uint8_t *copy = av_stream_new_side_data(to, sideData.type, sideData.size);

        if (copy) {
            std::memcpy(copy, sideData.data, sideData.size);
        }
    }
#endif
}

QString writeError(int code) {
    return QObject::tr("Cannot write the file: %1").arg(ffmpegError(code));
}

} // namespace

OutputFile::OutputFile(QString targetPath, const std::atomic_bool &cancel)
    : m_targetPath(std::move(targetPath)), m_cancel(cancel) {
}

OutputFile::~OutputFile() {
    if (m_context) {
        if (m_context->pb) {
            avio_closep(&m_context->pb);
        }

        avformat_free_context(m_context);
    }

    if (!m_renamed && !m_temporaryPath.isEmpty()) {
        QFile::remove(m_temporaryPath);
    }
}

const QString &OutputFile::targetPath() const {
    return m_targetPath;
}

AVFormatContext *OutputFile::context() const {
    return m_context;
}

QString OutputFile::create(const char *muxer) {
    // The muxer gets the name of the target and not of the temporary file: the extension can matter to it, as MPEG-TS
    // writes the packets of M2TS for ".m2ts".
    const int result = avformat_alloc_output_context2(&m_context, nullptr, muxer, m_targetPath.toUtf8().constData());

    if (result < 0) {
        return QObject::tr("Cannot create the file: %1").arg(ffmpegError(result));
    }

    m_context->interrupt_callback.callback = interruptCallback;
    m_context->interrupt_callback.opaque = const_cast<std::atomic_bool *>(&m_cancel);

    return {};
}

AVStream *OutputFile::addStream(const AVStream *from) {
    AVStream *to = avformat_new_stream(m_context, nullptr);

    if (!to || avcodec_parameters_copy(to->codecpar, from->codecpar) < 0) {
        return nullptr;
    }

    copyCodecTag(from, to, m_context);
    copySideData(from, to);
    to->time_base = from->time_base;
    to->avg_frame_rate = from->avg_frame_rate;
    to->r_frame_rate = from->r_frame_rate;
    to->sample_aspect_ratio = from->sample_aspect_ratio;
    to->disposition = from->disposition;
    av_dict_copy(&to->metadata, from->metadata, 0);
    m_lastDecodingTimes.push_back(AV_NOPTS_VALUE);

    return to;
}

QString OutputFile::open() {
    QString error;
    m_temporaryPath = createTemporaryFile(m_targetPath, &error);

    if (m_temporaryPath.isEmpty()) {
        return QObject::tr("Cannot create the file: %1").arg(error);
    }

    int result = avio_open2(&m_context->pb, m_temporaryPath.toUtf8().constData(), AVIO_FLAG_WRITE,
                            &m_context->interrupt_callback, nullptr);

    if (result < 0) {
        return QObject::tr("Cannot create the file: %1").arg(ffmpegError(result));
    }

    result = avformat_write_header(m_context, nullptr);

    return result < 0 ? writeError(result) : QString();
}

// Matroska may store no duration of audio packets. The MP4 muxer then gives the last packet of a track no duration, the
// edit list ends before it, and players drop it. Such a packet gets the duration of its frame, or of the packet before.
void OutputFile::fillInAudioDuration(AVPacket *packet, const AVStream *from, const AVStream *to) const {
    if (packet->duration > 0 || from->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) {
        return;
    }

    const int samples = av_get_audio_frame_duration2(from->codecpar, packet->size);
    const std::int64_t last = m_lastDecodingTimes[to->index];

    if (samples > 0 && from->codecpar->sample_rate > 0) {
        packet->duration = av_rescale_q(samples, AVRational{1, from->codecpar->sample_rate}, to->time_base);
    } else if (last != AV_NOPTS_VALUE && packet->dts != AV_NOPTS_VALUE && packet->dts > last) {
        packet->duration = packet->dts - last;
    }
}

// A muxer refuses a decoding time that goes back, and some files have them: FFmpeg derives the time of packets without
// one (MPEG-PS), and streams get glitches. Such a packet gets the nearest allowed time. The first packets of an MPEG-PS
// file can have no times at all after a seek back to its start, and a muxer does not accept that either; with a
// presentation time it finds the decoding time itself.
void OutputFile::keepDecodingTimesGrowing(AVPacket *packet, const AVStream *to) {
    std::int64_t &last = m_lastDecodingTimes[to->index];

    if (packet->dts == AV_NOPTS_VALUE) {
        if (packet->pts != AV_NOPTS_VALUE) {
            return;
        }

        packet->dts = last == AV_NOPTS_VALUE ? 0 : last + std::max<std::int64_t>(packet->duration, 1);
        packet->pts = packet->dts;
    } else if (last != AV_NOPTS_VALUE) {
        const bool mayRepeat = (m_context->oformat->flags & AVFMT_TS_NONSTRICT) != 0 ||
                               to->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE;
        packet->dts = std::max(packet->dts, last + (mayRepeat ? 0 : 1));
    }

    if (packet->pts != AV_NOPTS_VALUE) {
        packet->pts = std::max(packet->pts, packet->dts);
    }

    last = packet->dts;
}

QString OutputFile::write(AVPacket *packet, const AVStream *from, int to, std::int64_t shiftInMicroseconds) {
    const AVStream *output = m_context->streams[to];
    const std::int64_t shift = av_rescale_q(shiftInMicroseconds, AV_TIME_BASE_Q, from->time_base);

    if (packet->pts != AV_NOPTS_VALUE) {
        packet->pts -= shift;
    }

    if (packet->dts != AV_NOPTS_VALUE) {
        packet->dts -= shift;
    }

    av_packet_rescale_ts(packet, from->time_base, output->time_base);
    fillInAudioDuration(packet, from, output);
    keepDecodingTimesGrowing(packet, output);
    packet->stream_index = to;
    packet->pos = -1;

    const int result = av_interleaved_write_frame(m_context, packet);

    return result < 0 ? writeError(result) : QString();
}

QString OutputFile::close() {
    int result = av_write_trailer(m_context);

    if (result >= 0) {
        result = avio_closep(&m_context->pb);
    }

    return result < 0 ? writeError(result) : QString();
}

QString OutputFile::rename() {
    if (!QFile::rename(m_temporaryPath, m_targetPath)) {
        return QObject::tr("Cannot rename %1.").arg(m_temporaryPath);
    }

    m_renamed = true;

    return {};
}

} // namespace svc
