import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

// Your list. Laya never changes it; only you do. Tasks with a due date are on the calendar
// with reminders; ticking one off stops its alarms.
Item {
    id: page
    property bool showDone: false
    property var items: { app.revision; return app.tasks(page.showDone) }

    function add() {
        if (newTitle.text.trim() === "") {
            win.notify("Type the task first.")
            newTitle.forceActiveFocus()
            return
        }
        if (app.addTask(newTitle.text, newDue.text, "normal")) {
            newTitle.text = ""
            newDue.text = ""
            win.notify("Task added.")
        }
        newTitle.forceActiveFocus()
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 24
        anchors.rightMargin: 24
        anchors.bottomMargin: 16
        spacing: 12

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 60
            radius: Theme.radius
            color: Theme.panel
            border.color: Theme.line
            RowLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 10
                TextField {
                    id: newTitle
                    Layout.fillWidth: true
                    font.pixelSize: 15
                    placeholderText: "Add a task…"
                    onAccepted: page.add()
                }
                TextField {
                    id: newDue
                    Layout.preferredWidth: 220
                    placeholderText: "when? (friday 3pm, tomorrow)"
                    onAccepted: page.add()
                }
                Label {
                    Layout.preferredWidth: 140
                    text: newDue.text === "" ? "" : (app.parseDue(newDue.text) ? "reads as " + app.friendly(app.parseDue(newDue.text)) : "can't read this date")
                    color: newDue.text !== "" && !app.parseDue(newDue.text) ? Theme.red : Theme.muted
                    elide: Text.ElideRight
                }
                SmallButton { text: "Add"; primary: true; onClicked: page.add() }
            }
        }

        RowLayout {
            Label {
                text: {
                    let open = 0, overdue = 0
                    for (const t of page.items) { if (!t.done) open++; if (t.overdue) overdue++ }
                    return open + " open" + (overdue ? ", " + overdue + " overdue" : "")
                }
                color: Theme.muted
                Layout.fillWidth: true
            }
            CheckBox { text: "Show done"; checked: page.showDone; Accessible.onToggleAction: (toggle(), toggled()); onToggled: page.showDone = checked }
        }

        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 6
            model: page.items
            ScrollBar.vertical: ScrollBar {}

            delegate: Rectangle {
                id: row
                required property var modelData
                property bool editing: false
                width: ListView.view.width
                implicitHeight: editing ? 146 : 54
                radius: Theme.radius
                color: Theme.panel
                border.color: modelData.overdue ? Theme.red : Theme.line
                HoverHandler { id: hov }

                RowLayout {
                    visible: !row.editing
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 10
                    spacing: 8
                    CheckBox {
                        checked: row.modelData.done
                        Accessible.name: "Done: " + row.modelData.title
                        Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                        onToggled: app.setDone(row.modelData.id, checked)
                    }
                    Label {
                        Layout.fillWidth: true
                        text: row.modelData.title
                        font.pixelSize: 15
                        font.strikeout: row.modelData.done
                        color: row.modelData.done ? Theme.muted : Theme.text
                        elide: Text.ElideRight
                    }
                    Chip {
                        visible: row.modelData.priority === "high"
                        text: "Urgent"
                        tint: Theme.redSoft
                        ink: Theme.red
                    }
                    Chip {
                        visible: row.modelData.dueFriendly !== ""
                        text: (row.modelData.overdue ? "Overdue: " : "") + row.modelData.dueFriendly
                        tint: row.modelData.overdue ? Theme.redSoft : Theme.amberSoft
                        ink: row.modelData.overdue ? Theme.red : Theme.amber
                    }
                    Icon {
                        visible: row.modelData.fromConversation
                        glyph: ""
                        color: Theme.muted
                        ToolTip.visible: fromHover.hovered
                        ToolTip.text: "From a conversation"
                        HoverHandler { id: fromHover }
                    }
                    ToolButton {
                        id: copyBtn
                        property bool copied: false
                        implicitWidth: 34
                        contentItem: Icon {
                            glyph: copyBtn.copied ? "" : ""  // check mark / copy
                            color: copyBtn.copied ? Theme.accent : Theme.muted
                        }
                        Accessible.name: copied ? "Copied" : "Copy " + row.modelData.title
                        onClicked: {
                            app.copyText(row.modelData.title)
                            copied = true
                            copiedTimer.restart()
                        }
                        Timer { id: copiedTimer; interval: 1500; onTriggered: copyBtn.copied = false }
                        ToolTip.visible: hovered
                        ToolTip.text: copied ? "Copied" : "Copy the text"
                    }
                    SmallButton {
                        // Shown on hover or keyboard focus; always enabled so Tab and screen readers reach it.
                        // 0.01, not 0: Qt drops fully transparent items from the accessibility tree.
                        opacity: hov.hovered || activeFocus ? 1 : 0.01
                        text: "Edit"
                        Accessible.name: "Edit " + row.modelData.title
                        onClicked: {
                            row.editing = true
                            eTitle.text = row.modelData.title
                            eDue.text = row.modelData.due
                            ePrio.currentIndex = ["low", "normal", "high"].indexOf(row.modelData.priority)
                        }
                    }
                    SmallButton {
                        id: del
                        property bool armed: false
                        opacity: hov.hovered || armed || activeFocus ? 1 : 0.01
                        Layout.preferredWidth: 78   // the same width for "Delete" and "Delete?": nothing moves
                        text: armed ? "Delete?" : "Delete"
                        danger: true
                        Accessible.name: armed ? "Click again to delete " + row.modelData.title : "Delete " + row.modelData.title
                        onClicked: {
                            if (!armed) { armed = true; disarm.restart(); return }
                            armed = false
                            // Deleting removes this row, so say it first.
                            const w = win, title = row.modelData.title
                            if (app.deleteTask(row.modelData.id)) w.notify("Deleted “" + title + "”.")
                        }
                        Timer { id: disarm; interval: 3000; onTriggered: del.armed = false }
                    }
                }

                // Editing: the title on its own line, then Due (with how it reads) and Priority,
                // then Cancel · Save on their own line, on the right (fits from the 900 px minimum).
                ColumnLayout {
                    visible: row.editing
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 8
                    function save() {
                        if (app.updateTask(row.modelData.id, eTitle.text, eDue.text, ["low", "normal", "high"][ePrio.currentIndex], row.modelData.locked))
                            row.editing = false
                    }
                    TextField {
                        id: eTitle
                        Layout.fillWidth: true
                        font.pixelSize: 15
                        Accessible.name: "Task"
                        onAccepted: parent.save()
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Label { text: "Due"; color: Theme.muted }
                        TextField {
                            id: eDue
                            Layout.preferredWidth: 220
                            placeholderText: "friday 3pm, tomorrow (empty = none)"
                            Accessible.name: "Due"
                            onAccepted: parent.parent.save()
                        }
                        Label {
                            Layout.preferredWidth: 150
                            text: eDue.text === "" ? "no due date"
                                  : app.parseDue(eDue.text) ? "reads as " + app.friendly(app.parseDue(eDue.text)) : "can't read this date"
                            color: eDue.text !== "" && !app.parseDue(eDue.text) ? Theme.red : Theme.muted
                            font.pixelSize: 12
                            elide: Text.ElideRight
                        }
                        Label { text: "Priority"; color: Theme.muted; Layout.leftMargin: 8 }
                        ComboBox { id: ePrio; model: ["Low", "Normal", "Urgent"]; implicitWidth: 110; Accessible.name: "Priority" }
                        Item { Layout.fillWidth: true }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Item { Layout.fillWidth: true }
                        SmallButton { text: "Cancel"; onClicked: row.editing = false }
                        SmallButton { text: "Save"; primary: true; onClicked: parent.parent.save() }
                    }
                }
            }

            Label {
                anchors.centerIn: parent
                visible: page.items.length === 0
                text: "No tasks. Add one above, or accept some from the Inbox."
                color: Theme.muted
                font.pixelSize: 15
            }
        }
    }
}
