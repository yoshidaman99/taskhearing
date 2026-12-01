import QtQuick
import QtQuick.Controls
import TaskHearing

Rectangle {
    id: c
    property alias text: l.text
    property color tint: Theme.faint
    property color ink: Theme.text
    implicitWidth: l.implicitWidth + 16
    implicitHeight: 24
    radius: height / 2
    color: tint
    Label {
        id: l
        anchors.centerIn: parent
        color: c.ink
        font.pixelSize: 12
        font.weight: Font.DemiBold
    }
}
