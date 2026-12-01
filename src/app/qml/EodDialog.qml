import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

// End of day: a short note on the day (Laya's, yours, or one from the numbers; Edit lets you
// rewrite it and Laya fix its grammar), then what you finished
// with the time each took, what you added, focus time, meetings and what was heard, and today's
// tasks still open, each with Tomorrow or Drop. Copy puts it all on the clipboard; Done closes
// the day.
Dialog {
    id: dlg
    objectName: "eodDialog"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(640, win.width - 64)
    height: Math.min(body.implicitHeight + 150, win.height - 64)
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    padding: 0
    title: "End of day"

    property string day: ""
    property var r: ({})
    property bool editing: false
    property bool fixing: false       // Laya is fixing the grammar of the text being edited

    function startEdit() {
        noteField.text = r.summary || ""
        fixing = false
        editing = true
        noteField.forceActiveFocus()
        noteField.cursorPosition = noteField.length
    }
    function saveEdit() {
        app.saveDaySummary(r.date, noteField.text)
        editing = false
        fixing = false
        win.notify(noteField.text.trim() === "" ? "Back to the note from today's records." : "Your note is saved.")
    }
    function fixGrammar() {
        if (app.fixDayGrammar(r.date, noteField.text)) fixing = true
        else win.notify("Laya isn't loaded, so the grammar can't be fixed right now.")
    }

    // Still-open rows call these: the change rebuilds the rows, so the work and the message happen
    // here, on the dialog, not in the row being destroyed.
    function tomorrow(id) {
        const err = app.eodTomorrow(id, r.date)
        win.notify(err !== "" ? err : "On tomorrow's list.")
    }
    function drop(id) {
        app.eodDrop(id, r.date)
        win.notify("Off today's list. It's still in Tasks.")
    }
    function openFor(d) {
        day = d
        editing = false
        fixing = false
        reload()
        open()
        if (!r.byLaya && !r.byYou && app.ready && !r.empty) app.writeDaySummary(day)
    }
    function reload() { r = app.endOfDay(day) }

    Connections {
        target: app
        function onEodChanged(d) { if (dlg.visible && d === dlg.r.date) dlg.reload() }
        function onRevisionChanged() { if (dlg.visible) dlg.reload() }
        function onEodGrammarFixed(d, text, err) {
            if (!dlg.visible || d !== dlg.r.date || !dlg.fixing) return
            dlg.fixing = false
            if (text === "") { win.notify("Laya couldn't fix the grammar (" + err + "). Your text is unchanged."); return }
            if (text === noteField.text) { win.notify("Laya found nothing to fix."); return }
            noteField.text = text
            win.notify("Grammar fixed. Check it, then Save.")
        }
    }

    // A number with its label, in a row of four.
    component Stat: ColumnLayout {
        property string value
        property string label
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        spacing: 0
        Label {
            text: parent.value
            font.pixelSize: 22
            font.weight: Font.DemiBold
            font.features: { "tnum": 1 }
            color: Theme.text
        }
        Label { text: parent.label; color: Theme.muted; font.pixelSize: 12 }
    }

    component Heading: Label {
        Layout.topMargin: 6
        font.pixelSize: 14
        font.weight: Font.DemiBold
        color: Theme.text
    }

    ScrollView {
        id: scroller
        anchors.fill: parent
        anchors.bottomMargin: footerRow.height + 24
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            id: body
            x: 22
            width: scroller.availableWidth - 44
            spacing: 10

            Label {
                text: dlg.r.dayText || ""
                color: Theme.muted
                font.pixelSize: 13
            }

            // The note on the day.
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: noteCol.implicitHeight + 24
                radius: Theme.radius
                color: Theme.accentSoft
                ColumnLayout {
                    id: noteCol
                    x: 14; y: 12
                    width: parent.width - 28
                    spacing: 4
                    Label {
                        Layout.fillWidth: true
                        visible: !dlg.editing
                        text: dlg.r.summary || ""
                        wrapMode: Text.WordWrap
                        color: Theme.text
                        font.pixelSize: 15
                        lineHeight: 1.15
                    }
                    TextArea {
                        id: noteField
                        objectName: "eodNoteField"
                        visible: dlg.editing
                        Layout.fillWidth: true
                        Layout.minimumHeight: 96
                        wrapMode: TextArea.Wrap
                        readOnly: dlg.fixing
                        font.pixelSize: 15
                        placeholderText: "Your note on the day. Leave it empty to use the one from today's records."
                        Accessible.name: "Your note on the day"
                        Keys.onPressed: (e) => {
                            if (e.key === Qt.Key_Escape) { dlg.editing = false; dlg.fixing = false; e.accepted = true }
                            else if ((e.key === Qt.Key_Return || e.key === Qt.Key_Enter) && (e.modifiers & Qt.ControlModifier)) { dlg.saveEdit(); e.accepted = true }
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Label {
                            Layout.fillWidth: true
                            text: dlg.editing ? (dlg.fixing ? "Laya is fixing the grammar…" : "Ctrl+Enter saves, Esc cancels")
                                  : dlg.r.writing ? "Laya is writing a note on your day…"
                                  : dlg.r.byYou ? "Edited by you"
                                  : dlg.r.byLaya ? "Written by Laya from today's records" : "From today's records"
                            color: Theme.accent
                            font.pixelSize: 12
                            elide: Text.ElideRight
                        }
                        SmallButton {
                            objectName: "eodEditButton"
                            visible: !dlg.editing
                            enabled: !dlg.r.writing
                            text: "Edit"
                            Accessible.name: "Edit the note on your day"
                            onClicked: dlg.startEdit()
                        }
                        SmallButton {
                            objectName: "eodFixButton"
                            visible: dlg.editing
                            enabled: app.ready && !dlg.fixing && noteField.text.trim() !== ""
                            text: dlg.fixing ? "Fixing…" : "Fix grammar with Laya"
                            onClicked: dlg.fixGrammar()
                            ToolTip.visible: hovered
                            ToolTip.delay: 400
                            ToolTip.text: app.ready ? "Laya fixes grammar, spelling and punctuation only. You check it, then Save."
                                                    : "Laya isn't loaded yet"
                        }
                        SmallButton {
                            visible: dlg.editing
                            text: "Cancel"
                            onClicked: { dlg.editing = false; dlg.fixing = false }
                        }
                        SmallButton {
                            objectName: "eodSaveButton"
                            visible: dlg.editing
                            enabled: !dlg.fixing
                            primary: true
                            text: "Save"
                            onClicked: dlg.saveEdit()
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Stat { value: (dlg.r.finished || []).length; label: "finished" }
                Stat { value: (dlg.r.created || []).length; label: "added" }
                Stat { value: dlg.r.focusText || "0 min"; label: dlg.r.blocks === 1 ? "focus, 1 block" : "focus, " + (dlg.r.blocks || 0) + " blocks" }
                Stat { value: (dlg.r.meetings || []).length ? dlg.r.meetingText : "0"; label: (dlg.r.meetings || []).length === 1 ? "in 1 meeting" : "in " + (dlg.r.meetings || []).length + " meetings" }
            }

            Heading { text: "Finished"; visible: (dlg.r.finished || []).length > 0 }
            Repeater {
                model: dlg.r.finished || []
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 10
                    Label { text: ""; font.family: Theme.iconFont; color: Theme.accent; font.pixelSize: 13; Accessible.ignored: true }
                    Label { Layout.fillWidth: true; text: modelData.title; wrapMode: Text.WordWrap; color: Theme.text }
                    Label {
                        text: modelData.focusText === "" ? "no focus time"
                              : modelData.focusText + (modelData.estimateText !== "" ? " of " + modelData.estimateText : "")
                        color: modelData.estimateMin > 0 && modelData.focusMin > modelData.estimateMin ? Theme.amber : Theme.muted
                        font.pixelSize: 12
                        font.features: { "tnum": 1 }
                    }
                }
            }

            Heading { text: "Added today"; visible: (dlg.r.created || []).length > 0 }
            Repeater {
                model: dlg.r.created || []
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 10
                    Label { text: "+"; color: Theme.muted; Layout.preferredWidth: 13; horizontalAlignment: Text.AlignHCenter }
                    Label { Layout.fillWidth: true; text: modelData.title; wrapMode: Text.WordWrap; color: Theme.text }
                    Label { text: modelData.done ? "done" : "open"; color: modelData.done ? Theme.accent : Theme.muted; font.pixelSize: 12 }
                }
            }

            Heading { text: "Meetings"; visible: (dlg.r.meetings || []).length > 0 }
            Repeater {
                model: dlg.r.meetings || []
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 10
                    Label { Layout.fillWidth: true; text: modelData.title; color: Theme.text; elide: Text.ElideRight }
                    Label { text: modelData.lengthText; color: Theme.muted; font.pixelSize: 12 }
                }
            }
            Label {
                visible: (dlg.r.heardLines || 0) > 0
                Layout.fillWidth: true
                text: "Heard " + dlg.r.heardLines + (dlg.r.heardLines === 1 ? " line" : " lines") +
                      (dlg.r.listenedText !== "0 min" ? " over about " + dlg.r.listenedText + " of listening." : ".")
                color: Theme.muted
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }

            Heading { text: "Still open from today's list"; visible: (dlg.r.openTop3 || []).length > 0 }
            Repeater {
                model: dlg.r.openTop3 || []
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 8
                    Label { Layout.fillWidth: true; text: modelData.title; wrapMode: Text.WordWrap; color: Theme.text }
                    SmallButton {
                        text: "Tomorrow"
                        Accessible.name: "Move " + modelData.title + " to tomorrow's list"
                        onClicked: dlg.tomorrow(modelData.id)
                    }
                    SmallButton {
                        text: "Drop"
                        Accessible.name: "Take " + modelData.title + " off today's list; it stays in Tasks"
                        onClicked: dlg.drop(modelData.id)
                    }
                }
            }
            Label {
                visible: (dlg.r.parked || 0) > 0
                Layout.fillWidth: true
                text: dlg.r.parked + (dlg.r.parked === 1 ? " thought is" : " thoughts are") + " waiting in the parking lot."
                color: Theme.muted
                font.pixelSize: 12
            }
            Item { implicitHeight: 4 }
        }
    }

    RowLayout {
        id: footerRow
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 18
        spacing: 8
        SmallButton {
            text: dlg.r.writing ? "Laya is writing…" : "Write with Laya"
            visible: app.ready && !dlg.r.empty && !dlg.editing
            enabled: !dlg.r.writing
            onClicked: app.writeDaySummary(dlg.r.date)
            ToolTip.visible: hovered
            ToolTip.delay: 400
            ToolTip.text: dlg.r.byYou ? "Laya writes a new note from today's records, in place of yours"
                                      : "Laya writes the note on your day again from today's records"
        }
        Item { Layout.fillWidth: true }
        SmallButton {
            text: "Copy"
            onClicked: { app.copyText(app.eodText(dlg.r.date)); win.notify("Your day is copied.") }
        }
        SmallButton {
            text: "Done"
            primary: !dlg.editing
            onClicked: {
                if (dlg.editing && !dlg.fixing) app.saveDaySummary(dlg.r.date, noteField.text)   // don't lose what you typed
                dlg.editing = false
                app.eodDone(dlg.r.date)
                dlg.close()
            }
        }
    }
}
