import QtQuick
import QtQuick.Controls
import TaskHearing

// Visual countdown: the coloured arc is the time left, so "how much is left" reads at a glance
// without doing sums. Amber in overtime / flow, calm teal otherwise.
Item {
    id: r
    property real progress: 0          // 0..1 of the planned time used
    property string centerText: ""
    property string subText: ""
    property color tint: Theme.accent
    property color textColor: Theme.text
    property color trackColor: Theme.faint
    property real thickness: Math.max(6, width * 0.07)
    implicitWidth: 180
    implicitHeight: 180

    onProgressChanged: c.requestPaint()
    onTintChanged: c.requestPaint()
    onWidthChanged: c.requestPaint()

    Canvas {
        id: c
        anchors.fill: parent
        antialiasing: true
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const cx = width / 2, cy = height / 2, rad = Math.min(width, height) / 2 - r.thickness / 2 - 1
            ctx.lineWidth = r.thickness
            ctx.lineCap = "round"
            ctx.strokeStyle = r.trackColor
            ctx.beginPath()
            ctx.arc(cx, cy, rad, 0, 2 * Math.PI)
            ctx.stroke()
            const left = Math.max(0, Math.min(1, 1 - r.progress))
            if (left > 0) {
                ctx.strokeStyle = r.tint
                ctx.beginPath()
                ctx.arc(cx, cy, rad, -Math.PI / 2, -Math.PI / 2 + left * 2 * Math.PI)
                ctx.stroke()
            }
        }
    }
    Column {
        anchors.centerIn: parent
        spacing: 2
        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            text: r.centerText
            font.pixelSize: Math.max(14, r.width * 0.2)
            font.weight: Font.DemiBold
            color: r.textColor
        }
        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: r.subText !== ""
            text: r.subText
            font.pixelSize: Math.max(10, r.width * 0.075)
            color: Theme.muted
        }
    }
}
