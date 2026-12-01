import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

// What was said, as it is heard. Big text = Laya's clean version; small grey = what Whisper heard
// (only when different). "Fix" sends your correction to Laya; it applies from the next sentence.
// The chip says who spoke: Me, a name you gave, "Speaker 2" for a voice not named yet, or Them;
// click it to name them. Search (Ctrl+F) finds anything said, on any day, by words and by person.
Item {
    id: page

    ListModel { id: lines }
    NameSpeakerDialog { id: nameDialog }

    // Who spoke, as a chip. On "Them" lines it is a button that names the speaker.
    component SpeakerChip: Rectangle {
        id: chip
        property string who: "Them"
        property bool me: false
        property int lineId: -1
        property string quote: ""
        readonly property bool canName: !me && lineId >= 0
        signal nameRequested()
        implicitWidth: 104
        implicitHeight: 24
        radius: height / 2
        color: me ? Theme.meSoft : (chipHover.hovered && canName ? Theme.faint : Theme.themSoft)
        border.color: activeFocus ? Theme.accent : "transparent"
        border.width: 2
        activeFocusOnTab: canName
        Accessible.role: canName ? Accessible.Button : Accessible.StaticText
        Accessible.name: canName ? who + ". Name who is speaking" : who
        Accessible.onPressAction: if (canName) nameDialog.openFor(lineId, quote)
        Keys.onReturnPressed: if (canName) nameDialog.openFor(lineId, quote)
        Keys.onSpacePressed: if (canName) nameDialog.openFor(lineId, quote)
        HoverHandler { id: chipHover; cursorShape: chip.canName ? Qt.PointingHandCursor : Qt.ArrowCursor }
        TapHandler { enabled: chip.canName; onTapped: nameDialog.openFor(chip.lineId, chip.quote) }
        ToolTip.visible: chipHover.hovered && canName
        ToolTip.delay: 500
        ToolTip.text: who === "Them" || who.startsWith("Speaker ") ? "Who is this? Click to put a name on them" : "Change who said this"
        Label {
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            text: chip.who
            elide: Text.ElideRight
            color: chip.me ? Theme.me : Theme.them
            font.pixelSize: 12
            font.weight: Font.DemiBold
        }
    }

    // A line read out as a sentence: one full stop at the end, never two.
    function sentence(t) { t = (t || "").trim(); return /[.?!…]$/.test(t) ? t : t + "." }

    // --screenshot: "Who is speaking?" for the first line someone else said.
    function closeNameDialog() { nameDialog.close() }
    function nameFirstThem() {
        for (let i = 0; i < lines.count; ++i)
            if (lines.get(i).source !== "me") { nameDialog.openFor(lines.get(i).lineId, lines.get(i).clean || lines.get(i).raw); return true }
        return false
    }

    // Names change (you named someone, renamed or deleted a person): relabel what is on screen.
    function refreshSpeakers() {
        const ids = []
        for (let i = 0; i < lines.count; ++i) ids.push(lines.get(i).lineId)
        const names = app.speakersOf(ids)
        for (let i = 0; i < lines.count && i < names.length; ++i)
            if (lines.get(i).speaker !== names[i]) lines.setProperty(i, "speaker", names[i])
        if (page.searching) search.run()
    }

    // ▶ on a line plays what Whisper heard (kept in memory for 30 minutes, never on disk).
    property real playingId: -1
    Timer { id: playTimer; onTriggered: page.playingId = -1 }
    function play(id) {
        if (playingId === id) { app.stopPlayback(); playTimer.stop(); playingId = -1; return }
        const s = app.playLine(id)
        if (s <= 0) { win.notify("That sound is no longer kept (only the last 30 minutes of this run are, in memory)."); return }
        playingId = id
        playTimer.interval = Math.ceil(s * 1000) + 200
        playTimer.restart()
    }

    // "It's noise": hide this line and every copy of the same words.
    function markNoise(id, note) {
        const words = app.markNoise(id, note)
        if (words === "") { win.notify("Couldn't mark that line as noise."); return }
        for (let i = lines.count - 1; i >= 0; --i)
            if (app.normWords(lines.get(i).raw) === words) lines.remove(i)
    }

    // Only show "heard:" when Laya changed words, not just punctuation or capitals.
    function sameWords(a, b) {
        const n = (x) => x.toLowerCase().replace(/[^a-z0-9' ]+/g, " ").replace(/\s+/g, " ").trim()
        return n(a) === n(b)
    }

    // The search words in bold (the rest escaped, so text can't be read as markup).
    function highlight(text, words) {
        const esc = (x) => x.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
        const w = words.trim()
        if (w === "") return esc(text)
        const i = text.toLowerCase().indexOf(w.toLowerCase())
        if (i < 0) return esc(text)
        return esc(text.slice(0, i)) + "<b>" + esc(text.slice(i, i + w.length)) + "</b>" + esc(text.slice(i + w.length))
    }

    function indexOf(id) {
        for (let i = lines.count - 1; i >= 0; --i)
            if (lines.get(i).lineId === id) return i
        return -1
    }

    Component.onCompleted: {
        const recent = app.recentLines(40)
        for (const l of recent)
            lines.append({ lineId: l.id, source: l.source, speaker: l.speaker, raw: l.raw, clean: l.clean,
                           wasCorrect: l.wasCorrect, pending: false, fixed: l.fixed, old: true })
        list.positionViewAtEnd()
        page.loadPeople()
    }

    Connections {
        target: app
        // A deleted meeting takes its lines with it (all but the ones you fixed).
        function onMeetingsChanged() {
            for (let i = lines.count - 1; i >= 0; --i)
                if (!lines.get(i).pending && !app.lineExists(lines.get(i).lineId)) lines.remove(i)
        }
        function onPeopleChanged() { page.refreshSpeakers() }
        function onLineHeard(id, source, raw, delay, speaker) {
            lines.append({ lineId: id, source: source, speaker: speaker, raw: raw, clean: "", wasCorrect: false,
                           pending: true, fixed: false, old: false })
            // The app runs for days: keep the last 500 here (all of them stay in the database).
            if (lines.count > 500) lines.remove(0, lines.count - 500)
            if (list.atYEnd || list.count < 3) list.positionViewAtEnd()
        }
        function onLineCleaned(id, clean, wasCorrect) {
            const i = page.indexOf(id)
            if (i >= 0) lines.set(i, { clean: clean, wasCorrect: wasCorrect, pending: false })
        }
    }

    // Search: words, and who said them. Empty words + "Anyone" = not searching.
    readonly property bool searching: searchField.text.trim() !== "" || personBox.currentIndex > 0
    QtObject {
        id: search
        property var results: []
        property var people: []          // [{id, name}] for the filter
        property int openId: -1           // the result showing its context
        property var context: []
        function personId() {
            if (personBox.currentIndex <= 0) return -1
            if (personBox.currentIndex === 1) return 0
            return search.people[personBox.currentIndex - 2].id
        }
        function run() {
            openId = -1
            results = page.searching ? app.searchLines(searchField.text, personId()) : []
        }
        function toggle(id) {
            if (openId === id) { openId = -1; return }
            context = app.linesAround(id)
            openId = id
        }
    }
    function loadPeople() {
        const keep = personBox.currentIndex > 1 ? search.people[personBox.currentIndex - 2].id : -1
        search.people = app.people()
        let idx = personBox.currentIndex > 1 ? 0 : personBox.currentIndex
        for (let i = 0; i < search.people.length; ++i) if (search.people[i].id === keep) idx = i + 2
        personBox.currentIndex = idx
    }
    Timer { id: searchDelay; interval: 250; onTriggered: search.run() }
    function showSearch(words) { searchField.text = words; searchDelay.stop(); search.run(); if (search.results.length) search.toggle(search.results[0].id) }
    Shortcut {
        sequence: "Ctrl+F"
        enabled: win.page === 1
        onActivated: { searchField.forceActiveFocus(); searchField.selectAll() }
    }
    Connections {
        target: app
        function onPeopleChanged() { page.loadPeople() }
    }

    // Ctrl+L: fix the last sentence.
    Shortcut {
        sequence: "Ctrl+L"
        enabled: win.page === 1 && lines.count > 0 && !page.searching
        onActivated: {
            list.currentIndex = lines.count - 1
            list.positionViewAtEnd()
            list.currentItem.startFix()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 24
        anchors.rightMargin: 24
        anchors.bottomMargin: 16
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            Label {
                text: app.listening ? "Listening to your mic and computer audio…" : lines.count ? "Not listening. Earlier conversation below." : "Press Start listening to begin."
                color: app.listening ? Theme.accent : Theme.muted
                font.pixelSize: 14
                Layout.fillWidth: true
            }
            Label {
                text: "Ctrl+L fixes the last line"
                color: Theme.muted
                font.pixelSize: 12
            }
            SmallButton {
                text: app.ready ? "Check for tasks now" : "Check for tasks (needs the models)"
                enabled: app.ready && lines.count > 0
                onClicked: { app.extractNow(); win.notify("Checking the conversation for tasks…") }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            TextField {
                id: searchField
                Layout.fillWidth: true
                placeholderText: "Search everything said, any day (Ctrl+F)"
                Accessible.name: "Search what was said"
                onTextChanged: searchDelay.restart()
                Keys.onEscapePressed: { text = ""; personBox.currentIndex = 0; search.run() }
            }
            ComboBox {
                id: personBox
                Layout.preferredWidth: 200
                Accessible.name: "Said by"
                model: ["Said by anyone", "Said by me"].concat(search.people.map(p => "Said by " + p.name))
                onActivated: search.run()
            }
            SmallButton {
                visible: page.searching
                text: "Clear"
                onClicked: { searchField.text = ""; personBox.currentIndex = 0; search.run() }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: Theme.radius
            color: Theme.panel
            border.color: Theme.line

            ListView {
                id: list
                visible: !page.searching
                anchors.fill: parent
                anchors.margins: 8
                clip: true
                model: lines
                spacing: 2
                ScrollBar.vertical: ScrollBar {}

                delegate: Rectangle {
                    id: row
                    required property int index
                    required property var model
                    property bool fixing: false
                    Accessible.role: Accessible.ListItem
                    Accessible.name: (model.speaker || (model.source === "me" ? "Me" : "Them")) + ": " + (model.clean || model.raw)
                    function startFix() { fixing = true; fixField.text = model.clean || model.raw; noteField.text = ""; fixField.forceActiveFocus(); fixField.selectAll() }
                    width: ListView.view.width
                    implicitHeight: col.implicitHeight + 20
                    radius: Theme.radiusS
                    color: fixing ? Theme.accentSoft : hover.hovered ? Theme.hover : "transparent"
                    opacity: model.old ? 0.88 : 1
                    HoverHandler { id: hover }

                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 12
                        SpeakerChip {
                            Layout.alignment: Qt.AlignTop
                            Layout.topMargin: 2
                            who: model.speaker || (model.source === "me" ? "Me" : "Them")
                            me: model.source === "me"
                            lineId: model.lineId
                            quote: model.clean || model.raw
                        }
                        ColumnLayout {
                            id: col
                            Layout.fillWidth: true
                            spacing: 3
                            Label {
                                visible: !row.fixing
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: model.pending ? model.raw : (model.clean || model.raw)
                                color: model.pending ? Theme.muted : Theme.text
                                font.pixelSize: 16
                            }
                            Label {
                                visible: !row.fixing && !model.pending && model.clean !== "" && !page.sameWords(model.clean, model.raw)
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: "heard: " + model.raw
                                color: Theme.muted
                                font.pixelSize: 12
                            }
                            RowLayout {
                                visible: row.fixing
                                Layout.fillWidth: true
                                TextField {
                                    id: fixField
                                    Layout.fillWidth: true
                                    font.pixelSize: 15
                                    placeholderText: "What was really said"
                                    onAccepted: send()
                                    Keys.onEscapePressed: row.fixing = false
                                    function send() {
                                        if (text.trim() === "") return
                                        if (!app.sendToLaya(model.lineId, text, noteField.text)) return
                                        lines.set(row.index, { clean: text, fixed: true })
                                        row.fixing = false
                                    }
                                }
                                SmallButton { text: "Send to Laya"; primary: true; onClicked: fixField.send() }
                                SmallButton { text: "Cancel"; onClicked: row.fixing = false }
                            }
                            RowLayout {
                                visible: row.fixing
                                Layout.fillWidth: true
                                TextField {
                                    id: noteField
                                    Layout.fillWidth: true
                                    font.pixelSize: 13
                                    placeholderText: "Note for Laya (optional): what is this? e.g. a name, fan noise, keyboard"
                                    onAccepted: fixField.send()
                                    Keys.onEscapePressed: row.fixing = false
                                }
                                SmallButton {
                                    text: "It's noise, ignore it"
                                    onClicked: { row.fixing = false; page.markNoise(model.lineId, noteField.text) }
                                    ToolTip.visible: hovered
                                    ToolTip.delay: 400
                                    ToolTip.text: "Laya drops this line, and every line with the same words, now and from now on.\nUndo in Settings > Noise."
                                }
                            }
                        }
                        Label {
                            visible: !row.fixing
                            Layout.alignment: Qt.AlignTop
                            text: model.fixed ? "Fixed" : model.pending ? "…" : ""
                            color: Theme.accent
                            font.pixelSize: 12
                        }
                        SmallButton {
                            visible: page.playingId === model.lineId || (!model.old && (hover.hovered || row.fixing || row.ListView.isCurrentItem))
                            Layout.alignment: Qt.AlignTop
                            text: page.playingId === model.lineId ? "" : ""
                            font.family: Theme.iconFont
                            font.pixelSize: 12
                            Accessible.name: page.playingId === model.lineId ? "Stop" : "Hear this line"
                            onClicked: page.play(model.lineId)
                            ToolTip.visible: hovered
                            ToolTip.delay: 400
                            ToolTip.text: page.playingId === model.lineId ? "Stop" : "Hear this line"
                        }
                        SmallButton {
                            visible: !row.fixing && (hover.hovered || row.ListView.isCurrentItem)
                            Layout.alignment: Qt.AlignTop
                            text: "Fix"
                            onClicked: row.startFix()
                        }
                    }
                }

                Label {
                    anchors.centerIn: parent
                    visible: lines.count === 0
                    text: "Your conversation shows up here, sentence by sentence."
                    color: Theme.muted
                    font.pixelSize: 15
                }
            }

            // Search results: newest first. Click one to see what was said around it.
            ListView {
                id: found
                visible: page.searching
                anchors.fill: parent
                anchors.margins: 8
                clip: true
                model: search.results
                spacing: 2
                ScrollBar.vertical: ScrollBar {}
                header: Item {
                    width: ListView.view.width
                    height: search.results.length > 0 ? countLabel.implicitHeight + 10 : 0
                    Label {
                        id: countLabel
                        visible: search.results.length > 0
                        x: 10
                        y: 4
                        text: search.results.length >= 200 ? "The newest 200 lines. Add words to narrow it down."
                              : search.results.length === 1 ? "1 line" : search.results.length + " lines"
                        color: Theme.muted
                        font.pixelSize: 12
                    }
                }
                delegate: Rectangle {
                    id: hit
                    required property var modelData
                    readonly property bool open: search.openId === modelData.id
                    width: ListView.view.width
                    implicitHeight: hitCol.implicitHeight + 20
                    radius: Theme.radiusS
                    color: open ? Theme.panel : hitHover.hovered ? Theme.hover : "transparent"
                    border.color: open ? Theme.line : "transparent"
                    HoverHandler { id: hitHover }
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.speaker + ", " + modelData.when + ": " + page.sentence(modelData.text) + (open ? " Hide what was said around it" : " Show what was said around it")
                    Accessible.onPressAction: search.toggle(modelData.id)
                    TapHandler { onTapped: search.toggle(hit.modelData.id) }

                    ColumnLayout {
                        id: hitCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 10
                        spacing: 6
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 12
                            SpeakerChip {
                                Layout.alignment: Qt.AlignTop
                                Layout.topMargin: 2
                                who: hit.modelData.speaker
                                me: hit.modelData.source === "me"
                                lineId: hit.modelData.source === "them" ? hit.modelData.id : -1
                                quote: hit.modelData.text
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    textFormat: Text.StyledText
                                    text: page.highlight(hit.modelData.text, searchField.text)
                                    Accessible.name: hit.modelData.text      // screen readers get the words, not the bold markup
                                    color: Theme.text
                                    font.pixelSize: 15
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: hit.modelData.when + (hit.modelData.meeting ? ", in " + hit.modelData.meeting : "")
                                    color: Theme.muted
                                    font.pixelSize: 12
                                    elide: Text.ElideRight
                                }
                            }
                        }
                        // What was said around it.
                        Repeater {
                            model: hit.open ? search.context : []
                            delegate: RowLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.leftMargin: 116
                                spacing: 8
                                Label {
                                    Layout.preferredWidth: 90
                                    Layout.alignment: Qt.AlignTop
                                    text: modelData.speaker
                                    elide: Text.ElideRight
                                    color: modelData.source === "me" ? Theme.me : Theme.them
                                    font.pixelSize: 12
                                    font.weight: Font.DemiBold
                                }
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: modelData.text
                                    color: modelData.hit ? Theme.text : Theme.muted
                                    font.pixelSize: 13
                                    font.weight: modelData.hit ? Font.DemiBold : Font.Normal
                                }
                            }
                        }
                    }
                }

                Label {
                    anchors.centerIn: parent
                    width: parent.width - 40
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    visible: search.results.length === 0
                    text: searchField.text.trim() !== ""
                          ? "Nothing matches “" + searchField.text.trim() + "”" + (personBox.currentIndex > 0 ? " from that person." : ".")
                          : "Nothing said by that person yet."
                    color: Theme.muted
                    font.pixelSize: 15
                }
            }
        }
    }
}
