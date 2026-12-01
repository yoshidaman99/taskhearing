import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

// One task, broken into small steps: estimate, "first 2 minutes", and 5-15 minute steps you can
// edit, reorder by deleting and re-adding, or have Laya suggest with "Break it down".
Dialog {
    id: d
    property var taskId: 0
    property string taskTitle: ""
    property bool busy: false
    property int spent: 0

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 560
    height: Math.min(640, win.height - 80)
    modal: true
    title: taskTitle
    standardButtons: Dialog.NoButton

    ListModel { id: steps }

    function openFor(id, autoBreak) {
        const t = app.taskDetail(id)
        if (!t.id) return
        taskId = id
        taskTitle = t.title
        spent = t.spentMin
        estimate.value = t.estimateMin
        firstStep.text = t.firstStep
        steps.clear()
        for (const s of t.steps) steps.append({ title: s.title, minutes: s.minutes, done: s.done })
        busy = false
        open()
        if (autoBreak && steps.count === 0) breakDown()
    }
    function breakDown() {
        busy = true
        if (!app.breakDown(taskId)) busy = false
    }
    function total() {
        let m = 0
        for (let i = 0; i < steps.count; i++) m += steps.get(i).minutes
        return m
    }
    function save() {
        const list = []
        for (let i = 0; i < steps.count; i++) {
            const s = steps.get(i)
            list.push({ title: s.title, minutes: s.minutes, done: s.done })
        }
        app.saveSteps(taskId, list)
        app.savePlan(taskId, estimate.value, firstStep.text)
        close()
        win.notify("Saved.")
    }

    Connections {
        target: app
        function onBreakdownReady(id, list, totalMin) {
            if (id !== d.taskId) return
            d.busy = false
            steps.clear()
            for (const s of list) steps.append(s)
            if (firstStep.text === "" && list.length) firstStep.text = list[0].title
            if (estimate.value === 0) estimate.value = totalMin
        }
        function onBreakdownFailed(id, error) {
            if (id !== d.taskId) return
            d.busy = false
            win.notify("Couldn't break it down: " + error)
        }
    }

    contentItem: ColumnLayout {
        spacing: 10

        GridLayout {
            columns: 2
            columnSpacing: 10
            rowSpacing: 8
            Layout.fillWidth: true
            Label { text: "Estimate" }
            RowLayout {
                Stepper { id: estimate; label: "Estimate"; from: 0; to: 600; step: 5; holdStep: 5; suffix: "min" }
                Label {
                    visible: d.spent > 0
                    text: "spent " + d.spent + " min so far"
                    color: Theme.muted
                }
            }
            Label { text: "First 2 minutes" }
            TextField {
                id: firstStep
                Layout.fillWidth: true
                placeholderText: "The tiny first move, e.g. “open the doc”"
            }
        }

        RowLayout {
            Label {
                text: "Steps" + (steps.count ? " (" + d.total() + " min)" : "")
                font.weight: Font.DemiBold
                Layout.fillWidth: true
            }
            BusyIndicator { running: d.busy; visible: d.busy; implicitWidth: 28; implicitHeight: 28 }
            SmallButton {
                text: d.busy ? "Thinking…" : steps.count ? "Break it down again" : "Break it down"
                enabled: !d.busy
                onClicked: d.breakDown()
            }
        }

        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 4
            model: steps
            delegate: RowLayout {
                required property int index
                required property string title
                required property int minutes
                required property bool done
                width: ListView.view.width
                spacing: 6
                CheckBox { checked: done; Accessible.name: "Step " + (index + 1) + " done"; Accessible.onToggleAction: (toggle(), toggled()); onToggled: steps.setProperty(index, "done", checked) }
                TextField {
                    text: title
                    Accessible.name: "Step " + (index + 1)
                    Layout.fillWidth: true
                    font.strikeout: done
                    onEditingFinished: steps.setProperty(index, "title", text)
                }
                Stepper {
                    label: "Step " + (index + 1) + " minutes"
                    value: minutes
                    from: 1; to: 120
                    step: 5; fineBelow: 5
                    suffix: "min"
                    implicitWidth: 112
                    onValueModified: steps.setProperty(index, "minutes", value)
                }
                ToolButton { text: ""; font.family: Theme.iconFont; font.pixelSize: 12; Accessible.name: "Remove step " + (index + 1); onClicked: steps.remove(index); ToolTip.visible: hovered; ToolTip.text: "Remove this step" }
            }
            Label {
                anchors.centerIn: parent
                width: parent.width - 40
                visible: steps.count === 0 && !d.busy
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: "No steps yet. “Break it down” suggests 5-15 minute steps you can change."
                color: Theme.muted
            }
        }

        RowLayout {
            SmallButton {
                text: "+ Step"
                onClicked: steps.append({ title: "", minutes: 10, done: false })
            }
            Item { Layout.fillWidth: true }
            SmallButton { text: "Cancel"; onClicked: d.close() }
            SmallButton { text: "Save"; primary: true; onClicked: d.save() }
        }
    }
}
