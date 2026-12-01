import QtQuick
import QtQuick.Controls.Basic as B
import TaskHearing

// TaskHearing style: a round ring, sea green with a dot when chosen (matches CheckBox).
B.RadioButton {
    id: c
    spacing: 8
    // A screen reader's "press" (UI Automation Invoke) chooses it, like a click.
    Accessible.onPressAction: if (!c.checked) { c.checked = true; c.toggled() }
    indicator: Rectangle {
        implicitWidth: 20
        implicitHeight: 20
        x: c.mirrored ? c.width - width - c.rightPadding : c.leftPadding
        y: c.topPadding + (c.availableHeight - height) / 2
        radius: width / 2
        color: Theme.bg
        border.color: c.checked ? Theme.accent : Theme.muted
        border.width: 1.5
        opacity: c.enabled ? 1 : 0.5
        Rectangle {
            visible: c.visualFocus
            anchors.fill: parent
            anchors.margins: -3
            radius: width / 2
            color: "transparent"
            border.color: Theme.accent
            border.width: 2
        }
        Rectangle {
            anchors.centerIn: parent
            visible: c.checked
            width: 10
            height: 10
            radius: 5
            color: Theme.accent
        }
    }
    contentItem: B.Label {
        leftPadding: c.indicator && !c.mirrored ? c.indicator.width + c.spacing : 0
        rightPadding: c.indicator && c.mirrored ? c.indicator.width + c.spacing : 0
        text: c.text
        font: c.font
        color: Theme.text
        wrapMode: Text.WordWrap
        verticalAlignment: Text.AlignVCenter
        opacity: c.enabled ? 1 : 0.5
    }
}
