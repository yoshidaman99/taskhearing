import QtQuick
import QtQuick.Controls.Basic as B
import TaskHearing

// TaskHearing style: rounded box, sea green with a white tick when checked.
B.CheckBox {
    id: c
    spacing: 8
    indicator: Rectangle {
        implicitWidth: 20
        implicitHeight: 20
        x: c.mirrored ? c.width - width - c.rightPadding : c.leftPadding
        y: c.topPadding + (c.availableHeight - height) / 2
        radius: Theme.radiusS
        color: c.checked ? Theme.accent : Theme.bg
        border.color: c.checked ? Theme.accent : Theme.muted
        border.width: 1.5
        opacity: c.enabled ? 1 : 0.5
        // Keyboard focus (Tab): a sea-green ring outside the box, as on buttons.
        Rectangle {
            visible: c.visualFocus
            anchors.fill: parent
            anchors.margins: -3
            radius: Theme.radiusS + 3
            color: "transparent"
            border.color: Theme.accent
            border.width: 2
        }
        B.Label {
            anchors.centerIn: parent
            visible: c.checked
            text: "\uE73E"            // check mark (icon font)
            font.family: Theme.iconFont
            color: Theme.accentInk
            font.pixelSize: 12
            Accessible.ignored: true
        }
    }
    contentItem: B.Label {
        leftPadding: c.indicator && !c.mirrored ? c.indicator.width + c.spacing : 0
        rightPadding: c.indicator && c.mirrored ? c.indicator.width + c.spacing : 0
        text: c.text
        font: c.font
        color: Theme.text
        verticalAlignment: Text.AlignVCenter
        opacity: c.enabled ? 1 : 0.5
    }
}
