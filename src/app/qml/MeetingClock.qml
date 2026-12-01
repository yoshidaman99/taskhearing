pragma Singleton
import QtQuick

// The one clock every meeting badge reads (top bar, Meetings, the Now card, the mini clock), so
// they all show the same elapsed time. It ticks only while a meeting is recording.
QtObject {
    id: clock
    property real nowMs: Date.now()
    property bool running: false          // MeetingBadge sets it from app.runningMeeting

    readonly property Timer ticker: Timer {
        interval: 1000
        repeat: true
        running: clock.running
        triggeredOnStart: true
        onTriggered: clock.nowMs = Date.now()
    }
}
