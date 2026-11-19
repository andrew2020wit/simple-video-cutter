pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import SimpleVideoCutter

// The time line: the current position, the two markers with the part between them (F-14), the keyframes (F-31) and
// the frame preview under the mouse (F-32).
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
        id: mouseArea

        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor

        onPressed: mouse => timeline.seekRequested(timeline.secondsAt(mouse.x))
        onPositionChanged: mouse => {
            if (mouseArea.pressed) {
                timeline.scrubRequested(timeline.secondsAt(mouse.x))
            }
        }
        onReleased: mouse => timeline.seekRequested(timeline.secondsAt(mouse.x))
    }

    // The keyframe and the time under the mouse (F-32).
    Rectangle {
        id: preview

        // While dragging, the mouse may leave the timeline.
        readonly property double seconds: timeline.secondsAt(mouseArea.mouseX)
        readonly property bool shown: timeline.enabled && timeline.duration > 0
                                      && (mouseArea.containsMouse || mouseArea.pressed)

        x: Math.max(0, Math.min(timeline.width - width, timeline.xOf(seconds) - width / 2))
        y: -height - 6
        width: Math.max(timeLabel.implicitWidth, picture.visible ? picture.width : 0) + 8
        height: column.implicitHeight + 8
        radius: 4
        color: "#e6101010"
        visible: shown

        Column {
            id: column

            anchors.centerIn: parent
            spacing: 4

            Image {
                id: picture

                // The longer side is 192 px.
                readonly property real fit: 192 / Math.max(implicitWidth, implicitHeight, 1)

                anchors.horizontalCenter: parent.horizontalCenter
                width: implicitWidth * fit
                height: implicitHeight * fit
                visible: status === Image.Ready && implicitWidth > 0
                asynchronous: true
                cache: false
                retainWhileLoading: true
                source: preview.shown ? "image://frame/" + App.previewTime(preview.seconds).toFixed(3) : ""
            }

            Label {
                id: timeLabel

                anchors.horizontalCenter: parent.horizontalCenter
                leftPadding: 4
                rightPadding: 4
                text: App.formatTime(preview.seconds)
                color: "#ffffff"
                font.features: {
                    "tnum": 1
                }
            }
        }
    }
}
