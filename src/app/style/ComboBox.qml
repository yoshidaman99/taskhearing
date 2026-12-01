import QtQuick
import QtQuick.Controls.Basic as B
import TaskHearing

// TaskHearing style: a pill like the buttons, a quiet ▾, and a rounded list.
B.ComboBox {
    id: c
    font.pixelSize: 13
    leftPadding: 14
    rightPadding: 30
    // Screen readers (UI Automation "Invoke") open and close the list; each item is a button.
    Accessible.onPressAction: c.popup.visible ? c.popup.close() : c.popup.open()

    background: Rectangle {
        implicitWidth: 140
        implicitHeight: 32
        radius: height / 2
        color: c.down ? Theme.faint : c.hovered ? Theme.hover : Theme.bg
        border.color: c.visualFocus || c.popup.visible ? Theme.accent : Theme.fieldLine
        border.width: c.visualFocus ? 2 : 1
        opacity: c.enabled ? 1 : 0.5
    }
    contentItem: B.Label {
        text: c.displayText
        font: c.font
        color: Theme.text
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    indicator: B.Label {
        x: c.width - width - 12
        y: (c.height - height) / 2
        text: "\uE70D"                // chevron down (icon font)
        font.family: Theme.iconFont
        color: Theme.muted
        font.pixelSize: 10
        Accessible.ignored: true
    }
    delegate: B.ItemDelegate {
        id: d
        required property var model
        required property int index
        width: ListView.view.width
        text: c.textRole ? (Array.isArray(c.model) ? d.model.modelData[c.textRole] : d.model[c.textRole]) : d.model.modelData
        highlighted: c.highlightedIndex === index
        font: c.font
        contentItem: B.Label {
            text: d.text
            font: d.font
            color: d.highlighted ? Theme.accent : Theme.text
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        background: Rectangle {
            implicitHeight: 32
            radius: Theme.radiusS
            color: d.highlighted ? Theme.accentSoft : d.hovered ? Theme.hover : "transparent"
        }
    }
    popup: B.Popup {
        y: c.height + 4
        width: Math.max(c.width, 180)
        implicitHeight: Math.min(contentItem.implicitHeight + 8, 320)
        padding: 4
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: c.delegateModel
            currentIndex: c.highlightedIndex
            B.ScrollIndicator.vertical: B.ScrollIndicator {}
        }
        background: Rectangle {
            color: Theme.bg
            radius: Theme.radius
            border.color: Theme.line
            border.width: 1
        }
    }
}
