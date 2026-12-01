import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

// A ringing reminder: snooze it or mark it done. Stays until you answer (the toast may time out).
Rectangle {
    id: root
    property var alarm
    implicitHeight: body.implicitHeight + 24
    radius: Theme.radius
    color: Theme.amberSoft
    border.color: Theme.amber
    border.width: 1

    ColumnLayout {
        id: body
        x: 16
        y: 12
        width: parent.width - 28
        spacing: 8
    RowLayout {
        Layout.fillWidth: true
        spacing: 10
        Icon {
            glyph: ""
            font.pixelSize: 24
            color: Theme.amber
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0
            Label {
                text: root.alarm.title
                font.pixelSize: 16
                font.weight: Font.DemiBold
                color: Theme.text
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            Label {
                text: root.alarm.when + (root.alarm.persistent ? ", keeps reminding until you answer" : "")
                color: Theme.amber
                font.pixelSize: 13
            }
        }
    }
    Flow {
        Layout.fillWidth: true
        Layout.leftMargin: 34
        spacing: 8
        Repeater {
            model: [["5 min", "5"], ["15 min", "15"], ["1 hour", "60"], ["Tonight", "tonight"], ["Tomorrow", "tomorrow"]]
            delegate: SmallButton {
                required property var modelData
                text: modelData[0]
                onClicked: app.snooze(root.alarm.reminderId, modelData[1])
            }
        }
        SmallButton {
            text: "Done"
            primary: true
            onClicked: app.alarmDone(root.alarm.reminderId)
        }
    }
    }
}
