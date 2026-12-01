import QtQuick
import QtQuick.Controls.Basic as B
import TaskHearing

// TaskHearing style: white field, 8 px corners, sea-green border while you type.
B.TextField {
    id: c
    Accessible.name: placeholderText
    color: Theme.text
    placeholderTextColor: Theme.muted
    selectionColor: Theme.accentSoft
    selectedTextColor: Theme.text
    leftPadding: 12
    rightPadding: 12
    background: Rectangle {
        implicitWidth: 200
        implicitHeight: 36
        radius: Theme.radius
        color: c.enabled ? Theme.bg : Theme.panel
        border.color: c.activeFocus ? Theme.accent : Theme.fieldLine
        border.width: c.activeFocus ? 2 : 1
    }
}
