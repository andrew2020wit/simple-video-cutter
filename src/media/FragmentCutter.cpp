#include "FragmentCutter.h"

#include "Markers.h"
#include "MediaInput.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavformat/avio.h>
#include <libavutil/mathematics.h>
#include <libavutil/mem.h>
}

#include <QByteArrayList>
#include <QFile>
#include <QObject>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace svc {

namespace {

// Other streams may be stored a little behind the video: reading goes on this far past the end of the fragment.
constexpr double readAhead = 5;

int interruptCallback(void *opaque) {
    return static_cast<const std::atomic_bool *>(opaque)->load() ? 1 : 0;
}

// The name of a demuxer is a list ("mov,mp4,m4a,3gp,3g2,mj2", "matroska,webm") and a muxer has one name. The extension
// selects the right one in the list; it decides nothing when it does not belong to the detected format.
QByteArray muxerName(const AVFormatContext *input, const QString &targetPath) {
    const QByteArrayList names = QByteArray(input->iformat->name).split(',');
    const auto *byExtension = av_guess_format(nullptr, targetPath.toUtf8().constData(), nullptr);

    if (byExtension && names.contains(byExtension->name)) {
        return byExtension->name;
    }

    if (names.contains("mp4")) {
        return "mp4";
    }

    for (const QByteArray &name : names) {
        if (av_guess_format(name.constData(), nullptr, nullptr)) {
            return name;
        }
    }

    return {};
}

bool isCopied(const AVStream *stream) {
    switch (stream->codecpar->codec_type) {
    case AVMEDIA_TYPE_VIDEO:
    case AVMEDIA_TYPE_AUDIO:
    case AVMEDIA_TYPE_SUBTITLE:
    case AVMEDIA_TYPE_ATTACHMENT:
        return true;
    default:
        return false;
    }
}

bool isCoverArt(const AVStream *stream) {
    return (stream->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0;
}

bool isMatroska(const AVFormatContext *output) {
    return std::strcmp(output->oformat->name, "matroska") == 0 || std::strcmp(output->oformat->name, "webm") == 0;
}

// Matroska keeps cover art as an attachment, which the demuxer presents as a video stream with one picture. The muxer
// would write such a stream as a video track, so it is turned back into an attachment: the data is in the extradata.
bool makeAttachment(const AVStream *cover, AVStream *to) {
    const int size = cover->attached_pic.size;
    auto *data = static_cast<uint8_t *>(av_mallocz(size_t(size) + AV_INPUT_BUFFER_PADDING_SIZE));

    if (!data) {
        return false;
    }

    std::memcpy(data, cover->attached_pic.data, size);
    av_freep(&to->codecpar->extradata);
    to->codecpar->extradata = data;
    to->codecpar->extradata_size = size;
    to->codecpar->codec_type = AVMEDIA_TYPE_ATTACHMENT;

    return true;
}

// Creates an empty file next to the target for the data of a cut and returns its path, empty on an error. A file with
// that name can already exist: it may be someone else's, so it is left alone and the next free name is taken (F-26).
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

// The output file of a cut. Its temporary file is removed unless the cut has finished.
struct Output {
    QString temporaryPath;
    AVFormatContext *context = nullptr;
    bool finished = false;

    ~Output() {
        if (context) {
            if (context->pb) {
                avio_closep(&context->pb);
            }

            avformat_free_context(context);
        }

        if (!finished && !temporaryPath.isEmpty()) {
            QFile::remove(temporaryPath);
        }
    }
};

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

class Cutter {
public:
    Cutter(const CutRequest &request, const std::atomic_bool &cancel, const std::function<void(int)> &progress)
        : m_request(request), m_cancel(cancel), m_progress(progress) {
    }

    CutResult run() {
        QString error;
        m_input = openInput(m_request.sourcePath, &m_cancel, &error);

        if (!m_input) {
            return stopped(QObject::tr("Cannot read the video: %1").arg(error));
        }

        m_videoStream = mainVideoStream(m_input.get());

        if (m_videoStream < 0) {
            return stopped(QObject::tr("The file has no video stream."));
        }

        const double offset = fileStartSeconds(m_input.get());
        m_start = m_request.start + offset;

        if (m_request.end) {
            m_end = *m_request.end + offset;
        }

        m_startInMicroseconds = std::llround(m_start * AV_TIME_BASE);
        m_lastSecond = m_end.value_or(m_input->duration == AV_NOPTS_VALUE
                                          ? m_start
                                          : offset + double(m_input->duration) / AV_TIME_BASE);

        if (const CutResult result = openOutput(); result.outcome != CutOutcome::Done) {
            return result;
        }

        if (!seekToKeyframeBefore(m_input.get(), m_videoStream, m_start)) {
            return stopped(QObject::tr("Cannot seek in the video."));
        }

        if (const CutResult result = writeHeaderAndCoverArt(); result.outcome != CutOutcome::Done) {
            return result;
        }

        if (const CutResult result = copyPackets(); result.outcome != CutOutcome::Done) {
            return result;
        }

        return finish();
    }

private:
    struct VideoState {
        bool started = false;
        bool finished = false;
    };

    CutResult stopped(const QString &error) const {
        if (m_cancel) {
            return {CutOutcome::Cancelled, {}};
        }

        return {CutOutcome::Failed, error};
    }

    CutResult openOutput() {
        const QByteArray muxer = muxerName(m_input.get(), m_request.targetPath);

        if (muxer.isEmpty()) {
            return stopped(QObject::tr("Files in the %1 format cannot be written.")
                               .arg(QString::fromLatin1(m_input->iformat->name)));
        }

        // The muxer gets the name of the target and not of the temporary file: the extension can matter to it, as MPEG-TS
        // writes the packets of M2TS for ".m2ts".
        int result = avformat_alloc_output_context2(&m_output.context, nullptr, muxer.constData(),
                                                    m_request.targetPath.toUtf8().constData());

        if (result < 0) {
            return stopped(QObject::tr("Cannot create the file: %1").arg(ffmpegError(result)));
        }

        AVFormatContext *output = m_output.context;
        output->interrupt_callback.callback = interruptCallback;
        output->interrupt_callback.opaque = const_cast<std::atomic_bool *>(&m_cancel);
        av_dict_copy(&output->metadata, m_input->metadata, 0);
        m_streamMap.assign(m_input->nb_streams, -1);

        for (unsigned int i = 0; i < m_input->nb_streams; ++i) {
            const AVStream *from = m_input->streams[i];

            if (!isCopied(from)) {
                continue;
            }

            AVStream *to = avformat_new_stream(output, nullptr);

            if (!to) {
                return stopped(ffmpegError(AVERROR(ENOMEM)));
            }

            result = avcodec_parameters_copy(to->codecpar, from->codecpar);

            if (result < 0) {
                return stopped(ffmpegError(result));
            }

            if (isCoverArt(from) && isMatroska(output) && !makeAttachment(from, to)) {
                return stopped(ffmpegError(AVERROR(ENOMEM)));
            }

            copyCodecTag(from, to, output);
            copySideData(from, to);
            to->time_base = from->time_base;
            to->avg_frame_rate = from->avg_frame_rate;
            to->r_frame_rate = from->r_frame_rate;
            to->sample_aspect_ratio = from->sample_aspect_ratio;
            to->disposition = from->disposition;
            av_dict_copy(&to->metadata, from->metadata, 0);
            m_streamMap[i] = to->index;
        }

        QString error;
        m_output.temporaryPath = createTemporaryFile(m_request.targetPath, &error);

        if (m_output.temporaryPath.isEmpty()) {
            return stopped(QObject::tr("Cannot create the file: %1").arg(error));
        }

        result = avio_open2(&output->pb, m_output.temporaryPath.toUtf8().constData(), AVIO_FLAG_WRITE,
                            &output->interrupt_callback, nullptr);

        if (result < 0) {
            return stopped(QObject::tr("Cannot create the file: %1").arg(ffmpegError(result)));
        }

        return {CutOutcome::Done, {}};
    }

    CutResult writeHeaderAndCoverArt() {
        int result = avformat_write_header(m_output.context, nullptr);

        if (result < 0) {
            return stopped(QObject::tr("Cannot write the file: %1").arg(ffmpegError(result)));
        }

        // Cover art comes with the first packets of a file, and seeking has skipped them.
        for (unsigned int i = 0; i < m_input->nb_streams; ++i) {
            const AVStream *from = m_input->streams[i];

            if (m_streamMap[i] < 0 || !isCoverArt(from) || !from->attached_pic.data ||
                m_output.context->streams[m_streamMap[i]]->codecpar->codec_type != AVMEDIA_TYPE_VIDEO) {
                continue;
            }

            AVPacket *picture = av_packet_clone(&from->attached_pic);

            if (!picture) {
                return stopped(ffmpegError(AVERROR(ENOMEM)));
            }

            picture->stream_index = m_streamMap[i];
            result = av_interleaved_write_frame(m_output.context, picture);
            av_packet_free(&picture);

            if (result < 0) {
                return stopped(QObject::tr("Cannot write the file: %1").arg(ffmpegError(result)));
            }
        }

        return {CutOutcome::Done, {}};
    }

    // Whether a packet belongs to the fragment. A video stream starts on a keyframe and drops what is displayed
    // before it (the leading frames of an open GOP need the previous group of pictures). It ends on the first packet
    // past the end, which for the main stream is the end keyframe; the leading frames of that keyframe need it, so
    // they go too.
    bool isInFragment(const AVPacket *packet, const AVStream *stream, std::optional<double> time) {
        if (stream->codecpar->codec_type != AVMEDIA_TYPE_VIDEO) {
            if (!time) {
                return m_videoStates[m_videoStream].started;
            }

            return *time >= m_start && (!m_end || *time < *m_end - timeTolerance);
        }

        VideoState &state = m_videoStates[stream->index];
        const bool isKey = (packet->flags & AV_PKT_FLAG_KEY) != 0;

        if (!state.started && isKey) {
            const std::optional<double> keyframeTime = keyframeSeconds(m_input.get(), packet, stream);
            state.started = keyframeTime && *keyframeTime >= m_start - timeTolerance;
        }

        if (m_end && time && *time >= *m_end - timeTolerance) {
            state.finished = true;
        }

        return state.started && !state.finished && (!time || *time >= m_start - timeTolerance);
    }

    // A muxer refuses a decoding time that goes back, and some files have them: FFmpeg derives the time of packets
    // without one (MPEG-PS), and streams get glitches. Such a packet gets the nearest allowed time. The first packets
    // of an MPEG-PS file can have no times at all after a seek back to its start, and a muxer does not accept that
    // either; with a presentation time it finds the decoding time itself.
    void keepDecodingTimesGrowing(AVPacket *packet, const AVStream *to) {
        std::int64_t &last = m_lastDecodingTimes[to->index];

        if (packet->dts == AV_NOPTS_VALUE) {
            if (packet->pts != AV_NOPTS_VALUE) {
                return;
            }

            packet->dts = last == AV_NOPTS_VALUE ? 0 : last + std::max<std::int64_t>(packet->duration, 1);
            packet->pts = packet->dts;
        } else if (last != AV_NOPTS_VALUE) {
            const bool mayRepeat = (m_output.context->oformat->flags & AVFMT_TS_NONSTRICT) != 0 ||
                                   to->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE;
            packet->dts = std::max(packet->dts, last + (mayRepeat ? 0 : 1));
        }

        if (packet->pts != AV_NOPTS_VALUE) {
            packet->pts = std::max(packet->pts, packet->dts);
        }

        last = packet->dts;
    }

    CutResult writePacket(AVPacket *packet, const AVStream *from) {
        const AVStream *to = m_output.context->streams[m_streamMap[from->index]];
        const std::int64_t shift = av_rescale_q(m_startInMicroseconds, AV_TIME_BASE_Q, from->time_base);

        if (packet->pts != AV_NOPTS_VALUE) {
            packet->pts -= shift;
        }

        if (packet->dts != AV_NOPTS_VALUE) {
            packet->dts -= shift;
        }

        av_packet_rescale_ts(packet, from->time_base, to->time_base);
        keepDecodingTimesGrowing(packet, to);
        packet->stream_index = to->index;
        packet->pos = -1;

        const int result = av_interleaved_write_frame(m_output.context, packet);

        if (result < 0) {
            return stopped(QObject::tr("Cannot write the file: %1").arg(ffmpegError(result)));
        }

        return {CutOutcome::Done, {}};
    }

    void reportProgress(double time) {
        const double length = m_lastSecond - m_start;

        if (length <= 0) {
            return;
        }

        const int percent = std::clamp(int((time - m_start) / length * 100), 0, 100);

        if (percent > m_percent) {
            m_percent = percent;
            m_progress(percent);
        }
    }

    CutResult copyPackets() {
        std::unique_ptr<AVPacket, void (*)(AVPacket *)> packetHolder(av_packet_alloc(), [](AVPacket *packet) {
            av_packet_free(&packet);
        });
        AVPacket *packet = packetHolder.get();
        m_videoStates.assign(m_input->nb_streams, {});
        m_lastDecodingTimes.assign(m_output.context->nb_streams, AV_NOPTS_VALUE);

        while (!m_cancel) {
            const int result = av_read_frame(m_input.get(), packet);

            if (result == AVERROR_EOF) {
                break;
            }

            if (result < 0) {
                return stopped(QObject::tr("Cannot read the video: %1").arg(ffmpegError(result)));
            }

            const AVStream *from = m_input->streams[packet->stream_index];
            const bool isKnown = size_t(packet->stream_index) < m_streamMap.size();

            if (!isKnown || m_streamMap[packet->stream_index] < 0 || isCoverArt(from)) {
                av_packet_unref(packet);

                continue;
            }

            const std::optional<double> time = packetSeconds(packet, from);

            if (isInFragment(packet, from, time)) {
                const bool isMainVideo = packet->stream_index == m_videoStream;

                if (const CutResult written = writePacket(packet, from); written.outcome != CutOutcome::Done) {
                    return written;
                }

                m_hasVideo = m_hasVideo || isMainVideo;

                if (time) {
                    reportProgress(*time);
                }
            }

            av_packet_unref(packet);

            if (m_videoStates[m_videoStream].finished && time && *time > *m_end + readAhead) {
                break;
            }
        }

        if (m_cancel) {
            return {CutOutcome::Cancelled, {}};
        }

        if (!m_hasVideo) {
            return stopped(QObject::tr("No keyframe was found at the start of the fragment."));
        }

        return {CutOutcome::Done, {}};
    }

    CutResult finish() {
        int result = av_write_trailer(m_output.context);

        if (result >= 0) {
            result = avio_closep(&m_output.context->pb);
        }

        if (result < 0) {
            return stopped(QObject::tr("Cannot write the file: %1").arg(ffmpegError(result)));
        }

        if (!QFile::rename(m_output.temporaryPath, m_request.targetPath)) {
            return stopped(QObject::tr("Cannot rename %1.").arg(m_output.temporaryPath));
        }

        m_output.finished = true;

        return {CutOutcome::Done, {}};
    }

    const CutRequest &m_request;
    const std::atomic_bool &m_cancel;
    const std::function<void(int)> &m_progress;
    InputContext m_input;
    // Declared after the input: nothing of it refers to the input, but it must be closed first when a cut stops.
    Output m_output;
    std::vector<int> m_streamMap;
    std::vector<VideoState> m_videoStates;
    // By output stream.
    std::vector<std::int64_t> m_lastDecodingTimes;
    int m_videoStream = -1;
    bool m_hasVideo = false;
    // On the time line of the packets.
    double m_start = 0;
    std::optional<double> m_end;
    double m_lastSecond = 0;
    std::int64_t m_startInMicroseconds = 0;
    int m_percent = 0;
};

} // namespace

CutResult cutFragment(const CutRequest &request, const std::atomic_bool &cancel,
                      const std::function<void(int)> &progress) {
    return Cutter(request, cancel, progress).run();
}

} // namespace svc
