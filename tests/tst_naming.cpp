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
};

QTEST_APPLESS_MAIN(TestNaming)

#include "tst_naming.moc"
