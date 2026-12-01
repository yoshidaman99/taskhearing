import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

Rectangle {
    id: a
    property var item
    property bool showDay: false
    signal edit(var id)
    Layout.fillWidth: true
    implicitHeight: col.implicitHeight + 16
    radius: Theme.radiusS
    color: hov.hovered ? Theme.hover : "transparent"
    HoverHandler { id: hov }
    TapHandler { onTapped: a.edit(a.item.id) }

    ColumnLayout {
        id: col
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        spacing: 1
        Label {
            // A task's due time says so, in amber (needs you soon); events are plain.
            text: (a.showDay ? a.item.dayText + ", " : "") + (a.item.taskId > 0 ? "Task due " : "") + a.item.time
            color: a.item.taskId > 0 ? Theme.amber : Theme.muted
            font.pixelSize: 12
        }
        Label {
            text: a.item.title
            font.pixelSize: 15
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
        }
        Label {
            visible: a.item.reminders !== "" || a.item.repeat !== ""
            text: [a.item.repeat, a.item.reminders ? "Reminders: " + a.item.reminders : ""].filter(x => x).join("; ")
            color: Theme.muted
            font.pixelSize: 11
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
        }
    }
}
