import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

// Settings: which microphone and which speaker the app listens to, focus defaults, sounds.
// Everything is saved at once; audio changes apply the next time you press Start.
Item {
    id: page
    property var dev: ({ mics: [], speakers: [], apps: [] })
    function reload() { dev = app.audioDevices() }
    Component.onCompleted: reload()

    // [label, value] lists for the combo boxes.
    function micChoices() {
        const out = [["Default microphone", ""]]
        for (const m of dev.mics) out.push([m.name + (m.isDefault ? "  (Windows default)" : ""), m.id])
        out.push(["Off — don't record me", "off"])
        return out
    }
    function speakerChoices() {
        const out = [["Default speaker / headphones", ""]]
        for (const s of dev.speakers) out.push([s.name + (s.isDefault ? "  (Windows default)" : ""), s.id])
        out.push(["Only one app's sound…", "app"])
        out.push(["Off — don't record computer audio", "off"])
        return out
    }
    function indexOf(list, value) {
        for (let i = 0; i < list.length; i++) if (list[i][1] === value) return i
        return 0
    }

    // "HH:MM", saved when you leave the field.
    component TimeField: TextField {
        property string key
        property string value
        text: value
        implicitWidth: 70
        horizontalAlignment: TextInput.AlignHCenter
        inputMask: "99:99"
        onEditingFinished: {
            const p = text.split(":"), h = parseInt(p[0]), m = parseInt(p[1])
            if (h >= 0 && h < 24 && m >= 0 && m < 60) app.setSetting(key, (h < 10 ? "0" : "") + h + ":" + (m < 10 ? "0" : "") + m)
            else text = value
        }
    }

    component Section: Rectangle {
        default property alias content: col.data
        property string heading
        property string note
        Layout.fillWidth: true
        implicitHeight: col.implicitHeight + 28
        radius: Theme.radius
        color: Theme.panel
        border.color: Theme.line
        ColumnLayout {
            id: col
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 14
            spacing: 10
            Label { text: heading; font.pixelSize: 16; font.weight: Font.DemiBold }
            Label { visible: note !== ""; text: note; color: Theme.muted; wrapMode: Text.WordWrap; Layout.fillWidth: true }
        }
    }

    // --screenshot: 0 = top, 1 = bottom. Returns the full height of the settings.
    function scrollTo(frac) {
        const f = settingsScroll.contentItem
        const max = Math.max(0, f.contentHeight - f.height)
        f.contentY = Math.min(max, Math.max(0, frac * max))
        return f.contentHeight
    }

    ScrollView {
        id: settingsScroll
        objectName: "settingsScroll"
        anchors.fill: parent
        anchors.leftMargin: 24
        anchors.rightMargin: 24
        anchors.bottomMargin: 16
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: Math.min(parent.width, 760)
            spacing: 14

            Section {
                heading: "What the app listens to"
                note: "“Me” is your microphone. “Them” is the sound coming out of your speaker or headphones (calls, videos). Changes apply the next time you press Start."

                GridLayout {
                    columns: 2
                    columnSpacing: 12
                    rowSpacing: 10
                    Layout.fillWidth: true

                    Label { text: "Microphone (me)" }
                    ComboBox {
                        id: micBox
                        Accessible.name: "Microphone (me)"
                        Layout.fillWidth: true
                        property var choices: page.micChoices()
                        model: choices.map(c => c[0])
                        currentIndex: page.indexOf(choices, app.setting("mic_id", ""))
                        onActivated: app.setSetting("mic_id", choices[currentIndex][1])
                    }

                    Label { text: "Speaker (them)" }
                    ComboBox {
                        id: spkBox
                        Accessible.name: "Speaker (them)"
                        Layout.fillWidth: true
                        property var choices: page.speakerChoices()
                        model: choices.map(c => c[0])
                        currentIndex: page.indexOf(choices, app.setting("speaker_id", ""))
                        onActivated: app.setSetting("speaker_id", choices[currentIndex][1])
                    }

                    Label { text: "App"; visible: spkBox.currentIndex >= 0 && spkBox.choices[spkBox.currentIndex][1] === "app" }
                    RowLayout {
                        visible: spkBox.currentIndex >= 0 && spkBox.choices[spkBox.currentIndex][1] === "app"
                        Layout.fillWidth: true
                        ComboBox {
                            id: appBox
                            Accessible.name: "App to record"
                            Layout.fillWidth: true
                            editable: true
                            model: page.dev.apps.map(a => a.exe)
                            Component.onCompleted: editText = app.setting("them_app", "")
                            onActivated: app.setSetting("them_app", currentText)
                            onAccepted: app.setSetting("them_app", editText)
                        }
                        Label { text: "e.g. brave.exe, Teams.exe"; color: Theme.muted; font.pixelSize: 12 }
                    }
                }
                RowLayout {
                    SmallButton { text: "Refresh devices"; onClicked: page.reload() }
                    Label {
                        text: page.dev.mics.length + " microphone" + (page.dev.mics.length === 1 ? "" : "s") + ", "
                              + page.dev.speakers.length + " speaker" + (page.dev.speakers.length === 1 ? "" : "s") + " found"
                        color: Theme.muted
                        font.pixelSize: 12
                    }
                }
            }

            Section {
                heading: "Focus Time"
                GridLayout {
                    columns: 2
                    columnSpacing: 12
                    rowSpacing: 10
                    Label { text: "Focus block" }
                    Stepper {
                        label: "Focus block"
                        from: 1; to: 180
                        step: 5; holdStep: 5; fineBelow: 10
                        suffix: "min"
                        value: parseInt(app.setting("focus_min", "25"))
                        onValueModified: app.setSetting("focus_min", value + "")
                    }
                    Label { text: "Break" }
                    Stepper {
                        label: "Break"
                        from: 1; to: 60
                        step: 5; fineBelow: 10
                        suffix: "min"
                        value: parseInt(app.setting("break_min", "5"))
                        onValueModified: app.setSetting("break_min", value + "")
                    }
                }
                Switch {
                    text: "Flow mode by default (timer keeps going, break reminder after 90 min)"
                    checked: app.setting("flow", "off") === "on"
                    Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                    onToggled: app.setSetting("flow", checked ? "on" : "off")
                }
                Switch {
                    text: "Show the Now card (always on top)"
                    checked: app.setting("now_card", "on") === "on"
                    Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                    onToggled: { app.setSetting("now_card", checked ? "on" : "off"); win.nowCardWanted = checked }
                }
                RowLayout {
                    spacing: 10
                    Label { text: "Mini mode second clock" }
                    ComboBox {
                        id: zone2
                        Accessible.name: "Mini mode second clock"
                        objectName: "miniZone"
                        Layout.preferredWidth: 220
                        textRole: "name"
                        valueRole: "zone"
                        model: [
                            { name: "London", zone: "Europe/London" },
                            { name: "New York", zone: "America/New_York" },
                            { name: "Los Angeles", zone: "America/Los_Angeles" },
                            { name: "Toronto", zone: "America/Toronto" },
                            { name: "Paris", zone: "Europe/Paris" },
                            { name: "Dubai", zone: "Asia/Dubai" },
                            { name: "Manila", zone: "Asia/Manila" },
                            { name: "Singapore", zone: "Asia/Singapore" },
                            { name: "Tokyo", zone: "Asia/Tokyo" },
                            { name: "Sydney", zone: "Australia/Sydney" },
                            { name: "UTC", zone: "UTC" },
                            { name: "None", zone: "" }
                        ]
                        Component.onCompleted: currentIndex = Math.max(0, indexOfValue(app.setting("mini_zone2", "Europe/London")))
                        onActivated: {
                            app.setSetting("mini_zone2", currentValue)
                            app.setSetting("mini_zone2_name", currentValue === "" ? "" : currentText)
                            win.miniWindow.reloadZone()
                        }
                    }
                }
                RowLayout {
                    spacing: 10
                    Switch {
                        objectName: "miniLock"
                        text: "Lock the mini clock where it is"
                        checked: app.setting("mini_lock", "off") === "on"
                        Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                        onToggled: { app.setSetting("mini_lock", checked ? "on" : "off"); win.miniWindow.locked = checked }
                    }
                    SmallButton {
                        text: "Put it in the middle of the main screen"
                        onClicked: { win.miniWindow.recenter(); win.notify("The mini clock goes to the middle of your main screen.") }
                    }
                }
                RowLayout {
                    spacing: 10
                    Label { text: "Park it (Ctrl+Shift+D) pops up on" }
                    ComboBox {
                        id: parkWhere
                        Accessible.name: "Park it pops up on"
                        objectName: "parkWhere"
                        Layout.preferredWidth: 300
                        textRole: "name"
                        valueRole: "key"
                        model: [
                            { name: "The monitor I'm working on", key: "mouse" },
                            { name: "My main monitor", key: "main" },
                            { name: "A spot I choose (drag its title)", key: "spot" }
                        ]
                        Component.onCompleted: currentIndex = Math.max(0, indexOfValue(app.setting("park_where", "mouse")))
                        onActivated: app.setSetting("park_where", currentValue)
                    }
                    SmallButton { text: "Show it"; onClicked: win.showParking() }
                }
                Switch {
                    text: "Start with Windows, in the background (tray icon by the clock, no window)"
                    checked: app.startWithWindows()
                    Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                    onToggled: if (!app.setStartWithWindows(checked)) { checked = !checked; win.notify("Couldn't change Start with Windows.") }
                }
                RowLayout {
                    spacing: 10
                    Switch {
                        id: lowRam
                        text: "Keep RAM low (hand unused memory back to Windows every minute)"
                        checked: app.setting("low_ram", "on") === "on"
                        Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                        onToggled: { app.setSetting("low_ram", checked ? "on" : "off"); if (checked) { app.trimRam(); ramLabel.update() } }
                    }
                    Label {
                        id: ramLabel
                        function update() { text = "now " + Math.round(app.ramMB()) + " MB" }
                        color: Theme.muted
                        font.pixelSize: 12
                        Component.onCompleted: update()
                        Timer { interval: 5000; running: ramLabel.visible; repeat: true; onTriggered: ramLabel.update() }
                    }
                }
                Label {
                    text: "Closing the window keeps TaskHearing running in the tray (alarms keep working). Use the tray icon's menu to quit."
                    color: Theme.muted
                    font.pixelSize: 12
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
            }

            Section {
                objectName: "sayTaskSection"
                heading: "Say my task"
                RowLayout {
                    spacing: 10
                    Switch {
                        objectName: "sayTaskSetting"
                        text: "Say my task out loud during Focus"
                        enabled: app.speechAvailable()
                        checked: app.setting("say_task", "off") === "on"
                        Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                        onToggled: app.setSetting("say_task", checked ? "on" : "off")
                    }
                    Label { text: "every" }
                    ComboBox {
                        id: sayEveryBox
                        Accessible.name: "Say my task every"
                        Layout.preferredWidth: 130
                        readonly property var mins: [1, 2, 3, 5, 10, 15]
                        model: mins.map(m => m === 1 ? "1 minute" : m + " minutes")
                        currentIndex: Math.max(0, mins.indexOf(parseInt(app.setting("say_task_min", "1"))))
                        onActivated: app.setSetting("say_task_min", String(mins[currentIndex]))
                    }
                }
                RowLayout {
                    spacing: 10
                    Label { text: "Voice speed" }
                    ComboBox {
                        Accessible.name: "Voice speed"
                        Layout.preferredWidth: 130
                        readonly property var rates: [-3, 0, 3]
                        model: ["Slower", "Normal", "Faster"]
                        currentIndex: Math.max(0, rates.indexOf(parseInt(app.setting("say_task_rate", "0"))))
                        onActivated: app.setSetting("say_task_rate", String(rates[currentIndex]))
                    }
                    Label { text: "Volume" }
                    ComboBox {
                        Accessible.name: "Voice volume"
                        Layout.preferredWidth: 110
                        readonly property var vols: [40, 60, 80, 100]
                        model: vols.map(v => v + "%")
                        currentIndex: Math.max(0, vols.indexOf(parseInt(app.setting("say_task_volume", "80"))))
                        onActivated: app.setSetting("say_task_volume", String(vols[currentIndex]))
                    }
                    SmallButton {
                        text: "Test voice"
                        enabled: app.speechAvailable()
                        onClicked: app.sayTask()
                    }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Theme.muted
                    font.pixelSize: 12
                    text: app.speechAvailable()
                          ? "It says the task you are focusing on and its next step, e.g. “Still on: write the report. Next step: outline section 2.” It stays quiet in the last 15 seconds and while a meeting is running. The voice is the one built into Windows; nothing is downloaded or sent."
                          : "Windows has no voice installed. Add one in Windows Settings > Time & language > Speech."
                }
            }

            Section {
                heading: "Alerts and sounds"
                Switch {
                    text: "Heads-up 10 and 2 minutes before the next event"
                    checked: app.setting("transitions", "on") === "on"
                    Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                    onToggled: app.setSetting("transitions", checked ? "on" : "off")
                }
                Switch {
                    text: "Completion sound"
                    checked: app.setting("sounds", "on") === "on"
                    Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                    onToggled: app.setSetting("sounds", checked ? "on" : "off")
                }
                RowLayout {
                    Switch {
                        objectName: "focusWarn"
                        text: "Almost-done sounds (a ting at 1 minute left, a tick each second for the last 10)"
                        checked: app.setting("focus_warn", "on") === "on"
                        Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                        onToggled: app.setSetting("focus_warn", checked ? "on" : "off")
                    }
                    SmallButton { text: "Test"; onClicked: app.playTing() }
                }
                RowLayout {
                    Label { text: "Study-with-me sound (soft brown noise; set it to start with Focus on the Today page)" }
                    SmallButton {
                        text: app.ambient ? "Stop sound" : "Play now"
                        onClicked: app.ambient = !app.ambient
                    }
                    SmallButton { text: "Test chime"; onClicked: app.playChime() }
                }
                // End of day: when the day's summary comes up by itself.
                RowLayout {
                    spacing: 10
                    Label { text: "End of day summary at" }
                    ComboBox {
                        objectName: "eodTime"
                        Accessible.name: "End of day summary at"
                        Layout.preferredWidth: 130
                        readonly property var times: ["off", "16:00", "16:30", "17:00", "17:30", "18:00", "18:30", "19:00", "20:00", "21:00"]
                        model: times.map(t => t === "off" ? "Off" : t)
                        currentIndex: Math.max(0, times.indexOf(app.setting("eod_time", "17:30")))
                        onActivated: app.setSetting("eod_time", times[currentIndex])
                    }
                    SmallButton { text: "Show today's"; onClicked: win.openEod("") }
                }
            }

            Section {
                id: guardSection
                objectName: "guardSection"
                heading: "Focus guard"
                note: "During a Focus block the camera checks whether you are looking at the screen. Look away longer than the grace time and you hear a sound and a Focus window shows your task; look back for 5 seconds and it closes. Pictures stay in memory for a fifth of a second and are never saved or sent. The camera is off outside Focus blocks."
                property bool models: app.guardAvailable()
                property var cams: app.guardCameras()
                readonly property var g: app.guard
                Component.onDestruction: if (guardSection.g.why === "check") app.guardCheck(false)

                RowLayout {
                    spacing: 10
                    Switch {
                        objectName: "guardOn"
                        text: "Watch my focus with the camera"
                        enabled: guardSection.models && guardSection.cams.length > 0
                        checked: app.setting("guard_on", "off") === "on"
                        Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                        onToggled: app.setSetting("guard_on", checked ? "on" : "off")
                    }
                    Label {
                        text: !guardSection.models ? "The face models are not installed."
                              : guardSection.cams.length === 0 ? "No camera found."
                              : guardSection.g.why === "focus" ? "Watching now."
                              : ""
                        visible: text !== ""
                        color: guardSection.g.why === "focus" ? Theme.accent : Theme.muted
                        font.pixelSize: 12
                    }
                }
                GridLayout {
                    columns: 2
                    columnSpacing: 12
                    rowSpacing: 10
                    enabled: guardSection.models && guardSection.cams.length > 0
                    Label { text: "Camera" }
                    ComboBox {
                        Accessible.name: "Camera"
                        Layout.preferredWidth: 260
                        model: guardSection.cams.map(c => c.name)
                        currentIndex: Math.max(0, guardSection.cams.findIndex(c => c.id === app.setting("guard_camera", "")))
                        onActivated: app.setSetting("guard_camera", guardSection.cams[currentIndex].id)
                    }
                    Label { text: "Remind me after" }
                    ComboBox {
                        Accessible.name: "Remind me after looking away for"
                        Layout.preferredWidth: 160
                        readonly property var secs: [5, 8, 12, 20, 30]
                        model: secs.map(s => s + " seconds away")
                        currentIndex: Math.max(0, secs.indexOf(parseInt(app.setting("guard_grace", "8"))))
                        onActivated: app.setSetting("guard_grace", String(secs[currentIndex]))
                    }
                }
                Switch {
                    text: "Also say the task out loud"
                    enabled: guardSection.models && app.speechAvailable()
                    checked: app.setting("guard_voice", "on") === "on"
                    Accessible.onToggleAction: { toggle(); toggled() }
                    onToggled: app.setSetting("guard_voice", checked ? "on" : "off")
                }
                RowLayout {
                    spacing: 10
                    enabled: guardSection.models && guardSection.cams.length > 0
                    SmallButton {
                        objectName: "guardTrainButton"
                        text: guardSection.g.trained ? "Train it again" : "Train it"
                        primary: !guardSection.g.trained
                        onClicked: guardTrain.begin()
                    }
                    SmallButton {
                        visible: !!guardSection.g.trained
                        text: "Forget training"
                        onClicked: app.guardForget()
                    }
                    SmallButton {
                        objectName: "guardCheckButton"
                        text: guardSection.g.why === "check" ? "Stop camera check" : "Check camera"
                        enabled: guardSection.g.why !== "focus" && guardSection.g.why !== "train"
                        onClicked: app.guardCheck(guardSection.g.why !== "check")
                    }
                    Label {
                        text: guardSection.g.trained ? "Trained for you." : "Not trained yet: it uses a general guess. Train it for a better fit."
                        color: Theme.muted
                        font.pixelSize: 12
                    }
                }
                // Live while checking: does it see you, and does it think you're looking?
                RowLayout {
                    visible: guardSection.g.why === "check"
                    spacing: 8
                    Rectangle {
                        width: 10; height: 10; radius: 5
                        color: !guardSection.g.active ? Theme.muted : guardSection.g.looking ? Theme.accent : guardSection.g.face ? Theme.amber : Theme.red
                    }
                    Label {
                        text: !guardSection.g.active ? "Starting the camera…"
                              : guardSection.g.looking ? "Sees you, looking at the screen."
                              : guardSection.g.face ? "Sees you, looking away."
                              : "Can't see a face."
                        font.pixelSize: 13
                    }
                }
                Label {
                    visible: !!guardSection.g.error
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: "Camera: " + (guardSection.g.error || "")
                    color: Theme.red
                    font.pixelSize: 12
                }
            }

            Section {
                id: peopleSection
                objectName: "peopleSection"
                heading: "People"
                note: "Names you put on Them lines (click the chip on Live or in a meeting). With Remember voices on, TaskHearing learns each voice you name and labels that person by itself next time; voices not named yet show as Speaker 1, Speaker 2. A voice is kept as 256 numbers in the encrypted database, never as sound."
                property var list: app.people()
                property int renaming: -1
                // Rows call these: each change rebuilds the list (destroying the row), so the work
                // and the message happen here, on the section.
                function rename(id, name) {
                    renaming = -1
                    const err = app.renamePerson(id, name)
                    if (err !== "") { renaming = id; win.notify(err) }
                }
                function forget(id, name) {
                    app.forgetVoice(id)
                    win.notify(name + "'s voice is forgotten. The name stays on their lines.")
                }
                function remove(id, name) {
                    app.deletePerson(id)
                    win.notify(name + " is deleted. Their lines say Them again.")
                }
                Connections { target: app; function onPeopleChanged() { peopleSection.list = app.people() } }

                RowLayout {
                    Switch {
                        objectName: "rememberVoices"
                        text: "Remember voices"
                        checked: app.rememberVoices()
                        Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                        onToggled: app.setRememberVoices(checked)
                    }
                    Label {
                        text: app.voiceReady() ? "Voice recognition is ready." : app.ready ? "The voice model is not installed." : "Starts with the models."
                        color: Theme.muted
                        font.pixelSize: 12
                    }
                }
                Label {
                    visible: peopleSection.list.length === 0
                    text: "Nobody named yet."
                    color: Theme.muted
                }
                Repeater {
                    model: peopleSection.list
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 10
                        Label {
                            visible: peopleSection.renaming !== modelData.id
                            text: modelData.name
                            font.weight: Font.DemiBold
                            Layout.preferredWidth: 160
                            elide: Text.ElideRight
                        }
                        TextField {
                            id: renameField
                            visible: peopleSection.renaming === modelData.id
                            text: modelData.name
                            Layout.preferredWidth: 160
                            Accessible.name: "New name for " + modelData.name
                            onAccepted: renameSave.clicked()
                            Keys.onEscapePressed: peopleSection.renaming = -1
                        }
                        Label {
                            Layout.fillWidth: true
                            text: (modelData.lines === 1 ? "1 line" : modelData.lines + " lines") + ", "
                                  + (modelData.hasVoice ? "voice learned from " + modelData.samples + (modelData.samples === 1 ? " sample" : " samples") : "no voice remembered")
                            color: Theme.muted
                            font.pixelSize: 12
                            elide: Text.ElideRight
                        }
                        SmallButton {
                            visible: peopleSection.renaming === modelData.id
                            text: "Cancel"
                            Accessible.name: "Keep the name " + modelData.name
                            onClicked: peopleSection.renaming = -1
                        }
                        SmallButton {
                            id: renameSave
                            text: peopleSection.renaming === modelData.id ? "Save" : "Rename"
                            Accessible.name: (peopleSection.renaming === modelData.id ? "Save the new name for " : "Rename ") + modelData.name
                            primary: peopleSection.renaming === modelData.id
                            onClicked: {
                                if (peopleSection.renaming !== modelData.id) {
                                    peopleSection.renaming = modelData.id
                                    renameField.forceActiveFocus(); renameField.selectAll()
                                    return
                                }
                                peopleSection.rename(modelData.id, renameField.text)
                            }
                        }
                        SmallButton {
                            visible: modelData.hasVoice && peopleSection.renaming !== modelData.id
                            text: "Forget voice"
                            Accessible.name: "Forget " + modelData.name + "'s voice"
                            onClicked: peopleSection.forget(modelData.id, modelData.name)
                        }
                        SmallButton {
                            id: delPerson
                            // Asks first, like Delete on Tasks: the first click arms it for 3 seconds.
                            property bool armed: false
                            visible: peopleSection.renaming !== modelData.id
                            Layout.preferredWidth: 78   // "Delete" and "Delete?" are the same width
                            text: armed ? "Delete?" : "Delete"
                            danger: true
                            Accessible.name: armed ? "Click again to delete " + modelData.name : "Delete " + modelData.name
                            onClicked: {
                                if (!armed) { armed = true; disarmPerson.restart(); return }
                                armed = false
                                peopleSection.remove(modelData.id, modelData.name)
                            }
                            Timer { id: disarmPerson; interval: 3000; onTriggered: delPerson.armed = false }
                        }
                    }
                }
            }

            Section {
                id: brave
                heading: "Brave"
                note: "The TaskHearing extension shows your Now task, today's tasks, today's calendar and reminders in Brave, and can block sites while you focus. It talks to this app through a small helper on this computer, never through the network."
                property var info: app.braveInfo()

                RowLayout {
                    spacing: 10
                    Chip {
                        text: brave.info.registered ? "Helper connected" : "Helper not connected"
                        tint: brave.info.registered ? Theme.accentSoft : Theme.amberSoft
                        ink: brave.info.registered ? Theme.accent : Theme.amber
                    }
                    SmallButton {
                        text: brave.info.registered ? "Disconnect" : "Connect Brave"
                        primary: !brave.info.registered
                        enabled: brave.info.hostFound
                        onClicked: { win.notify(app.registerBrave(!brave.info.registered)); brave.info = app.braveInfo() }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    textFormat: Text.StyledText
                    Accessible.name: text.replace(/<br>/g, " ").replace(/<[^>]*>/g, "")   // the words, not the markup
                    text: "<b>Load the extension once:</b> open <b>brave://extensions</b>, turn on <b>Developer mode</b>, click <b>Load unpacked</b> and pick this folder:"
                }
                RowLayout {
                    Layout.fillWidth: true
                    TextField {
                        Layout.fillWidth: true
                        readOnly: true
                        selectByMouse: true
                        text: brave.info.extensionDir
                    }
                    SmallButton { text: "Open folder"; onClicked: app.openExtensionFolder() }
                }

                Label { text: "Sites to block during Focus Time (one per line)"; font.weight: Font.DemiBold; Layout.topMargin: 6 }
                ScrollView {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 110
                    TextArea {
                        id: sites
                        text: app.setting("block_sites", "")
                        placeholderText: "youtube.com\nreddit.com\nx.com"
                        wrapMode: TextEdit.NoWrap
                        background: Rectangle { color: Theme.panel; border.color: Theme.line; radius: Theme.radiusS }
                        onActiveFocusChanged: if (!activeFocus) app.setSetting("block_sites", text)
                    }
                }
                Switch {
                    text: "Block them while a Focus block is running"
                    checked: app.setting("block_on", "off") === "on"
                    Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                    onToggled: { app.setSetting("block_sites", sites.text); app.setSetting("block_on", checked ? "on" : "off") }
                }
            }

            Section {
                id: gcalSec
                heading: "Google Calendar"
                note: "Two-way sync with your main Google Calendar: events added or changed on either side show up on both. Only calendar events go to Google, sent by a small helper (th_gcal.exe); TaskHearing itself, with your audio and transcripts, stays offline."
                property var info: app.gcalInfo()
                property bool busy: false
                property string message: ""
                function refresh() { info = app.gcalInfo() }
                Connections {
                    target: app
                    function onGcalDone(ok, text) {
                        gcalSec.busy = text === ""
                        if (text !== "") { gcalSec.message = text; win.notify(text) }
                        gcalSec.refresh()
                    }
                    function onRevisionChanged() { if (!gcalSec.busy) gcalSec.refresh() }
                }

                // Connected
                ColumnLayout {
                    visible: gcalSec.info.connected
                    Layout.fillWidth: true
                    spacing: 6
                    Label {
                        text: "Connected" + (gcalSec.info.account !== "" ? " to " + gcalSec.info.account : "")
                        color: Theme.accent
                        font.weight: Font.DemiBold
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Theme.muted
                        font.pixelSize: 12
                        text: gcalSec.busy ? "Syncing…" : gcalSec.info.lastSync !== "" ? "Last sync " + gcalSec.info.lastSync + ": " + gcalSec.info.lastResult.replace("Google Calendar: ", "") + ". Syncs every 10 minutes and soon after you change an event."
                                                                                        : "Not synced yet."
                    }
                    RowLayout {
                        spacing: 8
                        SmallButton { text: "Sync now"; primary: true; enabled: !gcalSec.busy; onClicked: app.gcalSync() }
                        SmallButton { text: "Disconnect"; enabled: !gcalSec.busy; onClicked: app.gcalDisconnect() }
                    }
                }

                // Not connected: your own OAuth client, then sign in.
                ColumnLayout {
                    visible: !gcalSec.info.connected
                    Layout.fillWidth: true
                    spacing: 8
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        textFormat: Text.RichText
                        Accessible.name: text.replace(/<br>/g, " ").replace(/<[^>]*>/g, "")   // the words, not the markup
                        linkColor: Theme.accent
                        onLinkActivated: (link) => Qt.openUrlExternally(link)
                        text: "One-time setup (about 5 minutes), so the sign-in belongs to you and not to a third party:<br>" +
                              "1. Open <a href=\"https://console.cloud.google.com/projectcreate\"><font color=\"" + Theme.accent + "\">Google Cloud</font></a> and create a project (any name).<br>" +
                              "2. <a href=\"https://console.cloud.google.com/apis/library/calendar-json.googleapis.com\"><font color=\"" + Theme.accent + "\">Enable the Google Calendar API</font></a> for it.<br>" +
                              "3. <a href=\"https://console.cloud.google.com/auth/overview\"><font color=\"" + Theme.accent + "\">Google Auth Platform</font></a>: Get started, app name TaskHearing, audience <b>External</b>, then under Audience add your Gmail as a <b>test user</b>.<br>" +
                              "4. <a href=\"https://console.cloud.google.com/auth/clients\"><font color=\"" + Theme.accent + "\">Clients</font></a> > Create client > type <b>Desktop app</b>. Copy its Client ID and Client secret below."
                    }
                    GridLayout {
                        columns: 2
                        columnSpacing: 10
                        rowSpacing: 6
                        Layout.fillWidth: true
                        Label { text: "Client ID" }
                        TextField {
                            id: gcalId
                            Layout.fillWidth: true
                            placeholderText: "…apps.googleusercontent.com"
                            text: gcalSec.info.clientId
                        }
                        Label { text: "Client secret" }
                        TextField {
                            id: gcalSecret
                            Layout.fillWidth: true
                            echoMode: TextInput.Password
                            placeholderText: gcalSec.info.hasSecret ? "saved (type to replace)" : "GOCSPX-…"
                        }
                    }
                    RowLayout {
                        spacing: 10
                        SmallButton {
                            text: gcalSec.busy ? "Waiting for the browser…" : "Connect Google Calendar"
                            primary: true
                            enabled: !gcalSec.busy && gcalId.text.trim() !== "" && (gcalSecret.text.trim() !== "" || gcalSec.info.hasSecret)
                            onClicked: {
                                if (gcalSecret.text.trim() !== "" && !app.gcalSaveClient(gcalId.text, gcalSecret.text)) {
                                    win.notify("That Client ID doesn't look right: it should end with .apps.googleusercontent.com.")
                                    return
                                }
                                gcalSecret.text = ""
                                app.gcalConnect()
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            color: Theme.muted
                            font.pixelSize: 12
                            text: gcalSec.busy ? "Sign in in the browser tab that opened, then allow calendar access. (Google shows “unverified app” for your own test client: choose Continue.)"
                                               : gcalSec.message
                        }
                    }
                }
            }

            Section {
                id: trainSec
                heading: "Training"
                note: "Laya and the task organizer learn from your fixes and from what you accept or reject in the Inbox. Training runs on this computer (the listener pauses while it does), every version is kept, and a new one is used only if it is not worse on test sentences it never saw and still gets your fixes right."
                property var info: app.trainInfo()
                property var t: app.training
                function refresh() { info = app.trainInfo() }
                Connections {
                    target: app
                    function onTrainingChanged() { if (!app.training.running) trainSec.refresh() }
                }

                Label {
                    visible: trainSec.info.ready !== ""
                    text: trainSec.info.ready
                    color: Theme.amber
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }

                // Progress of a run.
                ColumnLayout {
                    visible: trainSec.t.running
                    Layout.fillWidth: true
                    spacing: 6
                    Label {
                        text: "Training " + (trainSec.t.slot === "laya" ? "Laya" : "the task organizer") + ", " + trainSec.t.stage +
                              (trainSec.t.total > 0 ? "  (step " + trainSec.t.step + " of " + trainSec.t.total + ", loss " + Number(trainSec.t.loss).toFixed(3) + ")" : "")
                        font.weight: Font.DemiBold
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                    ProgressBar {
                        Layout.fillWidth: true
                        indeterminate: trainSec.t.total === 0
                        value: trainSec.t.total > 0 ? trainSec.t.step / trainSec.t.total : 0
                    }
                    SmallButton { text: "Cancel"; onClicked: app.cancelTraining() }
                }
                Label {
                    visible: !trainSec.t.running && trainSec.t.message !== ""
                    text: trainSec.t.message
                    color: Theme.muted
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }

                Repeater {
                    model: ["laya", "tasks"]
                    delegate: ColumnLayout {
                        id: slotBox
                        required property string modelData
                        property var s: trainSec.info.slots[modelData]
                        Layout.fillWidth: true
                        Layout.topMargin: 6
                        spacing: 6
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10
                            Label {
                                text: slotBox.modelData === "laya" ? "Laya (transcript cleanup)" : "Task organizer"
                                font.weight: Font.DemiBold
                            }
                            Chip {
                                text: slotBox.s.active === "none" ? "Not trained yet" : "Using " + slotBox.s.active
                                tint: slotBox.s.active === "none" ? Theme.amberSoft : Theme.accentSoft
                                ink: slotBox.s.active === "none" ? Theme.amber : Theme.accent
                            }
                            Label { text: slotBox.s.newExamples + " new examples of yours"; color: Theme.muted }
                            Item { Layout.fillWidth: true }
                            SmallButton {
                                text: "Train now"
                                primary: true
                                enabled: !trainSec.t.running && trainSec.info.ready === "" && !app.listening
                                onClicked: { const why = app.trainNow(slotBox.modelData); if (why !== "") win.notify(why) }
                            }
                        }
                        Repeater {
                            model: slotBox.s.versions
                            delegate: RowLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: 10
                                Label { text: modelData.name; font.weight: modelData.active ? Font.Bold : Font.Normal; Layout.preferredWidth: 44 }
                                Chip {
                                    text: modelData.active ? "in use" : modelData.status
                                    tint: modelData.active ? Theme.accentSoft : (modelData.status === "rejected" ? Theme.amberSoft : Theme.line)
                                    ink: modelData.active ? Theme.accent : (modelData.status === "rejected" ? Theme.amber : Theme.muted)
                                }
                                Label {
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    color: Theme.muted
                                    text: modelData.created.substring(0, 16) + ", score " + modelData.score + " (was " + modelData.scoreBefore + "), " +
                                          modelData.examples + " examples, " + modelData.minutes + " min"
                                    ToolTip.visible: hov.hovered
                                    ToolTip.text: modelData.gate
                                    HoverHandler { id: hov }
                                }
                                SmallButton {
                                    visible: !modelData.active
                                    enabled: !trainSec.t.running
                                    text: "Use this"
                                    onClicked: { const e = app.activateVersion(slotBox.modelData, modelData.name); win.notify(e !== "" ? e : "Switching to " + modelData.name + "."); trainSec.refresh() }
                                }
                            }
                        }
                        SmallButton {
                            visible: slotBox.s.active !== "none"
                            enabled: !trainSec.t.running
                            text: "Use no adapter"
                            onClicked: { const e = app.activateVersion(slotBox.modelData, "none"); win.notify(e !== "" ? e : "Switched off."); trainSec.refresh() }
                        }
                    }
                }

                Switch {
                    Layout.topMargin: 6
                    text: "Train by itself when I'm away (plugged in, not listening, idle 15 min)"
                    checked: trainSec.info.auto
                    Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                    onToggled: app.setSetting("train_auto", checked ? "on" : "off")
                }
                RowLayout {
                    spacing: 8
                    Label { text: "…once there are at least" }
                    Stepper {
                        label: "New examples before training"
                        from: 1; to: 500
                        step: 10; holdStep: 10; fineBelow: 10
                        implicitWidth: 100
                        value: trainSec.info.minNew
                        onValueModified: app.setSetting("train_min_new", value + "")
                    }
                    Label { text: "new examples" }
                }
                // When auto-training may run.
                RowLayout {
                    spacing: 8
                    enabled: trainSec.info.auto
                    Label { text: "When" }
                    ComboBox {
                        id: whenBox
                        Accessible.name: "When training may run"
                        readonly property var keys: ["idle", "window", "daily"]
                        model: ["Any time I'm away", "Only between these times", "Start at a set time each day"]
                        implicitWidth: 260
                        currentIndex: Math.max(0, keys.indexOf(trainSec.info.when))
                        onActivated: (i) => { app.setSetting("train_when", keys[i]); trainSec.refresh() }
                    }
                    TimeField { visible: whenBox.currentIndex === 1; key: "train_from"; value: trainSec.info.from }
                    Label { visible: whenBox.currentIndex === 1; text: "to" }
                    TimeField { visible: whenBox.currentIndex === 1; key: "train_to"; value: trainSec.info.to }
                    TimeField { visible: whenBox.currentIndex === 2; key: "train_at"; value: trainSec.info.at }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Theme.muted
                    font.pixelSize: 12
                    text: whenBox.currentIndex === 0 ? "Starts after you've been away 15 minutes, when there are enough new examples."
                        : whenBox.currentIndex === 1 ? "Starts only inside this window (it can cross midnight, e.g. 22:00 to 06:00), after you've been away 15 minutes."
                        : "Starts at this time once a day (or within 2 hours of it), if there are enough new examples and you're not listening."
                }
                Switch {
                    text: "Keep the computer awake for training"
                    enabled: trainSec.info.auto
                    checked: trainSec.info.keepAwake
                    Accessible.onToggleAction: { toggle(); toggled() }  // screen readers save too
                    onToggled: app.setSetting("train_keep_awake", checked ? "on" : "off")
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: "No sleep while it trains, or while it is a training time and there are enough new examples waiting. The screen can still turn off. TaskHearing must be running (the tray is fine) and the computer plugged in."
                    color: Theme.muted
                    font.pixelSize: 12
                }
            }

            Section {
                id: noiseSec
                heading: "Noise"
                note: "Lines you marked “It's noise” on the Live screen. Every line with the same words is left out: not shown, not cleaned, not used for tasks or training."
                property var items: app.noisePhrases()
                Connections { target: app; function onRevisionChanged() { noiseSec.items = app.noisePhrases() } }
                Label { visible: noiseSec.items.length === 0; text: "Nothing marked yet."; color: Theme.muted }
                Repeater {
                    model: noiseSec.items
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 10
                        Label { text: "“" + modelData.example + "”"; font.weight: Font.DemiBold }
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            color: Theme.muted
                            text: (modelData.note !== "" ? modelData.note + ", " : "") + "ignored " + modelData.hits + (modelData.hits === 1 ? " time" : " times")
                        }
                        SmallButton {
                            text: "Remove"
                            Accessible.name: "Remove " + modelData.example
                            onClicked: app.removeNoise(modelData.phrase)   // the list refreshes on the revision change
                        }
                    }
                }
            }

            Item { implicitHeight: 8 }
        }
    }
}
