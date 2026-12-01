import QtQuick
import QtQuick.Controls.Basic as B
import TaskHearing

// TaskHearing style: a thin rounded thumb at the edge, no track. It shows while you scroll or point
// at it and fades out when the list is still, so it never sits on top of the cards.
B.ScrollBar {
    id: c
    readonly property bool showing: c.policy === B.ScrollBar.AlwaysOn || c.active || c.hovered || c.pressed
    padding: 2
    minimumSize: 0.08
    contentItem: Rectangle {
        implicitWidth: c.hovered || c.pressed ? 8 : 5
        implicitHeight: c.hovered || c.pressed ? 8 : 5
        radius: Math.min(width, height) / 2
        color: c.pressed ? Theme.muted : c.hovered ? Theme.neutral : Theme.line
        opacity: c.size < 1.0 && c.showing ? 1 : 0
        Behavior on opacity { enabled: !app.reduceMotion; NumberAnimation { duration: 250 } }
        Behavior on implicitWidth { enabled: !app.reduceMotion; NumberAnimation { duration: 120 } }
    }
    background: Item {}
}
