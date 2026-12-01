import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import TaskHearing

// The always-on-top "Now" card: one task, its next step, the timer. Drag it anywhere; it
// remembers where. Small enough to sit in a corner of the screen while you work.
Window {
    id: card
    width: 320
    height: body.implicitHeight + 24
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
    color: "transparent"
    title: "Now"

    readonly property var f: app.focus
    readonly property var n: app.nowTask
    readonly property bool hasTask: n.id !== undefined
    signal openApp()
    signal parkRequested()

    function fmt(sec) {
        const m = Math.floor(sec / 60), s = sec % 60
        return m + ":" + (s < 10 ? "0" : "") + s
    }
    // Where you dragged it, if that monitor is connected now; otherwise the bottom-right corner of
    // the main monitor. Always whole on one monitor.
    function place() {
        const p = app.placeWindow(width, height, app.setting("now_card_pos", ""), "corner")
        x = p.x; y = p.y
    }
    Component.onCompleted: place()
    onVisibleChanged: if (visible) place()

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusL
        color: Theme.ink
        border.color: card.f.running && card.f.overtimeSec > 0 ? Theme.amberBright : Theme.inkLine
        border.width: 1

        // Drag to move.
        DragHandler {
            target: null
            onActiveChanged: {
                if (active) card.startSystemMove()
                else app.setSetting("now_card_pos", card.x + "," + card.y)
            }
        }
        TapHandler { onDoubleTapped: card.openApp() }

        ColumnLayout {
            id: body
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 12
            spacing: 6

            // A meeting you started is running.
            MeetingBadge {
                objectName: "nowMeeting"
                onDark: true
                compact: true
                onClicked: card.openApp()
            }

            RowLayout {
                spacing: 10
                FocusRing {
                    Layout.preferredWidth: 58
                    Layout.preferredHeight: 58
                    thickness: 5
                    textColor: Theme.inkText
                    trackColor: Theme.inkLine
                    progress: card.f.running ? card.f.elapsedSec / (card.f.plannedMin * 60) : 0
                    tint: card.f.running && (card.f.overtimeSec > 0 || card.f.kind === "break") ? Theme.amberBright : Theme.primary
                    centerText: card.f.running ? (card.f.overtimeSec > 0 ? "+" + Math.floor(card.f.overtimeSec / 60) : Math.ceil(card.f.remainingSec / 60)) : "–"
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Label {
                        Layout.fillWidth: true
                        text: card.f.running && card.f.kind === "break" ? "Break: stand up, stretch, drink some water"
                              : card.hasTask ? card.n.title : "Pick your tasks for today"
                        color: Theme.onColor
                        font.pixelSize: 15
                        font.weight: Font.DemiBold
                        wrapMode: Text.WordWrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: card.hasTask && !(card.f.running && card.f.kind === "break") && text !== ""
                        text: card.n.step && card.n.step.title ? "Next: " + card.n.step.title + "  (" + card.n.stepsDone + "/" + card.n.stepsTotal + ")"
                              : card.n.firstStep ? "First: " + card.n.firstStep : ""
                        color: Theme.accentBright
                        font.pixelSize: 12
                        wrapMode: Text.WordWrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                    }
                    Label {
                        visible: card.f.running
                        text: card.f.kind === "break" ? "Break, " + card.fmt(card.f.remainingSec) + " left"
                              : card.f.overtimeSec > 0 ? "In flow, +" + card.fmt(card.f.overtimeSec)
                              : "Focus, " + card.fmt(card.f.remainingSec) + " left"
                        color: Theme.inkMuted
                        font.pixelSize: 12
                    }
                }
                ToolButton {
                    Layout.alignment: Qt.AlignTop
                    contentItem: Icon { glyph: ""; color: Theme.inkMuted; font.pixelSize: 12 }
                    Accessible.name: "Hide the Now card"
                    background: Item { implicitWidth: 28; implicitHeight: 28 }
                    onClicked: win.nowCardWanted = false
                    ToolTip.visible: hovered
                    ToolTip.text: "Hide for now (the tray menu brings it back)"
                }
            }

            Label {
                visible: app.transition !== ""
                Layout.fillWidth: true
                text: app.transition
                color: Theme.warmText
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }

            RowLayout {
                spacing: 6
                SmallButton {
                    onInk: true
                    visible: card.hasTask
                    primary: true
                    text: card.n.step && card.n.step.title ? "Step done" : "Done"
                    onClicked: app.completeNow()
                }
                SmallButton {
                    onInk: true
                    visible: card.hasTask && !card.f.running
                    text: "Just start 5 min"
                    onClicked: app.justStart(card.n.id)
                }
                SmallButton {
                    onInk: true
                    visible: card.f.running
                    text: "+5 min"
                    onClicked: app.extendFocus(5)
                }
                SmallButton {
                    onInk: true
                    visible: card.f.running
                    text: "Pause"
                    onClicked: app.pauseFocus()
                }
                SmallButton {
                    onInk: true
                    visible: !!card.f.paused
                    primary: true
                    text: "Resume"
                    onClicked: app.resumeFocus()
                }
                SmallButton {
                    onInk: true
                    visible: card.f.running || !!card.f.paused
                    text: "End"
                    danger: true
                    onClicked: app.stopFocus()
                }
                Item { Layout.fillWidth: true }
                SmallButton {
                    onInk: true
                    text: "Park"
                    onClicked: card.parkRequested()
                    ToolTip.visible: hovered
                    ToolTip.text: "Save a distracting thought for later (Ctrl+Shift+D)"
                }
            }
        }
    }
}
