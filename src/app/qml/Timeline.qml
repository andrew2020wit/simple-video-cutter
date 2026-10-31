pragma ComponentBehavior: Bound

import QtQuick

// The time line: the current position, the two markers with the part between them (F-14) and the keyframes (F-31).
Item {
    id: timeline

    required property double position
    required property double duration
    required property double startMarker
    required property double endMarker
    required property list<real> keyframes

    signal seekRequested(double seconds)
    signal scrubRequested(double seconds)

    function xOf(seconds) {
        return duration > 0 ? width * Math.min(Math.max(seconds / duration, 0), 1) : 0
    }

    function secondsAt(x) {
        return duration * Math.min(Math.max(x / width, 0), 1)
    }

    implicitHeight: 30

    onKeyframesChanged: ticks.requestPaint()
    onDurationChanged: ticks.requestPaint()
    onWidthChanged: ticks.requestPaint()

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        height: 14
        radius: 2
        color: "#c9c9c9"
    }

    Rectangle {
        x: timeline.xOf(timeline.startMarker)
        width: timeline.xOf(timeline.endMarker) - x
        anchors.verticalCenter: parent.verticalCenter
        height: 14
        color: "#1d6fd8"
    }

    // A film can have thousands of keyframes: one Canvas instead of an item for each. Where the ticks merge, the upper
    // half of the bar still shows the fragment.
    Canvas {
        id: ticks

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        height: 14

        onPaint: {
            const context = getContext("2d")
            const keyframes = timeline.keyframes
            let lastX = -1

            context.clearRect(0, 0, width, height)
            context.fillStyle = "#ffffff"

            for (let i = 0; i < keyframes.length; ++i) {
                const x = Math.round(timeline.xOf(keyframes[i]))

                if (x !== lastX) {
                    context.fillRect(x, height / 2, 1, height / 2)
                    lastX = x
                }
            }
        }
    }

    Repeater {
        model: [timeline.startMarker, timeline.endMarker]

        Rectangle {
            required property double modelData

            x: timeline.xOf(modelData) - width / 2
            width: 3
            height: timeline.height - 6
            anchors.verticalCenter: parent.verticalCenter
            color: "#0f4a96"
        }
    }

    Rectangle {
        x: timeline.xOf(timeline.position) - width / 2
        width: 2
        height: timeline.height
        color: "#111111"
    }

    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor

        onPressed: mouse => timeline.seekRequested(timeline.secondsAt(mouse.x))
        onPositionChanged: mouse => timeline.scrubRequested(timeline.secondsAt(mouse.x))
        onReleased: mouse => timeline.seekRequested(timeline.secondsAt(mouse.x))
    }
}
