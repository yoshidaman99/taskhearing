import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

// Meetings: the meetings you started (Start meeting), newest first. A meeting is its own span of
// time inside all-day listening, with its own transcript, tasks and summary. Pick one to see its
// summary, your notes, the tasks found in it and the whole transcript, with who said each line. "Summarize" has Laya write a title, a short
// summary and the key points; you can edit all of it. "Copy" puts everything on the clipboard.
// "Focus" tells Laya who and what matters; every summary you rewrite teaches it your way too.
Item {
    id: page
    property var list: []
    property string sel: ""
    property var cur: ({})
    property bool editing: false
    property string timeError: ""
    readonly property bool running: app.runningMeeting.session !== undefined
    property var focusInfo: app.summaryFocus()
    readonly property string focusText: {
        const parts = []
        if (focusInfo.people) parts.push(focusInfo.people)
        if (focusInfo.focus) parts.push(focusInfo.focus)
        return parts.join(", ")
    }
    readonly property bool hasSummary: cur.summary !== undefined && (cur.summary !== "" || (cur.points || []).length > 0)

    function reloadList() {
        list = app.meetings(search.text)
        if (sel === "" || !list.some(m => m.session === sel)) sel = list.length ? list[0].session : ""
    }
    function reloadDetail() {
        if (sel === "") { cur = ({}); return }
        const m = app.meeting(sel)
        cur = m
        if (!notes.activeFocus) notes.text = m.notes || ""
    }
    function startEdit() {
        titleField.text = cur.title || ""
        summaryField.text = cur.summary || ""
        pointsField.text = (cur.points || []).join("\n")
        peopleField.text = cur.people || ""
        startField.text = cur.startText || ""
        endField.text = cur.endText || ""
        timeError = ""
        editing = true
        titleField.forceActiveFocus()
    }
    function saveEdit() {
        // Everything below goes to this meeting, read once: saving the times reloads the page
        // (and the selection may move), so `sel` and `cur` are not read again after that.
        const id = sel, before = cur
        const title = titleField.text, summary = summaryField.text, points = pointsField.text.split("\n")
        const people = peopleField.text, myNotes = notes.text
        // Times first: a typo there keeps you in Edit with the reason, nothing half-saved.
        if (startField.text.trim() !== (before.startText || "") || (!before.running && endField.text.trim() !== (before.endText || ""))) {
            const err = app.setMeetingTimes(id, startField.text, endField.text)
            if (err !== "") { timeError = err; return }
        }
        timeError = ""
        const had = page.hasSummary
        const changed = summary.trim() !== (before.summary || "") ||
                        points.map(p => p.trim()).filter(p => p).join("\n") !== (before.points || []).join("\n")
        app.saveMeeting(id, title, summary, points, myNotes, people)
        if (sel !== id) sel = id      // stay on the meeting you edited
        editing = false
        win.notify(had && changed ? "Saved. Laya will write the next summaries more like yours." : "Meeting notes saved.")
    }
    function saveNotes() {
        if (sel === "" || notes.text === (cur.notes || "")) return
        app.saveMeeting(sel, cur.title || "", cur.summary || "", cur.points || [], notes.text, cur.people || "")
    }

    property string lastRunning: ""   // the recording meeting last shown (set once, not a binding)
    onSelChanged: { editing = false; reloadDetail(); transcript.positionViewAtBeginning() }
    Component.onCompleted: {
        lastRunning = app.runningMeeting.session !== undefined ? app.runningMeeting.session : ""
        reloadList()
    }
    onVisibleChanged: if (visible) { reloadList(); reloadDetail() }

    Connections {
        target: app
        function onMeetingsChanged() { page.focusInfo = app.summaryFocus(); page.reloadList(); page.reloadDetail() }
        // A meeting just started: show it. (Other changes, like edited times or a new title,
        // only refresh the list and leave your selection alone.)
        function onMeetingStateChanged() {
            const now = app.runningMeeting.session !== undefined ? app.runningMeeting.session : ""
            page.reloadList()
            if (now !== "" && now !== page.lastRunning) page.sel = now
            page.lastRunning = now
        }
        function onRevisionChanged() { if (page.visible) page.reloadDetail() }
        function onListeningChanged() { page.reloadList(); page.reloadDetail() }
        function onLineHeard() { if (page.visible) refreshSoon.restart() }
        function onMeetingSummaryReady(session) {
            if (session === page.sel) win.notify("Summary ready.")
        }
        function onMeetingSummaryFailed(session, error) { win.notify("Couldn't summarize: " + error) }
    }
    // New lines while a meeting is being recorded: refresh a moment later, not on every line.
    Timer { id: refreshSoon; interval: 2500; onTriggered: { page.reloadList(); page.reloadDetail() } }
    Timer { id: notesSave; interval: 900; onTriggered: page.saveNotes() }

    // ---------------------------------------------------------------- nothing recorded yet
    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(460, parent.width - 48)
        visible: page.list.length === 0 && search.text === ""
        spacing: 10
        Label {
            text: "No meetings yet"
            font.pixelSize: 20
            font.weight: Font.DemiBold
            color: Theme.text
            Layout.alignment: Qt.AlignHCenter
        }
        Label {
            text: "Press Start meeting when a call begins and End meeting when it's over. What is said in between " +
                  "becomes this meeting, with who said each line, the tasks found in it and a summary Laya writes. " +
                  "All-day listening keeps going on its own on Live."
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
            color: Theme.muted
            Layout.fillWidth: true
        }
        SmallButton {
            Layout.alignment: Qt.AlignHCenter
            text: "Start meeting"
            primary: true
            onClicked: app.startMeeting("")
        }
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 24
        anchors.rightMargin: 24
        anchors.bottomMargin: 16
        spacing: 16
        visible: page.list.length > 0 || search.text !== ""

        // ---------------------------------------------------------------- the list
        ColumnLayout {
            Layout.preferredWidth: 300
            Layout.maximumWidth: 300
            Layout.fillHeight: true
            spacing: 10

            // Start a meeting, or the one running now with its time and End meeting.
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: runRow.implicitHeight + 20
                radius: Theme.radius
                color: page.running ? Theme.liveSoft : Theme.panel
                border.color: page.running ? Theme.live : Theme.line
                RowLayout {
                    id: runRow
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 8
                    MeetingBadge { visible: page.running; onClicked: page.sel = app.runningMeeting.session }
                    Label {
                        visible: !page.running
                        Layout.fillWidth: true
                        text: "Not in a meeting"
                        color: Theme.muted
                    }
                    Item { visible: page.running; Layout.fillWidth: true }
                    SmallButton {
                        text: page.running ? "End meeting" : "Start meeting"
                        danger: page.running
                        onClicked: page.running ? app.endMeeting() : app.startMeeting("")
                    }
                }
            }

            TextField {
                id: search
                Accessible.name: "Search meetings"
                Layout.fillWidth: true
                placeholderText: "Search meetings and what was said"
                onTextChanged: searchSoon.restart()
                Timer { id: searchSoon; interval: 300; onTriggered: page.reloadList() }
            }

            ListView {
                id: meetingList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 8
                model: page.list
                ScrollBar.vertical: ScrollBar {}

                Label {
                    anchors.top: parent.top
                    anchors.topMargin: 12
                    width: parent.width
                    visible: page.list.length === 0 && search.text !== ""
                    text: "Nothing matches “" + search.text + "”."
                    color: Theme.muted
                    wrapMode: Text.WordWrap
                }

                delegate: Rectangle {
                    id: row
                    required property var modelData
                    readonly property bool chosen: modelData.session === page.sel
                    // Tab to a meeting, Enter or Space opens it; screen readers hear its title and date.
                    activeFocusOnTab: true
                    Accessible.role: Accessible.ListItem
                    Accessible.name: (modelData.title !== "" ? modelData.title : "Meeting") + (modelData.live ? ", recording" : "") + ", " + modelData.when + ", " + modelData.length
                    Accessible.onPressAction: page.sel = modelData.session
                    Keys.onReturnPressed: page.sel = modelData.session
                    Keys.onSpacePressed: page.sel = modelData.session
                    width: ListView.view.width
                    implicitHeight: rowBody.implicitHeight + 22
                    radius: Theme.radius
                    color: chosen ? Theme.accentSoft : rowMouse.containsMouse ? Theme.hover : Theme.panel
                    border.color: chosen || activeFocus ? Theme.accent : Theme.line
                    border.width: activeFocus ? 2 : 1

                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: page.sel = row.modelData.session
                    }
                    ColumnLayout {
                        id: rowBody
                        x: 12
                        y: 11
                        width: row.width - 24
                        spacing: 4
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Label {
                                Layout.fillWidth: true
                                text: row.modelData.title !== "" ? row.modelData.title : "Meeting"
                                font.pixelSize: 15
                                font.weight: Font.DemiBold
                                color: Theme.text
                                elide: Text.ElideRight
                            }
                            Rectangle {
                                visible: row.modelData.live
                                width: 8; height: 8; radius: 4
                                color: Theme.live
                            }
                            Label {
                                visible: row.modelData.live
                                text: "Recording"
                                color: Theme.live
                                font.pixelSize: 12
                                font.weight: Font.DemiBold
                            }
                        }
                        Label {
                            text: row.modelData.when + ", " + row.modelData.length
                            color: Theme.muted
                            font.pixelSize: 12
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: row.modelData.summary !== ""
                            text: row.modelData.summary
                            color: Theme.text
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                        }
                    }
                }
            }
        }

        // ---------------------------------------------------------------- the chosen meeting
        ScrollView {
            id: detail
            Layout.fillWidth: true
            Layout.preferredWidth: 400   // takes the rest of the row; long text wraps instead of widening it
            Layout.fillHeight: true
            visible: page.sel !== ""
            contentWidth: availableWidth
            clip: true

            ColumnLayout {
                width: detail.availableWidth - 14   // clear of the scrollbar
                spacing: 14

                // Title and details, then the actions on their own row (so the details keep the full
                // width in a narrow window).
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            visible: !page.editing
                            Layout.fillWidth: true
                            text: page.cur.title ? page.cur.title : "Meeting"
                            font.pixelSize: 20
                            font.weight: Font.DemiBold
                            color: Theme.text
                            wrapMode: Text.WordWrap
                        }
                        TextField {
                            id: titleField
                            Accessible.name: "Meeting title"
                            visible: page.editing
                            Layout.fillWidth: true
                            font.pixelSize: 17
                            placeholderText: "What was this meeting about?"
                        }
                        Label {
                            text: (page.cur.when || "") + ", " + (page.cur.length || "") + ". " +
                                  (page.cur.me || 0) + ((page.cur.me || 0) === 1 ? " line" : " lines") + " from you, " +
                                  (page.cur.them || 0) + " from others"
                            color: Theme.muted
                            font.pixelSize: 12
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                        }
                        Label {
                            visible: !page.editing && (page.cur.people || "") !== ""
                            Layout.fillWidth: true
                            text: "With " + (page.cur.people || "")
                            color: Theme.muted
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                        }
                        TextField {
                            id: peopleField
                            Accessible.name: "Who was there"
                            visible: page.editing
                            Layout.fillWidth: true
                            placeholderText: "Who was there? e.g. Sam (manager), Priya. Helps Laya name who said what"
                        }
                        // When it started and ended (a meeting started late or ended early).
                        GridLayout {
                            visible: page.editing
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            columns: 2
                            columnSpacing: 10
                            rowSpacing: 6
                            Label { text: "Started"; color: Theme.text }
                            TextField {
                                id: startField
                                Accessible.name: "Started, as year-month-day hours:minutes"
                                Layout.fillWidth: true
                                Layout.maximumWidth: 220
                                placeholderText: "2026-11-27 10:00"
                                inputMethodHints: Qt.ImhPreferNumbers
                            }
                            Label { text: "Ended"; color: Theme.text }
                            TextField {
                                id: endField
                                Accessible.name: page.cur.running ? "Ended: still recording" : "Ended, as year-month-day hours:minutes"
                                Layout.fillWidth: true
                                Layout.maximumWidth: 220
                                enabled: !page.cur.running
                                placeholderText: page.cur.running ? "Still recording" : "2026-11-27 11:00"
                                inputMethodHints: Qt.ImhPreferNumbers
                            }
                        }
                        Label {
                            visible: page.editing && page.timeError !== ""
                            Layout.fillWidth: true
                            text: page.timeError
                            color: Theme.red
                            wrapMode: Text.WordWrap
                        }
                    }
                    // The actions wrap onto a second line in a narrow window.
                    Flow {
                    visible: !page.editing
                    Layout.fillWidth: true
                    spacing: 8
                    SmallButton {
                        visible: !page.editing
                        text: page.cur.busy ? "Summarizing…"
                              : (page.hasSummary ? "Summarize again" : "Summarize") + (app.ready ? "" : " (needs the models)")
                        primary: !page.hasSummary
                        enabled: !page.cur.busy && app.ready && (page.cur.lines || 0) > 0
                        onClicked: app.summarizeMeeting(page.sel)
                    }
                    SmallButton {
                        visible: !page.editing
                        text: "Edit"
                        onClicked: page.startEdit()
                    }
                    SmallButton {
                        visible: !page.editing
                        text: "Copy"
                        onClicked: { app.copyText(app.meetingText(page.sel)); win.notify("Meeting notes copied.") }
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: "Summary, key points, your notes, tasks and the transcript as text"
                    }
                    SmallButton {
                        visible: !page.editing
                        text: "Delete"
                        danger: true
                        enabled: !page.cur.live
                        onClicked: confirmDelete.open()
                        ToolTip.visible: hovered && !enabled
                        ToolTip.text: "End the meeting first"
                    }
                    }
                }

                // Summary + key points
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: sumBody.implicitHeight + 28
                    radius: Theme.radius
                    color: Theme.panel
                    border.color: Theme.line

                    ColumnLayout {
                        id: sumBody
                        x: 16
                        y: 14
                        width: parent.width - 32
                        spacing: 8

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label {
                                text: "Summary"
                                color: Theme.text
                                font.pixelSize: 14
                                font.weight: Font.DemiBold
                            }
                            Item { Layout.fillWidth: true }
                            // Who and what Laya focuses on; click to change.
                            SmallButton {
                                id: focusButton
                                Layout.fillWidth: true
                                Layout.minimumWidth: 90
                                Layout.maximumWidth: Math.min(300, implicitWidth)
                                text: page.focusText !== "" ? "Focus: " + page.focusText : "Focus"
                                onClicked: focusDialog.openNow()
                                Accessible.name: "Summary focus: " + (page.focusText !== "" ? page.focusText : "not set")
                                ToolTip.visible: hovered
                                ToolTip.delay: 400
                                ToolTip.text: "Who and what matters in your meetings. " +
                                              (page.focusInfo.lessons > 0 ? "Laya also learned from " + page.focusInfo.lessons +
                                                                            (page.focusInfo.lessons === 1 ? " summary" : " summaries") + " you rewrote."
                                                                          : "Edit a summary and Laya learns your way too.")
                            }
                        }
                        RowLayout {
                            visible: !!page.cur.busy
                            spacing: 10
                            BusyIndicator { running: !!page.cur.busy; implicitWidth: 24; implicitHeight: 24 }
                            Label {
                                text: "Laya is reading the meeting. Long meetings take a minute or two."
                                color: Theme.muted
                            }
                        }
                        Label {
                            visible: !page.cur.busy && !page.hasSummary && !page.editing
                            Layout.fillWidth: true
                            text: page.cur.live
                                  ? "Still recording. Summarize now for what was said so far, or after you stop."
                                  : "No summary yet. “Summarize” has Laya write one with the key points; you can edit it after."
                            color: Theme.muted
                            wrapMode: Text.WordWrap
                        }
                        Label {
                            visible: !page.editing && (page.cur.summary || "") !== ""
                            Layout.fillWidth: true
                            text: page.cur.summary || ""
                            color: Theme.text
                            font.pixelSize: 14
                            wrapMode: Text.WordWrap
                            lineHeight: 1.15
                        }
                        Repeater {
                            model: page.editing ? [] : (page.cur.points || [])
                            delegate: RowLayout {
                                required property string modelData
                                Layout.fillWidth: true
                                spacing: 8
                                Rectangle {
                                    Layout.alignment: Qt.AlignTop
                                    Layout.topMargin: 7
                                    width: 6; height: 6; radius: width / 2
                                    color: Theme.accent
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: modelData
                                    color: Theme.text
                                    wrapMode: Text.WordWrap
                                }
                            }
                        }
                        TextArea {
                            id: summaryField
                            Accessible.name: "Summary"
                            visible: page.editing
                            Layout.fillWidth: true
                            wrapMode: TextArea.Wrap
                            placeholderText: "A few sentences: what it was for and how it ended"
                        }
                        Label { visible: page.editing; text: "Key points, one per line"; color: Theme.muted; font.pixelSize: 12 }
                        TextArea {
                            id: pointsField
                            Accessible.name: "Key points"
                            visible: page.editing
                            Layout.fillWidth: true
                            wrapMode: TextArea.Wrap
                            placeholderText: "Decisions, numbers, dates, who does what"
                        }
                        RowLayout {
                            visible: page.editing
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            spacing: 8
                            Item { Layout.fillWidth: true }
                            SmallButton { text: "Cancel"; onClicked: page.editing = false }
                            SmallButton { text: "Save"; primary: true; onClicked: page.saveEdit() }
                        }
                    }
                }

                // Your notes (saved as you type)
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: notesBody.implicitHeight + 28
                    radius: Theme.radius
                    color: Theme.panel
                    border.color: notes.activeFocus ? Theme.accent : Theme.line

                    ColumnLayout {
                        id: notesBody
                        x: 16
                        y: 14
                        width: parent.width - 32
                        spacing: 6
                        Label {
                            text: "My notes"
                            color: Theme.text
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                        }
                        TextArea {
                            id: notes
                            Accessible.name: "My notes"
                            Layout.fillWidth: true
                            Layout.minimumHeight: 70
                            wrapMode: TextArea.Wrap
                            placeholderText: "Anything to remember. It saves as you type."
                            background: null
                            leftPadding: 0
                            onTextChanged: if (activeFocus) notesSave.restart()
                            onActiveFocusChanged: if (!activeFocus) page.saveNotes()
                        }
                    }
                }

                // Tasks found in it
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: (page.cur.tasks || []).length > 0
                    spacing: 6
                    Label {
                        text: "Tasks from this meeting"
                        color: Theme.text
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: 6
                        Repeater {
                            model: page.cur.tasks || []
                            delegate: Chip {
                                required property var modelData
                                text: (modelData.state === "done" ? "Done: " : modelData.state === "inbox" ? "In the Inbox: " : "") + modelData.title
                                tint: modelData.state === "inbox" ? Theme.amberSoft : modelData.state === "done" ? Theme.faint : Theme.accentSoft
                                ink: modelData.state === "inbox" ? Theme.amber : modelData.state === "done" ? Theme.muted : Theme.accent
                            }
                        }
                    }
                }

                // Transcript
                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        text: "Transcript"
                        color: Theme.text
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                        Layout.fillWidth: true
                    }
                    Label {
                        text: (page.cur.lines || 0) === 1 ? "1 line" : (page.cur.lines || 0) + " lines"
                        color: Theme.muted
                        font.pixelSize: 12
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: (page.cur.lines || 0) === 0 ? emptyTranscript.implicitHeight + 28 : transcript.contentHeight + 20
                    radius: Theme.radius
                    color: Theme.panel
                    border.color: Theme.line

                    Label {
                        id: emptyTranscript
                        visible: (page.cur.lines || 0) === 0
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.margins: 14
                        wrapMode: Text.WordWrap
                        color: Theme.muted
                        text: page.cur.live
                              ? (app.listening ? "Nothing said yet. Lines show up here as they are heard."
                                 : app.ready ? "Nothing said yet. Press Start listening so the meeting hears what is said."
                                 : "Laya isn't loaded (calendar and tasks only), so this meeting keeps your notes and its times.")
                              : "Nothing was said in this meeting."
                    }

                    ListView {
                        id: transcript
                        x: 14
                        y: 10
                        width: parent.width - 28
                        height: contentHeight
                        interactive: false
                        spacing: 6
                        model: page.cur.transcript || []
                        delegate: RowLayout {
                            required property var modelData
                            width: ListView.view.width
                            spacing: 10
                            Label {
                                Layout.alignment: Qt.AlignTop
                                Layout.preferredWidth: 40
                                text: modelData.at
                                color: Theme.muted
                                font.pixelSize: 11
                                font.features: { "tnum": 1 }
                                topPadding: 2
                            }
                            // Who said it; on Them lines, click to name them.
                            Label {
                                id: whoLabel
                                Layout.alignment: Qt.AlignTop
                                Layout.preferredWidth: 96
                                text: modelData.speaker || (modelData.who === "me" ? "Me" : "Them")
                                elide: Text.ElideRight
                                color: modelData.who === "me" ? Theme.me : Theme.them
                                font.weight: Font.DemiBold
                                font.underline: modelData.who !== "me" && whoHover.hovered
                                activeFocusOnTab: modelData.who !== "me"
                                Accessible.role: modelData.who !== "me" ? Accessible.Button : Accessible.StaticText
                                Accessible.name: modelData.who !== "me" ? text + ". Name who is speaking" : text
                                Accessible.onPressAction: if (modelData.who !== "me") nameDialog.openFor(modelData.id, modelData.text)
                                Keys.onReturnPressed: if (modelData.who !== "me") nameDialog.openFor(modelData.id, modelData.text)
                                HoverHandler { id: whoHover; cursorShape: modelData.who !== "me" ? Qt.PointingHandCursor : Qt.ArrowCursor }
                                TapHandler { enabled: modelData.who !== "me"; onTapped: nameDialog.openFor(modelData.id, modelData.text) }
                                ToolTip.visible: whoHover.hovered && modelData.who !== "me"
                                ToolTip.delay: 500
                                ToolTip.text: "Click to name who said this"
                                Rectangle {
                                    visible: whoLabel.activeFocus
                                    anchors.fill: parent
                                    anchors.margins: -2
                                    radius: Theme.radiusS
                                    color: "transparent"
                                    border.color: Theme.accent
                                    border.width: 2
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                text: modelData.text
                                color: Theme.text
                                wrapMode: Text.WordWrap
                            }
                        }
                    }
                }
            }
        }
    }

    NameSpeakerDialog { id: nameDialog }

    // Train the summary: who and what to focus on. Your rewrites teach it the rest.
    Dialog {
        id: focusDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: 520
        title: "What should meeting summaries focus on?"
        function openNow() {
            const f = app.summaryFocus()
            focusPeople.text = f.people || ""
            focusWhat.text = f.focus || ""
            lessonsLabel.n = f.lessons || 0
            open()
            focusPeople.forceActiveFocus()
        }
        function save() {
            app.setSummaryFocus(focusPeople.text, focusWhat.text)
            close()
            win.notify(app.ready ? "Laya will use this for the next summaries. Press “Summarize again” to redo this one."
                                   : "Laya will use this for the next summaries.")
        }
        contentItem: ColumnLayout {
            spacing: 8
            Label { text: "People to focus on"; color: Theme.text; font.weight: Font.DemiBold }
            TextField {
                id: focusPeople
                Layout.fillWidth: true
                placeholderText: "e.g. Sam (my manager), the client, me"
                Accessible.name: "People to focus on"
                onAccepted: focusWhat.forceActiveFocus()
            }
            Label {
                Layout.fillWidth: true
                text: "Laya keeps what they ask for, decide and promise, with their names when the words make it clear."
                color: Theme.muted
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
            Label { text: "What matters to you"; color: Theme.text; font.weight: Font.DemiBold; Layout.topMargin: 6 }
            TextField {
                id: focusWhat
                Layout.fillWidth: true
                placeholderText: "e.g. deadlines, budget numbers, anything I agreed to do"
                Accessible.name: "What matters to you"
                onAccepted: focusDialog.save()
            }
            Label {
                Layout.fillWidth: true
                text: "These points go first and are never left out."
                color: Theme.muted
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: 6
                implicitHeight: lessonsLabel.implicitHeight + 20
                radius: Theme.radius
                color: Theme.accentSoft
                Label {
                    id: lessonsLabel
                    property int n: 0
                    x: 12
                    y: 10
                    width: parent.width - 24
                    text: n > 0 ? "Laya also learns from your edits: " + n + (n === 1 ? " summary" : " summaries") +
                                  " you rewrote so far. It reads your latest two with every summary."
                                : "Laya also learns from your edits: when you change a summary it wrote (Edit, then Save), it writes the next ones more like yours."
                    color: Theme.accent
                    font.pixelSize: 12
                    wrapMode: Text.WordWrap
                }
            }
        }
        footer: RowLayout {
            spacing: 8
            Item { Layout.fillWidth: true }
            SmallButton { text: "Cancel"; Layout.bottomMargin: 16; onClicked: focusDialog.close() }
            SmallButton { text: "Save"; primary: true; Layout.bottomMargin: 16; Layout.rightMargin: 20; onClicked: focusDialog.save() }
        }
    }

    Dialog {
        id: confirmDelete
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: "Delete this meeting?"
        width: 420
        contentItem: Label {
            text: "Its transcript, summary and notes are removed from this computer. Lines you corrected for Laya are kept so it keeps learning. Tasks you already accepted stay in Tasks."
            wrapMode: Text.WordWrap
            color: Theme.text
        }
        footer: RowLayout {
            spacing: 8
            Item { Layout.fillWidth: true }
            SmallButton { text: "Cancel"; Layout.bottomMargin: 12; onClicked: confirmDelete.close() }
            SmallButton {
                text: "Delete"
                danger: true
                Layout.rightMargin: 16
                Layout.bottomMargin: 12
                onClicked: {
                    confirmDelete.close()
                    if (app.deleteMeeting(page.sel)) { page.sel = ""; page.reloadList(); win.notify("Meeting deleted.") }
                }
            }
        }
    }
}
