#include "FragmentCutter.h"

#include "Markers.h"
#include "MediaInput.h"
#include "MediaOutput.h"
#include "VideoCropper.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/mem.h>
}

#include <QByteArrayList>
#include <QObject>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace svc {

namespace {

// Other streams may be stored a little behind the video: reading goes on this far past the end of the fragment.
constexpr double readAhead = 5;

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

class Cutter {
public:
    Cutter(const CutRequest &request, const std::atomic_bool &cancel, const std::function<void(int)> &progress)
        : m_request(request), m_cancel(cancel), m_progress(progress), m_output(request.targetPath, cancel) {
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

        if (const CutResult result = writeCoverArt(); result.outcome != CutOutcome::Done) {
            return result;
        }

        if (!seekToKeyframeBefore(m_input.get(), m_videoStream, m_start)) {
            return stopped(QObject::tr("Cannot seek in the video."));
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

        if (const QString error = m_output.create(muxer.constData()); !error.isEmpty()) {
            return stopped(error);
        }

        AVFormatContext *output = m_output.context();
        av_dict_copy(&output->metadata, m_input->metadata, 0);
        m_streamMap.assign(m_input->nb_streams, -1);

        for (unsigned int i = 0; i < m_input->nb_streams; ++i) {
            const AVStream *from = m_input->streams[i];

            if (!isCopied(from)) {
                continue;
            }

            AVStream *to = m_output.addStream(from);

            if (!to || (isCoverArt(from) && isMatroska(output) && !makeAttachment(from, to))) {
                return stopped(ffmpegError(AVERROR(ENOMEM)));
            }

            m_streamMap[i] = to->index;

            if (m_request.area && int(i) == m_videoStream) {
                const CutResult result = openCropper(from, to);

                if (result.outcome != CutOutcome::Done) {
                    return result;
                }
            }
        }

        if (const QString error = m_output.open(); !error.isEmpty()) {
            return stopped(error);
        }

        return {CutOutcome::Done, {}};
    }

    CutResult openCropper(const AVStream *from, AVStream *to) {
        m_cropper = std::make_unique<VideoCropper>();
        QString error = m_cropper->open(m_input.get(), m_videoStream, *m_request.area, m_start, m_output.context());

        if (error.isEmpty()) {
            error = m_cropper->describe(from, m_output.context(), to);
        }

        return error.isEmpty() ? CutResult{CutOutcome::Done, {}} : stopped(error);
    }

    // Cover art comes with the first packets of a file, and seeking skips them.
    CutResult writeCoverArt() {
        AVFormatContext *output = m_output.context();

        for (unsigned int i = 0; i < m_input->nb_streams; ++i) {
            const AVStream *from = m_input->streams[i];

            if (m_streamMap[i] < 0 || !isCoverArt(from) || !from->attached_pic.data ||
                output->streams[m_streamMap[i]]->codecpar->codec_type != AVMEDIA_TYPE_VIDEO) {
                continue;
            }

            AVPacket *picture = av_packet_clone(&from->attached_pic);

            if (!picture) {
                return stopped(ffmpegError(AVERROR(ENOMEM)));
            }

            picture->stream_index = m_streamMap[i];
            const int result = av_interleaved_write_frame(output, picture);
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
                const QString error =
                    isMainVideo && m_cropper ? m_cropper->process(packet, croppedPacketWriter()) : write(packet);

                if (!error.isEmpty()) {
                    return stopped(error);
                }

                m_hasVideo = m_hasVideo || isMainVideo;

                if (time) {
                    reportProgress(*time);
                }
            }

            av_packet_unref(packet);

            // The last pictures go to the file before the other streams are read on.
            if (m_cropper && m_videoStates[m_videoStream].finished && !m_cropperFinished) {
                if (const CutResult finished = finishCropper(); finished.outcome != CutOutcome::Done) {
                    return finished;
                }
            }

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

        return m_cropper && !m_cropperFinished ? finishCropper() : CutResult{CutOutcome::Done, {}};
    }

    QString write(AVPacket *packet) {
        const int stream = packet->stream_index;

        return m_output.write(packet, m_input->streams[stream], m_streamMap[stream], m_startInMicroseconds);
    }

    // An encoder can hold many pictures and give them all at the end, so a cancellation is checked here too.
    VideoCropper::PacketSink croppedPacketWriter() {
        return [this](AVPacket *packet) {
            if (m_cancel) {
                return ffmpegError(AVERROR_EXIT);
            }

            packet->stream_index = m_videoStream;

            return write(packet);
        };
    }

    CutResult finishCropper() {
        // Without any packet of the video the caller reports the error.
        m_cropperFinished = true;

        if (!m_hasVideo) {
            return {CutOutcome::Done, {}};
        }

        const QString error = m_cropper->finish(croppedPacketWriter());

        return error.isEmpty() ? CutResult{CutOutcome::Done, {}} : stopped(error);
    }

    CutResult finish() {
        QString error = m_output.close();

        if (error.isEmpty()) {
            error = m_output.rename();
        }

        if (!error.isEmpty()) {
            return stopped(error);
        }

        return {CutOutcome::Done, {}};
    }

    const CutRequest &m_request;
    const std::atomic_bool &m_cancel;
    const std::function<void(int)> &m_progress;
    InputContext m_input;
    // Declared after the input: nothing of it refers to the input, but it must be closed first when a cut stops.
    OutputFile m_output;
    // Only with an area of the picture.
    std::unique_ptr<VideoCropper> m_cropper;
    bool m_cropperFinished = false;
    std::vector<int> m_streamMap;
    std::vector<VideoState> m_videoStates;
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
