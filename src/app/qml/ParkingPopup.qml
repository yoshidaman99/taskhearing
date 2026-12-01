import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import TaskHearing

// Ctrl+Shift+D from anywhere: type the thought, Enter, and you're back where you were.
// Where it pops up (Settings > "Park it pops up on"), always whole on one monitor:
//   mouse = the monitor you're working on (under the mouse), upper third   (default)
//   main  = the main monitor, upper third
//   spot  = the spot you dragged it to last (drag the green title); falls back to the
//           monitor under the mouse if that monitor isn't connected
Window {
    id: pop
    width: 520
    height: 118
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
    color: "transparent"
    title: "Park a thought"

    function place() {
        const where = app.setting("park_where", "mouse")
        const p = app.placeWindow(width, height, where === "spot" ? app.setting("park_pos", "") : "",
                                  where === "main" ? "main-top" : "mouse")
        x = p.x; y = p.y
    }
    function showNow() {
        app.rememberForeground()
        field.text = ""
        place()
        show()
        raise()
        requestActivate()
        field.forceActiveFocus()
    }
    function done(save) {
        if (save && field.text.trim() !== "") app.park(field.text)
        hide()
        app.restoreForeground()
    }
    onActiveChanged: if (!active && visible) done(false)

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusL
        color: Theme.panel
        border.color: Theme.accent
        border.width: 2
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 16
            spacing: 8
            Label {
                Layout.fillWidth: true
                text: "Park it — deal with it later"
                font.pixelSize: 14
                font.weight: Font.DemiBold
                color: Theme.accent
                // Drag the title to move it; that spot is kept and "A spot I choose" uses it.
                DragHandler {
                    target: null
                    onActiveChanged: {
                        if (active) pop.startSystemMove()
                        else {
                            app.setSetting("park_pos", pop.x + "," + pop.y)
                            app.setSetting("park_where", "spot")
                            field.forceActiveFocus()
                        }
                    }
                }
                HoverHandler { cursorShape: Qt.SizeAllCursor }
            }
            TextField {
                id: field
                Layout.fillWidth: true
                font.pixelSize: 16
                placeholderText: "What popped into your head?"
                onAccepted: pop.done(true)
                // Esc must reach us even though the text field would take it (undo / IME):
                // claim it at the shortcut stage, then act on the key press.
                Keys.onShortcutOverride: (e) => { if (e.key === Qt.Key_Escape) e.accepted = true }
                Keys.onPressed: (e) => { if (e.key === Qt.Key_Escape) { e.accepted = true; pop.done(false) } }
            }
            // And anywhere else in the window (focus on the title after a drag, say).
            Shortcut {
                sequences: ["Esc"]
                context: Qt.WindowShortcut
                onActivated: pop.done(false)
            }
            Label {
                text: "Enter saves, Esc cancels"
                color: Theme.muted
                font.pixelSize: 11
            }
        }
    }
}
