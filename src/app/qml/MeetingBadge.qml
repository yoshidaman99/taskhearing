import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

// "● Meeting 12:04": shows that a meeting you started is still running, wherever it appears (top
// bar, Meetings, the Now card, the mini clock). Empty and invisible when no meeting runs.
Rectangle {
    id: badge
    property bool compact: false          // smaller, for the mini clock
    property bool onDark: false           // on Theme.ink backgrounds
    readonly property var meeting: app.runningMeeting
    readonly property bool running: meeting.session !== undefined
    readonly property real nowMs: MeetingClock.nowMs   // shared: every badge shows the same time
    signal clicked()

    function elapsed() {
        if (!running) return ""
        const s = Math.max(0, Math.floor((nowMs - Date.parse(meeting.started)) / 1000))
        const h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60, sec = s % 60
        const two = (n) => (n < 10 ? "0" : "") + n
        return h > 0 ? h + ":" + two(m) + ":" + two(sec) : m + ":" + two(sec)
    }

    visible: running
    implicitWidth: row.implicitWidth + (compact ? 12 : 20)
    implicitHeight: compact ? 22 : 30
    radius: height / 2
    color: onDark ? Theme.inkRaised : Theme.liveSoft
    border.color: onDark ? "transparent" : Theme.live
    border.width: onDark ? 0 : 1
    // A button: Tab reaches it, Enter or Space opens Meetings, like a click.
    activeFocusOnTab: visible
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()
    Keys.onSpacePressed: clicked()
    Accessible.role: Accessible.Button
    Accessible.onPressAction: clicked()
    Accessible.name: "Meeting recording" + (meeting.title ? ", " + meeting.title : "") + ", " + elapsed() + ". Open Meetings"

    onRunningChanged: MeetingClock.running = running
    Component.onCompleted: if (running) MeetingClock.running = true

    RowLayout {
        id: row
        anchors.centerIn: parent
        spacing: 6
        Rectangle {
            id: dot
            implicitWidth: 8
            implicitHeight: 8
            radius: 4
            color: Theme.live
            SequentialAnimation on opacity {
                running: badge.running && !app.reduceMotion
                loops: Animation.Infinite
                NumberAnimation { to: 0.35; duration: 900; easing.type: Easing.InOutSine }
                NumberAnimation { to: 1; duration: 900; easing.type: Easing.InOutSine }
            }
        }
        Label {
            text: "Meeting"
            color: badge.onDark ? Theme.inkText : Theme.live
            font.pixelSize: badge.compact ? 11 : 13
            font.weight: Font.DemiBold
        }
        Label {
            text: badge.elapsed()
            color: badge.onDark ? Theme.inkText : Theme.live
            font.pixelSize: badge.compact ? 11 : 13
            font.features: { "tnum": 1 }
        }
    }

    // Keyboard focus: the same sea-green ring as every button.
    Rectangle {
        visible: badge.activeFocus
        anchors.fill: parent
        anchors.margins: -3
        radius: height / 2
        color: "transparent"
        border.color: Theme.accent
        border.width: 2
    }

    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onClicked: badge.clicked()
    }
}
