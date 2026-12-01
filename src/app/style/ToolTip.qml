import QtQuick
import QtQuick.Controls.Basic as B
import TaskHearing

// TaskHearing style: a small black label, no border.
B.ToolTip {
    id: c
    padding: 8
    font.pixelSize: 12
    contentItem: B.Label {
        text: c.text
        font: c.font
        color: Theme.inkText
        wrapMode: Text.Wrap
    }
    background: Rectangle {
        color: Theme.ink
        radius: Theme.radiusS
    }
}
