pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import SimpleVideoCutter

ApplicationWindow {
    id: window

    readonly property bool editable: App.ready && !App.saving

    function handleKey(event) {
        if ((event.modifiers & ~Qt.KeypadModifier) !== Qt.NoModifier) {
            return
        }

        // Keys with a repeat are the ones that make sense held down.
        const key = App.physicalKey(event.key)

        switch (key) {
        case Qt.Key_Left:
            App.stepKeyframe(-1)
            break
        case Qt.Key_Right:
            App.stepKeyframe(1)
            break
        case Qt.Key_Up:
            player.volume += 5
            break
        case Qt.Key_Down:
            player.volume -= 5
            break
        default:
            if (event.isAutoRepeat) {
                return
            }

            switch (key) {
            case Qt.Key_Space:
                if (App.ready) {
                    player.togglePause()
                }
                break
            case Qt.Key_M:
                player.muted = !player.muted
                break
            case Qt.Key_I:
                App.setStart()
                break
            case Qt.Key_O:
                App.setEnd()
                break
            case Qt.Key_P:
                App.playFragment()
                break
            case Qt.Key_C:
                App.cut()
                break
            case Qt.Key_A:
                App.exportAudio()
                break
            default:
                return
            }
        }

        event.accepted = true
    }

    width: 1000
    height: 680
    // The row of buttons and times fits, with hours in the times.
    minimumWidth: 870
    minimumHeight: 420
    visible: true
    // F-33. The file name goes in last: it can contain "%2" and the like.
    title: App.videoName ? qsTr("%2 — Simple Video Cutter %1").arg(Qt.application.version).arg(App.videoName)
                         : qsTr("Simple Video Cutter %1").arg(Qt.application.version)

    palette.window: "#f0f0f0"
    palette.windowText: "#111111"
    palette.base: "#ffffff"
    palette.text: "#111111"
    palette.button: "#e8e8e8"
    palette.buttonText: "#111111"
    palette.highlight: "#1d6fd8"
    palette.highlightedText: "#ffffff"

    Component.onCompleted: App.player = player

    Connections {
        target: App

        function onFileRequested() {
            openDialog.open()
        }

        function onOpenFailed(message) {
            openError.informativeText = message
            openError.open()
        }
    }

    FileDialog {
        id: openDialog

        title: qsTr("Open video")
        nameFilters: [
            qsTr("Video files (*.mkv *.mp4 *.m4v *.mov *.avi *.webm *.ts *.m2ts *.mts *.mpg *.mpeg *.wmv *.flv *.ogv)"),
            qsTr("All files (*)")
        ]

        onAccepted: App.openUrl(selectedFile)
        onRejected: Qt.quit()
    }

    MessageDialog {
        id: openError

        title: qsTr("Simple Video Cutter")
        text: qsTr("This video cannot be opened.")
        buttons: MessageDialog.Ok

        onAccepted: openDialog.open()
        onRejected: openDialog.open()
    }

    Item {
        anchors.fill: parent
        focus: true

        Keys.onPressed: event => window.handleKey(event)

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "black"

                MpvPlayer {
                    id: player

                    anchors.fill: parent
                }

                CropSelection {
                    anchors.fill: parent
                    visible: App.selectingArea
                    editable: window.editable
                    videoSize: player.videoSize
                    area: App.area

                    onAreaSelected: area => App.selectArea(area)
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.margins: 10
                spacing: 8

                Timeline {
                    Layout.fillWidth: true
                    enabled: App.ready
                    position: player.position
                    duration: player.duration
                    startMarker: App.startMarker
                    endMarker: App.endMarker
                    keyframes: App.keyframes

                    onSeekRequested: seconds => App.seekTo(seconds)
                    onScrubRequested: seconds => App.scrubTo(seconds)
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    Button {
                        text: player.paused || !App.ready ? qsTr("Play") : qsTr("Pause")
                        enabled: App.ready
                        focusPolicy: Qt.NoFocus
                        implicitWidth: 80

                        onClicked: player.togglePause()
                    }

                    Label {
                        text: qsTr("%1 / %2").arg(App.formatTime(player.position)).arg(App.formatTime(player.duration))
                        font.features: {
                            "tnum": 1
                        }
                    }

                    Item {
                        Layout.fillWidth: true
                    }

                    Button {
                        text: player.muted ? qsTr("Unmute") : qsTr("Mute")
                        focusPolicy: Qt.NoFocus
                        implicitWidth: 80

                        onClicked: player.muted = !player.muted
                    }

                    Slider {
                        Layout.preferredWidth: 120
                        from: 0
                        to: 100
                        value: player.volume
                        focusPolicy: Qt.NoFocus

                        onMoved: player.volume = value
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    Button {
                        text: qsTr("Set start")
                        enabled: window.editable
                        focusPolicy: Qt.NoFocus

                        onClicked: App.setStart()
                    }

                    Button {
                        text: qsTr("Set end")
                        enabled: window.editable
                        focusPolicy: Qt.NoFocus

                        onClicked: App.setEnd()
                    }

                    Button {
                        text: qsTr("Play fragment")
                        enabled: App.ready
                        focusPolicy: Qt.NoFocus

                        onClicked: App.playFragment()
                    }

                    Button {
                        text: qsTr("Cut")
                        enabled: App.canCut
                        focusPolicy: Qt.NoFocus
                        highlighted: true

                        onClicked: App.cut()
                    }

                    Button {
                        id: cropButton

                        enabled: window.editable
                        focusPolicy: Qt.NoFocus
                        implicitWidth: 36
                        checkable: true
                        checked: App.selectingArea
                        Accessible.name: ToolTip.text
                        ToolTip.visible: hovered
                        ToolTip.delay: 500
                        ToolTip.text: App.selectingArea ? qsTr("Remove the selected area")
                                                        : qsTr("Select the area of the picture to save")

                        contentItem: Item {
                            CropIcon {
                                anchors.centerIn: parent
                                opacity: cropButton.enabled ? 1 : 0.4
                            }
                        }

                        onToggled: App.selectingArea = checked
                    }

                    Button {
                        text: qsTr("Export audio")
                        enabled: App.canExportAudio
                        focusPolicy: Qt.NoFocus

                        onClicked: App.exportAudio()
                    }

                    Item {
                        Layout.preferredWidth: 8
                    }

                    TimeValue {
                        label: qsTr("Start")
                        seconds: App.startMarker
                        clickable: App.ready

                        onClicked: App.seekTo(App.startMarker)
                    }

                    TimeValue {
                        label: qsTr("End")
                        seconds: App.endMarker
                        clickable: App.ready

                        onClicked: App.seekTo(App.endMarker)
                    }

                    TimeValue {
                        label: qsTr("Duration")
                        seconds: App.endMarker - App.startMarker
                    }

                    Item {
                        Layout.fillWidth: true
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 28
                    spacing: 8

                    ProgressBar {
                        Layout.fillWidth: true
                        visible: App.saving
                        from: 0
                        to: 100
                        value: App.saveProgress
                    }

                    Button {
                        visible: App.saving
                        text: qsTr("Cancel")
                        focusPolicy: Qt.NoFocus

                        onClicked: App.cancelSaving()
                    }

                    Label {
                        Layout.fillWidth: true
                        visible: !App.saving
                        text: App.message
                        color: App.messageIsError ? "#b3261e" : palette.windowText
                        elide: Text.ElideMiddle
                    }
                }
            }
        }
    }
}
