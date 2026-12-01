import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import TaskHearing

// The focus guard's reminder: comes up on top of everything when you looked away for longer than
// the grace time during a Focus block, with the task and its next step. It closes by itself once
// you have looked back at the screen for 5 seconds.
Window {
    id: w
    objectName: "focusGuardWindow"
    width: 560
    height: body.implicitHeight + 56
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
    // No owner: Qt holds back a window whose owner (the main window) is hidden, and in Mini mode
    // or in the tray it is. The reminder must come up either way.
    transientParent: null
    color: "transparent"
    title: "Focus"
    property bool forceShow: false     // --screenshot
    visible: !!app.guard.alert || forceShow

    readonly property var f: app.focus
    readonly property var n: app.nowTask
    readonly property real back: app.guard.backFor || 0
    readonly property bool looking: !!app.guard.looking

    function place() {
        const p = app.placeWindow(width, height, "", "main-top")
        x = p.x; y = p.y
    }
    onVisibleChanged: if (visible) { place(); raise() }

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusL
        color: Theme.bg
        border.color: Theme.primary
        border.width: 2

        ColumnLayout {
            id: body
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 28
            spacing: 10

            Label {
                text: "Focus"
                color: Theme.primary
                font.pixelSize: 44
                font.weight: Font.Bold
                Accessible.role: Accessible.Heading
            }
            Label {
                Layout.fillWidth: true
                text: w.f.title && w.f.title !== "Focus time" ? w.f.title : (w.n.title || "Back to what you were doing")
                color: Theme.text
                font.pixelSize: 22
                font.weight: Font.DemiBold
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: w.n.step !== undefined && w.n.step.title !== undefined && w.n.title === w.f.title
                text: "Next step: " + (w.n.step ? w.n.step.title : "")
                color: Theme.accent
                font.pixelSize: 16
                wrapMode: Text.WordWrap
            }
            // Looking back: the 5 seconds fill up, then it closes.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                spacing: 6
                Label {
                    text: w.looking ? "Welcome back. This closes in " + Math.max(1, Math.ceil(5 - w.back)) + " s."
                                    : "Look back at the screen and it closes after 5 seconds."
                    color: Theme.muted
                    font.pixelSize: 13
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 6
                    radius: 3
                    color: Theme.faint
                    Rectangle {
                        width: parent.width * Math.min(1, w.back / 5)
                        height: parent.height
                        radius: 3
                        color: Theme.accent
                        Behavior on width { enabled: !app.reduceMotion; NumberAnimation { duration: 200 } }
                    }
                }
            }
            RowLayout {
                Layout.topMargin: 6
                spacing: 8
                SmallButton { text: "I'm back"; primary: true; onClicked: app.guardBack() }
                SmallButton {
                    text: "Guard off for this block"
                    onClicked: app.guardPause()
                    ToolTip.visible: hovered
                    ToolTip.delay: 400
                    ToolTip.text: "The camera turns off until the next Focus block"
                }
            }
        }
    }
}
