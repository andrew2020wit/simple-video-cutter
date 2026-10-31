#include "KeyMapping.h"
#include "TimeFormat.h"

#include <QTest>

class TestMisc : public QObject {
    Q_OBJECT

private slots:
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
