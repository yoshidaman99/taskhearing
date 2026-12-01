import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import TaskHearing

// Mini mode: one round clock that stays on top of every program, everything inside the circle.
// Shaped like the Focus ring on Today (thick ring, big black number), in the SW 340 colours:
//   Thu 26 Nov                (focus / break / in flow while a block runs)
//   14:05                     your time, or the Focus countdown
//   Send the budget …         the task you are on (2 lines)
//   London 13:05              the second clock (Settings > Mini mode second clock)
// The ring is the Focus countdown: the peach-red arc is the time left (amber for a break or
// overtime) on a pale peach track; a full peach-red ring when nothing runs. Colours: Theme.qml.
// Point at it: a white island with a round play button appears inside the circle (Focus on the
// current task; pause while a block runs); point at the island and End and Break spread out. Click it: the Today popup opens by the circle, with Focus (15 / 25 / 45,
// Start, +5 min, Stop) and your tasks for today (tick done, play to focus on one).
// Drag it anywhere (it remembers where; Settings can lock it or put it back in the middle of the
// main screen). Double-click opens the full app again.
Window {
    id: bar
    width: 200
    height: 200
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
    color: "transparent"
    title: "TaskHearing mini"

    readonly property var f: app.focus
    readonly property var n: app.nowTask
    property date now: new Date()
    property string zone: app.setting("mini_zone2", "Europe/London")
    property string zoneName: app.setting("mini_zone2_name", "London")
    property string zoneClock: zone === "" ? "" : app.zoneTime(zone)
    readonly property bool paused: !!f.paused                // stopped where it was; Play carries on
    readonly property bool active: f.running || paused       // a block on the clock, running or not
    readonly property real progress: active && f.plannedMin > 0 ? Math.min(1, f.elapsedSec / (f.plannedMin * 60)) : 0
    readonly property bool warmPhase: active && (f.kind === "break" || f.overtimeSec > 0)
    readonly property color ringColor: warmPhase ? Theme.amber : Theme.primary
    readonly property int breakMin: parseInt(app.setting("break_min", "5"))
    property bool islandDemo: false                          // --screenshot: the island spread out
    readonly property string taskText: active && f.kind === "break" ? "Break: stand up, stretch, drink some water"
                                       : n.id !== undefined ? n.title : "No task picked"
    property bool locked: app.setting("mini_lock", "off") === "on"
    property int focusMin: parseInt(app.setting("focus_min", "25"))
    property alias todayWindow: today
    signal openApp()

    function startFocus(taskId) { app.startFocus(taskId, bar.focusMin, false) }
    function refreshMin() { bar.focusMin = parseInt(app.setting("focus_min", "25")) }
    function showToday() { refreshMin(); today.place(); today.show(); today.raise(); today.requestActivate() }
    function toggleToday() { if (today.visible) today.hide(); else showToday() }
    function chooseMin(m) { bar.focusMin = m; app.setSetting("focus_min", String(m)) }

    function reloadZone() {
        zone = app.setting("mini_zone2", "Europe/London")
        zoneName = app.setting("mini_zone2_name", "London")
        tick()
    }
    function tick() {
        now = new Date()
        zoneClock = zone === "" ? "" : app.zoneTime(zone)
        ring.requestPaint()
    }
    function fmt(sec) {
        const m = Math.floor(sec / 60), s = sec % 60
        return m + ":" + (s < 10 ? "0" : "") + s
    }
    // Where you last put it, if that spot is on a monitor that is connected now; otherwise the
    // middle of the main monitor. Checked every time it opens (monitors come and go).
    function place() {
        const p = app.placeWindow(width, height, app.setting("mini_pos7", ""))
        x = p.x; y = p.y
    }
    function recenter() {
        app.setSetting("mini_pos7", "")
        place()
    }
    Component.onCompleted: place()
    onVisibleChanged: {
        if (visible) { place(); tick(); raise() }
        else today.hide()
    }
    onXChanged: if (today.visible) today.place()
    onYChanged: if (today.visible) today.place()

    // On the window itself, so pointing at the play button still counts as pointing at the clock.
    HoverHandler { id: hover; onHoveredChanged: if (hovered) bar.refreshMin() }
    onProgressChanged: ring.requestPaint()
    onRingColorChanged: ring.requestPaint()
    onActiveChanged: ring.requestPaint()

    Timer {
        interval: 1000; repeat: true; running: bar.visible
        onTriggered: bar.tick()
    }

    // The clock face sits 5 px inside the window so its soft shadow has room.
    readonly property real face: width - 10

    // Shadow, lit disc, ring and the ring's fine inner edge, all in one Canvas.
    Canvas {
        id: ring
        objectName: "miniRing"
        anchors.fill: parent
        antialiasing: true
        readonly property real thickness: 12
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const cx = width / 2, cy = height / 2, r = bar.face / 2
            // Soft shadow under the face.
            for (let k = 4; k >= 1; k--) {
                ctx.fillStyle = Qt.rgba(Theme.ink.r, Theme.ink.g, Theme.ink.b, 0.035)
                ctx.beginPath()
                ctx.arc(cx, cy + 1.5, r + k, 0, 2 * Math.PI)
                ctx.fill()
            }
            // The disc: white in the middle fading to the palette's peach surface.
            const g = ctx.createRadialGradient(cx, cy - r * 0.25, r * 0.1, cx, cy, r)
            g.addColorStop(0, Theme.bg)
            g.addColorStop(1, Theme.panel)
            ctx.fillStyle = g
            ctx.beginPath()
            ctx.arc(cx, cy, r, 0, 2 * Math.PI)
            ctx.fill()
            // The ring (idle: full peach red; running: pale track + the arc of time left).
            const rad = r - thickness / 2
            ctx.lineWidth = thickness
            ctx.lineCap = "round"
            ctx.strokeStyle = bar.active ? Theme.sideActive : Theme.primary
            ctx.beginPath()
            ctx.arc(cx, cy, rad, 0, 2 * Math.PI)
            ctx.stroke()
            if (bar.active) {
                // Overtime: a full ring. Otherwise the part still to go, from 12 o'clock.
                const left = bar.f.overtimeSec > 0 ? 1 : Math.max(0, 1 - bar.progress)
                if (left > 0) {
                    ctx.strokeStyle = bar.ringColor
                    ctx.beginPath()
                    ctx.arc(cx, cy, rad, -Math.PI / 2, -Math.PI / 2 + left * 2 * Math.PI)
                    ctx.stroke()
                }
            }
            // A fine line just inside the ring gives it an edge.
            ctx.lineWidth = 1
            ctx.strokeStyle = Theme.sideActive
            ctx.beginPath()
            ctx.arc(cx, cy, r - thickness - 3, 0, 2 * Math.PI)
            ctx.stroke()
        }
    }

    // Drag, double-click and the tooltip, on the face.
    Item {
        x: 5; y: 5
        width: bar.face
        height: bar.face
        DragHandler {
            target: null
            enabled: !bar.locked  // Settings > "Lock the mini clock where it is"
            onActiveChanged: {
                if (active) bar.startSystemMove()
                else app.setSetting("mini_pos7", bar.x + "," + bar.y)
            }
        }
        TapHandler {
            onSingleTapped: bar.toggleToday()
            onDoubleTapped: { today.hide(); bar.openApp() }
        }
        Accessible.role: Accessible.Button
        Accessible.name: "Mini clock, " + Qt.formatTime(bar.now, "HH:mm") + ". Today's tasks and Focus"
        Accessible.description: "Click: today's tasks and Focus. Double-click: open TaskHearing (Ctrl+Alt+H from any program)."
        Accessible.onPressAction: bar.toggleToday()
    }

    // Everything inside the circle, centred.
    Column {
        id: body
        width: 124
        x: (bar.width - width) / 2
        y: (bar.height - height) / 2 - (playRow.visible ? 4 : 0)   // room under the island
        spacing: 0

        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: (bar.paused ? (bar.f.kind === "break" ? "Break paused" : "Paused")
                   : bar.f.running ? (bar.f.kind === "break" ? "Break" : bar.f.overtimeSec > 0 ? "In flow" : bar.f.flow ? "Flow mode" : "Focus")
                                 : Qt.formatDate(bar.now, "ddd d MMM"))
            color: bar.warmPhase ? Theme.amber : Theme.link
            font.pixelSize: 12
            font.weight: Font.DemiBold
        }
        Label {
            objectName: "miniTime"
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: !bar.active ? Qt.formatTime(bar.now, "HH:mm")
                  : bar.f.overtimeSec > 0 ? "+" + bar.fmt(bar.f.overtimeSec) : bar.fmt(bar.f.remainingSec)
            color: bar.paused ? Theme.muted : Theme.text
            font.pixelSize: 46
            font.weight: Font.Medium
            font.letterSpacing: -1
            font.features: { "tnum": 1 }
        }
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 22; height: 2; radius: height / 2
            color: Theme.primary
            opacity: 0.45
        }
        Label {
            objectName: "miniTask"
            width: parent.width
            topPadding: 5
            horizontalAlignment: Text.AlignHCenter
            text: bar.taskText
            color: bar.n.id !== undefined || bar.active ? Theme.text : Theme.muted
            font.pixelSize: 12
            wrapMode: Text.Wrap
            elide: Text.ElideRight
            maximumLineCount: 2
            lineHeight: 0.95
        }
        Item { width: 1; height: 4 }
        // Pointing at the clock (or while paused): a small white island floats in the face with the
        // play / pause button. Point at the island and it spreads out: End on the left, Break on
        // the right. Pause keeps the time; play carries on from it.
        Item {
            id: playRow
            objectName: "miniIsland"
            visible: hover.hovered || bar.paused
            width: parent.width
            height: 42
            readonly property bool open: islandHover.hovered || bar.islandDemo || endBtn.activeFocus || breakBtn.activeFocus
            readonly property bool showEnd: bar.active
            readonly property bool showBreak: !(bar.active && bar.f.kind === "break")
            readonly property real spread: 33          // a side button and its gap
            readonly property real leftOut: open && showEnd ? spread : 0
            readonly property real rightOut: open && showBreak ? spread : 0
            HoverHandler { id: islandHover }

            // The island: white, a hairline edge and a soft shadow, around the play button; it
            // grows outward from the button, so the button itself never moves.
            Item {
                id: island
                x: playBtn.x - 4 - playRow.leftOut
                y: playBtn.y - 4
                width: playBtn.width + 8 + playRow.leftOut + playRow.rightOut
                height: playBtn.height + 8
                Behavior on x { enabled: !app.reduceMotion && !bar.islandDemo; NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
                Behavior on width { enabled: !app.reduceMotion && !bar.islandDemo; NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
                Repeater {
                    model: 3
                    Rectangle {
                        required property int index
                        x: -index; y: 1 + index * 0.6
                        width: island.width + 2 * index; height: island.height + index
                        radius: height / 2
                        color: Qt.rgba(Theme.ink.r, Theme.ink.g, Theme.ink.b, 0.05 - index * 0.012)
                    }
                }
                Rectangle {
                    anchors.fill: parent
                    radius: height / 2
                    color: Theme.bg
                    border.color: Theme.sideActive
                    border.width: 1
                }
            }

            component IslandButton: AbstractButton {
                id: ib
                property string glyph
                property string tip
                width: 30; height: 30
                hoverEnabled: true
                Accessible.name: tip
                contentItem: Label {
                    text: ib.glyph
                    font.family: Theme.iconFont
                    font.pixelSize: 13
                    color: ib.hovered ? Theme.link : Theme.text
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    radius: height / 2
                    color: ib.down ? Theme.faint : ib.hovered ? Theme.hover : "transparent"
                    Rectangle {
                        visible: ib.visualFocus
                        anchors.fill: parent
                        anchors.margins: -2
                        radius: height / 2
                        color: "transparent"
                        border.color: Theme.accent
                        border.width: 2
                    }
                }
                ToolTip.visible: hovered
                ToolTip.delay: 300
                ToolTip.text: tip
            }

            IslandButton {
                id: endBtn
                objectName: "miniEnd"
                visible: playRow.showEnd
                anchors.verticalCenter: playBtn.verticalCenter
                x: playBtn.x - (playRow.open ? playRow.spread : 0)
                opacity: playRow.open ? 1 : 0
                enabled: playRow.open || activeFocus
                glyph: "\uE71A"
                tip: "End this block"
                onClicked: app.stopFocus()
                Behavior on x { enabled: !app.reduceMotion && !bar.islandDemo; NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
                Behavior on opacity { enabled: !app.reduceMotion && !bar.islandDemo; NumberAnimation { duration: 160 } }
            }
            IslandButton {
                id: breakBtn
                objectName: "miniBreak"
                visible: playRow.showBreak
                anchors.verticalCenter: playBtn.verticalCenter
                x: playBtn.x + playBtn.width - width + (playRow.open ? playRow.spread : 0)
                opacity: playRow.open ? 1 : 0
                enabled: playRow.open || activeFocus
                glyph: "\uEC32"
                tip: "Take a " + bar.breakMin + " min break" + (bar.f.running ? " (this block ends with the time so far)" : "")
                onClicked: app.startBreak(bar.breakMin)
                Behavior on x { enabled: !app.reduceMotion && !bar.islandDemo; NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
                Behavior on opacity { enabled: !app.reduceMotion && !bar.islandDemo; NumberAnimation { duration: 160 } }
            }
            SmallButton {
                id: playBtn
                objectName: "miniPlay"
                x: (playRow.width - width) / 2
                y: (playRow.height - height) / 2
                width: 34
                height: 34
                primary: true
                text: bar.f.running ? "\uE769" : "\uE768"
                font.family: Theme.iconFont
                font.pixelSize: 13
                Accessible.name: bar.f.running ? "Pause" : bar.paused ? "Resume" : "Start " + bar.focusMin + " min focus"
                onClicked: bar.f.running ? app.pauseFocus() : bar.paused ? app.resumeFocus()
                                         : bar.startFocus(bar.n.id !== undefined ? bar.n.id : 0)
                ToolTip.visible: hovered
                ToolTip.delay: 300
                ToolTip.text: bar.f.running ? "Pause (the time stays where it is)"
                              : bar.paused ? "Carry on from " + bar.fmt(bar.f.overtimeSec > 0 ? bar.f.overtimeSec : bar.f.remainingSec)
                              : "Focus " + bar.focusMin + " min" + (bar.n.id !== undefined ? " on " + bar.n.title : "")
            }
        }
        // A meeting you started is running: its badge shows above the second clock (both stay).
        MeetingBadge {
            objectName: "miniMeeting"
            compact: true
            visible: running && !playRow.visible
            anchors.horizontalCenter: parent.horizontalCenter
        }
        Item { width: 1; height: 3; visible: app.runningMeeting.session !== undefined && zonePill.visible }
        Rectangle {
            id: zonePill
            visible: bar.zoneClock !== "" && !playRow.visible
            anchors.horizontalCenter: parent.horizontalCenter
            width: zoneLabel.implicitWidth + 16
            height: 18
            radius: height / 2
            color: Theme.accentSoft
            Label {
                id: zoneLabel
                objectName: "miniZoneTime"
                anchors.centerIn: parent
                text: bar.zoneName + " " + bar.zoneClock
                color: Theme.accent
                font.pixelSize: 11
                font.weight: Font.DemiBold
                font.features: { "tnum": 1 }
            }
        }
    }

    // ---------------------------------------------------------------- the Today popup
    Window {
        id: today
        objectName: "miniToday"
        width: 336
        height: card.height + 18
        flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
        color: "transparent"
        title: "TaskHearing today"

        readonly property var items: { app.revision; return today.visible ? app.top3() : [] }
        function place() {
            const p = app.placeNear(width, height, bar.x + 5, bar.y + 5, bar.face, bar.face)
            x = p.x; y = p.y
        }
        onHeightChanged: if (visible) place()
        Shortcut { sequence: "Esc"; onActivated: today.hide() }
        Shortcut { sequence: "Ctrl+Shift+M"; onActivated: app.runningMeeting.session !== undefined ? app.endMeeting() : app.startMeeting("") }

        // Soft shadow, then the card.
        Repeater {
            model: 3
            Rectangle {
                required property int index
                x: 9 - index * 2; y: 9 - index * 2
                width: card.width + index * 4; height: card.height + index * 4
                radius: Theme.radiusL + index * 2
                color: Theme.ink
                opacity: 0.045
            }
        }
        Rectangle {
            id: card
            x: 9; y: 7
            width: today.width - 18
            height: sheet.implicitHeight + 30
            radius: Theme.radiusL
            color: Theme.bg
            border.color: Theme.line

            ColumnLayout {
                id: sheet
                x: 16; y: 14
                width: card.width - 32
                spacing: 12

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Label { text: "Today"; color: Theme.heading; font.pixelSize: 19; font.weight: Font.DemiBold }   // 19 px bold: large text, so peach red passes 3:1
                    Label { text: Qt.formatDate(bar.now, "ddd d MMM"); color: Theme.muted; font.pixelSize: 12; Layout.fillWidth: true }
                    ToolButton {
                        implicitWidth: 28; implicitHeight: 28
                        contentItem: Icon { glyph: "\uE711"; color: Theme.muted; font.pixelSize: 11 }
                        Accessible.name: "Close"
                        onClicked: today.hide()
                        ToolTip.visible: hovered
                        ToolTip.text: "Close (Esc)"
                    }
                }

                // Focus: choose and start, or the running block with +5 min / Stop.
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: focusCol.implicitHeight + 24
                    radius: Theme.radius
                    color: Theme.panel
                    ColumnLayout {
                        id: focusCol
                        x: 12; y: 12
                        width: parent.width - 24
                        spacing: 8

                        Label {
                            Layout.fillWidth: true
                            text: bar.paused ? (bar.f.kind === "break" ? "Break paused, " : "Paused, ") + bar.fmt(bar.f.overtimeSec > 0 ? bar.f.overtimeSec : bar.f.remainingSec) + (bar.f.overtimeSec > 0 ? " over" : " left")
                                  : !bar.f.running ? "Focus on " + (bar.n.id !== undefined ? bar.n.title : "anything")
                                  : bar.f.kind === "break" ? "Break, " + bar.fmt(bar.f.remainingSec) + " left"
                                  : bar.f.overtimeSec > 0 ? "In flow, +" + bar.fmt(bar.f.overtimeSec)
                                  : "Focus, " + bar.fmt(bar.f.remainingSec) + " left"
                            color: bar.warmPhase ? Theme.amber : Theme.text
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        // Time left, as on the ring.
                        Rectangle {
                            visible: bar.active
                            Layout.fillWidth: true
                            implicitHeight: 6
                            radius: height / 2
                            color: Theme.sideActive
                            Rectangle {
                                width: parent.width * (bar.f.overtimeSec > 0 ? 1 : Math.max(0, 1 - bar.progress))
                                height: parent.height
                                radius: height / 2
                                color: bar.ringColor
                            }
                        }
                        RowLayout {
                            visible: !bar.active
                            Layout.fillWidth: true
                            spacing: 6
                            Repeater {
                                model: [15, 25, 45]
                                SmallButton {
                                    required property int modelData
                                    text: String(modelData)
                                    primary: bar.focusMin === modelData
                                    Accessible.name: modelData + " minutes"
                                    onClicked: bar.chooseMin(modelData)
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                text: "min"
                                color: Theme.muted
                                font.pixelSize: 12
                            }
                        }
                        // Its own row, so Start is never cut off (lengths like "Start 120 min").
                        RowLayout {
                            visible: !bar.active
                            Layout.fillWidth: true
                            spacing: 6
                            SmallButton { text: "Break " + bar.breakMin; onClicked: app.startBreak(bar.breakMin) }
                            Item { Layout.fillWidth: true }
                            SmallButton {
                                text: "Start " + bar.focusMin + " min"
                                primary: true
                                onClicked: bar.startFocus(bar.n.id !== undefined ? bar.n.id : 0)
                            }
                        }
                        RowLayout {
                            visible: bar.f.running
                            Layout.fillWidth: true
                            spacing: 6
                            SmallButton { text: "+5 min"; visible: bar.f.kind !== "break"; onClicked: app.extendFocus(5) }
                            SmallButton { text: "Break"; visible: bar.f.kind !== "break"; onClicked: app.startBreak(bar.breakMin) }
                            Item { Layout.fillWidth: true }
                            SmallButton { text: "Pause"; onClicked: app.pauseFocus() }
                            SmallButton { text: "End"; danger: true; onClicked: app.stopFocus() }
                        }
                        RowLayout {
                            visible: bar.paused
                            Layout.fillWidth: true
                            spacing: 6
                            Item { Layout.fillWidth: true }
                            SmallButton { text: "End"; danger: true; onClicked: app.stopFocus() }
                            SmallButton { text: "Resume"; primary: true; onClicked: app.resumeFocus() }
                        }
                    }
                }

                // Meeting: start one from Mini mode, or see and end the one recording.
                Rectangle {
                    id: meetCard
                    readonly property bool recording: app.runningMeeting.session !== undefined
                    Layout.fillWidth: true
                    implicitHeight: meetRow.implicitHeight + 24
                    radius: Theme.radius
                    color: recording ? Theme.liveSoft : Theme.panel
                    border.color: recording ? Theme.live : "transparent"
                    border.width: recording ? 1 : 0
                    RowLayout {
                        id: meetRow
                        x: 12; y: 12
                        width: parent.width - 24
                        spacing: 8
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                text: meetCard.recording ? (app.runningMeeting.title || "Meeting") : "Meeting"
                                color: meetCard.recording ? Theme.live : Theme.text
                                font.pixelSize: 13
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: !meetCard.recording
                                text: "Its own lines, tasks and summary."
                                color: Theme.muted
                                font.pixelSize: 12
                                elide: Text.ElideRight
                            }
                            MeetingBadge { compact: true; visible: meetCard.recording; onClicked: { today.hide(); bar.openApp() } }
                        }
                        SmallButton {
                            objectName: "miniMeetingButton"
                            text: meetCard.recording ? "End meeting" : "Start meeting"
                            danger: meetCard.recording
                            onClicked: meetCard.recording ? app.endMeeting() : app.startMeeting("")
                            ToolTip.visible: hovered
                            ToolTip.delay: 400
                            ToolTip.text: meetCard.recording ? "Stop collecting this meeting. It is saved in Meetings."
                                                             : "Collect what is said from now on into its own meeting"
                        }
                    }
                }

                // Today's tasks.
                RowLayout {
                    Layout.fillWidth: true
                    Label { text: "Today's tasks"; color: Theme.text; font.pixelSize: 13; font.weight: Font.DemiBold; Layout.fillWidth: true }
                    Label {
                        visible: today.items.length > 0
                        text: today.items.filter(t => t.done).length + " of " + today.items.length + " done"
                        color: Theme.muted
                        font.pixelSize: 12
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Repeater {
                        model: today.items
                        Rectangle {
                            id: taskRow
                            required property var modelData
                            readonly property bool active: bar.f.running && bar.f.taskId === modelData.id
                            Layout.fillWidth: true
                            implicitHeight: 40
                            radius: Theme.radiusS
                            color: active ? Theme.sideActive : rowHover.hovered ? Theme.hover : "transparent"
                            HoverHandler { id: rowHover }
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 2
                                anchors.rightMargin: 4
                                spacing: 4
                                CheckBox {
                                    checked: taskRow.modelData.done
                                    Accessible.name: "Done: " + taskRow.modelData.title
                                    Accessible.onToggleAction: (toggle(), toggled())
                                    onToggled: app.setDone(taskRow.modelData.id, checked)
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: taskRow.modelData.title
                                    font.pixelSize: 13
                                    font.strikeout: taskRow.modelData.done
                                    font.weight: taskRow.active ? Font.DemiBold : Font.Normal
                                    color: taskRow.modelData.done ? Theme.muted : taskRow.active ? Theme.sideActiveText : Theme.text
                                    elide: Text.ElideRight
                                }
                                ToolButton {
                                    visible: !taskRow.modelData.done && !taskRow.active
                                    implicitWidth: 30; implicitHeight: 30
                                    contentItem: Icon { glyph: "\uE768"; color: Theme.link; font.pixelSize: 12 }
                                    Accessible.name: "Focus " + bar.focusMin + " min on " + taskRow.modelData.title
                                    onClicked: bar.startFocus(taskRow.modelData.id)
                                    ToolTip.visible: hovered
                                    ToolTip.text: "Focus " + bar.focusMin + " min on this"
                                }
                            }
                        }
                    }
                    Label {
                        visible: today.items.length === 0
                        Layout.fillWidth: true
                        text: "Nothing picked for today yet."
                        color: Theme.muted
                        font.pixelSize: 13
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Item { Layout.fillWidth: true }
                    SmallButton {
                        text: "Open TaskHearing"
                        onClicked: { today.hide(); bar.openApp() }
                    }
                }
            }
        }
    }
}
