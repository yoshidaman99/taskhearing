#pragma once
// The main window without Windows' title bar: the page runs to the top edge and draws its own
// minimize / maximize / close (Main.qml, objectName "captionButtons"). Windows still sees a normal
// resizable window, so the shadow, rounded corners, resizing from every edge, Aero Snap, and the
// Snap Layouts flyout on the maximize button keep working.
//
// Drag areas are the QML items named "titleBar" (and any item named "dragArea"): pressing on
// them where no control is moves the window, and a double click maximizes. The maximize button is
// the item named "maxButton"; the window's maxHover / maxPressed properties tell it how to look.

class QQuickWindow;

void make_frameless(QQuickWindow* win);
