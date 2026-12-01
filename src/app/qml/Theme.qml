pragma Singleton
import QtQuick

// One place for colours and sizes. Palette: SW 340 (Sanzo Wada) Peach Red · Sea Green · Neutral
// Gray · Black on white. Each colour has one meaning:
//   peach red  = the main action and the Focus timer (primary buttons, page titles, where you
//                are in the menu, the Focus ring on Today, the mini clock and the Now card)
//   sea green  = selected things, keyboard focus rings, you ("Me")
//   neutral    = other people ("Them"), quiet text
//   amber      = needs you soon (alarms, waiting in the Inbox, not set up yet, over the
//                estimate, a break or overtime)        deep red = overdue / urgent / delete
// The Now card is black so it sits quietly over any program; the mini clock is the light face.
// Corners: radiusS (small items), radius (cards, fields), radiusL (floating windows, dialogs);
// pills and dots use height / 2.
QtObject {
    // page
    readonly property color bg: "#ffffff"
    readonly property color panel: "#fbf3f1"        // cards and inputs (palette surface)
    readonly property color text: "#111314"
    readonly property color muted: "#595a5b"
    readonly property color heading: "#f15a30"
    readonly property color link: "#ce3b15"
    readonly property color hover: "#f4e8e5"        // pointer over a button or row
    readonly property color faint: "#ddd6d4"        // pressed, quiet chips
    readonly property color line: "#ccc6c5"
    readonly property color fieldLine: "#8e8583"   // input borders (3:1 on white and panel)

    // sidebar (palette menu)
    readonly property color side: "#fbf3f1"
    readonly property color sideText: "#111314"
    readonly property color sideMuted: "#6f7071"
    readonly property color sideHover: "#ddd6d4"
    readonly property color sideLine: "#ccc6c5"
    readonly property color sideActive: "#f9d7ce"
    readonly property color sideActiveText: "#bc2a04"

    // the main action: peach red with black text, darker with white text when pressed or hovered
    readonly property color primary: "#f15a30"
    readonly property color primaryInk: "#111111"
    readonly property color primaryHover: "#c93610"
    readonly property color primaryHoverInk: "#ffffff"

    // act / focus: sea green
    readonly property color accent: "#007464"
    readonly property color accentInk: "#ffffff"
    readonly property color accentSoft: "#d9f1ec"
    readonly property color accentBright: "#00b49b"  // on black (the Now card's ring and next step)

    readonly property color amber: "#965800"
    readonly property color amberSoft: "#fbecd4"
    readonly property color red: "#a31e00"
    readonly property color redHover: "#7d1700"
    readonly property color redSoft: "#f9d7ce"
    // a meeting is recording (the dot and badge on the top bar, Meetings, the Now card, the mini clock)
    readonly property color live: "#c4280b"
    readonly property color liveSoft: "#fde8e2"

    // who spoke
    readonly property color me: "#007464"
    readonly property color meSoft: "#d9f1ec"
    readonly property color them: "#3f4448"
    readonly property color themSoft: "#e6e4e3"

    // black floating windows
    readonly property color ink: "#111314"
    readonly property color inkRaised: "#1e2123"     // buttons on black
    readonly property color inkLine: "#2e3234"
    readonly property color inkText: "#ffffff"
    readonly property color inkMuted: "#b6bfc1"      // palette neutral gray
    readonly property color amberBright: "#f2a93b"   // break / overtime on black (the Now card)
    readonly property color warmText: "#f7a589"      // "Team sync in 8 min" on black
    readonly property color neutral: "#b6bfc1"       // palette Neutral Gray: days outside the month

    readonly property color scrim: "#801f1512"
    readonly property color snack: "#111314"

    readonly property string font: "Segoe UI"
    // Windows' icon font (Segoe Fluent Icons on Windows 11, Segoe MDL2 Assets on 10). See Icon.qml.
    readonly property string iconFont: Qt.fontFamilies().indexOf("Segoe Fluent Icons") >= 0 ? "Segoe Fluent Icons" : "Segoe MDL2 Assets"
    readonly property int radiusS: 6
    readonly property int radius: 8
    readonly property int radiusL: 14
    readonly property color onColor: "#ffffff"      // text on a coloured fill (red, green, black)
    readonly property int pad: 16
}
