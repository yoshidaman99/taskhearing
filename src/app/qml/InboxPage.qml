import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

// Tasks the organizer found. Nothing reaches your list or calendar until you accept it.
// Keys: ↑/↓ choose, A accept, E edit, R reject.
Item {
    id: page
    property var items: { app.revision; return app.inbox() }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 24
        anchors.rightMargin: 24
        anchors.bottomMargin: 16
        spacing: 12

        Label {
            text: page.items.length
                  ? page.items.length + (page.items.length === 1 ? " suggestion" : " suggestions") + " from your conversations. You decide what stays. Keys: A accept, E edit, R reject."
                  : ""
            color: Theme.muted
            visible: page.items.length > 0
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 10
            model: page.items
            focus: win.page === 3
            keyNavigationEnabled: true
            currentIndex: 0
            ScrollBar.vertical: ScrollBar {}

            Keys.onPressed: (e) => {
                if (!currentItem || currentItem.editing) return
                if (e.key === Qt.Key_A) { currentItem.doAccept(); e.accepted = true }
                else if (e.key === Qt.Key_R) { app.reject(currentItem.modelData.id); e.accepted = true }
                else if (e.key === Qt.Key_E) { currentItem.startEdit(); e.accepted = true }
            }

            delegate: Rectangle {
                id: card
                required property int index
                required property var modelData
                property bool editing: false
                width: ListView.view.width
                implicitHeight: body.implicitHeight + 28
                radius: Theme.radius
                color: Theme.panel
                border.color: ListView.isCurrentItem ? Theme.accent : Theme.line
                border.width: ListView.isCurrentItem ? 2 : 1

                function startEdit() {
                    editing = true
                    titleField.text = modelData.title
                    dueField.text = modelData.due
                    prio.currentIndex = ["low", "normal", "high"].indexOf(modelData.priority)
                    titleField.forceActiveFocus()
                }
                function doAccept() {
                    // Accepting removes this card, so keep the list before it goes.
                    const l = list
                    if (editing) {
                        if (app.accept(modelData.id, titleField.text, dueField.text, ["low", "normal", "high"][prio.currentIndex])) editing = false
                    } else {
                        app.accept(modelData.id, modelData.title, modelData.due, modelData.priority)
                    }
                    l.forceActiveFocus()
                }

                MouseArea { anchors.fill: parent; onClicked: { list.currentIndex = card.index; list.forceActiveFocus() } }

                ColumnLayout {
                    id: body
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 14
                    spacing: 8

                    RowLayout {
                        visible: !card.editing
                        Layout.fillWidth: true
                        spacing: 10
                        Label {
                            text: card.modelData.title
                            font.pixelSize: 17
                            font.weight: Font.DemiBold
                            color: Theme.text
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                        }
                        Chip {
                            visible: card.modelData.dueFriendly !== ""
                            text: "Due " + card.modelData.dueFriendly
                            tint: Theme.amberSoft
                            ink: Theme.amber
                        }
                        Chip {
                            visible: card.modelData.due === "" && card.modelData.whenText !== ""
                            text: "“" + card.modelData.whenText + "” (no date)"
                            tint: Theme.amberSoft
                            ink: Theme.amber
                        }
                        Chip {
                            visible: card.modelData.priority === "high"
                            text: "Urgent"
                            tint: Theme.redSoft
                            ink: Theme.red
                        }
                        Chip {
                            visible: card.modelData.owner === "other"
                            text: "Someone else's"
                            tint: Theme.faint
                            ink: Theme.muted
                        }
                    }

                    GridLayout {
                        visible: card.editing
                        columns: 2
                        columnSpacing: 10
                        Layout.fillWidth: true
                        Label { text: "Task"; color: Theme.muted }
                        TextField { id: titleField; Accessible.name: "Task"; Layout.fillWidth: true; font.pixelSize: 15; onAccepted: card.doAccept() }
                        Label { text: "Due"; color: Theme.muted }
                        RowLayout {
                            TextField {
                                id: dueField
                                Accessible.name: "Due"
                                Layout.preferredWidth: 260
                                placeholderText: "friday 3pm, tomorrow, 2026-12-05 10:30"
                                onAccepted: card.doAccept()
                            }
                            Label {
                                text: dueField.text === "" ? "no due date" : (app.parseDue(dueField.text) ? "reads as " + app.friendly(app.parseDue(dueField.text)) : "can't read this date")
                                color: dueField.text !== "" && !app.parseDue(dueField.text) ? Theme.red : Theme.muted
                            }
                            Item { Layout.fillWidth: true }
                            Label { text: "Priority"; color: Theme.muted }
                            ComboBox { id: prio; Accessible.name: "Priority"; model: ["Low", "Normal", "Urgent"]; implicitWidth: 110 }
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        text: "“" + card.modelData.quote + "”"
                        color: Theme.muted
                        font.italic: true
                        wrapMode: Text.WordWrap
                        visible: card.modelData.quote !== ""
                    }

                    // Reviewing: Accept / Edit / Reject. Editing: Cancel · Save and accept on the right,
                    // like every other edit form in the app.
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        SmallButton { visible: !card.editing; text: "Accept  (A)"; Accessible.name: "Accept " + card.modelData.title; primary: true; onClicked: card.doAccept() }
                        SmallButton { visible: !card.editing; text: "Edit  (E)"; Accessible.name: "Edit " + card.modelData.title; onClicked: card.startEdit() }
                        SmallButton { visible: !card.editing; text: "Reject  (R)"; Accessible.name: "Reject " + card.modelData.title; danger: true; onClicked: app.reject(card.modelData.id) }
                        Item { visible: card.editing; Layout.fillWidth: true }
                        SmallButton { visible: card.editing; text: "Cancel"; onClicked: { card.editing = false; list.forceActiveFocus() } }
                        SmallButton { visible: card.editing; text: "Save and accept"; primary: true; onClicked: card.doAccept() }
                    }
                }
            }

            ColumnLayout {
                anchors.centerIn: parent
                visible: page.items.length === 0
                spacing: 6
                Label {
                    Layout.alignment: Qt.AlignHCenter
                    text: "Inbox zero"
                    font.pixelSize: 22
                    color: Theme.accent
                }
                Label {
                    Layout.alignment: Qt.AlignHCenter
                    text: "Tasks heard in your conversations wait here for your OK."
                    color: Theme.muted
                }
            }
        }
    }
}
