#include "Markers.h"

#include <QTest>

#include <algorithm>
#include <vector>

using namespace svc;

namespace {

// Keyframes every 2 s; the video is 7 s long.
const std::vector<double> keyframes = {0, 2, 4, 6};
const VideoRange video{0, 7};

KeyframeNeighbours lookup(double seconds) {
    KeyframeNeighbours result;

    for (const double keyframe : keyframes) {
        if (keyframe <= seconds + timeTolerance) {
            result.before = keyframe;
        } else if (!result.after) {
            result.after = keyframe;
        }
    }

    return result;
}

} // namespace

class TestMarkers : public QObject {
    Q_OBJECT

private slots:
    void nearest_data() {
        QTest::addColumn<double>("position");
        QTest::addColumn<double>("expected");

        QTest::newRow("on a keyframe") << 2.0 << 2.0;
        QTest::newRow("closer to the earlier one") << 2.9 << 2.0;
        QTest::newRow("closer to the later one") << 3.1 << 4.0;
        QTest::newRow("equal distance: the earlier one") << 3.0 << 2.0;
    }

    void nearest() {
        QFETCH(double, position);
        QFETCH(double, expected);

        const KeyframeNeighbours around = lookup(position);
        QCOMPARE(*nearestKeyframe(position, around.before, around.after), expected);
    }

    void nearestWithOneSide() {
        QCOMPARE(*nearestKeyframe(1, std::nullopt, 2.0), 2.0);
        QCOMPARE(*nearestKeyframe(9, 6.0, std::nullopt), 6.0);
        QVERIFY(!nearestKeyframe(1, std::nullopt, std::nullopt));
    }

    void initialState() {
        const Markers markers = initialMarkers({0.5, 7});

        QCOMPARE(markers.start, 0.5);
        QCOMPARE(markers.end, 7.0);
    }

    void startGoesToTheNearestKeyframe() {
        QCOMPARE(placeStart({0, 7}, video, 3.1, lookup).start, 4.0);
        QCOMPARE(placeStart({0, 7}, video, 2.9, lookup).start, 2.0);
    }

    void endGoesToTheNearestKeyframe() {
        QCOMPARE(placeEnd({0, 7}, video, 3.1, lookup).end, 4.0);
        QCOMPARE(placeEnd({0, 7}, video, 2.9, lookup).end, 2.0);
    }

    // F-11: the end of the video is a possible position of the end marker.
    void endOfVideoCountsAsAKeyframe() {
        QCOMPARE(placeEnd({0, 4}, video, 6.6, lookup).end, 7.0);
        QCOMPARE(placeEnd({0, 4}, video, 6.4, lookup).end, 6.0);
        QCOMPARE(placeEnd({0, 4}, video, 7.0, lookup).end, 7.0);
    }

    // F-15.
    void startAfterEndResetsTheEnd() {
        const Markers markers = placeStart({0, 2}, video, 4, lookup);

        QCOMPARE(markers.start, 4.0);
        QCOMPARE(markers.end, 7.0);
    }

    void endBeforeStartResetsTheStart() {
        const Markers markers = placeEnd({4, 6}, video, 2, lookup);

        QCOMPARE(markers.start, 0.0);
        QCOMPARE(markers.end, 2.0);
    }

    // F-30.
    void endOnTheStartGoesToTheNextKeyframe() {
        const Markers markers = placeEnd({2, 7}, video, 2.4, lookup);

        QCOMPARE(markers.start, 2.0);
        QCOMPARE(markers.end, 4.0);
    }

    void endOnTheLastKeyframeGoesToTheEndOfTheVideo() {
        const Markers markers = placeEnd({6, 7}, video, 6.2, lookup);

        QCOMPARE(markers.start, 6.0);
        QCOMPARE(markers.end, 7.0);
    }

    void startOnTheEndGoesToThePreviousKeyframe() {
        const Markers markers = placeStart({0, 4}, video, 4.4, lookup);

        QCOMPARE(markers.start, 2.0);
        QCOMPARE(markers.end, 4.0);
    }

    // The end lands on the first keyframe while the start is later: the crossing rule moves the start there.
    void endOnTheFirstKeyframeBeforeTheStart() {
        const Markers markers = placeEnd({4, 7}, video, 0.2, lookup);

        QCOMPARE(markers.start, 0.0);
        QCOMPARE(markers.end, 2.0);
    }

    void markersAreNeverEqual() {
        Markers markers = initialMarkers(video);

        for (double position = 0; position <= 7; position += 0.25) {
            for (double other = 7; other >= 0; other -= 0.25) {
                markers = placeStart(markers, video, position, lookup);
                QVERIFY(markers.start < markers.end);
                markers = placeEnd(markers, video, other, lookup);
                QVERIFY(markers.start < markers.end);
            }
        }
    }

    void wholeVideo() {
        QVERIFY(isWholeVideo({0, 7}, video));
        QVERIFY(!isWholeVideo({2, 7}, video));
        QVERIFY(!isWholeVideo({0, 6}, video));
    }
};

QTEST_APPLESS_MAIN(TestMarkers)

#include "tst_markers.moc"
