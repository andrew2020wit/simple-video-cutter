#include "AudioExporter.h"
#include "FragmentCutter.h"
#include "FrameGrabber.h"
#include "KeyframeFinder.h"
#include "KeyframeScanner.h"
#include "MediaInput.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRectF>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <vector>

using namespace svc;

namespace {

QString sample(const char *name) {
    return QStringLiteral(SVC_TEST_DATA_DIR "/") + QString::fromLatin1(name);
}

// What the tests look at in a file.
struct Summary {
    QString format;
    std::vector<AVCodecID> codecs;
    std::vector<AVMediaType> types;
    std::vector<QString> languages;
    // Of the main video stream, in presentation time and order.
    std::vector<double> keyframes;
    std::vector<double> frames;
    double firstAudio = -1;
    double lastAudio = -1;
    int audioPackets = 0;
    // Of all audio streams, in the order of reading.
    std::vector<double> audioTimes;
    // Of the packets of each stream.
    std::vector<qint64> bytes;
    int subtitlePackets = 0;
    int coverArt = 0;
    // The first cover art.
    AVCodecID coverCodec = AV_CODEC_ID_NONE;
    int coverWidth = 0;
    int coverHeight = 0;
    QByteArray cover;
    double duration = 0;
};

Summary summarize(const QString &path) {
    QString error;
    const InputContext input = openInput(path, nullptr, &error);
    Summary summary;

    if (!input) {
        qWarning() << path << error;

        return summary;
    }

    const int video = mainVideoStream(input.get());
    const double offset = fileStartSeconds(input.get());
    summary.format = QString::fromLatin1(input->iformat->name);
    summary.duration = double(input->duration) / AV_TIME_BASE;

    for (unsigned int i = 0; i < input->nb_streams; ++i) {
        const AVStream *stream = input->streams[i];
        const AVDictionaryEntry *language = av_dict_get(stream->metadata, "language", nullptr, 0);
        summary.codecs.push_back(stream->codecpar->codec_id);
        summary.types.push_back(stream->codecpar->codec_type);
        summary.languages.push_back(language ? QString::fromUtf8(language->value) : QString());

        if ((stream->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0 && summary.coverArt++ == 0) {
            summary.coverCodec = stream->codecpar->codec_id;
            summary.coverWidth = stream->codecpar->width;
            summary.coverHeight = stream->codecpar->height;
            summary.cover = QByteArray(reinterpret_cast<const char *>(stream->attached_pic.data),
                                       stream->attached_pic.size);
        }
    }

    AVPacket *packet = av_packet_alloc();
    summary.bytes.assign(input->nb_streams, 0);

    while (av_read_frame(input.get(), packet) >= 0) {
        const AVStream *stream = input->streams[packet->stream_index];
        const double time = packetSeconds(packet, stream).value_or(0) - offset;
        summary.bytes[size_t(packet->stream_index)] += packet->size;

        if (packet->stream_index == video) {
            summary.frames.push_back(time);

            if (packet->flags & AV_PKT_FLAG_KEY) {
                summary.keyframes.push_back(time);
            }
        } else if (stream->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            if (summary.audioPackets == 0) {
                summary.firstAudio = time;
            }

            summary.lastAudio = time;
            ++summary.audioPackets;
            summary.audioTimes.push_back(time);
        } else if (stream->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE) {
            ++summary.subtitlePackets;
        }

        av_packet_unref(packet);
    }

    av_packet_free(&packet);
    std::sort(summary.frames.begin(), summary.frames.end());

    return summary;
}

bool closeTo(double first, double second, double tolerance) {
    return std::abs(first - second) <= tolerance;
}

struct DecodedFrame {
    double time = 0;
    QByteArray pixels;
};

// Every frame of the main video stream, decoded from the start of the file without seeking, in presentation order. The
// pixels are those of FrameGrabber for a picture of the size of the video.
std::vector<DecodedFrame> decodeAllFrames(const QString &path) {
    QString error;
    const InputContext input = openInput(path, nullptr, &error);
    std::vector<DecodedFrame> frames;

    if (!input) {
        return frames;
    }

    const int video = mainVideoStream(input.get());
    const AVStream *stream = input->streams[video];
    const double offset = fileStartSeconds(input.get());
    const AVCodec *decoder = avcodec_find_decoder(stream->codecpar->codec_id);
    AVCodecContext *codec = avcodec_alloc_context3(decoder);
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();

    const auto receive = [&] {
        while (avcodec_receive_frame(codec, frame) == 0) {
            const int width = frame->width;
            const int height = frame->height;
            SwsContext *converter = sws_getContext(width, height, AVPixelFormat(frame->format), width, height,
                                                   AV_PIX_FMT_RGB32, SWS_BILINEAR, nullptr, nullptr, nullptr);
            QByteArray pixels(qsizetype(width) * height * 4, Qt::Uninitialized);
            std::uint8_t *destination[4] = {reinterpret_cast<std::uint8_t *>(pixels.data()), nullptr, nullptr,
                                            nullptr};
            const int destinationStride[4] = {width * 4, 0, 0, 0};
            sws_scale(converter, frame->data, frame->linesize, 0, height, destination, destinationStride);
            sws_freeContext(converter);
            frames.push_back({double(frame->best_effort_timestamp) * av_q2d(stream->time_base) - offset, pixels});
            av_frame_unref(frame);
        }
    };

    if (avcodec_parameters_to_context(codec, stream->codecpar) >= 0 && avcodec_open2(codec, decoder, nullptr) >= 0) {
        while (av_read_frame(input.get(), packet) >= 0) {
            if (packet->stream_index == video) {
                avcodec_send_packet(codec, packet);
                receive();
            }

            av_packet_unref(packet);
        }

        avcodec_send_packet(codec, nullptr);
        receive();
    }

    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&codec);

    return frames;
}

} // namespace

class TestMedia : public QObject {
    Q_OBJECT

private:
    static constexpr double frame = 0.04;

    QTemporaryDir m_folder;

    CutResult cut(const char *name, double start, std::optional<double> end, const QString &target) {
        const std::atomic_bool cancel = false;
        const auto ignoreProgress = [](int) {
        };

        return cutFragment({sample(name), target, start, end, std::nullopt}, cancel, ignoreProgress);
    }

    // A copy of a sample in a folder of its own: the audio files of an export go next to the video.
    QString copyOfSample(const QString &name, const QString &folderName) {
        const QString path = m_folder.filePath(folderName + u'/' + name);

        if (QDir(m_folder.path()).mkpath(folderName)) {
            QFile::copy(sample(name.toLatin1().constData()), path);
        }

        return path;
    }

    static AudioExportResult exportAudioOf(const QString &path, std::optional<double> start, std::optional<double> end,
                                           std::optional<double> frameTime = std::nullopt) {
        const std::atomic_bool cancel = false;
        const auto ignoreProgress = [](int) {
        };

        return exportAudio({path, start, end, frameTime}, cancel, ignoreProgress);
    }

private slots:
    void initTestCase() {
        QVERIFY(m_folder.isValid());
    }

    void unsupportedFiles() {
        QString error;

        QVERIFY(!KeyframeFinder::open(sample("audio-only.m4a"), &error));
        QVERIFY(!error.isEmpty());

        error.clear();
        QVERIFY(!KeyframeFinder::open(sample("no-such-file.mkv"), &error));
        QVERIFY(!error.isEmpty());
    }

    void neighbours_data() {
        QTest::addColumn<QString>("name");

        QTest::newRow("mp4") << "sample.mp4";
        QTest::newRow("mkv") << "sample.mkv";
        QTest::newRow("ts") << "sample.ts";
        QTest::newRow("open gop") << "open-gop.mkv";
    }

    void neighbours() {
        QFETCH(QString, name);

        const QByteArray file = name.toLatin1();
        const std::vector<double> keyframes = summarize(sample(file.constData())).keyframes;
        QCOMPARE(int(keyframes.size()), 3);

        QString error;
        const auto finder = KeyframeFinder::open(sample(file.constData()), &error);
        QVERIFY2(finder, qPrintable(error));

        // In MPEG-TS the audio starts first, so the first keyframe is a little after the time 0.
        KeyframeNeighbours around = finder->neighbours(0);
        QVERIFY(closeTo(around.before ? *around.before : *around.after, keyframes[0], 0.001));

        // A seek to the first keyframe must not land past it.
        around = finder->neighbours(keyframes[0]);
        QVERIFY(closeTo(*around.before, keyframes[0], 0.001));
        QVERIFY(closeTo(*around.after, keyframes[1], 0.001));

        around = finder->neighbours(keyframes[1]);
        QVERIFY(closeTo(*around.before, keyframes[1], 0.001));
        QVERIFY(closeTo(*around.after, keyframes[2], 0.001));

        around = finder->neighbours(keyframes[1] + 1);
        QVERIFY(closeTo(*around.before, keyframes[1], 0.001));
        QVERIFY(closeTo(*around.after, keyframes[2], 0.001));

        // A second search goes back in the file.
        around = finder->neighbours(keyframes[0] + 1);
        QVERIFY(closeTo(*around.before, keyframes[0], 0.001));
        QVERIFY(closeTo(*around.after, keyframes[1], 0.001));

        around = finder->neighbours(keyframes[2] + 1.5);
        QVERIFY(closeTo(*around.before, keyframes[2], 0.001));
        QVERIFY(!around.after);

        around = finder->neighbours(keyframes[1] - 0.1);
        QVERIFY(closeTo(*around.before, keyframes[0], 0.001));
    }

    // Just after a seek MPEG-PS gives wrong times: a search and a scan must agree on every keyframe all the same.
    void programStreamNeighbours() {
        const std::vector<double> keyframes = summarize(sample("sample.mpg")).keyframes;
        QVERIFY(keyframes.size() > 3);

        QString error;
        const auto finder = KeyframeFinder::open(sample("sample.mpg"), &error);
        QVERIFY2(finder, qPrintable(error));

        for (size_t i = 0; i < keyframes.size(); ++i) {
            const KeyframeNeighbours around = finder->neighbours(keyframes[i]);
            QVERIFY(closeTo(*around.before, keyframes[i], 0.001));

            if (i + 1 < keyframes.size()) {
                QVERIFY(closeTo(*around.after, keyframes[i + 1], 0.001));
            } else {
                QVERIFY(!around.after);
            }
        }
    }

    void programStreamFragments() {
        const std::vector<double> keyframes = summarize(sample("sample.mpg")).keyframes;
        QVERIFY(keyframes.size() > 3);

        for (size_t i = 0; i + 1 < keyframes.size(); ++i) {
            const QString target = m_folder.filePath(QStringLiteral("program-stream-%1.mpg").arg(i));
            const CutResult result = cut("sample.mpg", keyframes[i], keyframes[i + 1], target);
            QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));

            // The groups of pictures are open: the last frames before the end keyframe need it, so they are not copied.
            const Summary fragment = summarize(target);
            QCOMPARE(int(fragment.keyframes.size()), 1);
            QVERIFY(closeTo(fragment.frames.size() * frame, keyframes[i + 1] - keyframes[i], 3 * frame));

            // A fragment is opened after the cut: its only keyframe is decoded before the start time of the file.
            QString error;
            const auto finder = KeyframeFinder::open(target, &error);
            QVERIFY2(finder, qPrintable(error));

            const KeyframeNeighbours around = finder->neighbours(0);
            QVERIFY(around.before.has_value());
            QVERIFY(!around.after);
        }

        const QString target = m_folder.filePath(QStringLiteral("program-stream-to-end.mpg"));
        const CutResult result = cut("sample.mpg", keyframes[1], std::nullopt, target);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));
        QCOMPARE(int(summarize(target).keyframes.size()), int(keyframes.size()) - 1);
    }

    // F-19: a fragment replaces the source, so the next cut often starts at its first keyframe.
    void programStreamFragmentOfAFragment() {
        const std::vector<double> keyframes = summarize(sample("sample.mpg")).keyframes;
        const QString first = m_folder.filePath(QStringLiteral("program-stream-first.mpg"));
        const CutResult firstResult = cut("sample.mpg", keyframes[1], keyframes[3], first);
        QVERIFY2(firstResult.outcome == CutOutcome::Done, qPrintable(firstResult.error));

        QString error;
        const auto finder = KeyframeFinder::open(first, &error);
        QVERIFY2(finder, qPrintable(error));

        const KeyframeNeighbours around = finder->neighbours(0);
        QVERIFY(around.before.has_value());
        QVERIFY(around.after.has_value());

        const std::atomic_bool cancel = false;
        const auto ignoreProgress = [](int) {
        };
        const QString second = m_folder.filePath(QStringLiteral("program-stream-second.mpg"));
        const CutResult secondResult = cutFragment(
            {first, second, *around.before, *around.after, std::nullopt}, cancel, ignoreProgress);
        QVERIFY2(secondResult.outcome == CutOutcome::Done, qPrintable(secondResult.error));

        const Summary fragment = summarize(second);
        QCOMPARE(int(fragment.keyframes.size()), 1);
        QVERIFY(closeTo(fragment.frames.size() * frame, *around.after - *around.before, 3 * frame));
    }

    void scansAllKeyframes_data() {
        QTest::addColumn<QString>("name");

        QTest::newRow("mp4") << "sample.mp4";
        QTest::newRow("mkv") << "sample.mkv";
        QTest::newRow("ts") << "sample.ts";
        QTest::newRow("open gop") << "open-gop.mkv";
    }

    void scansAllKeyframes() {
        QFETCH(QString, name);

        const QByteArray file = name.toLatin1();
        const std::vector<double> expected = summarize(sample(file.constData())).keyframes;
        const std::atomic_bool cancel = false;
        std::vector<double> keyframes;

        scanKeyframes(sample(file.constData()), cancel, [&keyframes](const std::vector<double> &batch) {
            keyframes.insert(keyframes.end(), batch.begin(), batch.end());
        });

        QCOMPARE(keyframes.size(), expected.size());

        for (size_t i = 0; i < expected.size(); ++i) {
            QVERIFY(closeTo(keyframes[i], expected[i], 0.001));
        }
    }

    void scanOfAnUnreadableFileFindsNothing() {
        const std::atomic_bool cancel = false;
        bool called = false;

        scanKeyframes(sample("no-such-file.mkv"), cancel, [&called](const std::vector<double> &) {
            called = true;
        });
        scanKeyframes(sample("audio-only.m4a"), cancel, [&called](const std::vector<double> &) {
            called = true;
        });

        QVERIFY(!called);
    }

    void cancelledScanFindsNothing() {
        const std::atomic_bool cancel = true;
        bool called = false;

        scanKeyframes(sample("sample.mkv"), cancel, [&called](const std::vector<double> &) {
            called = true;
        });

        QVERIFY(!called);
    }

    void cutsBetweenKeyframes_data() {
        QTest::addColumn<QString>("name");

        QTest::newRow("mp4") << "sample.mp4";
        QTest::newRow("mkv") << "sample.mkv";
        QTest::newRow("ts") << "sample.ts";
    }

    // The fragment between two keyframes 2 s apart has two seconds of frames, starts on a keyframe at the start of
    // the file and does not contain the end keyframe (F-27).
    void cutsBetweenKeyframes() {
        QFETCH(QString, name);

        const QByteArray file = name.toLatin1();
        const Summary source = summarize(sample(file.constData()));
        const QString target = m_folder.filePath(QStringLiteral("between-") + name);
        const CutResult result = cut(file.constData(), source.keyframes[1], source.keyframes[2], target);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));

        const Summary fragment = summarize(target);

        QCOMPARE(fragment.format, source.format);
        QVERIFY(fragment.codecs == source.codecs);
        QVERIFY(fragment.languages == source.languages);
        QCOMPARE(int(fragment.frames.size()), 50);
        QCOMPARE(int(fragment.keyframes.size()), 1);
        QVERIFY(closeTo(fragment.frames.front(), 0, 0.1));
        QVERIFY(closeTo(fragment.frames.back() - fragment.frames.front(), 2 - frame, 0.001));
        QVERIFY(closeTo(fragment.firstAudio, fragment.frames.front(), 0.1));
        QVERIFY(closeTo(fragment.lastAudio, fragment.frames.back(), 0.1));
        QVERIFY(!QFile::exists(target + QStringLiteral(".part")));
    }


    void savesAnAreaOfThePicture_data() {
        QTest::addColumn<QString>("name");
        // In the picture as it is shown and as it is stored: 32 x 24 pixels.
        QTest::addColumn<QRectF>("area");
        QTest::addColumn<QRect>("pixels");
        QTest::addColumn<int>("rotation");

        const QRectF area(16.0 / 64, 8.0 / 36, 32.0 / 64, 24.0 / 36);
        const QRect pixels(16, 8, 32, 24);

        QTest::newRow("mp4") << "sample.mp4" << area << pixels << 0;
        QTest::newRow("mkv") << "sample.mkv" << area << pixels << 0;
        QTest::newRow("ts") << "sample.ts" << area << pixels << 0;
        QTest::newRow("mpeg-ps") << "sample.mpg" << area << pixels << 0;
        QTest::newRow("open gop") << "open-gop.mkv" << area << pixels << 0;
        // Turned clockwise by 270 degrees: the left column of the stored picture is the bottom row of the shown one.
        QTest::newRow("rotated") << "rotated.mp4" << QRectF(8.0 / 36, 8.0 / 64, 24.0 / 36, 32.0 / 64)
                                 << QRect(24, 8, 32, 24) << 270;
    }

    // F-41, F-42: the pictures of the area are those of the source, at the same times, and the other streams are copied.
    void savesAnAreaOfThePicture() {
        QFETCH(QString, name);
        QFETCH(QRectF, area);
        QFETCH(QRect, pixels);
        QFETCH(int, rotation);

        const QString path = sample(name.toLatin1().constData());
        const std::vector<double> keyframes = summarize(path).keyframes;
        const QString copyPath = m_folder.filePath(QStringLiteral("copy-") + name);
        const QString areaPath = m_folder.filePath(QStringLiteral("area-") + name);
        const std::atomic_bool cancel = false;
        const auto ignoreProgress = [](int) {
        };
        CutRequest request{path, copyPath, keyframes[1], keyframes[2], std::nullopt};
        const CutResult copyResult = cutFragment(request, cancel, ignoreProgress);
        QVERIFY2(copyResult.outcome == CutOutcome::Done, qPrintable(copyResult.error));

        request.targetPath = areaPath;
        request.area = CropArea{area.x(), area.y(), area.width(), area.height()};
        const CutResult areaResult = cutFragment(request, cancel, ignoreProgress);
        QVERIFY2(areaResult.outcome == CutOutcome::Done, qPrintable(areaResult.error));

        const Summary copy = summarize(copyPath);
        const Summary cropped = summarize(areaPath);
        QCOMPARE(cropped.format, copy.format);
        QVERIFY(cropped.codecs == copy.codecs);
        QVERIFY(cropped.languages == copy.languages);
        QCOMPARE(cropped.audioPackets, copy.audioPackets);
        QCOMPARE(cropped.subtitlePackets, copy.subtitlePackets);
        QVERIFY(closeTo(cropped.firstAudio - cropped.frames.front(), copy.firstAudio - copy.frames.front(), 0.002));
        QVERIFY(!QFile::exists(areaPath + QStringLiteral(".part")));

        QString error;
        const InputContext input = openInput(areaPath, nullptr, &error);
        QVERIFY2(input, qPrintable(error));

        const AVStream *stream = input->streams[mainVideoStream(input.get())];
        QCOMPARE(QSize(stream->codecpar->width, stream->codecpar->height), pixels.size());
        QCOMPARE(displayRotation(stream), rotation);

        const std::vector<DecodedFrame> expected = decodeAllFrames(copyPath);
        const std::vector<DecodedFrame> actual = decodeAllFrames(areaPath);
        QVERIFY(!expected.empty());
        QCOMPARE(actual.size(), expected.size());

        // Most pictures of MPEG-PS have no time of their own, and FFmpeg derives it a few frames off.
        const double tolerance = name.endsWith(QStringLiteral(".mpg")) ? 3 * frame + 0.002 : 0.002;

        for (size_t i = 0; i < actual.size(); ++i) {
            QVERIFY(closeTo(actual[i].time - actual[0].time, expected[i].time - expected[0].time, tolerance));

            qint64 difference = 0;

            for (int y = 0; y < pixels.height(); ++y) {
                const char *actualRow = actual[i].pixels.constData() + qsizetype(y) * pixels.width() * 4;
                const char *expectedRow =
                    expected[i].pixels.constData() + (qsizetype(y + pixels.y()) * 64 + pixels.x()) * 4;

                for (int byte = 0; byte < pixels.width() * 4; ++byte) {
                    difference += std::abs(int(uchar(actualRow[byte])) - int(uchar(expectedRow[byte])));
                }
            }

            const double meanDifference = double(difference) / (pixels.width() * pixels.height() * 3);
            QVERIFY2(meanDifference < 10, qPrintable(QString::number(meanDifference)));
        }
    }

    void cancelledSavingOfAnAreaLeavesNoFile() {
        const QString target = m_folder.filePath(QStringLiteral("cancelled-area.mp4"));
        std::atomic_bool cancel = false;
        const CutResult result = cutFragment({sample("sample.mp4"), target, 0, std::nullopt, CropArea{0, 0, 1, 1}},
                                             cancel, [&cancel](int) { cancel = true; });

        QCOMPARE(result.outcome, CutOutcome::Cancelled);
        QVERIFY(!QFile::exists(target));
        QVERIFY(!QFile::exists(target + QStringLiteral(".part")));
    }

    void cutsToTheEndOfTheVideo() {
        const QString target = m_folder.filePath(QStringLiteral("to-end.mp4"));
        const CutResult result = cut("sample.mp4", 4, std::nullopt, target);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));

        const Summary fragment = summarize(target);
        QCOMPARE(int(fragment.frames.size()), 50);
        QVERIFY(closeTo(fragment.frames.front(), 0, 0.001));
    }

    void cutsFromTheFirstKeyframe() {
        const QString target = m_folder.filePath(QStringLiteral("from-start.mkv"));
        const CutResult result = cut("sample.mkv", 0, 2, target);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));

        const Summary fragment = summarize(target);
        QCOMPARE(int(fragment.frames.size()), 50);
    }

    // F-23: subtitles keep only their cues inside the fragment; the attachment stream goes along.
    void copiesAllStreams() {
        const QString target = m_folder.filePath(QStringLiteral("streams.mkv"));
        const CutResult result = cut("sample.mkv", 2, 4, target);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));

        const Summary fragment = summarize(target);
        const std::vector<AVMediaType> types = {AVMEDIA_TYPE_VIDEO, AVMEDIA_TYPE_AUDIO, AVMEDIA_TYPE_AUDIO,
                                                AVMEDIA_TYPE_SUBTITLE, AVMEDIA_TYPE_ATTACHMENT};
        QVERIFY(fragment.types == types);
        QCOMPARE(fragment.subtitlePackets, 1);
    }

    void keepsCoverArt_data() {
        QTest::addColumn<QString>("name");

        QTest::newRow("mp4") << "cover.mp4";
        QTest::newRow("mkv") << "cover.mkv";
    }

    void keepsCoverArt() {
        QFETCH(QString, name);

        const QByteArray file = name.toLatin1();
        const Summary source = summarize(sample(file.constData()));
        const QString target = m_folder.filePath(QStringLiteral("cut-") + name);
        const CutResult result = cut(file.constData(), source.keyframes[1], source.keyframes[2], target);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));

        const Summary fragment = summarize(target);
        QCOMPARE(source.coverArt, 1);
        QCOMPARE(fragment.coverArt, 1);
        QVERIFY(fragment.types == source.types);
        QCOMPARE(int(fragment.frames.size()), 50);
    }

    // The frames before the start keyframe in display order need the previous group of pictures.
    void dropsLeadingFramesOfAnOpenGop() {
        // The times of the keyframes depend on the start time of the file, and FFmpeg versions disagree on it here: the
        // audio starts before 0.
        const Summary source = summarize(sample("open-gop.mkv"));
        const double length = source.keyframes[2] - source.keyframes[1];
        const QString target = m_folder.filePath(QStringLiteral("open-gop-cut.mkv"));
        const CutResult result = cut("open-gop.mkv", source.keyframes[1], source.keyframes[2], target);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));

        const Summary fragment = summarize(target);
        QVERIFY2(fragment.frames.front() >= -0.001, qPrintable(QString::number(fragment.frames.front())));
        QVERIFY2(fragment.frames.back() < length, qPrintable(QString::number(fragment.frames.back())));
        QVERIFY2(closeTo(fragment.keyframes.front(), 0, 0.001), qPrintable(QString::number(fragment.keyframes.front())));
    }

    void cancelledCutLeavesNoFile() {
        const QString target = m_folder.filePath(QStringLiteral("cancelled.mkv"));
        std::atomic_bool cancel = false;
        const auto cancelOnProgress = [&cancel](int) {
            cancel = true;
        };
        const CutResult result = cutFragment({sample("sample.mkv"), target, 0, 4}, cancel, cancelOnProgress);

        QVERIFY(result.outcome == CutOutcome::Cancelled);
        QVERIFY(!QFile::exists(target));
        QVERIFY(!QFile::exists(target + QStringLiteral(".part")));
    }

    // The packets of M2TS are 4 bytes longer than those of MPEG-TS, which start with the sync byte.
    void writesM2tsForItsExtension() {
        const QString target = m_folder.filePath(QStringLiteral("fragment.m2ts"));
        const CutResult result = cut("sample.ts", 2, 4, target);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));

        QFile file(target);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.size() % 192, 0);
        QCOMPARE(file.read(5).at(4), char(0x47));
    }

    // F-26: a file with the name of the temporary file is not ours.
    void keepsAFileNamedLikeTheTemporaryOne_data() {
        QTest::addColumn<QString>("source");
        QTest::addColumn<bool>("succeeds");

        QTest::newRow("done") << "sample.mkv" << true;
        QTest::newRow("failed") << "no-such-file.mkv" << false;
    }

    void keepsAFileNamedLikeTheTemporaryOne() {
        QFETCH(QString, source);
        QFETCH(bool, succeeds);

        const QString target = m_folder.filePath(QStringLiteral("taken-") + source);
        const QString other = target + QStringLiteral(".part");
        QFile file(other);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("not ours"), qint64(8));
        file.close();

        const CutResult result = cut(source.toLatin1().constData(), 2, 4, target);

        QCOMPARE(result.outcome == CutOutcome::Done, succeeds);
        QCOMPARE(QFile::exists(target), succeeds);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("not ours"));
        QVERIFY(!QFile::exists(target + QStringLiteral(".2.part")));
    }

    void failedCutLeavesNoFile() {
        const QString target = m_folder.filePath(QStringLiteral("no-such-folder/fragment.mkv"));
        const CutResult result = cut("sample.mkv", 2, 4, target);

        QVERIFY(result.outcome == CutOutcome::Failed);
        QVERIFY(!result.error.isEmpty());
        QVERIFY(!QFile::exists(target));
    }

    void reportsProgress() {
        const QString target = m_folder.filePath(QStringLiteral("progress.mkv"));
        const std::atomic_bool cancel = false;
        std::vector<int> values;
        const auto keep = [&values](int percent) {
            values.push_back(percent);
        };
        const CutResult result = cutFragment({sample("sample.mkv"), target, 0, 4}, cancel, keep);

        QVERIFY(result.outcome == CutOutcome::Done);
        QVERIFY(!values.empty());
        QVERIFY(std::is_sorted(values.begin(), values.end()));
        QVERIFY(values.back() > 90);
    }

    void countsAudioTracks_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<int>("count");

        QTest::newRow("one") << "sample.mp4" << 1;
        QTest::newRow("two") << "sample.mkv" << 2;
        QTest::newRow("eight") << "audio-tracks.mkv" << 8;
    }

    void countsAudioTracks() {
        QFETCH(QString, name);
        QFETCH(int, count);

        QString error;
        const auto finder = KeyframeFinder::open(sample(name.toLatin1().constData()), &error);
        QVERIFY2(finder, qPrintable(error));
        QCOMPARE(finder->audioTrackCount(), count);
    }

    // F-34, F-37: a file for each audio track, with only that track and its language.
    void exportsEachAudioTrack() {
        const QString source = copyOfSample(QStringLiteral("sample.mkv"), QStringLiteral("tracks"));
        QVERIFY(QFile::exists(source));
        const QDir folder = QFileInfo(source).dir();
        const Summary original = summarize(source);

        AudioExportResult result = exportAudioOf(source, std::nullopt, std::nullopt);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));
        QCOMPARE(result.paths, (QStringList{folder.filePath(QStringLiteral("sample-1-track1.m4a")),
                                            folder.filePath(QStringLiteral("sample-1-track2.m4a"))}));

        const QStringList languages = {QStringLiteral("eng"), QStringLiteral("ukr")};

        for (qsizetype i = 0; i < result.paths.size(); ++i) {
            const Summary audio = summarize(result.paths[i]);
            QVERIFY(audio.types == std::vector<AVMediaType>{AVMEDIA_TYPE_AUDIO});
            QVERIFY(audio.codecs == std::vector<AVCodecID>{AV_CODEC_ID_AAC});
            QCOMPARE(audio.languages.front(), languages[i]);
            QCOMPARE(audio.audioPackets * 2, original.audioPackets);
        }

        result = exportAudioOf(source, std::nullopt, std::nullopt);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));
        QCOMPARE(result.paths.front(), folder.filePath(QStringLiteral("sample-2-track1.m4a")));
    }

    // F-35: the audio packets between the markers.
    void exportsTheAudioOfAFragment_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("audioName");

        QTest::newRow("mp4") << "sample.mp4" << "sample-1.m4a";
        QTest::newRow("ts") << "sample.ts" << "sample-1.m4a";
        QTest::newRow("mpeg-ps") << "sample.mpg" << "sample-1.mp2";
        QTest::newRow("open gop") << "open-gop.mkv" << "open-gop-1.m4a";
    }

    void exportsTheAudioOfAFragment() {
        QFETCH(QString, name);
        QFETCH(QString, audioName);

        const QString source = copyOfSample(name, QStringLiteral("fragment-") + name);
        QVERIFY(QFile::exists(source));
        const Summary original = summarize(source);
        const double start = original.keyframes[1];
        const double end = original.keyframes[2];

        const AudioExportResult result = exportAudioOf(source, start, end);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));
        QCOMPARE(result.paths, QStringList{QFileInfo(source).dir().filePath(audioName)});

        const auto isInside = [start, end](double time) {
            return time >= start - 0.0005 && time < end - 0.0005;
        };
        const auto expected = std::count_if(original.audioTimes.begin(), original.audioTimes.end(), isInside);
        const Summary audio = summarize(result.paths.front());
        QVERIFY(audio.types == std::vector<AVMediaType>{AVMEDIA_TYPE_AUDIO});
        QCOMPARE(audio.audioPackets, int(expected));
        QVERIFY2(closeTo(audio.lastAudio - audio.firstAudio, end - start, 0.1),
                 qPrintable(QString::number(audio.lastAudio - audio.firstAudio)));
    }

    // F-35: without a start or an end, from the start of the file up to its end; in MPEG-TS the audio starts before
    // the first keyframe.
    void exportsWholeTracks_data() {
        QTest::addColumn<QString>("name");

        QTest::newRow("mp4") << "sample.mp4";
        QTest::newRow("ts") << "sample.ts";
        QTest::newRow("mpeg-ps") << "sample.mpg";
        QTest::newRow("open gop") << "open-gop.mkv";
    }

    void exportsWholeTracks() {
        QFETCH(QString, name);

        const QString source = copyOfSample(name, QStringLiteral("whole-") + name);
        QVERIFY(QFile::exists(source));
        const Summary original = summarize(source);

        const AudioExportResult result = exportAudioOf(source, std::nullopt, std::nullopt);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));

        const Summary audio = summarize(result.paths.front());
        QCOMPARE(audio.audioPackets, original.audioPackets);
        QVERIFY(closeTo(audio.lastAudio - audio.firstAudio, original.lastAudio - original.firstAudio, 0.001));
    }

    // F-36: the container is chosen by the codec, Matroska takes what the usual one does not.
    void exportsEachCodecToItsContainer() {
        const QString source = copyOfSample(QStringLiteral("audio-tracks.mkv"), QStringLiteral("codecs"));
        QVERIFY(QFile::exists(source));

        const Summary original = summarize(source);
        const AudioExportResult result = exportAudioOf(source, std::nullopt, std::nullopt);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));

        const QStringList extensions = {"mp3", "opus", "ogg", "flac", "m4a", "wav", "mka", "ac3"};
        const std::vector<AVCodecID> codecs = {AV_CODEC_ID_MP3,       AV_CODEC_ID_OPUS,      AV_CODEC_ID_VORBIS,
                                               AV_CODEC_ID_FLAC,      AV_CODEC_ID_ALAC,      AV_CODEC_ID_PCM_S16LE,
                                               AV_CODEC_ID_PCM_S16BE, AV_CODEC_ID_AC3};
        QCOMPARE(result.paths.size(), extensions.size());

        for (qsizetype i = 0; i < extensions.size(); ++i) {
            const QString name = QStringLiteral("audio-tracks-1-track%1.%2").arg(i + 1).arg(extensions[i]);
            QCOMPARE(QFileInfo(result.paths[i]).fileName(), name);

            const Summary audio = summarize(result.paths[i]);
            QVERIFY2(audio.types == std::vector<AVMediaType>{AVMEDIA_TYPE_AUDIO}, qPrintable(name));
            QVERIFY2(audio.codecs == std::vector<AVCodecID>{codecs[size_t(i)]}, qPrintable(name));
            // The whole track: WAV has packets of its own size, and some codecs have long frames (ALAC: 0.5 s here).
            QCOMPARE(audio.bytes.front(), original.bytes[size_t(i) + 1]);
        }
    }

    // F-39: without cover art in the video, the frame shown in the window, as JPEG, in the files that can hold it.
    void addsTheFrameAsThePicture() {
        const QString source = copyOfSample(QStringLiteral("audio-tracks.mkv"), QStringLiteral("frame"));
        QVERIFY(QFile::exists(source));

        const AudioExportResult result = exportAudioOf(source, std::nullopt, std::nullopt, 1.0);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));
        QCOMPARE(result.paths.size(), 8);

        // mp3, opus, ogg, flac, m4a, wav, mka, ac3.
        const std::vector<int> pictures = {1, 1, 1, 1, 1, 0, 1, 0};

        for (qsizetype i = 0; i < result.paths.size(); ++i) {
            const QString name = QFileInfo(result.paths[i]).fileName();
            const Summary audio = summarize(result.paths[i]);
            QVERIFY2(audio.coverArt == pictures[size_t(i)], qPrintable(name));

            if (audio.coverArt > 0) {
                QVERIFY2(audio.coverCodec == AV_CODEC_ID_MJPEG, qPrintable(name));
                QVERIFY2(audio.coverWidth == 64 && audio.coverHeight == 36, qPrintable(name));
            }

            const auto audioStreams = std::count(audio.types.begin(), audio.types.end(), AVMEDIA_TYPE_AUDIO);
            QVERIFY2(audioStreams == 1, qPrintable(name));
        }
    }

    // F-39: cover art of the video is copied as it is.
    void copiesTheCoverArtOfTheVideo_data() {
        QTest::addColumn<QString>("name");

        QTest::newRow("mp4") << "cover.mp4";
        QTest::newRow("mkv") << "cover.mkv";
    }

    void copiesTheCoverArtOfTheVideo() {
        QFETCH(QString, name);

        const QString source = copyOfSample(name, QStringLiteral("cover-") + name);
        QVERIFY(QFile::exists(source));
        const Summary original = summarize(source);
        QVERIFY(!original.cover.isEmpty());

        const AudioExportResult result = exportAudioOf(source, std::nullopt, std::nullopt, 1.0);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));

        const Summary audio = summarize(result.paths.front());
        QCOMPARE(audio.coverArt, 1);
        QCOMPARE(audio.cover, original.cover);
    }

    void cancelledExportLeavesNoFiles() {
        const QString source = copyOfSample(QStringLiteral("sample.mkv"), QStringLiteral("cancelled"));
        QVERIFY(QFile::exists(source));
        std::atomic_bool cancel = false;
        const auto cancelOnProgress = [&cancel](int) {
            cancel = true;
        };

        const AudioExportResult result = exportAudio({source, std::nullopt, std::nullopt, std::nullopt}, cancel, cancelOnProgress);
        QVERIFY(result.outcome == CutOutcome::Cancelled);
        QVERIFY(result.paths.isEmpty());
        QCOMPARE(QFileInfo(source).dir().entryList(QDir::Files), QStringList{QStringLiteral("sample.mkv")});
    }

    void exportOfAnUnreadableFileFails() {
        const AudioExportResult result =
            exportAudioOf(m_folder.filePath(QStringLiteral("no-such-file.mkv")), std::nullopt, std::nullopt);

        QVERIFY(result.outcome == CutOutcome::Failed);
        QVERIFY(!result.error.isEmpty());
    }

    // F-32: the picture for a time is that of the last keyframe at or before it.
    void framePreview_data() {
        QTest::addColumn<QString>("name");

        QTest::newRow("mp4") << "sample.mp4";
        QTest::newRow("mkv") << "sample.mkv";
        QTest::newRow("ts") << "sample.ts";
        QTest::newRow("mpeg-ps") << "sample.mpg";
        QTest::newRow("open gop") << "open-gop.mkv";
        QTest::newRow("cover art") << "cover.mp4";
    }

    void framePreview() {
        QFETCH(QString, name);

        const QByteArray file = name.toLatin1();
        const Summary summary = summarize(sample(file.constData()));
        const std::vector<double> &keyframes = summary.keyframes;
        QVERIFY(keyframes.size() >= 3);

        FrameGrabber grabber(sample(file.constData()));
        std::vector<VideoFrame> pictures;

        for (const double keyframe : keyframes) {
            const VideoFrame picture = grabber.grab(keyframe, 320);
            QVERIFY(!picture.isNull());
            QCOMPARE(picture.width, 320);
            QCOMPARE(picture.height, 180);
            pictures.push_back(picture);
        }

        for (size_t i = 1; i < pictures.size(); ++i) {
            QVERIFY2(pictures[i].pixels != pictures[i - 1].pixels, qPrintable(QString::number(keyframes[i])));
        }

        // Between keyframes and up to the last frame before the next one; from the end of the file back.
        for (size_t i = pictures.size(); i-- > 0;) {
            const double next = i + 1 < keyframes.size() ? keyframes[i + 1] : summary.duration;

            for (const double seconds : {(keyframes[i] + next) / 2, next - frame}) {
                QVERIFY2(grabber.grab(seconds, 320).pixels == pictures[i].pixels, qPrintable(QString::number(seconds)));
            }
        }

        // In MPEG-TS the audio starts first, so the first keyframe is a little after the time 0.
        QVERIFY(grabber.grab(0, 320).pixels == pictures[0].pixels);
    }

    void framePreviewIsTurnedAsThePlayerShowsIt() {
        const VideoFrame picture = FrameGrabber(sample("sample.mp4")).grab(2, 320);
        const VideoFrame turned = FrameGrabber(sample("rotated.mp4")).grab(2, 320);
        QVERIFY(!picture.isNull());
        QCOMPARE(turned.width, 180);
        QCOMPARE(turned.height, 320);

        // A quarter turn counterclockwise: the top left corner goes to the bottom left one.
        const auto *from = reinterpret_cast<const quint32 *>(picture.pixels.constData());
        const auto *to = reinterpret_cast<const quint32 *>(turned.pixels.constData());

        for (int y = 0; y < picture.height; ++y) {
            for (int x = 0; x < picture.width; ++x) {
                if (to[(picture.width - 1 - x) * turned.width + y] != from[y * picture.width + x]) {
                    QFAIL(qPrintable(QStringLiteral("pixel %1, %2").arg(x).arg(y)));
                }
            }
        }
    }

    void noFramePreviewWithoutAPicture() {
        QVERIFY(FrameGrabber(sample("audio-only.m4a")).grab(1, 320).isNull());
        QVERIFY(FrameGrabber(sample("no-such-file.mkv")).grab(1, 320).isNull());
    }

    // F-39: any frame, not only a keyframe; a time between two frames gives the earlier one.
    void grabsTheFrameShownAtATime_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<double>("tolerance");

        QTest::newRow("mp4") << "sample.mp4" << 0.001;
        QTest::newRow("mkv") << "sample.mkv" << 0.001;
        QTest::newRow("ts") << "sample.ts" << 0.001;
        // The times of MPEG-PS are derived and differ after a seek: the frames shown before an open GOP keyframe are
        // not decoded from it, and the frames after it get other times than when the file is read from the start.
        QTest::newRow("mpeg-ps") << "sample.mpg" << 3 * frame;
        QTest::newRow("open gop") << "open-gop.mkv" << 0.001;
    }

    void grabsTheFrameShownAtATime() {
        QFETCH(QString, name);
        QFETCH(double, tolerance);

        const QByteArray file = name.toLatin1();
        const Summary summary = summarize(sample(file.constData()));
        const std::vector<double> &frames = summary.frames;
        FrameGrabber grabber(sample(file.constData()));
        const std::atomic_bool cancel = false;

        for (const double keyframe : summary.keyframes) {
            const VideoFrame picture = grabber.grabFrame(keyframe, 1920, cancel);
            QCOMPARE(picture.width, 64);
            QCOMPARE(picture.height, 36);
            QVERIFY2(picture.pixels == grabber.grab(keyframe, 64).pixels, qPrintable(QString::number(keyframe)));
        }

        // Neighbouring frames of the samples can be the same, so the pictures are compared with all frames decoded
        // from the start. Around the second keyframe: the last frames before it need the whole group of pictures.
        const std::vector<DecodedFrame> decoded = decodeAllFrames(sample(file.constData()));
        QCOMPARE(decoded.size(), frames.size());
        const auto second = std::find_if(decoded.begin(), decoded.end(), [&summary](const DecodedFrame &each) {
            return each.time >= summary.keyframes[1] - 0.001;
        });
        QVERIFY(second - decoded.begin() >= 3 && decoded.end() - second > 4);

        const auto isFrameAt = [&decoded, tolerance](const QByteArray &pixels, double time) {
            return std::any_of(decoded.begin(), decoded.end(), [&pixels, time, tolerance](const DecodedFrame &each) {
                return closeTo(each.time, time, tolerance) && each.pixels == pixels;
            });
        };

        for (auto each = second - 3; each != second + 4; ++each) {
            const QString time = QString::number(each->time);
            QVERIFY2(isFrameAt(grabber.grabFrame(each->time, 1920, cancel).pixels, each->time), qPrintable(time));
            QVERIFY2(isFrameAt(grabber.grabFrame(each->time + frame / 2, 1920, cancel).pixels, each->time),
                     qPrintable(time));
        }

        // Before the first frame and past the last one.
        QVERIFY(grabber.grabFrame(-1, 1920, cancel).pixels == decoded.front().pixels);
        QVERIFY(grabber.grabFrame(summary.duration + 1, 1920, cancel).pixels == decoded.back().pixels);
    }

    void grabbedFrameFitsTheSizeAndIsTurned() {
        const std::atomic_bool cancel = false;
        const VideoFrame smaller = FrameGrabber(sample("sample.mp4")).grabFrame(1, 32, cancel);
        QCOMPARE(smaller.width, 32);
        QCOMPARE(smaller.height, 18);

        const VideoFrame turned = FrameGrabber(sample("rotated.mp4")).grabFrame(1, 1920, cancel);
        QCOMPARE(turned.width, 36);
        QCOMPARE(turned.height, 64);

        const std::atomic_bool cancelled = true;
        QVERIFY(FrameGrabber(sample("sample.mp4")).grabFrame(1, 1920, cancelled).isNull());
    }

    void pathsWithCyrillicLetters() {
        const QString target = m_folder.filePath(QStringLiteral("фрагмент.mkv"));
        const CutResult result = cut("sample.mkv", 2, 4, target);
        QVERIFY2(result.outcome == CutOutcome::Done, qPrintable(result.error));

        QVERIFY(QFile::exists(target));
        QCOMPARE(int(summarize(target).frames.size()), 50);
    }
};

QTEST_GUILESS_MAIN(TestMedia)

#include "tst_media.moc"
