import QtQuick

// Selecting an area of the picture with the mouse, over the video (F-40). The area is in fractions of the picture.
Item {
    id: selection

    // The size of the picture as the player shows it, empty when it is unknown.
    required property size videoSize
    // Empty: no area.
    required property rect area
    property bool editable: true

    // The part of the item that the picture takes: it is centred and keeps its aspect ratio.
    readonly property real pictureScale: videoSize.width > 0 && videoSize.height > 0
                                         ? Math.min(width / videoSize.width, height / videoSize.height) : 0
    readonly property rect picture: Qt.rect((width - videoSize.width * pictureScale) / 2,
                                            (height - videoSize.height * pictureScale) / 2,
                                            videoSize.width * pictureScale, videoSize.height * pictureScale)
    // While the mouse draws, the new area; it replaces the old one when the button is released.
    readonly property rect shownArea: mouseArea.drawing ? mouseArea.drawnArea : area

    signal areaSelected(rect area)

    Item {
        id: frame

        x: selection.picture.x + selection.shownArea.x * selection.picture.width
        y: selection.picture.y + selection.shownArea.y * selection.picture.height
        width: selection.shownArea.width * selection.picture.width
        height: selection.shownArea.height * selection.picture.height
        visible: width > 0 && height > 0

        // Two borders, so that the frame is seen on any picture.
        Rectangle {
            anchors.fill: parent
            anchors.margins: -1
            color: "transparent"
            border.color: "#ffffff"
        }

        Rectangle {
            anchors.fill: parent
            anchors.margins: -2
            color: "transparent"
            border.color: "#1d6fd8"
        }
    }

    // What will be cut off is dimmed: above, below, on the left and on the right of the area.
    Repeater {
        model: frame.visible ? [
            Qt.rect(0, 0, selection.width, frame.y),
            Qt.rect(0, frame.y + frame.height, selection.width, selection.height - frame.y - frame.height),
            Qt.rect(0, frame.y, frame.x, frame.height),
            Qt.rect(frame.x + frame.width, frame.y, selection.width - frame.x - frame.width, frame.height)
        ] : []

        Rectangle {
            required property rect modelData

            x: modelData.x
            y: modelData.y
            z: -1
            width: modelData.width
            height: modelData.height
            color: "#99000000"
        }
    }

    MouseArea {
        id: mouseArea

        property bool drawing: false
        property point origin
        property rect drawnArea

        // The point of the picture nearest to the mouse, in fractions of the picture.
        function pointAt(x, y) {
            const picture = selection.picture

            return Qt.point(Math.min(Math.max((x - picture.x) / picture.width, 0), 1),
                            Math.min(Math.max((y - picture.y) / picture.height, 0), 1))
        }

        anchors.fill: parent
        enabled: selection.editable && selection.pictureScale > 0
        cursorShape: enabled ? Qt.CrossCursor : Qt.ArrowCursor

        onPressed: mouse => {
            origin = pointAt(mouse.x, mouse.y)
            drawnArea = Qt.rect(origin.x, origin.y, 0, 0)
        }
        onPositionChanged: mouse => {
            const point = pointAt(mouse.x, mouse.y)

            drawnArea = Qt.rect(Math.min(origin.x, point.x), Math.min(origin.y, point.y),
                                Math.abs(point.x - origin.x), Math.abs(point.y - origin.y))
            // A click leaves the area as it is.
            drawing = drawing || drawnArea.width > 0 || drawnArea.height > 0
        }
        onReleased: {
            if (drawing) {
                selection.areaSelected(drawnArea)
            }

            drawing = false
        }
        onCanceled: drawing = false
    }
}
