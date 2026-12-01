import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TaskHearing

// The app's one number stepper: − [ 25 min ] +, a pill in the same style as the buttons.
// Used for every number you set (Focus length, task estimate, step minutes, break, training count),
// so they all look and work the same.
//   click − / +       moves by `step` and snaps to its multiples (25 -> 30 -> 35); below
//                     `fineBelow` it moves by 1 (useful for short minute counts)
//   press and hold    keeps moving by `holdStep`
//   type a number     (click the middle), Enter; ↑ / ↓ move by 1
Rectangle {
    id: s
    property int value: 0
    property int from: 0
    property int to: 999
    property int step: 1
    property int holdStep: 1
    property int fineBelow: 0
    property string suffix: ""      // e.g. "min", shown after the number when not typing
    property string label: ""       // what it sets ("Focus length"): its spoken name
    signal valueModified()

    function set(v) {
        v = Math.max(s.from, Math.min(s.to, v))
        if (v === s.value) return
        s.value = v
        s.valueModified()
    }
    function up() {
        if (s.step <= 1 || s.value < s.fineBelow) set(s.value + 1)
        else set(Math.floor(s.value / s.step) * s.step + s.step)
    }
    function down() {
        if (s.step <= 1 || s.value <= s.fineBelow) set(s.value - 1)
        else set(Math.ceil(s.value / s.step) * s.step - s.step)
    }

    implicitWidth: 120
    implicitHeight: 32
    radius: height / 2
    color: Theme.bg
    border.color: input.activeFocus ? Theme.accent : Theme.line
    border.width: 1
    activeFocusOnTab: false

    RowLayout {
        anchors.fill: parent
        spacing: 0
        Rectangle {
            Layout.preferredWidth: 32
            Layout.fillHeight: true
            radius: height / 2
            color: minus.pressed ? Theme.faint : minus.containsMouse ? Theme.hover : "transparent"
            opacity: s.value > s.from ? 1 : 0.4
            Label { anchors.centerIn: parent; text: "−"; font.pixelSize: 16; color: Theme.text }
            Accessible.role: Accessible.Button
            Accessible.name: s.label !== "" ? "Less " + s.label : "Less"
            Accessible.onPressAction: s.down()
            MouseArea {
                id: minus
                anchors.fill: parent
                hoverEnabled: true
                onClicked: s.down()
                pressAndHoldInterval: 400
                onPressAndHold: holdMinus.start()
                onReleased: holdMinus.stop()
                onCanceled: holdMinus.stop()
                Timer { id: holdMinus; interval: 120; repeat: true; onTriggered: s.set(s.value - s.holdStep) }
            }
        }
        TextInput {
            id: input
            Layout.fillWidth: true
            horizontalAlignment: TextInput.AlignHCenter
            font.pixelSize: 13
            color: Theme.text
            selectByMouse: true
            activeFocusOnTab: true
            Accessible.name: s.label !== "" ? s.label : "Number"
            validator: IntValidator { bottom: s.from; top: s.to }
            text: s.value + (activeFocus || s.suffix === "" ? "" : " " + s.suffix)
            function shown() { return s.value + (activeFocus || s.suffix === "" ? "" : " " + s.suffix) }
            // Left without a usable number (blank, or Esc): go back to showing the value.
            onActiveFocusChanged: activeFocus ? selectAll() : (text = Qt.binding(shown))
            onEditingFinished: {
                const v = parseInt(text)
                if (!isNaN(v)) s.set(v)
                text = Qt.binding(shown)
                focus = false
            }
            Keys.onEscapePressed: focus = false
            Keys.onUpPressed: s.set(s.value + 1)
            Keys.onDownPressed: s.set(s.value - 1)
        }
        Rectangle {
            Layout.preferredWidth: 32
            Layout.fillHeight: true
            radius: height / 2
            color: plus.pressed ? Theme.faint : plus.containsMouse ? Theme.hover : "transparent"
            opacity: s.value < s.to ? 1 : 0.4
            Label { anchors.centerIn: parent; text: "+"; font.pixelSize: 16; color: Theme.text }
            Accessible.role: Accessible.Button
            Accessible.name: s.label !== "" ? "More " + s.label : "More"
            Accessible.onPressAction: s.up()
            MouseArea {
                id: plus
                anchors.fill: parent
                hoverEnabled: true
                onClicked: s.up()
                pressAndHoldInterval: 400
                onPressAndHold: holdPlus.start()
                onReleased: holdPlus.stop()
                onCanceled: holdPlus.stop()
                Timer { id: holdPlus; interval: 120; repeat: true; onTriggered: s.set(s.value + s.holdStep) }
            }
        }
    }
}
