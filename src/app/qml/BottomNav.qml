import QtQuick
import QtQuick.Controls
import TaskHearing

// The pages, along the bottom of the main window: a white bar floating over the page. Above
// the page you are on, the bar's top edge swells into a soft bump that holds up a small white
// ball with the TaskHearing logo; pick another page and the bump slides over with a little hop of
// the ball. The page you are on shows as a peach-red disc with its name under it; the others are
// grey icons (their names come up on hover). All drawn here: no pictures besides the app's own
// logo. Ctrl+1 to Ctrl+7 still switch pages.
Item {
    id: nav
    objectName: "bottomNav"
    implicitHeight: 112

    property int current: 0
    property var names: []
    property int inboxCount: 0
    signal picked(int index)

    // Windows' icon font, one glyph per page.
    readonly property var glyphs: ["", "", "", "", "", "", ""]

    readonly property real barHeight: 58
    readonly property real barTop: height - barHeight - 14
    readonly property real slotWidth: Math.min(96, (width - 48) / Math.max(1, names.length))
    readonly property real barWidth: slotWidth * names.length + 24
    readonly property real barX: (width - barWidth) / 2
    function slotCenter(i) { return barX + 12 + slotWidth * (i + 0.5) }

    // Where the bump is (slides) and how high the ball sits above it (hops on a change).
    property real bumpX: slotCenter(current)
    property real hop: 0
    Behavior on bumpX {
        enabled: !app.reduceMotion
        SpringAnimation { spring: 3.2; damping: 0.32; epsilon: 0.25 }
    }
    onCurrentChanged: if (!app.reduceMotion) hopAnim.restart()
    SequentialAnimation {
        id: hopAnim
        NumberAnimation { target: nav; property: "hop"; to: 4; duration: 150; easing.type: Easing.OutQuad }
        NumberAnimation { target: nav; property: "hop"; to: 0; duration: 420; easing.type: Easing.OutBounce }
    }
    onBumpXChanged: shape.requestPaint()
    onHopChanged: shape.requestPaint()
    onWidthChanged: shape.requestPaint()
    onHeightChanged: shape.requestPaint()

    // Bar + bump + ball, one white shape with one soft shadow.
    Canvas {
        id: shape
        anchors.fill: parent
        antialiasing: true
        readonly property real ballR: 14
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const x0 = nav.barX, x1 = nav.barX + nav.barWidth
            const y0 = nav.barTop, y1 = nav.barTop + nav.barHeight
            const r = 18
            const cx = Math.max(x0 + r + 34, Math.min(x1 - r - 34, nav.bumpX))
            const bw = 34, bh = 10          // half-width and height of the bump
            function outline() {
                ctx.beginPath()
                ctx.moveTo(x0 + r, y0)
                ctx.lineTo(cx - bw, y0)
                // The bump: a smooth swell, like a drop about to come off.
                ctx.bezierCurveTo(cx - bw * 0.45, y0, cx - bw * 0.55, y0 - bh, cx, y0 - bh)
                ctx.bezierCurveTo(cx + bw * 0.55, y0 - bh, cx + bw * 0.45, y0, cx + bw, y0)
                ctx.lineTo(x1 - r, y0)
                ctx.arcTo(x1, y0, x1, y0 + r, r)
                ctx.lineTo(x1, y1 - r)
                ctx.arcTo(x1, y1, x1 - r, y1, r)
                ctx.lineTo(x0 + r, y1)
                ctx.arcTo(x0, y1, x0, y1 - r, r)
                ctx.lineTo(x0, y0 + r)
                ctx.arcTo(x0, y0, x0 + r, y0, r)
                ctx.closePath()
            }
            const by = y0 - bh - shape.ballR - 3 - nav.hop
            // Shadow first (bar and ball), then the white fill on top, then a hairline edge.
            ctx.save()
            ctx.shadowColor = Qt.rgba(0.55, 0.16, 0.04, 0.20)
            ctx.shadowBlur = 22
            ctx.shadowOffsetY = 5
            ctx.fillStyle = Theme.bg
            outline(); ctx.fill()
            ctx.beginPath(); ctx.arc(cx, by, shape.ballR, 0, 2 * Math.PI); ctx.fill()
            ctx.restore()
            ctx.fillStyle = Theme.bg
            outline(); ctx.fill()
            ctx.lineWidth = 1
            ctx.strokeStyle = Theme.sideActive
            outline(); ctx.stroke()
            ctx.beginPath(); ctx.arc(cx, by, shape.ballR, 0, 2 * Math.PI)
            ctx.fill(); ctx.stroke()
            logo.x = cx - logo.width / 2
            logo.y = by - logo.height / 2
        }
    }
    // The app's logo, riding in the ball.
    Image {
        id: logo
        objectName: "navLogo"
        source: "icons/taskhearing.png"
        width: 19; height: 19
        smooth: true
        mipmap: true
        Accessible.ignored: true
    }

    // The page buttons.
    Repeater {
        model: nav.names
        delegate: AbstractButton {
            id: tab
            required property int index
            required property string modelData
            readonly property bool on: nav.current === index
            x: nav.barX + 12 + nav.slotWidth * index
            y: nav.barTop
            width: nav.slotWidth
            height: nav.barHeight
            hoverEnabled: true
            focusPolicy: Qt.TabFocus
            onClicked: nav.picked(index)
            Accessible.role: Accessible.PageTab
            Accessible.name: modelData + ", Ctrl+" + (index + 1)
            Accessible.selected: on
            ToolTip.visible: hovered && !on
            ToolTip.delay: 300
            ToolTip.text: modelData + " (Ctrl+" + (index + 1) + ")"

            // The disc: peach red under the page you are on, a faint tint on hover.
            Rectangle {
                id: disc
                width: 34; height: 34; radius: 17
                x: (tab.width - width) / 2
                y: tab.on ? 5 : 12
                color: tab.on ? Theme.primary : tab.down ? Theme.faint : tab.hovered ? Theme.hover : "transparent"
                scale: tab.on ? 1 : 0.92
                Behavior on y { enabled: !app.reduceMotion; NumberAnimation { duration: 260; easing.type: Easing.OutBack } }
                Behavior on color { enabled: !app.reduceMotion; ColorAnimation { duration: 180 } }
                Behavior on scale { enabled: !app.reduceMotion; NumberAnimation { duration: 260; easing.type: Easing.OutBack } }
                Label {
                    anchors.centerIn: parent
                    text: nav.glyphs[tab.index] || ""
                    font.family: Theme.iconFont
                    font.pixelSize: 16
                    color: tab.on ? Theme.onColor : tab.hovered ? Theme.link : Theme.sideMuted
                    Behavior on color { enabled: !app.reduceMotion; ColorAnimation { duration: 180 } }
                }
                // Keyboard focus (Tab): the sea-green ring the rest of the app uses.
                Rectangle {
                    visible: tab.visualFocus
                    anchors.fill: parent
                    anchors.margins: -3
                    radius: width / 2
                    color: "transparent"
                    border.color: Theme.accent
                    border.width: 2
                }
            }
            // New tasks waiting in Task Inbox.
            Rectangle {
                visible: tab.index === 3 && nav.inboxCount > 0
                x: disc.x + disc.width - width / 2 - 2
                y: disc.y - 3
                height: 17
                width: Math.max(17, inboxLabel.implicitWidth + 8)
                radius: height / 2
                color: Theme.amber
                border.color: Theme.bg
                border.width: 1.5
                Label {
                    id: inboxLabel
                    anchors.centerIn: parent
                    text: nav.inboxCount
                    color: Theme.onColor
                    font.pixelSize: 10
                    font.weight: Font.Bold
                }
            }
            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                y: disc.y + disc.height + 3
                text: tab.modelData
                color: Theme.link
                font.pixelSize: 11
                font.weight: Font.DemiBold
                opacity: tab.on ? 1 : 0
                Behavior on opacity { enabled: !app.reduceMotion; NumberAnimation { duration: 200 } }
            }
        }
    }
}
