#include "CropArea.h"
#include "FramePreview.h"
#include "KeyMapping.h"
#include "TimeFormat.h"

#include <QRect>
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

    // F-41.
    void storedArea_data() {
        QTest::addColumn<QList<double>>("area");
        QTest::addColumn<QSize>("size");
        QTest::addColumn<int>("rotation");
        QTest::addColumn<QSize>("step");
        QTest::addColumn<QRect>("expected");

        const QList<double> area{0.1, 0.2, 0.3, 0.5};
        const QSize size(1000, 500);
        const QSize step(2, 2);

        QTest::newRow("not turned") << area << size << 0 << step << QRect(100, 100, 300, 250);
        QTest::newRow("90 degrees") << area << size << 90 << step << QRect(200, 300, 500, 150);
        QTest::newRow("180 degrees") << area << size << 180 << step << QRect(600, 150, 300, 250);
        QTest::newRow("270 degrees") << area << size << 270 << step << QRect(300, 50, 500, 150);
        QTest::newRow("the nearest even pixels") << QList<double>{0.0133, 0.0067, 0.5, 0.5} << QSize(100, 100) << 0
                                                 << step << QRect(2, 0, 50, 50);
        QTest::newRow("rows of an interlaced picture") << QList<double>{0.1, 0.1, 0.5, 0.5} << QSize(100, 100) << 0
                                                       << QSize(2, 4) << QRect(10, 12, 50, 48);
        QTest::newRow("the whole picture of an odd size") << QList<double>{0, 0, 1, 1} << QSize(101, 51) << 0 << step
                                                          << QRect(0, 0, 100, 50);
        QTest::newRow("at least one step") << QList<double>{1, 1, 0, 0} << QSize(100, 100) << 0 << step
                                           << QRect(98, 98, 2, 2);
    }

    void storedArea() {
        QFETCH(QList<double>, area);
        QFETCH(QSize, size);
        QFETCH(int, rotation);
        QFETCH(QSize, step);
        QFETCH(QRect, expected);

        const svc::PixelArea result = svc::storedArea({area[0], area[1], area[2], area[3]}, size.width(),
                                                      size.height(), rotation, step.width(), step.height());

        QCOMPARE(QRect(result.x, result.y, result.width, result.height), expected);
    }

    // F-40.
    void isUsableArea() {
        QVERIFY(svc::isUsableArea({0, 0, 1, 1}, 640, 360));
        QVERIFY(svc::isUsableArea({0.5, 0.5, 0.05, 0.1}, 640, 360));
        QVERIFY(!svc::isUsableArea({0.5, 0.5, 0.04, 0.1}, 640, 360));
        QVERIFY(!svc::isUsableArea({0.5, 0.5, 0.05, 0.08}, 640, 360));
        QVERIFY(!svc::isUsableArea({0.8, 0.5, 0.3, 0.3}, 640, 360));
        QVERIFY(!svc::isUsableArea({0, 0, 1, 1}, 0, 0));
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
