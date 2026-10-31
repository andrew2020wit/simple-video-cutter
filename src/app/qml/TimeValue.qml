import QtQuick
import QtQuick.Controls
import SimpleVideoCutter

// A labelled time; a clickable one moves the current position there (F-14).
Label {
    id: value

    required property string label
    required property double seconds
    property bool clickable: false

    signal clicked

    text: qsTr("%1: %2").arg(label).arg(App.formatTime(seconds))
    font.underline: clickable && hover.hovered
    font.features: {
        "tnum": 1
    }

    HoverHandler {
        id: hover

        enabled: value.clickable
        cursorShape: Qt.PointingHandCursor
    }

    TapHandler {
        enabled: value.clickable

        onTapped: value.clicked()
    }
}
