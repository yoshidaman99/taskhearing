import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

// New / edit event: name, start, end, repeat, reminders.
Dialog {
    id: d
    property var eventId: 0
    readonly property var offsets: [10080, 1440, 60, 30, 10, 0]
    readonly property var offsetNames: ["1 week before", "1 day before", "1 hour before", "30 min before", "10 min before", "At the start"]
    readonly property var repeats: [["Doesn't repeat", ""], ["Every day", "FREQ=DAILY"], ["Every week", "FREQ=WEEKLY"],
                                    ["Every weekday", "FREQ=WEEKLY;BYDAY=MO,TU,WE,TH,FR"], ["Every month", "FREQ=MONTHLY"], ["Every year", "FREQ=YEARLY"]]
    property var checked: [false, true, true, false, true, false]
    property string customRule: ""

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 480
    modal: true
    title: eventId ? "Edit event" : "New event"
    standardButtons: Dialog.NoButton

    function openNew(date) {
        eventId = 0
        name.text = ""
        start.text = date + " 09:00"
        end.text = ""
        repeat.currentIndex = 0
        customRule = ""
        checked = [false, true, true, false, true, false]
        persistent.checked = false
        open()
        name.forceActiveFocus()
    }
    function openEdit(id) {
        const e = app.eventInfo(id)
        if (!e.id) return
        eventId = id
        name.text = e.title
        start.text = e.start
        end.text = e.end
        customRule = ""
        let r = 0
        for (let i = 0; i < repeats.length; ++i) if (repeats[i][1] === e.rrule) r = i
        if (e.rrule && r === 0) customRule = e.rrule
        repeat.currentIndex = r
        const c = []
        for (const o of offsets) c.push(e.reminders.indexOf(o) >= 0)
        checked = c
        persistent.checked = e.persistent
        open()
    }
    function save() {
        const mins = []
        for (let i = 0; i < offsets.length; ++i) if (checked[i]) mins.push(offsets[i])
        const rule = customRule !== "" && repeat.currentIndex === 0 ? customRule : repeats[repeat.currentIndex][1]
        if (app.saveEvent(eventId, name.text, start.text, end.text, rule, mins, persistent.checked)) {
            win.notify(eventId ? "Event saved." : "Event added.")
            close()
        }
    }

    contentItem: ColumnLayout {
        spacing: 10
        TextField { id: name; Accessible.name: "Event name"; Layout.fillWidth: true; placeholderText: "What is it?"; font.pixelSize: 16; onAccepted: d.save() }
        GridLayout {
            columns: 3
            Layout.fillWidth: true
            Label { text: "Starts"; color: Theme.muted }
            TextField { id: start; Accessible.name: "Starts"; Layout.fillWidth: true; placeholderText: "2026-12-05 10:30, friday 3pm, or a date for all day" }
            Label {
                text: start.text === "" ? "" : app.parseDue(start.text) ? app.friendly(app.parseDue(start.text)) : "can't read this date"
                color: app.parseDue(start.text) ? Theme.muted : Theme.red
                Layout.preferredWidth: 130
                elide: Text.ElideRight
            }
            Label { text: "Ends"; color: Theme.muted }
            TextField { id: end; Accessible.name: "Ends"; Layout.fillWidth: true; placeholderText: "optional" }
            Label {
                text: end.text === "" ? "" : app.parseDue(end.text) ? app.friendly(app.parseDue(end.text)) : "can't read this date"
                color: end.text !== "" && !app.parseDue(end.text) ? Theme.red : Theme.muted
                Layout.preferredWidth: 130
                elide: Text.ElideRight
            }
            Label { text: "Repeats"; color: Theme.muted }
            ComboBox {
                id: repeat
                Accessible.name: "Repeats"
                Layout.fillWidth: true
                model: d.repeats.map(r => r[0])
            }
            Label {
                text: d.customRule !== "" && repeat.currentIndex === 0 ? app.repeatText(d.customRule) : ""
                color: Theme.muted
                font.pixelSize: 11
                Layout.preferredWidth: 130
                elide: Text.ElideRight
            }
        }
        Label { text: "Remind me"; color: Theme.muted }
        Flow {
            Layout.fillWidth: true
            spacing: 4
            Repeater {
                model: d.offsetNames
                CheckBox {
                    required property int index
                    required property string modelData
                    text: modelData
                    checked: d.checked[index]
                    Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                    onToggled: { const c = d.checked.slice(); c[index] = checked; d.checked = c }
                }
            }
        }
        Switch { id: persistent; text: "Keep reminding every 2 minutes until I answer" }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 6
            SmallButton {
                visible: d.eventId !== 0
                text: "Delete"
                danger: true
                onClicked: { app.deleteEvent(d.eventId); d.close() }
            }
            Item { Layout.fillWidth: true }
            SmallButton { text: "Cancel"; onClicked: d.close() }
            SmallButton { text: "Save"; primary: true; onClicked: d.save() }
        }
    }
}
