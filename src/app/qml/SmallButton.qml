import QtQuick
import QtQuick.Controls
import TaskHearing

// The app's one button: a pill.
//   plain             white with a line (most buttons)
//   primary           peach red, the main action on a screen
//   danger            red text (Delete); with primary: a red fill (Stop listening)
//   large             40 px tall, 14 px semibold (Start listening in the top bar)
//   onInk             on a black window (the Now card): raised black, white text
Button {
    id: b
    property bool primary: false
    property bool danger: false
    property bool large: false
    property bool onInk: false
    readonly property bool active: b.down || b.hovered
    font.pixelSize: large ? 14 : 13
    font.weight: large ? Font.DemiBold : Font.Normal
    padding: 0
    contentItem: Label {
        text: b.text
        font: b.font
        color: !b.enabled ? (b.onInk ? Theme.inkMuted : Theme.muted)
             : b.primary && b.danger ? Theme.onColor
             : b.primary ? (b.active ? Theme.primaryHoverInk : Theme.primaryInk)
             : b.danger ? (b.onInk ? Theme.warmText : Theme.red)
             : b.onInk ? Theme.inkText : Theme.text
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        leftPadding: b.large ? 20 : 12
        rightPadding: b.large ? 20 : 12
    }
    background: Rectangle {
        implicitHeight: b.large ? 40 : 32
        implicitWidth: b.large ? 170 : 44
        radius: height / 2
        color: !b.enabled && b.primary ? Theme.faint
             : b.primary && b.danger ? (b.active ? Theme.redHover : Theme.red)
             : b.primary ? (b.active ? Theme.primaryHover : Theme.primary)
             : b.onInk ? (b.active ? Theme.inkLine : Theme.inkRaised)
             : b.down ? Theme.faint : b.hovered ? Theme.hover : Theme.bg
        border.color: !b.enabled ? Theme.faint
                    : b.primary && b.danger ? Theme.red
                    : b.primary ? (b.active ? Theme.primaryHover : Theme.primary)
                    : b.onInk ? Theme.inkLine
                    : b.danger ? Theme.redSoft : Theme.line
        border.width: 1
        // Keyboard focus (Tab): a sea-green ring outside the pill.
        Rectangle {
            visible: b.visualFocus
            anchors.fill: parent
            anchors.margins: -3
            radius: height / 2
            color: "transparent"
            border.color: Theme.accent
            border.width: 2
        }
    }
}
