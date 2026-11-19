#include "FramePreview.h"
#include "KeyMapping.h"
#include "TimeFormat.h"

#include <QTest>

class TestMisc : public QObject {
    Q_OBJECT

private slots:
    // F-32.
    void framePreviewTime_data() {
        QTest::addColumn<QList<double>>("keyframes");
        QTest::addColumn<double>("duration");
        QTest::addColumn<double>("seconds");
        QTest::addColumn<double>("expected");

        const QList<double> keyframes{0.05, 2, 4};

        QTest::newRow("between keyframes") << keyframes << 6.0 << 3.0 << 2.0;
        QTest::newRow("on a keyframe") << keyframes << 6.0 << 2.0 << 2.0;
        QTest::newRow("a rounding before a keyframe") << keyframes << 6.0 << 1.9998 << 2.0;
        QTest::newRow("before the first keyframe") << keyframes << 6.0 << 0.0 << 0.05;
        QTest::newRow("after the last keyframe found") << keyframes << 6.0 << 5.5 << 5.0;
        QTest::newRow("a step of 1/400 of a long video") << QList<double>{0, 2} << 1000.0 << 7.4 << 5.0;
        QTest::newRow("not below the last keyframe found") << QList<double>{0, 2} << 1000.0 << 2.3 << 2.0;
        QTest::newRow("no keyframes found yet") << QList<double>{} << 6.0 << 3.7 << 3.0;
    }

    void framePreviewTime() {
        QFETCH(QList<double>, keyframes);
        QFETCH(double, duration);
        QFETCH(double, seconds);
        QFETCH(double, expected);

        QCOMPARE(svc::framePreviewTime(keyframes, duration, seconds), expected);
    }

    void formatTime_data() {
        QTest::addColumn<double>("seconds");
        QTest::addColumn<QString>("expected");

        QTest::newRow("zero") << 0.0 << "00:00.000";
        QTest::newRow("milliseconds") << 8.341 << "00:08.341";
        QTest::newRow("rounding carries over") << 59.9996 << "01:00.000";
        QTest::newRow("minutes") << 754.5 << "12:34.500";
        QTest::newRow("hours") << 3661.25 << "1:01:01.250";
        QTest::newRow("negative") << -1.0 << "00:00.000";
    }

    void formatTime() {
        QFETCH(double, seconds);
        QFETCH(QString, expected);

        QCOMPARE(svc::formatTime(seconds), expected);
    }

    // F-28.
    void physicalKey_data() {
        QTest::addColumn<int>("key");
        QTest::addColumn<int>("expected");

        QTest::newRow("latin stays") << int(Qt::Key_I) << int(Qt::Key_I);
        QTest::newRow("start, Russian") << 0x0428 << int(Qt::Key_I);
        QTest::newRow("end, Russian") << 0x0429 << int(Qt::Key_O);
        QTest::newRow("fragment, Russian") << 0x0417 << int(Qt::Key_P);
        QTest::newRow("cut, Russian") << 0x0421 << int(Qt::Key_C);
        QTest::newRow("mute, Russian") << 0x042C << int(Qt::Key_M);
    }

    void physicalKey() {
        QFETCH(int, key);
        QFETCH(int, expected);

        QCOMPARE(svc::physicalKey(key), expected);
    }
};

QTEST_APPLESS_MAIN(TestMisc)

#include "tst_misc.moc"
