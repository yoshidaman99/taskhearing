import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

ApplicationWindow {
    id: win
    width: 1200
    height: 780
    minimumWidth: 900
    minimumHeight: 600
    visible: true
    title: "TaskHearing"
    color: Theme.bg
    // Switches, check boxes, text fields, combo boxes and dialogs take these (Basic style).
    palette.window: Theme.bg
    palette.windowText: Theme.text
    palette.base: Theme.bg
    palette.alternateBase: Theme.panel
    palette.text: Theme.text
    palette.button: Theme.panel
    palette.buttonText: Theme.text
    palette.highlight: Theme.accent
    palette.highlightedText: Theme.accentInk
    palette.mid: Theme.line
    palette.midlight: Theme.faint
    palette.dark: Theme.accent      // a switch that is on, a check box being pressed
    palette.light: Theme.panel
    palette.placeholderText: Theme.muted
    palette.toolTipBase: Theme.ink
    palette.toolTipText: Theme.inkText
    palette.link: Theme.link
    font.family: Theme.font
    font.pixelSize: 14

    property int page: 0
    // No Windows title bar (frameless.cpp): the page draws minimize / maximize / close.
    property bool frameless: false
    property bool maxHover: false
    property bool maxPressed: false
    property real maxInset: 0      // maximized: the frame Windows hides above the screen
    property bool quitting: false
    readonly property var pageNames: ["Today", "Live", "Meetings", "Task Inbox", "Tasks", "Calendar", "Settings"]
    property bool nowCardWanted: app.setting("now_card", "on") === "on"
    property bool screenshotMode: false
    // Mini mode: the window hides and a small always-on-top ring shows the time (or the Focus
    // countdown); its popup shows the task.
    property bool miniMode: false
    onVisibleChanged: if (visible && miniMode) miniMode = false  // the tray or a second launch opened the app
    function setMini(on) {
        miniMode = on
        if (on) { win.hide() }
        else {
            if (win.visibility === Window.Minimized) win.showNormal(); else win.show()
            win.raise(); win.requestActivate()
        }
    }
    // Global Ctrl+Alt+H (C++): from any program, Mini mode on; again, the full window back.
    property bool miniHotkey: false                  // set from C++ when Ctrl+Alt+H is ours
    function toggleMini() { setMini(!miniMode) }
    property alias nowCardWindow: nowCard        // for --screenshot
    property alias parkingWindow: parking
    property alias guardWindow: guardWindow
    property alias miniWindow: miniBar

    // Called from C++ for the global Ctrl+Shift+D hotkey.
    function showParking() { parking.showNow() }
    function scrollSettings(frac) { return settingsPage.scrollTo(frac) }  // --screenshot

    // Closing the window keeps the app (and its alarms) running in the tray.
    onClosing: (close) => {
        if (!quitting) {
            close.accepted = false
            win.hide()
        }
    }

    Shortcut { sequence: "Ctrl+1"; onActivated: win.page = 0 }
    Shortcut { sequence: "Ctrl+2"; onActivated: win.page = 1 }
    Shortcut { sequence: "Ctrl+3"; onActivated: win.page = 2 }
    Shortcut { sequence: "Ctrl+4"; onActivated: win.page = 3 }
    Shortcut { sequence: "Ctrl+5"; onActivated: win.page = 4 }
    Shortcut { sequence: "Ctrl+6"; onActivated: win.page = 5 }
    Shortcut { sequence: "Ctrl+7"; onActivated: win.page = 6 }
    Shortcut { sequence: "Ctrl+Shift+D"; context: Qt.ApplicationShortcut; onActivated: parking.showNow() }
    Shortcut { sequence: "Ctrl+M"; onActivated: win.setMini(!win.miniMode) }
    Shortcut { sequence: "Ctrl+Space"; onActivated: app.listening ? app.stop() : app.start() }
    Shortcut { sequence: "Ctrl+E"; onActivated: win.openEod("") }
    Shortcut { sequence: "Ctrl+Shift+M"; onActivated: app.runningMeeting.session !== undefined ? app.endMeeting() : app.startMeeting("") }

    function notify(text) { snack.show(text) }
    function openEod(day) { eodDialog.openFor(day) }
    function closeEod() { eodDialog.close() }                    // --screenshot
    function editEod() { eodDialog.startEdit() }                 // --screenshot
    function searchLive(words) { livePage.showSearch(words) }    // --screenshot
    function nameSpeakerDemo() { livePage.showSearch(""); return livePage.nameFirstThem() }   // --screenshot
    function closeNameSpeaker() { livePage.closeNameDialog() }                                 // --screenshot
    property alias eodWindow: eodDialog   // for --screenshot

    Connections {
        target: app
        function onToast(text) { win.notify(text) }
        function onLesson(text) { win.notify(text) }
        function onCelebrate(what) { confetti.play(what) }
        // End-of-day time (Settings): bring the app up with the day's summary.
        function onEodDue(day) {
            if (win.screenshotMode) return
            if (win.miniMode) win.setMini(false)
            else { win.show(); win.raise(); win.requestActivate() }
            win.openEod(day)
        }
        function onFocusEnded(kind, flow) {
            if (kind === "focus" && flow) win.notify("Time's up, but you're in flow. The timer keeps going; take a break when you're ready.")
        }
    }

    // The page fills the window; the pages are along the bottom (BottomNav.qml).
    RowLayout {
        anchors.fill: parent
        anchors.topMargin: win.maxInset
        spacing: 0

        // ---------------------------------------------------------------- main area
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // Top bar: page title, model status, Start/Stop.
            Rectangle {
                id: titleBar
                objectName: "titleBar"      // drag here to move the window; double-click maximizes
                Layout.fillWidth: true
                // A narrow window (down to the 900 px minimum): smaller buttons, no Mini mode button
                // (Ctrl+M and the tray still have it), so everything fits beside the window buttons.
                readonly property bool narrow: width < 900
                Layout.preferredHeight: 80
                color: Theme.bg
                CaptionButtons {
                    id: caption
                    window: win
                    visible: win.frameless
                    anchors.top: parent.top
                    anchors.right: parent.right
                    z: 2
                }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 22
                    anchors.rightMargin: caption.visible ? caption.width + 16 : 20
                    spacing: titleBar.narrow ? 10 : 16
                    // The logo, where the sidebar's used to be.
                    Image {
                        objectName: "dragArea"
                        source: "icons/taskhearing.png"
                        Layout.preferredWidth: 32
                        Layout.preferredHeight: 32
                        smooth: true
                        mipmap: true
                        Accessible.name: "TaskHearing"
                    }
                    // Page title, and under it what the models are doing.
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            text: win.pageNames[win.page]
                            font.pixelSize: 24
                            font.weight: Font.DemiBold
                            color: Theme.heading
                        }
                        Label {
                            Layout.fillWidth: true
                            text: app.status
                            color: Theme.muted
                            elide: Text.ElideRight
                            maximumLineCount: 1
                            wrapMode: Text.WordWrap
                            lineHeight: 0.95
                            font.pixelSize: 12
                            ToolTip.visible: truncated && statusHover.hovered
                            ToolTip.text: app.status
                            HoverHandler { id: statusHover }
                        }
                        Label {
                            objectName: "todayDate"
                            Layout.fillWidth: true
                            text: app.todayText + "  ·  Nothing leaves this computer."
                            color: Theme.sideMuted
                            font.pixelSize: 11
                            elide: Text.ElideRight
                        }
                    }
                    MeetingBadge {
                        compact: titleBar.narrow
                        onClicked: win.page = 2
                        ToolTip.visible: badgeHover.hovered
                        ToolTip.delay: 400
                        ToolTip.text: (app.runningMeeting.title || "Meeting") + " is recording. Open Meetings"
                        HoverHandler { id: badgeHover }
                    }
                    SmallButton {
                        visible: !titleBar.narrow
                        text: "Mini mode"
                        onClicked: win.setMini(true)
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: "Only the time and your task, on top of every program (Ctrl+M here, Ctrl+Alt+H from any program)"
                    }
                    // A meeting is its own thing: a span of time with its own transcript, tasks and
                    // summary. All-day listening (the button next to it) keeps going around it.
                    SmallButton {
                        id: meetingButton
                        large: !titleBar.narrow
                        danger: app.runningMeeting.session !== undefined
                        text: app.runningMeeting.session !== undefined ? "End meeting" : "Start meeting"
                        onClicked: app.runningMeeting.session !== undefined ? app.endMeeting() : app.startMeeting("")
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: app.runningMeeting.session !== undefined
                                      ? "Stop collecting this meeting (Ctrl+Shift+M). Listening goes back to all-day."
                                      : "Collect what is said from now on into its own meeting, with its own tasks and summary (Ctrl+Shift+M)"
                    }
                    SmallButton {
                        id: listenButton
                        large: !titleBar.narrow
                        primary: true
                        danger: app.listening
                        enabled: app.ready
                        text: app.listening ? "Stop listening" : "Start listening"
                        onClicked: app.listening ? app.stop() : app.start()
                        ToolTip.visible: hovered
                        ToolTip.text: "Ctrl+Space"
                    }
                }
            }

            // Alarms that are ringing now (also shown as Windows toasts).
            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 24
                Layout.rightMargin: 24
                spacing: 8
                visible: app.alarms.length > 0
                Repeater {
                    model: app.alarms
                    delegate: AlarmBanner {
                        required property var modelData
                        alarm: modelData
                        Layout.fillWidth: true
                    }
                }
            }

            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: win.page
                TodayPage {}
                LivePage { id: livePage }
                MeetingsPage {}
                InboxPage {}
                TasksPage {}
                CalendarPage {}
                SettingsPage { id: settingsPage }
            }

            // Room under the page for the floating menu, so the end of a page can scroll clear of it.
            Item { Layout.fillWidth: true; Layout.preferredHeight: 106 }
        }
    }

    // The pages menu floats over the bottom of the window (BottomNav.qml): no footer behind it.
    BottomNav {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: implicitHeight
        names: win.pageNames
        current: win.page
        inboxCount: app.inboxCount
        onPicked: (i) => win.page = i
    }

    MiniBar {
        id: miniBar
        objectName: "miniBar"
        visible: win.miniMode && !win.screenshotMode
        onOpenApp: win.setMini(false)
    }

    NowCard {
        id: nowCard
        visible: win.nowCardWanted && !win.miniMode && !win.screenshotMode
        onOpenApp: { win.show(); win.raise(); win.requestActivate(); win.page = 0 }
        onParkRequested: parking.showNow()
    }
    ParkingPopup { id: parking }
    EodDialog { id: eodDialog }
    FocusGuardWindow { id: guardWindow }
    GuardTrainWindow { id: guardTrain }

    // Small celebration when something gets done: a burst of dots and a line of text.
    Item {
        id: confetti
        anchors.fill: parent
        visible: false
        z: 50
        property string what
        function play(t) {
            if (app.reduceMotion) { win.notify(t); return }   // Windows animations are off
            what = t
            visible = true
            burst.restart()
        }
        Repeater {
            id: dots
            model: 18
            delegate: Rectangle {
                required property int index
                readonly property real angle: index / 18 * 2 * Math.PI
                width: 10; height: 10; radius: width / 2
                color: [Theme.primary, Theme.accentBright, Theme.neutral, Theme.accent][index % 4]
                x: confetti.width / 2 + Math.cos(angle) * burst.dist - 5
                y: confetti.height / 2 + Math.sin(angle) * burst.dist - 5
                opacity: 1 - burst.dist / 220
            }
        }
        Rectangle {
            anchors.centerIn: parent
            width: doneLabel.implicitWidth + 40
            height: 52
            radius: height / 2
            color: Theme.accent
            opacity: Math.min(1, 1.6 - burst.dist / 160)
            Label {
                id: doneLabel
                anchors.centerIn: parent
                text: confetti.what
                color: Theme.onColor
                font.pixelSize: 17
                font.weight: Font.DemiBold
            }
        }
        NumberAnimation {
            id: burst
            target: burst
            property: "dist"
            from: 0; to: 220
            duration: 1300
            easing.type: Easing.OutCubic
            property real dist: 0
            onFinished: confetti.visible = false
        }
    }

    // Short messages at the bottom ("Added to your tasks and calendar").
    Rectangle {
        id: snack
        property string text
        function show(t) { text = t; opacity = 1; hideTimer.restart() }
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
        width: Math.min(snackLabel.implicitWidth + 40, win.width - 80)
        height: 44
        radius: height / 2
        color: Theme.snack
        opacity: 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 180 } }
        Label {
            id: snackLabel
            anchors.centerIn: parent
            width: Math.min(implicitWidth, win.width - 120)
            text: snack.text
            color: Theme.onColor
            elide: Text.ElideRight
        }
        Timer { id: hideTimer; interval: 4500; onTriggered: snack.opacity = 0 }
    }
}
