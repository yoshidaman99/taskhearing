import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import TaskHearing

// Month view + the agenda of the chosen day and the week after it. .ics files in and out
// (no accounts, no sync).
Item {
    id: page
    property date shown: new Date()
    property string selected: Qt.formatDate(new Date(), "yyyy-MM-dd")
    property var cells: { app.revision; return app.monthCells(shown.getFullYear(), shown.getMonth() + 1) }
    property var dayItems: { app.revision; return app.agenda(selected, 1) }
    property var weekItems: {
        app.revision
        const d = new Date(selected + "T00:00:00")
        d.setDate(d.getDate() + 1)
        return app.agenda(Qt.formatDate(d, "yyyy-MM-dd"), 7)
    }

    readonly property bool narrow: width < 900
    function moveMonth(n) { shown = new Date(shown.getFullYear(), shown.getMonth() + n, 1) }
    // Arrow keys on the month grid: move the chosen day, turning the page when it leaves the month.
    function moveDay(n) {
        const d = new Date(selected + "T00:00:00")
        d.setDate(d.getDate() + n)
        selected = Qt.formatDate(d, "yyyy-MM-dd")
        if (d.getMonth() !== shown.getMonth() || d.getFullYear() !== shown.getFullYear())
            shown = new Date(d.getFullYear(), d.getMonth(), 1)
    }
    function dayName(iso) { return Qt.formatDate(new Date(iso + "T00:00:00"), "dddd d MMMM") }

    FileDialog {
        id: importDialog
        title: "Import a calendar file"
        nameFilters: ["Calendar files (*.ics)"]
        onAccepted: win.notify(app.importIcs(selectedFile))
    }
    FileDialog {
        id: exportDialog
        title: "Save your calendar"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "ics"
        nameFilters: ["Calendar files (*.ics)"]
        onAccepted: win.notify(app.exportIcs(selectedFile))
    }
    EventDialog { id: editor }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 24
        anchors.rightMargin: 24
        anchors.bottomMargin: 16
        spacing: 16

        // ------------------------------------------------ month
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: Theme.radius
            color: Theme.panel
            border.color: Theme.line

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 14
                spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    SmallButton { text: ""; font.family: Theme.iconFont; font.pixelSize: 12; Accessible.name: "Previous month"; onClicked: page.moveMonth(-1) }
                    SmallButton { text: ""; font.family: Theme.iconFont; font.pixelSize: 12; Accessible.name: "Next month"; onClicked: page.moveMonth(1) }
                    Label {
                        text: Qt.formatDate(page.shown, page.narrow ? "MMM yyyy" : "MMMM yyyy")
                        font.pixelSize: page.narrow ? 17 : 19
                        font.weight: Font.DemiBold
                        Layout.leftMargin: page.narrow ? 4 : 8
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        elide: Text.ElideRight
                    }
                    SmallButton {
                        text: "Today"
                        onClicked: { page.shown = new Date(); page.selected = Qt.formatDate(new Date(), "yyyy-MM-dd") }
                    }
                    SmallButton { text: "New event"; primary: true; onClicked: editor.openNew(page.selected) }
                }
                GridLayout {
                    columns: 7
                    columnSpacing: 0
                    rowSpacing: 0
                    Layout.fillWidth: true
                    Repeater {
                        model: ["Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"]
                        Label {
                            required property string modelData
                            text: modelData
                            color: Theme.muted
                            font.pixelSize: 12
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            horizontalAlignment: Text.AlignHCenter
                        }
                    }
                }
                GridLayout {
                    id: monthGrid
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    columns: 7
                    columnSpacing: 4
                    rowSpacing: 4
                    // One Tab stop for the month: arrows pick a day, Enter adds an event on it.
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Table
                    Accessible.name: "Month, chosen day " + page.dayName(page.selected) + ". Arrow keys move, Enter adds an event"
                    Keys.onLeftPressed: page.moveDay(-1)
                    Keys.onRightPressed: page.moveDay(1)
                    Keys.onUpPressed: page.moveDay(-7)
                    Keys.onDownPressed: page.moveDay(7)
                    Keys.onReturnPressed: editor.openNew(page.selected)
                    Keys.onEnterPressed: editor.openNew(page.selected)
                    Repeater {
                        model: page.cells
                        delegate: Rectangle {
                            id: cell
                            required property var modelData
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Layout.preferredWidth: 1
                            Layout.preferredHeight: 1
                            radius: Theme.radiusS
                            color: page.selected === modelData.date ? Theme.accentSoft : cellHover.hovered ? Theme.hover : "transparent"
                            readonly property bool chosen: page.selected === modelData.date
                            border.color: chosen && monthGrid.activeFocus ? Theme.text : modelData.today ? Theme.accent : Theme.faint
                            border.width: (chosen && monthGrid.activeFocus) || modelData.today ? 2 : 1
                            clip: true
                            Accessible.role: Accessible.Cell
                            Accessible.name: page.dayName(modelData.date) + (modelData.events.length === 0 ? ""
                                             : ", " + modelData.events.length + (modelData.events.length === 1 ? " item" : " items"))
                            Accessible.selected: chosen
                            Accessible.onPressAction: page.selected = modelData.date
                            HoverHandler { id: cellHover }
                            TapHandler {
                                onTapped: page.selected = cell.modelData.date
                                onDoubleTapped: editor.openNew(cell.modelData.date)
                            }
                            Column {
                                anchors.fill: parent
                                anchors.margins: 5
                                spacing: 2
                                Label {
                                    text: cell.modelData.day
                                    font.pixelSize: 13
                                    font.weight: cell.modelData.today ? Font.Bold : Font.Normal
                                    color: cell.modelData.inMonth ? Theme.text : Theme.neutral
                                }
                                Repeater {
                                    model: cell.modelData.events.slice(0, 3)
                                    Rectangle {
                                        required property var modelData
                                        width: parent.width
                                        height: 18
                                        radius: Theme.radiusS
                                        color: modelData.taskId > 0 ? Theme.amberSoft : Theme.accentSoft
                                        Label {
                                            anchors.fill: parent
                                            anchors.leftMargin: 4
                                            verticalAlignment: Text.AlignVCenter
                                            // Narrow cells show the time alone; the agenda has the rest.
                                            text: page.narrow && modelData.time ? modelData.time
                                                  : (modelData.time ? modelData.time + " " : "") + modelData.title
                                            font.pixelSize: 11
                                            elide: page.narrow ? Text.ElideNone : Text.ElideRight
                                            color: Theme.text
                                        }
                                    }
                                }
                                Label {
                                    visible: cell.modelData.events.length > 3
                                    text: "+" + (cell.modelData.events.length - 3) + " more"
                                    font.pixelSize: 11
                                    color: Theme.muted
                                }
                            }
                        }
                    }
                }
            }
        }

        // ------------------------------------------------ agenda
        Rectangle {
            Layout.preferredWidth: page.narrow ? 220 : 330
            Layout.fillHeight: true
            radius: Theme.radius
            color: Theme.panel
            border.color: Theme.line

            RowLayout {
                id: fileRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 14
                spacing: 8
                SmallButton { text: "Import .ics"; Layout.fillWidth: true; onClicked: importDialog.open() }
                SmallButton { text: "Export .ics"; Layout.fillWidth: true; onClicked: exportDialog.open() }
            }
            ScrollView {
                id: agendaScroll
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: fileRow.top
                anchors.margins: 14
                contentWidth: availableWidth
                clip: true
                ColumnLayout {
                    width: agendaScroll.availableWidth
                    spacing: 8
                    Label {
                        text: Qt.formatDate(new Date(page.selected + "T00:00:00"), "dddd d MMMM")
                        font.pixelSize: 17
                        font.weight: Font.DemiBold
                    }
                    Label {
                        visible: page.dayItems.length === 0
                        text: "Nothing planned. Double-click a day to add an event."
                        color: Theme.muted
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                    Repeater {
                        model: page.dayItems
                        delegate: AgendaItem { required property var modelData; item: modelData; onEdit: (id) => editor.openEdit(id) }
                    }
                    Label {
                        text: "Next 7 days"
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                        color: Theme.muted
                        Layout.topMargin: 14
                    }
                    Label {
                        visible: page.weekItems.length === 0
                        text: "Nothing in the next 7 days."
                        color: Theme.muted
                    }
                    Repeater {
                        model: page.weekItems
                        delegate: AgendaItem { required property var modelData; item: modelData; showDay: true; onEdit: (id) => editor.openEdit(id) }
                    }
                }
            }
        }
    }
}
