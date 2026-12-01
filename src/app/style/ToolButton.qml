import QtQuick
import QtQuick.Controls.Basic as B
import TaskHearing

// TaskHearing style: icon buttons get a round hover and a sea-green focus ring.
B.ToolButton {
    id: c
    Accessible.name: text !== "" ? text : ToolTip.text
    background: Rectangle {
        implicitWidth: 32
        implicitHeight: 32
        radius: height / 2
        color: c.down ? Theme.faint : c.hovered ? Theme.hover : "transparent"
        border.color: Theme.accent
        border.width: c.visualFocus ? 2 : 0
    }
}
