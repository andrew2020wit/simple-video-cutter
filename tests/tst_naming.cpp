#include "FragmentNaming.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

class TestNaming : public QObject {
    Q_OBJECT

private:
    static void touch(const QString &path) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
    }

private slots:
    void firstFragment_data() {
        QTest::addColumn<QString>("source");
        QTest::addColumn<QString>("expected");

        QTest::newRow("simple") << "movie.mkv" << "movie-1.mkv";
        QTest::newRow("several dots") << "movie.part1.mkv" << "movie.part1-1.mkv";
        QTest::newRow("fragment of a fragment") << "movie-1.mkv" << "movie-1-1.mkv";
        QTest::newRow("no extension") << "movie" << "movie-1";
        QTest::newRow("spaces and Cyrillic") << "мой фильм.mp4" << "мой фильм-1.mp4";
        QTest::newRow("case of the extension") << "MOVIE.MKV" << "MOVIE-1.MKV";
        QTest::newRow("percent signs") << "50%2Foff%1 %3.mkv" << "50%2Foff%1 %3-1.mkv";
    }

    void firstFragment() {
        QFETCH(QString, source);
        QFETCH(QString, expected);

        const QTemporaryDir folder;
        QVERIFY(folder.isValid());
        QCOMPARE(svc::fragmentPath(folder.filePath(source)), folder.filePath(expected));
    }

    void takesTheSmallestFreeNumber() {
        const QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const QString source = folder.filePath(QStringLiteral("movie.mkv"));

        touch(folder.filePath(QStringLiteral("movie-1.mkv")));
        QCOMPARE(svc::fragmentPath(source), folder.filePath(QStringLiteral("movie-2.mkv")));

        touch(folder.filePath(QStringLiteral("movie-3.mkv")));
        QCOMPARE(svc::fragmentPath(source), folder.filePath(QStringLiteral("movie-2.mkv")));

        touch(folder.filePath(QStringLiteral("movie-2.mkv")));
        QCOMPARE(svc::fragmentPath(source), folder.filePath(QStringLiteral("movie-4.mkv")));
    }

    void numbersHaveNoLeadingZeros() {
        const QTemporaryDir folder;
        QVERIFY(folder.isValid());

        for (int number = 1; number <= 9; ++number) {
            touch(folder.filePath(QStringLiteral("movie-%1.mkv").arg(number)));
        }

        QCOMPARE(svc::fragmentPath(folder.filePath(QStringLiteral("movie.mkv"))),
                 folder.filePath(QStringLiteral("movie-10.mkv")));
    }

    // F-37.
    void audioPaths_data() {
        QTest::addColumn<QString>("source");
        QTest::addColumn<QStringList>("extensions");
        QTest::addColumn<QStringList>("existing");
        QTest::addColumn<QStringList>("expected");

        QTest::newRow("one track") << "movie.mkv" << QStringList{"m4a"} << QStringList{} << QStringList{"movie-1.m4a"};
        QTest::newRow("several tracks")
            << "movie.mkv" << QStringList{"m4a", "ac3", "m4a"} << QStringList{}
            << QStringList{"movie-1-track1.m4a", "movie-1-track2.ac3", "movie-1-track3.m4a"};
        QTest::newRow("no extension") << "movie" << QStringList{"mp3"} << QStringList{} << QStringList{"movie-1.mp3"};
        QTest::newRow("several dots") << "movie.part1.mkv" << QStringList{"opus"} << QStringList{}
                                      << QStringList{"movie.part1-1.opus"};
        QTest::newRow("percent signs") << "50%2Foff%1.mkv" << QStringList{"m4a", "m4a"} << QStringList{}
                                       << QStringList{"50%2Foff%1-1-track1.m4a", "50%2Foff%1-1-track2.m4a"};
        QTest::newRow("fragments do not count") << "movie.mkv" << QStringList{"m4a"} << QStringList{"movie-1.mkv"}
                                                << QStringList{"movie-1.m4a"};
        QTest::newRow("taken") << "movie.mkv" << QStringList{"m4a"} << QStringList{"movie-1.m4a", "movie-3.m4a"}
                               << QStringList{"movie-2.m4a"};
        QTest::newRow("one of the files taken")
            << "movie.mkv" << QStringList{"m4a", "ac3"} << QStringList{"movie-1-track2.ac3"}
            << QStringList{"movie-2-track1.m4a", "movie-2-track2.ac3"};
        QTest::newRow("the name of one track taken")
            << "movie.mkv" << QStringList{"m4a", "ac3"} << QStringList{"movie-1.m4a"}
            << QStringList{"movie-1-track1.m4a", "movie-1-track2.ac3"};
    }

    void audioPaths() {
        QFETCH(QString, source);
        QFETCH(QStringList, extensions);
        QFETCH(QStringList, existing);
        QFETCH(QStringList, expected);

        const QTemporaryDir folder;
        QVERIFY(folder.isValid());

        for (const QString &name : std::as_const(existing)) {
            touch(folder.filePath(name));
        }

        QStringList paths;

        for (const QString &name : std::as_const(expected)) {
            paths.append(folder.filePath(name));
        }

        QCOMPARE(svc::audioPaths(folder.filePath(source), extensions), paths);
    }
};

QTEST_APPLESS_MAIN(TestNaming)

#include "tst_naming.moc"
