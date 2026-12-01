import QtQuick
import QtQuick.Controls.Basic as B
import TaskHearing

// TaskHearing style: dialogs are rounded white panels over a soft scrim, the title in heading size.
B.Dialog {
    id: c
    padding: 20
    topPadding: 6
    background: Rectangle {
        color: Theme.bg
        radius: Theme.radiusL
        border.color: Theme.line
        border.width: 1
    }
    header: B.Label {
        text: c.title
        visible: c.title !== ""
        elide: Text.ElideRight
        font.pixelSize: 17
        font.weight: Font.DemiBold
        color: Theme.text
        leftPadding: 20
        rightPadding: 20
        topPadding: 18
        bottomPadding: 6
    }
    B.Overlay.modal: Rectangle { color: Theme.scrim }
    B.Overlay.modeless: Rectangle { color: "transparent" }
}
