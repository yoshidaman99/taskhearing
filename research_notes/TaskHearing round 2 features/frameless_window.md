# Frameless Qt 6.8 (QML, Windows 11) main window with an all-white custom title area that keeps native behaviour

Scope: Qt 6.8.3 MSVC, C++20, QQuickWindow / QML, Windows 11. Goal: no native title bar, but keep Snap Layouts on the maximize button, Aero snap, resize borders, the DWM shadow, rounded corners, double-click to maximize and drag to move.

## Approach A: keep WS_CAPTION/WS_THICKFRAME, handle WM_NCCALCSIZE + WM_NCHITTEST (+ DWM margins)

### Takeaway
This is the only approach that keeps every native behaviour (Snap Layouts, Aero snap, shadow, Win11 rounded corners, system menu). The window keeps its normal overlapped styles. WM_NCCALCSIZE (wParam TRUE) returns 0 so the client area covers the whole window, with the top inset re-added only when maximized. WM_NCHITTEST returns HTCAPTION, HTTOP/HTLEFT/... and HTMAXBUTTON (== HTZOOM, value 9). The pitfalls are the maximized overflow (the window is larger than the work area by the resize-border thickness), the auto-hide taskbar, Qt overwriting styles set in a constructor, and the fact that Qt's `nativeEvent` does not see every non-client message.

### Cited Findings
- Microsoft's official recipe: "To remove the standard window frame, you must handle the WM_NCCALCSIZE message, specifically when its wParam value is TRUE and the return value is 0." The change only shows on the next resize, so force it with `SetWindowPos(..., SWP_FRAMECHANGED)` right after creation. — [MS Learn: Custom Window Frame Using DWM](https://learn.microsoft.com/en-us/windows/win32/dwm/customframe)
- Same page: extend the frame with `DwmExtendFrameIntoClientArea` in WM_ACTIVATE rather than WM_CREATE, so the extension is right both at the default size and when maximized. Caption-button hit testing should go through `DwmDefWindowProc` first. Resizing and moving need your own WM_NCHITTEST logic (the sample `HitTestNCA` returns a 3x3 table of HTTOPLEFT/HTTOP/HTCAPTION/HTTOPRIGHT/HTLEFT/HTRIGHT/HTBOTTOM*). — [MS Learn: Custom Window Frame Using DWM](https://learn.microsoft.com/en-us/windows/win32/dwm/customframe)
- Snap Layouts: "For Win32 apps, make sure you are responding appropriately to WM_NCHITTEST (with a return value of HTMAXBUTTON for the maximize/restore button)." The sample maps the screen point to client coordinates and returns HTMAXBUTTON if it is inside the button rectangle. Also, the minimum window width should be 500 epx or less (330 epx or less recommended), or the window shows the flyout but won't snap into the zones. — [MS Learn: Support snap layouts for desktop apps on Windows 11](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/ui/apply-snap-layout-menu)
- HTMAXBUTTON has value 9. When custom frames keep standard caption buttons, WM_NCHITTEST should first go to DwmDefWindowProc. — [MS Learn: WM_NCHITTEST](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-nchittest) (via search summary)
- Symptom when HTMAXBUTTON is not returned: the custom button gets no snap-layout flyout. A Microsoft Q&A user reports no highlighting and no click reaction when it is returned without further handling. — [MS Q&A: Customized title bar is not supporting window 11 split screen features](https://learn.microsoft.com/en-us/answers/questions/571064/customized-title-bar-is-not-supporting-window-11-s) (search summary)
- QWindowKit's production code (Apache-2.0) is the best reference:
  - It maps the Maximize system button to `HTZOOM` (same value as HTMAXBUTTON), and keeps a 2px resize band (`kBorderSize`) around the buttons when the window is not maximized, so the top edge still resizes above the caption buttons.
  - It **subclasses the HWND** (`SetWindowLongPtrW(hWnd, GWLP_WNDPROC, QWKHookedWndProc)`) instead of relying only on Qt's native event filter, because, in its code comments, Qt filters non-input messages before the dispatcher sees them, so non-client messages never reach the filter.
  - WM_NCCALCSIZE is forwarded to Qt's original WndProc first. QWK then edits the result in a `QAbstractNativeEventFilter` (`WindowsNativeEventFilter`) so Qt's own bookkeeping of the frame margins stays consistent.
  - DWM margins: `MARGINS{65536,0,0,0}` when extending. When the system border is disabled, it uses an `extra-margins` default of `QMargins(1,1,1,1)` so the window keeps its shadow.
  - Source: [QWindowKit win32windowcontext.cpp](https://raw.githubusercontent.com/stdware/qwindowkit/main/src/core/contexts/win32windowcontext.cpp)
- QWindowKit `nonClientCalcSizeHandler` details:
  - It restores the original top (`clientRect->top = originalTop;`), so there is no native caption.
  - When maximized and not fullscreen it adds `getResizeBorderThickness(hWnd)` to top (and, without the system border, also trims left, right and bottom). Its comment: "When a window is maximized, its size is actually a little bit more than the monitor's work area."
  - With an auto-hide taskbar (`SHAppBarMessage(ABM_GETSTATE)` & `ABS_AUTOHIDE`, then `ABM_GETAUTOHIDEBAREX` per edge) it leaves a `kAutoHideTaskBarThickness` (2 px) strip on that edge so the taskbar can still be revealed.
  - It returns 0, not WVR_REDRAW: "Do not return WVR_REDRAW otherwise child HWNDs will be mispositioned."
  - Source: [QWindowKit win32windowcontext.cpp, second half](https://raw.githubusercontent.com/stdware/qwindowkit/main/src/core/contexts/win32windowcontext.cpp)
- An older approach is to keep WS_THICKFRAME/WS_SYSMENU/WS_MAXIMIZEBOX/WS_MINIMIZEBOX and paint the caption yourself. Its author warns that on Windows 10, calling `DwmExtendFrameIntoClientArea` can give "ugly white borders". On Win10 the top border is faked by darkening the top pixel (active vs inactive colour). — [Kubyshkin: Win32 custom title bar](https://kubyshkin.name/posts/win32-window-custom-title-bar-caption/) (code: [grassator/win32-window-custom-titlebar](https://github.com/grassator/win32-window-custom-titlebar))
- Qt 6.8 regression report: native frameless code (SetWindowLong + DwmExtendFrameIntoClientArea in the main window constructor) worked on Qt 5.15. On Qt 6.8.1 it lost Aero Snap, resizing, double-click maximize and the rounded corners and shadow. Delaying the calls with `QTimer::singleShot` (or doing them in `showEvent`) restored them. The suspicion is that Qt overwrites styles set before the platform window is shown. — [Qt Forum: frameless window not working with Qt 6.8](https://forum.qt.io/topic/161229/frameless-window-not-working-with-qt-6-8)
- Maximized-overflow bugs in Qt 6 with WM_NCCALCSIZE:
  - Qt 6.6.1 user: when maximized, the right and bottom edges extend past the drawable area. — [Qt Forum post 783888](https://forum.qt.io/post/783888)
  - QTBUG-120196 (Qt::FramelessWindowHint + WS_THICKFRAME + WM_NCCALCSIZE painting the wrong region when maximized) is marked Fixed. — [QTBUG-120196](https://bugreports.qt.io/browse/QTBUG-120196) (from search snippet; the Jira page itself would not load)
  - QTBUG-123399 (frame-margin changes on maximize/restore when WM_NCCALCSIZE returns 0) was reported resolved in 6.6.2. — [QTBUG-123399](https://bugreports.qt.io/browse/QTBUG-123399) (search snippet)
  - QTBUG-120973: a maximized frameless QML window on a vertical taskbar sits behind the taskbar, with a gap at the opposite edge. — [QTBUG-120973](https://bugreports.qt.io/browse/QTBUG-120973) (search snippet)
- VLC's Qt client-side-decoration fix for a cut-off maximized window cites FramelessHelper's Win32 code. — [VLC MR 467](https://code.videolan.org/videolan/vlc/-/merge_requests/467)

### Inferences
Concrete recipe for a hand-rolled version, built from the MS docs and QWK's code. I have not compiled or tested it.

1. **Window flags in QML/C++**: do **not** set `Qt::FramelessWindowHint` (it makes the window WS_POPUP-like and loses the shadow and snap). Keep the normal `Qt::Window` flags. Call `QQuickWindow::setDefaultAlphaBuffer(false)`; an opaque white window is fine.
2. **Install after the platform window exists**: after `engine.load()`, take the `QQuickWindow*` and call `win->winId()` (this forces creation). Then install the hook either before `show()` or from a queued call / `showEvent`, because the Qt 6.8 forum report shows that styles set too early get overwritten.
3. **Hook the WndProc** (QWK's approach; recommended over `nativeEvent` for WM_NCHITTEST/WM_NCMOUSE*):
   ```cpp
   static WNDPROC g_qtProc = nullptr;
   static LRESULT CALLBACK HookProc(HWND h, UINT m, WPARAM w, LPARAM l) {
       LRESULT r = 0;
       if (DwmDefWindowProc(h, m, w, l, &r)) return r;           // per MS custom-frame doc
       switch (m) {
       case WM_NCCALCSIZE: if (w) {
           auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(l);
           const RECT orig = p->rgrc[0];
           CallWindowProcW(g_qtProc, h, m, w, l);                  // let Qt/DefWindowProc apply the frame
           p->rgrc[0].top = orig.top;                               // remove caption + top border
           if (IsZoomed(h)) {                                       // maximized overflow fix
               UINT dpi = GetDpiForWindow(h);
               int f = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi)
                     + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
               p->rgrc[0].top += f;
               // + auto-hide taskbar: leave 2px on the taskbar edge (ABM_GETAUTOHIDEBAREX)
           }
           return 0; }                                              // not WVR_REDRAW
           break;
       case WM_NCHITTEST: return HitTest(h, l);                     // see below
       }
       return CallWindowProcW(g_qtProc, h, m, w, l);
   }
   // install: g_qtProc = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)HookProc);
   // then:    SetWindowPos(hwnd, nullptr, 0,0,0,0, SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
   //          MARGINS m{0,0,1,0}; DwmExtendFrameIntoClientArea(hwnd, &m);  // keep shadow (QWK uses 1px / {65536,0,0,0})
   ```
   Left, right and bottom stay native, so Win11 draws the resize band outside the visible window (an invisible 7-8 px DWM area). That keeps resizing, the shadow and the rounded corners. Only the top resize band must be hit-tested by hand (the first ~4-8 px of the title bar return HTTOP when not maximized).
   - The `SM_CYSIZEFRAME + SM_CXPADDEDBORDER` formula is the common one, but I took the exact name of QWK's `getResizeBorderThickness` from its comment, not the function body.
4. **HitTest(h, l)**: convert the point with `ScreenToClient`, then to Qt logical coordinates by dividing by `win->devicePixelRatio()`. Then:
   - top `resizeBand` px and not maximized → HTTOP (HTTOPLEFT/HTTOPRIGHT in the corners)
   - inside the QML max-button rect → HTMAXBUTTON
   - inside the title-bar rect and not over an interactive QML item (min and close buttons, search field, tabs) → HTCAPTION
   - everything else → HTCLIENT

   HTCAPTION gives drag-to-move, Aero snap on drag, double-click to maximize, and the right-click system menu, all from DefWindowProc. Keep the min and close buttons as HTCLIENT, which is simpler because QML gets normal mouse events. Only the maximize button needs the non-client treatment.
5. **Exposing rects from QML**: give each interactive title-bar item a C++-registered rect, for example a `TitleBarHelper` QML singleton or attached object. Update it on `x/y/width/height` changes through `item.mapToItem(null, 0, 0, w, h)`. Read it in HitTest under a mutex or atomic, since WndProc runs on the GUI thread just like QML, so a plain member is fine.
6. **Multi-monitor/DPI**: use `GetDpiForWindow` + `GetSystemMetricsForDpi` (not `GetSystemMetrics`), because the window can move between monitors with different scales. Qt 6 is per-monitor-v2 DPI aware by default. Hit-test math must convert physical to logical with the window's current `devicePixelRatio()`.

### Gaps
- The exact QTBUG-120196 fix version, and whether the 6.8.3 code still needs a vertical-taskbar workaround (QTBUG-120973): the Jira pages would not render through fetch.
- I could not confirm whether Qt 6.8's own `QWindowsWindow` already changes its cached frame margins when the app's WM_NCCALCSIZE returns 0 without forwarding first. QWK's choice to forward first suggests that it doesn't, or that the cached margins would be wrong.
- The full body of QWK's `getResizeBorderThickness` was not retrieved.

## Approach B: Qt::FramelessWindowHint + startSystemMove/startSystemResize

### Takeaway
The approach is simple and portable. Drag-to-move (with Aero snap when dragging to the edges) and edge resize work through `QWindow::startSystemMove()` / `startSystemResize(edges)`. You lose the Snap Layouts flyout, because no WM_NCHITTEST returns HTMAXBUTTON. Without native hacks you also lose the DWM shadow and Win11 rounded corners, plus the system menu and native double-click behaviour, which you must reimplement. It is not acceptable for the stated objective.

### Cited Findings
- `startSystemMove()`: "Calling this will start an interactive move operation on the window by platforms that support it." `startSystemResize(Qt::Edges)`: "edges should either be a single edge, or two adjacent edges (a corner)". Both return true if supported. — [Qt 6 QWindow docs](https://doc.qt.io/qt-6/qwindow.html)
- `Qt::FramelessWindowHint`: "Produces a borderless window." — [Qt namespace docs](https://doc.qt.io/qt-6/qt.html)
- Windows only offers Snap Layouts to a window that answers WM_NCHITTEST with HTMAXBUTTON, so front-end (client-area) code alone cannot trigger it. The Tauri write-up's workaround is a transparent native child HWND over the button. — [dev.to: Snap Layouts in a frameless Tauri app](https://dev.to/zbrooklyn/windows-11-snap-layouts-in-a-frameless-tauri-app-the-part-every-guide-gets-wrong-2fjh)
- The Qt 5.15 blog introduced startSystemMove/startSystemResize for client-side decorations. — [Qt blog: Custom client-side window decorations in Qt 5.15](https://www.qt.io/blog/custom-window-decorations)
- With Qt::FramelessWindowHint plus manually added WS_THICKFRAME and a WM_NCCALCSIZE handler (a hybrid), maximized painting bugs were reported in Qt 6.6 (QTBUG-120196). — [QTBUG-120196](https://bugreports.qt.io/browse/QTBUG-120196) (search snippet)

### Inferences
- In QML the B version is: a `DragHandler { target: null; onActiveChanged: if (active) window.startSystemMove() }` on the title bar, eight edge `DragHandler`s / `MouseArea`s calling `startSystemResize(Qt.LeftEdge | Qt.TopEdge)` and so on, plus `onDoubleClicked: window.visibility === Window.Maximized ? window.showNormal() : window.showMaximized()`. Easy, but no Snap Layouts flyout, and no shadow or rounded corners unless you also patch styles natively. At that point you are doing Approach A anyway.
- Hybrid "FramelessWindowHint + add WS_THICKFRAME|WS_CAPTION back" is what many tutorials do. It is fragile in Qt 6 (see the bugs above), so prefer A without FramelessWindowHint, or QWindowKit.

### Gaps
- I found no first-party Qt statement listing exactly what Windows behaviours FramelessWindowHint drops. The list above (shadow, rounded corners, Snap Layouts) is inferred from the WS_POPUP-style behaviour and the cited sources.

## Qt 6.8 specifics: ExpandedClientAreaHint, QWindowKit / framelesshelper, QQuickWindow pitfalls

### Takeaway
`Qt::ExpandedClientAreaHint` and `Qt::NoTitleBarBackgroundHint` were introduced in **Qt 6.9**, so they are not available on 6.8.3. Their Windows behaviour was described as not ready even after 6.9. **QWindowKit (Apache-2.0, free, maintained, Qt Quick support)** is the recommended library and does exactly Approach A, including Snap Layouts. framelesshelper (MIT) is archived and tells users to switch to QWindowKit.

### Cited Findings
- `Qt::ExpandedClientAreaHint`: "Requests that the window's client area is expanded to areas where it might be obscured by, or conflicting with other UI elements, such as the window's titlebar controls…". Introduced in Qt 6.9. `Qt::NoTitleBarBackgroundHint` is also 6.9. — [Qt namespace docs](https://doc.qt.io/qt-6/qt.html)
- Qt 6.9 blog on expanded client areas and safe areas. — [Qt blog: Expanded Client Areas and Safe Areas in Qt 6.9](https://www.qt.io/blog/expanded-client-areas-and-safe-areas-in-qt-6.9)
- A VLC developer said the expanded client area feature "is only available with Qt 6.9, and is not ready now". — [VLC MR 6510](https://code.videolan.org/videolan/vlc/-/merge_requests/6510) / [VLC MR 6586](https://code.videolan.org/videolan/vlc/-/merge_requests/6586) (search snippets)
- Qt 6.10.2 report: `Qt::CustomizeWindowHint` is broken on Windows (Widgets), so window-hint behaviour on Windows has been unstable recently. — [Qt interest list, Feb 2026](https://lists.qt-project.org/pipermail/interest/2026-February/040415.html)
- **QWindowKit basics**:
  - Licence: Apache 2.0. Minimum Qt 5.12, with 5.15.2+ or 6.6.2+ recommended.
  - It "relies on Qt private implementation details".
  - Windows 11 Snap Layout support "when system button roles are configured". Attributes include `mica`, `dark-mode`, `dwm-blur`, `acrylic-material` and `dwm-border-color`.
  - Qt Quick support is **off by default** (`QWINDOWKIT_BUILD_QUICK`).
  - CMake: `find_package(QWindowKit REQUIRED COMPONENTS Quick)`, then link `QWindowKit::Quick`.
  - Source: [QWindowKit GitHub](https://github.com/stdware/qwindowkit)
- **QWindowKit known issues**:
  - Don't switch back to the native frame at runtime, and don't call `setWindowFlags()` after `setup()`.
  - Avoid maximizing a window with a constrained maximum width or height (Qt may report the wrong geometry).
  - Win10 Qt Quick top-border workaround: with D3D11/D3D12 a white line may show at the top. `QT_QPA_DISABLE_REDIRECTION_SURFACE=1` on Qt 6.7+ may fix it (not for OpenGL/Vulkan).
  - Native child widgets need `WA_DontCreateNativeAncestors`.
  - Source: [QWindowKit GitHub](https://github.com/stdware/qwindowkit)
- QWindowKit releases: latest 1.5.0 (18 Jan, marked Latest), with 1.4.0 before it. The release notes don't mention Qt 6.8 or 6.9 explicitly. — [QWindowKit releases](https://github.com/stdware/qwindowkit/releases)
- `QuickWindowAgent` QML API: `Q_INVOKABLE bool setup(QQuickWindow*)`, `setTitleBar(QQuickItem*)`, `setSystemButton(SystemButton, QQuickItem*)`, `setHitTestVisible(QQuickItem*, bool visible = true)`. — [quickwindowagent.h](https://raw.githubusercontent.com/stdware/qwindowkit/main/src/quick/quickwindowagent.h)
- QWindowKit QML example:
  ```qml
  WindowAgent { id: windowAgent }
  Component.onCompleted: { windowAgent.setup(window); windowAgent.setWindowAttribute("dark-mode", true) }
  // on titleBar:
  windowAgent.setTitleBar(titleBar)
  windowAgent.setSystemButton(WindowAgent.Minimize, minButton)
  windowAgent.setSystemButton(WindowAgent.Maximize, maxButton)
  windowAgent.setSystemButton(WindowAgent.Close, closeButton)
  ```
  The max button icon switches on `window.visibility === Window.Maximized`. The close button uses a `#e81123` background when hovered or pressed. — [QWindowKit examples/qml/FramelessWindow.qml](https://raw.githubusercontent.com/stdware/qwindowkit/main/examples/qml/FramelessWindow.qml)
- Setup requires `QWK::registerTypes(&engine)` before loading QML. The docs also call for `QQuickWindow::setDefaultAlphaBuffer(true)`. — [QWindowKit docs (Algolia)](https://docsearch.algolia.com/mcp/docs/repo/stdware/qwindowkit); [QWindowKit wiki](https://github.com/stdware/qwindowkit/wiki)
- framelesshelper: MIT, "archived by the owner on Dec 19, 2023", "THIS REPO IS NO LONGER MAINTAINED", "PLEASE USE THE BRAND NEW QWINDOWKIT INSTEAD!" — [framelesshelper GitHub](https://github.com/wangwenx190/framelesshelper)

### Inferences
- For TaskHearing on Qt 6.8.3 the lowest-risk path is to **vendor QWindowKit 1.5.0 as a CMake subdirectory with `QWINDOWKIT_BUILD_QUICK=ON`**:
  - In main.cpp, call `QWK::registerTypes(&engine)`.
  - In QML: `WindowAgent` with `setup(window)` and `setTitleBar(titleBar)`, then `setSystemButton` for min, max and close. Use `setHitTestVisible(item)` for any interactive item placed in the title bar (search box, tabs, menu button) so it gets clicks instead of HTCAPTION.
  - Do not set `flags: Qt.FramelessWindowHint` yourself. QWK manages the frame, and the docs warn against `setWindowFlags` after `setup()`.
  - It is Apache-2.0, so attribution and a NOTICE are needed in the installer's third-party licences.
- Because QWK uses Qt private APIs, pin the exact QWK commit against Qt 6.8.3 and rebuild if Qt is upgraded.
- An all-white title area is just a white `Rectangle` in QML. Win11 still draws the 1px DWM border and the shadow around it. Use QWK's `dwm-border-color` attribute or `DwmSetWindowAttribute(DWMWA_BORDER_COLOR)` if the grey border clashes. Note: `DWMWA_BORDER_COLOR` is Win11-only; it is from Win32 knowledge, not a fetched source.
- The `setDefaultAlphaBuffer(true)` requirement in QWK docs may only matter for Mica/acrylic. For a solid white window, test both settings, because an alpha buffer costs some GPU work.

### Gaps
- No source explicitly confirms "QWindowKit 1.5.0 is tested on Qt 6.8.3". This needs a build test.
- The exact year of QWK 1.5.0 was not shown on the releases page (likely Jan 2026, given 1.4.0 in May).

## Making HTMAXBUTTON work with a QML-drawn maximize button (hover/press)

### Takeaway
Once WM_NCHITTEST returns HTMAXBUTTON, Windows treats the button area as non-client. Qt then receives WM_NCMOUSEMOVE / WM_NCLBUTTONDOWN / WM_NCLBUTTONUP / WM_NCMOUSELEAVE instead of client mouse messages, so the QML button never sees hover or press. You must translate them back. QWindowKit does this for you through `setSystemButton(WindowAgent.Maximize, maxButton)`. A hand-rolled hook must do the following:
- On WM_NCMOUSEMOVE over the button: call DefWindowProc (that keeps the Snap flyout timer), then post a synthetic WM_MOUSEMOVE with client coordinates.
- On WM_NCLBUTTONDOWN/UP: swallow the message (do not let DefWindowProc run its own maximize tracking loop) and post WM_LBUTTONDOWN/UP, or set QML state directly.
- On WM_NCMOUSELEAVE: clear hover, and filter spurious WM_MOUSELEAVE.

### Cited Findings
- QWindowKit: for `WM_NCMOUSEMOVE` over a chrome button it calls `DefWindowProcW`, then `emulateClientAreaMessage()` posts `WM_MOUSEMOVE` / `WM_LBUTTONDOWN` etc. with client coordinates. A tag in `wParam` (`kMessageTag`) separates its own synthetic `WM_MOUSELEAVE` from Qt's, and superfluous `WM_MOUSELEAVE`s are filtered so Qt doesn't drop hover state on the buttons. — [QWindowKit win32windowcontext.cpp](https://raw.githubusercontent.com/stdware/qwindowkit/main/src/core/contexts/win32windowcontext.cpp)
- PyQt-Frameless-Window's documented implementation:
  - Hover: in `WM_NCHITTEST`, if the cursor is over the max button, set the button state to HOVER and return HTMAXBUTTON.
  - Leave: on `WM_NCMOUSELEAVE` (0x2A2) / `WM_MOUSELEAVE`, reset to NORMAL.
  - Press: on `WM_NCLBUTTONDOWN` / `WM_NCLBUTTONDBLCLK`, send a synthetic `QMouseEvent(MouseButtonPress)` to the button and return handled (result 0) so Windows doesn't process it.
  - Release: on `WM_NCLBUTTONUP` / `WM_NCRBUTTONUP`, send `MouseButtonRelease` to complete the click.
  - It locates the button relative to the window's top-left rather than with raw `childAt(x,y)`, because a maximized frameless window can be larger than the screen.
  - Snap layout is opt-in because users may restyle the button.
  - Source: [PyQt-Frameless-Window: Snap layout](https://pyqt-frameless-window.readthedocs.io/en/latest/snap-layout.html)
- tauri-plugin-snap-layout subclasses the window, returns HTMAXBUTTON over the button area, and also handles WM_NCLBUTTONDOWN/WM_NCLBUTTONUP for that code. — [tauri-plugin-snap-layout snap.rs](https://docs.rs/crate/tauri-plugin-snap-layout/1.0.7/source/src/snap.rs) (search summary)
- If hover still works but the flyout never appears, the window never received the mouse messages (the hit test happened on a child HWND). — [dev.to Tauri article](https://dev.to/zbrooklyn/windows-11-snap-layouts-in-a-frameless-tauri-app-the-part-every-guide-gets-wrong-2fjh)
- Mozilla fixed the same thing for Firefox's drawn-in title bar (bugs 1718629 / 1729744). — [Bugzilla 1718629](https://bugzilla.mozilla.org/show_bug.cgi?id=1718629)

### Inferences
- **Simplest QML-side design for a hand-rolled hook**:
  - Don't rely on QML `hovered`/`pressed` for the max button. Expose `Q_PROPERTY(bool maxHovered)` / `maxPressed` on a C++ `TitleBarHelper`, set from the hook (NCMOUSEMOVE: hovered=true; NCMOUSELEAVE: hovered=false; NCLBUTTONDOWN: pressed=true, return 0; NCLBUTTONUP: if pressed and still over the button, toggle maximize; pressed=false; return 0).
  - Bind the QML button's background to these properties.
  - Trigger maximize from C++ with `ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE)`, or emit a signal to QML.
  - This avoids synthetic-message ordering problems with Qt's mouse grabbing.
- Also handle WM_NCLBUTTONDBLCLK over HTMAXBUTTON (swallow it), or a quick double click may maximize twice.
- Without the mouse-leave filtering QWK does, a synthetic WM_MOUSEMOVE followed by Windows' own WM_MOUSELEAVE makes Qt drop the hover state when moving between the client area and the max button. That is why the C++-property approach is more robust than posting synthetic client messages.
- Keep min and close buttons as HTCLIENT (ordinary QML Buttons). Only the maximize button needs HTMAXBUTTON for Snap Layouts.

### Gaps
- No source gives a complete, tested Qt-Quick-only (no QWK) code sample for the hover/press emulation. The C++-property design above is inference.
- It is not documented whether `QQuickWindow` keeps a mouse grab across a swallowed WM_NCLBUTTONDOWN. This needs testing.
