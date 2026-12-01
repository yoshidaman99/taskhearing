import QtQuick
import QtQuick.Controls.Basic as B
import TaskHearing

// TaskHearing style: like TextField, for several lines.
B.TextArea {
    id: c
    Accessible.name: placeholderText
    color: Theme.text
    placeholderTextColor: Theme.muted
    selectionColor: Theme.accentSoft
    selectedTextColor: Theme.text
    padding: 10
    background: Rectangle {
        implicitWidth: 200
        implicitHeight: 40
        radius: Theme.radius
        color: c.enabled ? Theme.bg : Theme.panel
        border.color: c.activeFocus ? Theme.accent : Theme.fieldLine
        border.width: c.activeFocus ? 2 : 1
    }
}
