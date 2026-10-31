pragma ComponentBehavior: Bound

import QtQuick

// The time line: the current position, the two markers and the part between them (F-14).
Item {
    id: timeline

    required property double position
    required property double duration
    required property double startMarker
    required property double endMarker

    signal seekRequested(double seconds)
    signal scrubRequested(double seconds)

    function xOf(seconds) {
        return duration > 0 ? width * Math.min(Math.max(seconds / duration, 0), 1) : 0
    }

    function secondsAt(x) {
        return duration * Math.min(Math.max(x / width, 0), 1)
    }

    implicitHeight: 30

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        height: 10
        radius: 2
        color: "#c9c9c9"
    }

    Rectangle {
        x: timeline.xOf(timeline.startMarker)
        width: timeline.xOf(timeline.endMarker) - x
        anchors.verticalCenter: parent.verticalCenter
        height: 10
        color: "#1d6fd8"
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
