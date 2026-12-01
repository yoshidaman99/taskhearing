import QtQuick
import QtQuick.Controls.Basic as B
import TaskHearing

// TaskHearing style: sea-green track when on; a dark ring around it with keyboard focus.
B.Switch {
    id: c
    spacing: 10
    indicator: Rectangle {
        implicitWidth: 40
        implicitHeight: 22
        x: c.mirrored ? c.width - width - c.rightPadding : c.leftPadding
        y: c.topPadding + (c.availableHeight - height) / 2
        radius: height / 2
        color: c.checked ? Theme.accent : Theme.faint
        border.color: Theme.text
        border.width: c.visualFocus ? 2 : 0
        opacity: c.enabled ? 1 : 0.5
        Rectangle {
            width: 16
            height: 16
            radius: height / 2
            y: 3
            x: c.checked ? parent.width - width - 3 : 3
            color: Theme.onColor
            Behavior on x { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
        }
    }
    contentItem: B.Label {
        leftPadding: c.indicator && !c.mirrored ? c.indicator.width + c.spacing : 0
        rightPadding: c.indicator && c.mirrored ? c.indicator.width + c.spacing : 0
        text: c.text
        font: c.font
        color: Theme.text
        verticalAlignment: Text.AlignVCenter
        wrapMode: Text.WordWrap
        opacity: c.enabled ? 1 : 0.5
    }
}
