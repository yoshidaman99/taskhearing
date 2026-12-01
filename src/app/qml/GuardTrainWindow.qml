import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import TaskHearing

// "Train it": full screen. Look at five dots in turn (the screen corners and the middle), then
// look away until the chime. The app fits your own looking / away model from those moments.
Window {
    id: w
    objectName: "guardTrainWindow"
    flags: Qt.Window | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
    color: Theme.bg
    title: "Train the focus guard"

    property int stage: 0          // 0 intro, 1 dots, 2 look away, 3 result, 4 failed
    property int dot: 0
    property string note: ""
    property bool ok: false
    readonly property var dots: [Qt.point(0.5, 0.5), Qt.point(0.08, 0.1), Qt.point(0.92, 0.1), Qt.point(0.92, 0.88), Qt.point(0.08, 0.88)]

    function begin() {
        stage = 0; dot = 0; note = ""
        showFullScreen()
        raise(); requestActivate()
        app.guardTrainStart()
    }
    function cancel() {
        dotTimer.stop(); awayTimer.stop(); settle.stop()
        if (stage === 1 || stage === 2 || stage === 0) app.guardTrainCancel()
        close()
    }
    function startDots() { stage = 1; dot = 0; app.guardTrainPhase(""); settle.restart(); dotTimer.restart() }

    onClosing: if (stage < 3) app.guardTrainCancel()

    Shortcut { sequence: "Esc"; onActivated: w.cancel() }
    Connections {
        target: app
        function onGuardTrainFailed(error) { w.note = error; w.stage = 4; dotTimer.stop(); awayTimer.stop() }
    }

    // Each dot: 0.6 s to settle your eyes, then 2 s of samples.
    Timer { id: settle; interval: 600; onTriggered: app.guardTrainPhase(w.stage === 1 ? "look" : "away") }
    Timer {
        id: dotTimer
        interval: 2600
        repeat: true
        onTriggered: {
            app.guardTrainPhase("")
            if (w.dot < w.dots.length - 1) { w.dot += 1; settle.restart(); return }
            stop()
            w.stage = 2
            settle.interval = 1500
            settle.restart()
            awayTimer.restart()
        }
    }
    Timer {
        id: awayTimer
        interval: 8000
        onTriggered: {
            app.guardTrainPhase("")
            app.playChime()
            settle.interval = 600
            const r = app.guardTrainFinish()
            w.ok = r.ok
            w.note = r.note
            w.stage = 3
        }
    }

    // The dot to look at.
    Rectangle {
        visible: w.stage === 1
        width: 34; height: 34; radius: 17
        color: Theme.primary
        x: w.width * w.dots[w.dot].x - width / 2
        y: w.height * w.dots[w.dot].y - height / 2
        Behavior on x { enabled: !app.reduceMotion; NumberAnimation { duration: 350; easing.type: Easing.InOutCubic } }
        Behavior on y { enabled: !app.reduceMotion; NumberAnimation { duration: 350; easing.type: Easing.InOutCubic } }
        Rectangle { anchors.centerIn: parent; width: 8; height: 8; radius: 4; color: Theme.onColor }
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(560, w.width - 80)
        spacing: 14
        visible: w.stage !== 1

        Label {
            Layout.fillWidth: true
            text: w.stage === 0 ? "Train the focus guard"
                  : w.stage === 2 ? "Now look away from the screen"
                  : w.stage === 3 ? (w.ok ? "Trained" : "Let's try that again")
                  : "The camera didn't start"
            font.pixelSize: 28
            font.weight: Font.DemiBold
            color: w.stage === 2 ? Theme.primary : Theme.text
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }
        Label {
            Layout.fillWidth: true
            text: w.stage === 0 ? "Sit the way you usually work. A dot moves to each corner of the screen and the middle: look at it until it moves. Then you'll be asked to look away until you hear a chime. It takes about 20 seconds; the pictures are never saved."
                  : w.stage === 2 ? "At your phone, the desk, out of the window: anywhere but the screen. Keep looking away until you hear the chime."
                  : w.note
            font.pixelSize: 16
            color: Theme.muted
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            visible: w.stage === 0
            text: !app.guard.active ? "Starting the camera…" : app.guard.face ? "The camera sees you." : "The camera can't see your face yet. Move into view."
            color: app.guard.face ? Theme.accent : Theme.amber
            font.pixelSize: 14
        }
        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            spacing: 10
            visible: w.stage !== 2
            SmallButton { text: w.stage === 3 && w.ok ? "Done" : "Cancel"; onClicked: w.stage === 3 ? w.close() : w.cancel() }
            SmallButton {
                visible: w.stage === 0
                text: "Start"
                primary: true
                large: true
                enabled: !!app.guard.active
                onClicked: w.startDots()
            }
            SmallButton {
                visible: w.stage === 3 && !w.ok || w.stage === 4
                text: "Try again"
                primary: true
                onClicked: w.begin()
            }
        }
    }

    Label {
        visible: w.stage === 1
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 40
        text: "Look at the dot (" + (w.dot + 1) + " of 5). Esc stops."
        color: Theme.muted
        font.pixelSize: 14
    }
}
