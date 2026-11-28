#include "AudioExporter.h"

#include "CoverPicture.h"
#include "FragmentNaming.h"
#include "Markers.h"
#include "MediaInput.h"
#include "MediaOutput.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#include <QFile>
#include <QObject>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace svc {

namespace {

// Audio can be stored ahead of the video: reading starts this far before the start of the fragment.
constexpr double readBehind = 5;
// And behind it: reading goes on this far past the end of the fragment.
constexpr double readAhead = 5;

// Where a container keeps a picture (F-39).
enum class PictureKind {
    None,
    AttachedPicture,
    MatroskaAttachment,
    OggComment,
};

struct Container {
    const char *muxer;
    const char *extension;
    PictureKind picture;
};

constexpr Container matroskaAudio{"matroska", "mka", PictureKind::MatroskaAttachment};

bool isPcm(AVCodecID codec) {
    const AVCodecDescriptor *descriptor = avcodec_descriptor_get(codec);

    return descriptor && std::strncmp(descriptor->name, "pcm_", 4) == 0;
}

// F-36.
std::optional<Container> usualContainer(AVCodecID codec) {
    switch (codec) {
    case AV_CODEC_ID_AAC:
    case AV_CODEC_ID_ALAC:
        return Container{"ipod", "m4a", PictureKind::AttachedPicture};
    case AV_CODEC_ID_MP3:
        return Container{"mp3", "mp3", PictureKind::AttachedPicture};
    case AV_CODEC_ID_MP2:
        return Container{"mp2", "mp2", PictureKind::None};
    case AV_CODEC_ID_AC3:
        return Container{"ac3", "ac3", PictureKind::None};
    case AV_CODEC_ID_EAC3:
        return Container{"eac3", "eac3", PictureKind::None};
    case AV_CODEC_ID_DTS:
        return Container{"dts", "dts", PictureKind::None};
    case AV_CODEC_ID_TRUEHD:
        return Container{"truehd", "thd", PictureKind::None};
    case AV_CODEC_ID_FLAC:
        return Container{"flac", "flac", PictureKind::AttachedPicture};
    case AV_CODEC_ID_OPUS:
        return Container{"opus", "opus", PictureKind::OggComment};
    case AV_CODEC_ID_VORBIS:
        return Container{"ogg", "ogg", PictureKind::OggComment};
    default:
        break;
    }

    if (isPcm(codec)) {
        return Container{"wav", "wav", PictureKind::None};
    }

    return std::nullopt;
}

// The usual container of the codec, if it accepts this variant of it (WAV does not take big-endian PCM), or Matroska.
std::optional<Container> containerFor(AVCodecID codec) {
    std::vector<Container> candidates;

    if (const std::optional<Container> usual = usualContainer(codec)) {
        candidates.push_back(*usual);
    }

    candidates.push_back(matroskaAudio);

    for (const Container &container : candidates) {
        const AVOutputFormat *format = av_guess_format(container.muxer, nullptr, nullptr);

        // A negative answer means that the muxer does not know: a raw muxer can name only one codec, and that of Ogg
        // depends on the encoders in the build.
        if (format && avformat_query_codec(format, codec, FF_COMPLIANCE_NORMAL) != 0) {
            return container;
        }
    }

    return std::nullopt;
}

class Exporter {
public:
    Exporter(const AudioExportRequest &request, const std::atomic_bool &cancel,
             const std::function<void(int)> &progress)
        : m_request(request), m_cancel(cancel), m_progress(progress) {
    }

    AudioExportResult run() {
        QString error;
        m_input = openInput(m_request.sourcePath, &m_cancel, &error);

        if (!m_input) {
            return stopped(QObject::tr("Cannot read the video: %1").arg(error));
        }

        const double offset = fileStartSeconds(m_input.get());

        if (m_request.start) {
            m_start = *m_request.start + offset;
        }

        if (m_request.end) {
            m_end = *m_request.end + offset;
        }

        m_firstSecond = m_start.value_or(offset);
        m_lastSecond = m_end.value_or(m_input->duration == AV_NOPTS_VALUE
                                          ? m_firstSecond
                                          : offset + double(m_input->duration) / AV_TIME_BASE);

        if (const AudioExportResult result = openOutputs(); result.outcome != CutOutcome::Done) {
            return result;
        }

        if (m_start && !seekToStart()) {
            return stopped(QObject::tr("Cannot seek in the video."));
        }

        for (unsigned int i = 0; i < m_input->nb_streams; ++i) {
            if (m_trackOfStream[i] < 0) {
                m_input->streams[i]->discard = AVDISCARD_ALL;
            }
        }

        if (const AudioExportResult result = copyPackets(); result.outcome != CutOutcome::Done) {
            return result;
        }

        return finish();
    }

private:
    struct Track {
        int stream = -1;
        std::unique_ptr<OutputFile> output;
        bool started = false;
        bool finished = false;
        bool hasAudio = false;
        // The output stream of an attached picture, -1 without one.
        int pictureStream = -1;
    };

    AudioExportResult stopped(const QString &error) const {
        if (m_cancel) {
            return {CutOutcome::Cancelled, {}, {}};
        }

        return {CutOutcome::Failed, error, {}};
    }

    static AudioExportResult done() {
        return {CutOutcome::Done, {}, {}};
    }

    AudioExportResult openOutputs() {
        std::vector<Container> containers;
        m_trackOfStream.assign(m_input->nb_streams, -1);

        for (unsigned int i = 0; i < m_input->nb_streams; ++i) {
            const AVCodecParameters *codec = m_input->streams[i]->codecpar;

            if (codec->codec_type != AVMEDIA_TYPE_AUDIO) {
                continue;
            }

            const std::optional<Container> container = containerFor(codec->codec_id);

            if (!container) {
                return stopped(QObject::tr("Audio in the %1 format cannot be written.")
                                   .arg(QString::fromLatin1(avcodec_get_name(codec->codec_id))));
            }

            m_trackOfStream[i] = int(m_tracks.size());
            m_tracks.push_back({int(i), nullptr, !m_start, false, false});
            containers.push_back(*container);
        }

        if (m_tracks.empty()) {
            return stopped(QObject::tr("The video has no audio track."));
        }

        const bool takesPicture = std::any_of(containers.begin(), containers.end(), [](const Container &container) {
            return container.picture != PictureKind::None;
        });

        if (takesPicture) {
            m_picture = coverPicture(m_input.get(), m_request.sourcePath, m_request.frameTime, m_cancel);
        }

        QStringList extensions;

        for (const Container &container : containers) {
            extensions.append(QString::fromLatin1(container.extension));
        }

        const QStringList paths = audioPaths(m_request.sourcePath, extensions);

        for (size_t i = 0; i < m_tracks.size(); ++i) {
            Track &track = m_tracks[i];
            track.output = std::make_unique<OutputFile>(paths[qsizetype(i)], m_cancel);

            if (const QString error = track.output->create(containers[i].muxer); !error.isEmpty()) {
                return stopped(error);
            }

            AVFormatContext *output = track.output->context();
            av_dict_copy(&output->metadata, m_input->metadata, 0);
            AVStream *to = track.output->addStream(m_input->streams[track.stream]);

            if (!to) {
                return stopped(ffmpegError(AVERROR(ENOMEM)));
            }

            // The only track of the file.
            to->disposition |= AV_DISPOSITION_DEFAULT;

            if (!addPicture(track, to, containers[i].picture)) {
                return stopped(ffmpegError(AVERROR(ENOMEM)));
            }

            if (const QString error = track.output->open(); !error.isEmpty()) {
                return stopped(error);
            }

            if (const QString error = writePicture(track); !error.isEmpty()) {
                return stopped(error);
            }
        }

        return done();
    }

    // F-39. False without memory.
    bool addPicture(Track &track, AVStream *audio, PictureKind kind) {
        if (m_picture.isNull() || kind == PictureKind::None) {
            return true;
        }

        if (kind == PictureKind::OggComment) {
            return av_dict_set(&audio->metadata, "METADATA_BLOCK_PICTURE", m_picture.flacPictureBlock().constData(),
                               0) >= 0;
        }

        AVStream *stream = avformat_new_stream(track.output->context(), nullptr);

        if (!stream) {
            return false;
        }

        AVCodecParameters *parameters = stream->codecpar;
        parameters->codec_id = m_picture.isPng ? AV_CODEC_ID_PNG : AV_CODEC_ID_MJPEG;

        if (kind == PictureKind::MatroskaAttachment) {
            const qsizetype size = m_picture.data.size();
            auto *data = static_cast<uint8_t *>(av_mallocz(size_t(size) + AV_INPUT_BUFFER_PADDING_SIZE));

            if (!data) {
                return false;
            }

            std::memcpy(data, m_picture.data.constData(), size_t(size));
            parameters->codec_type = AVMEDIA_TYPE_ATTACHMENT;
            parameters->extradata = data;
            parameters->extradata_size = int(size);

            return av_dict_set(&stream->metadata, "filename", m_picture.isPng ? "cover.png" : "cover.jpg", 0) >= 0 &&
                   av_dict_set(&stream->metadata, "mimetype", m_picture.mimeType(), 0) >= 0;
        }

        parameters->codec_type = AVMEDIA_TYPE_VIDEO;
        parameters->width = m_picture.width;
        parameters->height = m_picture.height;
        stream->disposition = AV_DISPOSITION_ATTACHED_PIC;
        stream->time_base = AVRational{1, 90000};
        track.pictureStream = stream->index;

        // ID3 and FLAC take the type of the picture from the comment.
        return av_dict_set(&stream->metadata, "comment", "Cover (front)", 0) >= 0;
    }

    // An attached picture is the only packet of its stream, written after the header.
    QString writePicture(const Track &track) {
        if (track.pictureStream < 0) {
            return {};
        }

        std::unique_ptr<AVPacket, void (*)(AVPacket *)> picture(av_packet_alloc(), [](AVPacket *packet) {
            av_packet_free(&packet);
        });

        if (!picture || av_new_packet(picture.get(), int(m_picture.data.size())) < 0) {
            return ffmpegError(AVERROR(ENOMEM));
        }

        std::memcpy(picture->data, m_picture.data.constData(), size_t(m_picture.data.size()));
        picture->stream_index = track.pictureStream;
        picture->flags |= AV_PKT_FLAG_KEY;
        picture->pts = 0;
        picture->dts = 0;
        const int result = av_interleaved_write_frame(track.output->context(), picture.get());

        return result < 0 ? QObject::tr("Cannot write the file: %1").arg(ffmpegError(result)) : QString();
    }

    bool seekToStart() {
        const double target = *m_start - readBehind;
        const int video = mainVideoStream(m_input.get());

        if (video >= 0) {
            return seekToKeyframeBefore(m_input.get(), video, target);
        }

        return seekBackward(m_input.get(), m_tracks.front().stream, target);
    }

    // Whether a packet belongs to the fragment (F-35). A packet without a time goes with its neighbours.
    bool isInFragment(Track &track, std::optional<double> time) {
        if (!time) {
            return track.started && !track.finished;
        }

        if (m_end && *time >= *m_end - timeTolerance) {
            track.finished = true;
        }

        const bool isInside = (!m_start || *time >= *m_start - timeTolerance) && !track.finished;
        track.started = track.started || isInside;

        return isInside;
    }

    void reportProgress(double time) {
        const double length = m_lastSecond - m_firstSecond;

        if (length <= 0) {
            return;
        }

        const int percent = std::clamp(int((time - m_firstSecond) / length * 100), 0, 100);

        if (percent > m_percent) {
            m_percent = percent;
            m_progress(percent);
        }
    }

    AudioExportResult copyPackets() {
        std::unique_ptr<AVPacket, void (*)(AVPacket *)> packetHolder(av_packet_alloc(), [](AVPacket *packet) {
            av_packet_free(&packet);
        });
        AVPacket *packet = packetHolder.get();
        const std::int64_t shift = std::llround(m_firstSecond * AV_TIME_BASE);

        while (!m_cancel) {
            const int result = av_read_frame(m_input.get(), packet);

            if (result == AVERROR_EOF) {
                break;
            }

            if (result < 0) {
                return stopped(QObject::tr("Cannot read the video: %1").arg(ffmpegError(result)));
            }

            const bool isKnown = size_t(packet->stream_index) < m_trackOfStream.size();

            if (!isKnown || m_trackOfStream[packet->stream_index] < 0) {
                av_packet_unref(packet);

                continue;
            }

            Track &track = m_tracks[m_trackOfStream[packet->stream_index]];
            const AVStream *from = m_input->streams[packet->stream_index];
            const std::optional<double> time = packetSeconds(packet, from);

            if (isInFragment(track, time)) {
                if (const QString error = track.output->write(packet, from, 0, shift); !error.isEmpty()) {
                    return stopped(error);
                }

                track.hasAudio = true;

                if (time) {
                    reportProgress(*time);
                }
            }

            av_packet_unref(packet);

            const bool isFinished = std::all_of(m_tracks.begin(), m_tracks.end(), [](const Track &each) {
                return each.finished;
            });

            if (isFinished || (m_end && time && *time > *m_end + readAhead)) {
                break;
            }
        }

        if (m_cancel) {
            return {CutOutcome::Cancelled, {}, {}};
        }

        return done();
    }

    // Tracks without audio in the fragment give no file (F-35). A file gets its name only when all of them have been
    // written, and an error with one of the names takes away the others.
    AudioExportResult finish() {
        std::vector<OutputFile *> outputs;

        for (const Track &track : m_tracks) {
            if (track.hasAudio) {
                outputs.push_back(track.output.get());
            }
        }

        if (outputs.empty()) {
            return stopped(QObject::tr("The fragment has no audio."));
        }

        for (OutputFile *output : outputs) {
            if (const QString error = output->close(); !error.isEmpty()) {
                return stopped(error);
            }
        }

        AudioExportResult result = done();

        for (OutputFile *output : outputs) {
            if (const QString error = output->rename(); !error.isEmpty()) {
                for (const QString &path : std::as_const(result.paths)) {
                    QFile::remove(path);
                }

                return stopped(error);
            }

            result.paths.append(output->targetPath());
        }

        return result;
    }

    const AudioExportRequest &m_request;
    const std::atomic_bool &m_cancel;
    const std::function<void(int)> &m_progress;
    InputContext m_input;
    // Declared after the input, so that the files are closed first when an export stops.
    std::vector<Track> m_tracks;
    // Index in m_tracks by input stream, -1 for other streams.
    std::vector<int> m_trackOfStream;
    CoverPicture m_picture;
    // On the time line of the packets.
    std::optional<double> m_start;
    std::optional<double> m_end;
    double m_firstSecond = 0;
    double m_lastSecond = 0;
    int m_percent = 0;
};

} // namespace

AudioExportResult exportAudio(const AudioExportRequest &request, const std::atomic_bool &cancel,
                              const std::function<void(int)> &progress) {
    return Exporter(request, cancel, progress).run();
}

} // namespace svc
