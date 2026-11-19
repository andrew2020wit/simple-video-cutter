#include "FragmentCutter.h"
#include "FrameGrabber.h"
#include "KeyframeFinder.h"
#include "KeyframeScanner.h"
#include "MediaInput.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#include <QDir>
#include <QFile>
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
    int subtitlePackets = 0;
    int coverArt = 0;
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
        summary.coverArt += (stream->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0 ? 1 : 0;
    }

    AVPacket *packet = av_packet_alloc();

    while (av_read_frame(input.get(), packet) >= 0) {
        const AVStream *stream = input->streams[packet->stream_index];
        const double time = packetSeconds(packet, stream).value_or(0) - offset;

        if (packet->stream_index == video) {
            summary.frames.push_back(time);

            if (packet->flags & AV_PKT_FLAG_KEY) {
                summary.keyframes.push_back(time);
            }
        } else if (stream->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            if (summary.firstAudio < 0) {
                summary.firstAudio = time;
            }

            summary.lastAudio = time;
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

        return cutFragment({sample(name), target, start, end}, cancel, ignoreProgress);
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
        const CutResult secondResult = cutFragment({first, second, *around.before, *around.after}, cancel, ignoreProgress);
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
