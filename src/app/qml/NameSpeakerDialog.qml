import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

// "Who is speaking?": puts a name on a "Them" line, on every line of the same voice in that run,
// or on every "Them" line of the run. With Remember voices on, TaskHearing learns the voice from
// those lines and names that person by itself next time.
Dialog {
    id: dlg
    title: "Who is speaking?"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(520, win.width - 80)
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    padding: 20

    property var info: ({})          // app.lineSpeaker(): speaker, personId, tag, sameVoice, runThem, hasVoice
    property string quote: ""
    property var people: []
    property string error: ""
    signal named(var result)

    function openFor(lineId, text) {
        info = app.lineSpeaker(lineId)
        if (info.id === undefined) { win.notify("That line is gone."); return }
        quote = text
        people = app.people()
        error = ""
        nameField.text = info.personId > 0 ? info.speaker : ""
        if (info.tag !== "" && info.sameVoice > 1) voiceChoice.checked = true
        else lineChoice.checked = true
        open()
    }

    function save(name) {
        const s = voiceChoice.checked ? "voice" : runChoice.checked ? "run" : "line"
        const r = app.nameSpeaker(info.id, name, s)
        if (!r.ok) { error = r.error; return }
        close()
        named(r)
        const n = r.count === 1 ? "1 line" : r.count + " lines"
        win.notify(name.trim() === "" ? n + " back to Them."
                   : r.learned > 0 ? n + (r.count === 1 ? " now says " : " now say ") + r.name + ". Their voice is remembered for next time."
                   : n + (r.count === 1 ? " now says " : " now say ") + r.name + ".")
    }

    onOpened: { nameField.forceActiveFocus(); nameField.selectAll() }

    ButtonGroup { id: scope }

    ColumnLayout {
        anchors.fill: parent
        spacing: 12

        Label {
            Layout.fillWidth: true
            text: "“" + dlg.quote + "”"
            wrapMode: Text.WordWrap
            maximumLineCount: 3
            elide: Text.ElideRight
            color: Theme.muted
            font.italic: true
        }

        TextField {
            id: nameField
            Layout.fillWidth: true
            placeholderText: "Their name, e.g. Sam"
            Accessible.name: "Name"
            onAccepted: if (text.trim() !== "") dlg.save(text)
        }

        // People you named before: one click.
        Flow {
            Layout.fillWidth: true
            spacing: 6
            visible: dlg.people.length > 0
            Repeater {
                model: dlg.people
                delegate: SmallButton {
                    required property var modelData
                    text: modelData.name
                    Accessible.name: "Use " + modelData.name
                    onClicked: nameField.text = modelData.name
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            RadioButton {
                id: lineChoice
                ButtonGroup.group: scope
                text: "Only this line"
            }
            RadioButton {
                id: voiceChoice
                ButtonGroup.group: scope
                visible: dlg.info.tag !== undefined && dlg.info.tag !== "" && dlg.info.sameVoice > 1
                text: "Every line from " + dlg.info.tag + " in this conversation (" + dlg.info.sameVoice + ")"
            }
            RadioButton {
                id: runChoice
                ButtonGroup.group: scope
                visible: dlg.info.runThem > 1
                text: "Every Them line in this conversation (" + dlg.info.runThem + "), for a call with one person"
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.muted
            font.pixelSize: 12
            text: !app.rememberVoices()
                  ? "Remember voices is off (Settings > People), so only these lines get the name."
                  : !dlg.info.hasVoice && lineChoice.checked
                    ? "This line is too short to learn a voice from (under a second). The name is still saved."
                    : "TaskHearing learns this voice from these lines and puts the name on it next time. Only numbers describing the voice are kept, never the sound."
        }

        Label {
            Layout.fillWidth: true
            visible: dlg.error !== ""
            text: dlg.error
            color: Theme.red
            wrapMode: Text.WordWrap
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            SmallButton {
                visible: dlg.info.personId > 0
                text: "Back to Them"
                onClicked: dlg.save("")
            }
            Item { Layout.fillWidth: true }
            SmallButton { text: "Cancel"; onClicked: dlg.close() }
            SmallButton {
                text: "Save name"
                primary: true
                enabled: nameField.text.trim() !== ""
                onClicked: dlg.save(nameField.text)
            }
        }
    }
}
