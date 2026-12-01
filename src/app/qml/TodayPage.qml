import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

// Today: the things you picked for today, one at a time, on the left (the rest of the list stays
// hidden until you ask for it), Focus Time and today's schedule on the right, the parking lot underneath.
Item {
    id: page
    onVisibleChanged: {
        if (!visible) picker.close()
        else sayEvery = parseInt(app.setting("say_task_min", "1"))
    }
    property var topItems: { app.revision; return app.top3() }
    property var schedule: { app.revision; return app.agenda(Qt.formatDate(new Date(), "yyyy-MM-dd"), 1) }
    property var parkedItems: { app.revision; return app.parked() }
    property var streakInfo: { app.revision; return app.streak() }
    property string hint: { app.revision; return app.estimateHint() }
    property int chosenMin: parseInt(app.setting("focus_min", "25"))
    property bool flow: app.setting("flow", "off") === "on"
    // How often the spoken reminder speaks (Settings > Say my task); re-read when Today is shown again.
    property int sayEvery: parseInt(app.setting("say_task_min", "1"))

    function fmt(sec) {
        const m = Math.floor(sec / 60), s = sec % 60
        return m + ":" + (s < 10 ? "0" : "") + s
    }
    function focusOn(taskId) { app.startFocus(taskId, page.chosenMin, page.flow) }

    TaskDetailDialog { id: detail }

    // Pick from your tasks (most urgent first).
    Dialog {
        id: picker
        title: "Pick for today"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 520
        height: Math.min(80 + 110 + Math.max(1, items.length) * 50, 520, win.height - 120)
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        padding: 16
        property var items: []
        onAboutToShow: items = app.top3Candidates()
        onOpened: pickList.forceActiveFocus()
        ColumnLayout {
            anchors.fill: parent
            spacing: 10
            Label {
                text: "Most urgent first. Pick as many as you like."
                color: Theme.muted
            }
            ListView {
                id: pickList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 4
                focus: true
                keyNavigationEnabled: true
                activeFocusOnTab: true
                model: picker.items
                Keys.onReturnPressed: if (currentIndex >= 0) { app.addTop3(picker.items[currentIndex].id); picker.close() }
                Keys.onEnterPressed: if (currentIndex >= 0) { app.addTop3(picker.items[currentIndex].id); picker.close() }
                delegate: ItemDelegate {
                    required property var modelData
                    width: ListView.view.width
                    height: 46
                    Accessible.name: "Pick " + modelData.title + (modelData.due !== "" ? ", due " + modelData.due : "")
                    onClicked: { app.addTop3(modelData.id); picker.close() }
                    required property int index
                    focusPolicy: Qt.NoFocus
                    highlighted: ListView.isCurrentItem && pickList.activeFocus
                    background: Rectangle {
                        radius: Theme.radiusS
                        color: parent.hovered || parent.highlighted ? Theme.hover : "transparent"
                        border.color: Theme.accent
                        border.width: parent.highlighted ? 2 : 0
                    }
                    contentItem: RowLayout {
                        spacing: 8
                        Label { text: modelData.title; Layout.fillWidth: true; elide: Text.ElideRight; font.pixelSize: 15 }
                        Chip {
                            visible: modelData.due !== ""
                            text: (modelData.overdue ? "Overdue: " : "") + modelData.due
                            tint: modelData.overdue ? Theme.redSoft : Theme.amberSoft
                            ink: modelData.overdue ? Theme.red : Theme.amber
                        }
                    }
                }
                Label {
                    anchors.centerIn: parent
                    visible: picker.items.length === 0
                    text: "No open tasks. Add some on the Tasks page."
                    color: Theme.muted
                }
            }
        }
    }

    // The whole page scrolls when the window is too short for it (small screens, half-screen).
    Flickable {
        id: scroller
        anchors.fill: parent
        contentWidth: width
        contentHeight: mainRow.height + 16
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
    RowLayout {
        id: mainRow
        x: 24
        width: scroller.width - 48
        // 720 px fits the Focus card, the streak and a few schedule lines; shorter windows scroll.
        height: Math.max(720, scroller.height - 16, leftCol.implicitHeight)   // a long list scrolls
        spacing: 18

        // ------------------------------------------------------------ left: today's tasks + parking lot
        ColumnLayout {
            id: leftCol
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 12

            // Heads-up before the next event.
            Rectangle {
                Layout.fillWidth: true
                visible: app.transition !== ""
                implicitHeight: 44
                radius: Theme.radius
                color: Theme.amberSoft
                Label {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    verticalAlignment: Text.AlignVCenter
                    text: app.transition
                    color: Theme.amber
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
            }

            RowLayout {
                Label { text: "Today's tasks"; font.pixelSize: 18; font.weight: Font.DemiBold; Layout.fillWidth: true }
                SmallButton {
                    text: "+ Pick a task"
                    onClicked: picker.open()
                }
                SmallButton {
                    objectName: "eodButton"
                    text: "End of day"
                    onClicked: win.openEod("")
                    ToolTip.visible: hovered
                    ToolTip.delay: 400
                    ToolTip.text: "What you did today: finished, added, focus time, meetings (Ctrl+E)"
                }
            }

            Repeater {
                model: page.topItems
                delegate: Rectangle {
                    id: card
                    required property var modelData
                    required property int index
                    readonly property bool active: app.focus.running && app.focus.taskId === modelData.id
                    Layout.fillWidth: true
                    implicitHeight: cardCol.implicitHeight + 24
                    radius: Theme.radius
                    color: modelData.done ? Theme.bg : Theme.panel
                    border.color: active ? Theme.accent : Theme.line
                    border.width: active ? 2 : 1

                    ColumnLayout {
                        id: cardCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 12
                        spacing: 6
                        RowLayout {
                            spacing: 10
                            CheckBox {
                                checked: card.modelData.done
                                Accessible.name: "Done: " + card.modelData.title
                                Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                                onToggled: app.setDone(card.modelData.id, checked)
                            }
                            Label {
                                text: card.modelData.title
                                font.pixelSize: 16
                                font.weight: Font.DemiBold
                                font.strikeout: card.modelData.done
                                color: card.modelData.done ? Theme.muted : Theme.text
                                Layout.fillWidth: true
                                Layout.minimumWidth: 100
                                wrapMode: Text.WordWrap
                                maximumLineCount: 3
                                elide: Text.ElideRight
                            }
                            ToolButton {
                                text: ""
                                font.family: Theme.iconFont
                                font.pixelSize: 12
                                Accessible.name: "Not today: " + card.modelData.title
                                onClicked: app.removeTop3(card.modelData.id)
                                ToolTip.visible: hovered
                                ToolTip.text: "Not today"
                            }
                        }
                        Label {
                            visible: !card.modelData.done && (card.modelData.nextStep !== "" || card.modelData.firstStep !== "")
                            Layout.leftMargin: 44
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: (card.modelData.stepsDone === 0 && card.modelData.firstStep !== "" ? "First 2 minutes: " + card.modelData.firstStep
                                                                                                      : "Next: " + card.modelData.nextStep)
                                  + (card.modelData.stepsTotal ? "   (" + card.modelData.stepsDone + "/" + card.modelData.stepsTotal + " steps)" : "")
                            color: Theme.accent
                        }
                        Label {
                            visible: card.modelData.estimateMin > 0 || card.modelData.spentMin > 0
                            Layout.leftMargin: 44
                            text: (card.modelData.estimateMin > 0 ? "Estimate " + card.modelData.estimateMin + " min" : "No estimate")
                                  + (card.modelData.spentMin > 0 ? ", spent " + card.modelData.spentMin + " min" : "")
                            color: card.modelData.estimateMin > 0 && card.modelData.spentMin > card.modelData.estimateMin ? Theme.amber : Theme.muted
                            font.pixelSize: 12
                        }
                        // The due date and the actions; they wrap onto a second line in a narrow window.
                        Flow {
                            visible: !card.modelData.done
                            Layout.leftMargin: 44
                            Layout.fillWidth: true
                            spacing: 8
                            Chip {
                                visible: card.modelData.due !== ""
                                y: 4
                                text: (card.modelData.overdue ? "Overdue: " : "") + card.modelData.due
                                tint: card.modelData.overdue ? Theme.redSoft : Theme.amberSoft
                                ink: card.modelData.overdue ? Theme.red : Theme.amber
                            }
                            SmallButton {
                                text: card.active ? "Focusing…" : "Focus " + page.chosenMin + " min"
                                primary: true
                                enabled: !card.active
                                onClicked: page.focusOn(card.modelData.id)
                            }
                            SmallButton {
                                text: "Just start 5 min"
                                visible: !card.active
                                onClicked: app.justStart(card.modelData.id)
                            }
                            SmallButton {
                                text: card.modelData.stepsTotal ? "Steps" : "Break it down"
                                onClicked: detail.openFor(card.modelData.id, card.modelData.stepsTotal === 0)
                            }
                        }
                    }
                }
            }

            // Empty state.
            Rectangle {
                visible: page.topItems.length === 0
                Layout.fillWidth: true
                implicitHeight: 120
                radius: Theme.radius
                color: Theme.panel
                border.color: Theme.line
                ColumnLayout {
                    anchors.centerIn: parent
                    spacing: 8
                    Label { text: "What are the 3 things that matter today?"; font.pixelSize: 16; Layout.alignment: Qt.AlignHCenter }
                    SmallButton { text: "Pick from your tasks"; primary: true; Layout.alignment: Qt.AlignHCenter; onClicked: picker.open() }
                }
            }

            // Parking lot: thoughts that showed up mid-focus (Ctrl+Shift+D from anywhere).
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 150
                radius: Theme.radius
                color: Theme.panel
                border.color: Theme.line
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8
                    RowLayout {
                        Label { text: "Parking lot"; font.pixelSize: 16; font.weight: Font.DemiBold }
                        Label { text: "Ctrl+Shift+D from anywhere"; color: Theme.muted; font.pixelSize: 12; Layout.fillWidth: true }
                    }
                    TextField {
                        id: parkField
                        Layout.fillWidth: true
                        placeholderText: "A thought to deal with later… (Enter)"
                        onAccepted: { if (text.trim() !== "" && app.park(text)) text = "" }
                    }
                    ListView {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 2
                        model: page.parkedItems
                        delegate: RowLayout {
                            required property var modelData
                            width: ListView.view.width
                            spacing: 6
                            Label { text: modelData.text; Layout.fillWidth: true; elide: Text.ElideRight }
                            Label { text: modelData.created.substring(11); color: Theme.muted; font.pixelSize: 11 }
                            SmallButton { text: "Make a task"; onClicked: app.parkedToTask(modelData.id); Accessible.name: "Make a task: " + modelData.text }
                            ToolButton { text: ""; font.family: Theme.iconFont; font.pixelSize: 14; Accessible.name: "Dealt with: " + modelData.text; onClicked: app.parkedDone(modelData.id); ToolTip.visible: hovered; ToolTip.text: "Dealt with" }
                        }
                        Label {
                            anchors.centerIn: parent
                            visible: page.parkedItems.length === 0
                            text: "Empty. Your head is clear."
                            color: Theme.muted
                        }
                    }
                }
            }
        }

        // ------------------------------------------------------------ right: Focus Time + schedule
        ColumnLayout {
            id: rightCol
            Layout.preferredWidth: page.width < 1000 ? 300 : 340
            Layout.maximumWidth: 340
            Layout.fillHeight: true
            spacing: 12

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: focusCol.implicitHeight + 28
                radius: Theme.radius
                color: Theme.panel
                border.color: Theme.line
                ColumnLayout {
                    id: focusCol
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 14
                    spacing: 10

                    Label {
                        text: !app.focus.running && !app.focus.paused ? "Focus Time" : app.focus.kind === "break" ? "Break" : app.focus.title
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                    }
                    FocusRing {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.preferredWidth: 170
                        Layout.preferredHeight: 170
                        progress: app.focus.running || app.focus.paused ? app.focus.elapsedSec / (app.focus.plannedMin * 60) : 0
                        tint: (app.focus.running || app.focus.paused) && (app.focus.overtimeSec > 0 || app.focus.kind === "break") ? Theme.amber : Theme.primary
                        centerText: !app.focus.running && !app.focus.paused ? page.chosenMin + ":00"
                                    : app.focus.overtimeSec > 0 ? "+" + page.fmt(app.focus.overtimeSec) : page.fmt(app.focus.remainingSec)
                        subText: app.focus.paused ? "paused" : !app.focus.running ? "ready" : app.focus.overtimeSec > 0 ? "in flow" : app.focus.flow ? "flow mode" : "left"
                    }

                    // Not running: choose a length.
                    RowLayout {
                        visible: !app.focus.running && !app.focus.paused
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 6
                        Repeater {
                            model: [15, 25, 45]
                            delegate: SmallButton {
                                required property int modelData
                                text: modelData + ""
                                primary: page.chosenMin === modelData
                                onClicked: { page.chosenMin = modelData; app.setSetting("focus_min", modelData + "") }
                            }
                        }
                        // Any other length: − [ 30 min ] +, the app's one stepper style.
                        Stepper {
                            label: "Focus length"
                            from: 1; to: 180
                            step: 5; holdStep: 5; fineBelow: 10
                            suffix: "min"
                            value: page.chosenMin
                            onValueModified: {
                                page.chosenMin = value
                                app.setSetting("focus_min", value + "")
                                value = Qt.binding(() => page.chosenMin)   // keep following the 15/25/45 buttons
                            }
                        }
                    }
                    RowLayout {
                        visible: !app.focus.running && !app.focus.paused
                        Layout.alignment: Qt.AlignHCenter
                        SmallButton {
                            text: "Start " + page.chosenMin + " min"
                            primary: true
                            onClicked: page.focusOn(app.nowTask.id ? app.nowTask.id : 0)
                        }
                        SmallButton { text: "Break " + app.setting("break_min", "5"); onClicked: app.startBreak(parseInt(app.setting("break_min", "5"))) }
                    }

                    // Running.
                    RowLayout {
                        visible: app.focus.running
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 6
                        SmallButton { text: "+5 min"; onClicked: app.extendFocus(5) }
                        SmallButton {
                            visible: app.focus.kind === "focus"
                            text: "Break " + app.setting("break_min", "5")
                            onClicked: app.startBreak(parseInt(app.setting("break_min", "5")))
                        }
                        SmallButton { text: "Pause"; onClicked: app.pauseFocus() }
                        SmallButton { text: "End"; danger: true; onClicked: app.stopFocus() }
                    }
                    // Paused: the clock waits at the time you paused it.
                    RowLayout {
                        visible: !!app.focus.paused
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 6
                        SmallButton { text: "Resume"; primary: true; onClicked: app.resumeFocus() }
                        SmallButton {
                            visible: app.focus.kind === "focus"
                            text: "Break " + app.setting("break_min", "5")
                            onClicked: app.startBreak(parseInt(app.setting("break_min", "5")))
                        }
                        SmallButton { text: "End"; danger: true; onClicked: app.stopFocus() }
                    }

                    Switch {
                        text: "Flow mode (no interruption)"
                        checked: page.flow
                        Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                        onToggled: { page.flow = checked; app.setSetting("flow", checked ? "on" : "off") }
                        ToolTip.visible: hovered
                        ToolTip.text: "When the time is up the timer keeps going quietly. After 90 minutes you get a gentle break reminder."
                    }
                    // Study-with-me sound: starts by itself with each focus block (and stops when
                    // it ends) when this is on; the button plays or stops it by hand any time.
                    ColumnLayout {
                        spacing: 4
                        Switch {
                            id: ambientAuto
                            objectName: "ambientFocus"
                            text: "Study-with-me sound with Focus"
                            checked: app.setting("ambient_focus", "off") === "on"
                            Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                            onToggled: app.setSetting("ambient_focus", checked ? "on" : "off")
                            ToolTip.visible: hovered
                            ToolTip.text: "On: the soft brown noise starts when you start a Focus block and stops when it ends."
                        }
                        SmallButton {
                            Layout.leftMargin: 8
                            objectName: "ambientManual"
                            text: app.ambient ? "Stop sound" : "Play now"
                            onClicked: app.ambient = !app.ambient
                        }
                    }
                    // Spoken reminder: Windows' own voice says the task (and its next step) every
                    // few minutes of a Focus block. The interval, speed and volume are in Settings.
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Switch {
                            id: sayTask
                            objectName: "sayTask"
                            text: "Say my task out loud"
                            enabled: app.speechAvailable()
                            checked: app.setting("say_task", "off") === "on"
                            Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                            onToggled: app.setSetting("say_task", checked ? "on" : "off")
                            ToolTip.visible: hovered
                            ToolTip.text: "During Focus, a voice says what you are working on and its next step. Change how often in Settings > Say my task."
                        }
                        Label {
                            Layout.leftMargin: 52
                            text: !app.speechAvailable() ? "Windows has no voice installed (Settings > Time & language > Speech)."
                                  : page.sayEvery === 1 ? "Every minute. Change it in Settings > Say my task."
                                  : "Every " + page.sayEvery + " minutes. Change it in Settings > Say my task."
                            color: Theme.muted
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true     // wraps inside the card, however narrow
                        }
                        // The camera is on for the focus guard: say so plainly.
                        RowLayout {
                            objectName: "guardBadge"
                            visible: app.guard.why === "focus"
                            Layout.topMargin: 6
                            spacing: 6
                            Rectangle { width: 8; height: 8; radius: 4; color: app.guard.looking ? Theme.accent : Theme.amber }
                            Label {
                                text: "Camera on: focus guard" + (app.guard.face ? "" : " (can't see you)")
                                color: Theme.muted
                                font.pixelSize: 12
                            }
                            SmallButton { text: "Off for this block"; onClicked: app.guardPause() }
                        }
                    }
                }
            }

            // Streak + estimate hint.
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: statCol.implicitHeight + 24
                radius: Theme.radius
                color: Theme.accentSoft
                ColumnLayout {
                    id: statCol
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 12
                    spacing: 4
                    Label { text: page.streakInfo.text; font.weight: Font.DemiBold; color: Theme.accent; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                    Label {
                        text: page.streakInfo.thisWeek + " active day" + (page.streakInfo.thisWeek === 1 ? "" : "s") + " this week. A missed day is a pause, not a failure."
                        color: Theme.muted
                        font.pixelSize: 12
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                    Label { text: page.hint; color: Theme.muted; font.pixelSize: 12; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                }
            }

            // Today's schedule.
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 180
                radius: Theme.radius
                color: Theme.panel
                border.color: Theme.line
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 6
                    Label { text: "Today's schedule"; font.pixelSize: 16; font.weight: Font.DemiBold }
                    ListView {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 4
                        model: page.schedule
                        delegate: AgendaItem {
                            required property var modelData
                            item: modelData
                            width: ListView.view.width
                        }
                        Label {
                            anchors.centerIn: parent
                            visible: page.schedule.length === 0
                            text: "Nothing scheduled."
                            color: Theme.muted
                        }
                    }
                }
            }
        }
    }
    }
}
