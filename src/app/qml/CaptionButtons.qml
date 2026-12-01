import QtQuick
import QtQuick.Controls
import TaskHearing

// Minimize, maximize and close, in a soft rounded corner at the top right (the window has no
// Windows title bar; see frameless.cpp). Maximize is hit-tested by Windows itself as the real
// maximize button, so hovering it brings up Snap Layouts; win.maxHover / maxPressed draw its state.
Rectangle {
    id: bar
    objectName: "captionButtons"
    property var window
    readonly property bool maxed: window && window.visibility === Window.Maximized
    implicitWidth: row.implicitWidth + 8
    implicitHeight: 34
    color: Theme.panel
    bottomLeftRadius: Theme.radiusL
    Accessible.role: Accessible.ToolBar
    Accessible.name: "Window"

    component CapButton: AbstractButton {
        id: b
        property string glyph
        property bool closeKind: false
        property bool forceHover: false
        property bool forcePressed: false
        readonly property bool lit: hovered || forceHover
        implicitWidth: 44
        implicitHeight: 30
        focusPolicy: Qt.TabFocus
        background: Rectangle {
            radius: Theme.radiusS
            color: b.closeKind ? (b.down || b.forcePressed ? Theme.red : b.lit ? Theme.live : "transparent")
                               : (b.down || b.forcePressed ? Theme.sideActive : b.lit ? Theme.sideHover : "transparent")
            border.width: b.visualFocus ? 2 : 0
            border.color: Theme.accent
        }
        contentItem: Text {
            text: b.glyph
            font.family: Theme.iconFont
            font.pixelSize: 10
            color: b.closeKind && (b.lit || b.down) ? Theme.onColor : Theme.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        ToolTip.visible: hovered && !closeKind
        ToolTip.delay: 600
        ToolTip.text: Accessible.name
    }

    Row {
        id: row
        anchors.verticalCenter: parent.verticalCenter
        anchors.right: parent.right
        anchors.rightMargin: 4
        spacing: 2
        CapButton {
            glyph: ""   // ChromeMinimize
            Accessible.name: "Minimize"
            onClicked: bar.window.showMinimized()
        }
        CapButton {
            objectName: "maxButton"
            glyph: bar.maxed ? "" : ""   // ChromeRestore / ChromeMaximize
            Accessible.name: bar.maxed ? "Restore" : "Maximize"
            forceHover: !!bar.window && !!bar.window.maxHover
            forcePressed: !!bar.window && !!bar.window.maxPressed
            onClicked: bar.maxed ? bar.window.showNormal() : bar.window.showMaximized()   // keyboard
        }
        CapButton {
            glyph: ""   // ChromeClose
            closeKind: true
            Accessible.name: "Close (TaskHearing keeps running in the tray)"
            onClicked: bar.window.close()
        }
    }
}
