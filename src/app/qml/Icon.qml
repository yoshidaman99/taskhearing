import QtQuick
import QtQuick.Controls
import TaskHearing

// Windows' own icon font (Segoe Fluent Icons on Windows 11, Segoe MDL2 Assets on 10): crisp at
// any size, nothing to ship.
Label {
    property string glyph
    text: glyph
    font.family: Theme.iconFont
    font.pixelSize: 16
    verticalAlignment: Text.AlignVCenter
    horizontalAlignment: Text.AlignHCenter

    // Glyphs used in the app.
    readonly property string calendar: ""
    readonly property string lock: ""
    readonly property string unlock: ""
    readonly property string mic: ""
    readonly property string alarm: ""
}
