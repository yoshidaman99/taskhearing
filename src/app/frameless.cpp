#include "frameless.h"

#include <windows.h>
#include <windowsx.h>

#include <QAbstractNativeEventFilter>
#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtGui/qpa/qplatformwindow_p.h>

namespace {

int dpi_of(HWND h) {
    const UINT d = GetDpiForWindow(h);
    return d ? static_cast<int>(d) : 96;
}
// The resize frame above the caption, in physical pixels.
int frame_y(HWND h) {
    const int d = dpi_of(h);
    return GetSystemMetricsForDpi(SM_CYSIZEFRAME, d) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, d);
}
int caption_y(HWND h) { return GetSystemMetricsForDpi(SM_CYCAPTION, dpi_of(h)); }

// Grow the client area over the title bar and the frame above it (the top edge then resizes
// through WM_NCHITTEST). The margins stay the same when maximized (changing them would make Qt
// shrink the window on every restore); instead the page is pushed down by the frame Windows hides
// off screen, through the window's maxInset property.
void apply_margins(QQuickWindow* win) {
    if (!win->handle()) return;
    auto* ni = win->nativeInterface<QNativeInterface::Private::QWindowsWindow>();
    if (!ni) return;
    const HWND h = reinterpret_cast<HWND>(win->winId());
    const QMargins m(0, -(caption_y(h) + frame_y(h)), 0, 0);
    if (ni->customMargins() != m) ni->setCustomMargins(m);
    const qreal inset = IsZoomed(h) ? frame_y(h) / win->devicePixelRatio() : 0.0;
    if (win->property("maxInset").toReal() != inset) win->setProperty("maxInset", inset);
}

void collect(QQuickItem* it, QList<QQuickItem*>& out) {
    for (QQuickItem* c : it->childItems()) {
        if (!c->isVisible()) continue;
        const QString n = c->objectName();
        if (n == "titleBar" || n == "dragArea" || n == "maxButton") out.push_back(c);
        collect(c, out);
    }
}

// Does any item from the deepest one under `p` up to `stop` take mouse input (a button, a field,
// anything with a handler)? Then the press belongs to the page, not to the window drag.
bool interactive_at(QQuickItem* item, QPointF p, QQuickItem* stop) {
    for (QQuickItem* cur = item; cur;) {
        QQuickItem* next = nullptr;
        const auto kids = cur->childItems();
        for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
            QQuickItem* c = *it;
            if (!c->isVisible() || c->opacity() <= 0) continue;   // a disabled button is still not drag space
            if (c->contains(c->mapFromItem(stop, p))) {
                next = c;
                break;
            }
        }
        if (!next) break;
        // Text (labels) only takes presses for links; everything else that takes a press is a control.
        if (next->acceptedMouseButtons() != Qt::NoButton && !next->inherits("QQuickText")) return true;
        cur = next;
    }
    return false;
}

bool inside(QQuickItem* it, QPointF scenePt) {
    return it && it->isVisible() && it->contains(it->mapFromScene(scenePt));
}

class Frameless : public QAbstractNativeEventFilter {
public:
    explicit Frameless(QQuickWindow* w) : win_(w) {}

    bool nativeEventFilter(const QByteArray& type, void* message, qintptr* result) override {
        if (type != "windows_generic_MSG") return false;
        MSG* m = static_cast<MSG*>(message);
        if (!win_->handle() || m->hwnd != reinterpret_cast<HWND>(win_->winId())) return false;
        switch (m->message) {
        case WM_NCHITTEST: return hit_test(m, result);
        case WM_NCMOUSEMOVE:
            set_hover(m->wParam == HTMAXBUTTON);
            if (m->wParam == HTMAXBUTTON) {
                TRACKMOUSEEVENT t{sizeof t, TME_LEAVE | TME_NONCLIENT, m->hwnd, 0};
                TrackMouseEvent(&t);
            }
            return false;
        case WM_NCMOUSELEAVE:
            set_hover(false);
            set_pressed(false);
            return false;
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONDBLCLK:
            if (m->wParam != HTMAXBUTTON) return false;
            set_pressed(true);   // ours: DefWindowProc would draw an old-style button
            *result = 0;
            return true;
        case WM_NCLBUTTONUP:
            if (m->wParam != HTMAXBUTTON) return false;
            if (win_->property("maxPressed").toBool()) ShowWindow(m->hwnd, IsZoomed(m->hwnd) ? SW_RESTORE : SW_MAXIMIZE);
            set_pressed(false);
            *result = 0;
            return true;
        case WM_SIZE:
        case WM_DPICHANGED:
            QMetaObject::invokeMethod(win_, [w = win_] { apply_margins(w); }, Qt::QueuedConnection);
            return false;
        default: return false;
        }
    }

private:
    void set_hover(bool on) {
        if (win_->property("maxHover").toBool() != on) win_->setProperty("maxHover", on);
    }
    void set_pressed(bool on) {
        if (win_->property("maxPressed").toBool() != on) win_->setProperty("maxPressed", on);
    }

    bool hit_test(MSG* m, qintptr* result) {
        POINT pt{GET_X_LPARAM(m->lParam), GET_Y_LPARAM(m->lParam)};
        ScreenToClient(m->hwnd, &pt);
        RECT rc;
        GetClientRect(m->hwnd, &rc);
        if (pt.x < rc.left || pt.y < rc.top || pt.x >= rc.right || pt.y >= rc.bottom) return false;   // the side frames
        // The top edge resizes (the frame that used to be above the title bar).
        if (!IsZoomed(m->hwnd)) {
            const int band = std::max(4, frame_y(m->hwnd) - 2);
            if (pt.y < band) {
                const int corner = band * 2;
                *result = pt.x < corner ? HTTOPLEFT : pt.x >= rc.right - corner ? HTTOPRIGHT : HTTOP;
                return true;
            }
        }
        const qreal dpr = win_->devicePixelRatio();
        const QPointF p(pt.x / dpr, pt.y / dpr);
        QList<QQuickItem*> named;
        collect(win_->contentItem(), named);
        for (auto* mx : named)
            if (mx->objectName() == "maxButton" && inside(mx, p)) {
                *result = HTMAXBUTTON;   // Windows 11 shows Snap Layouts on hover
                return true;
            }
        set_hover(false);
        // Something drawn over the page (a dialog, a popup, its dimmed backdrop) takes the press.
        if (QQuickItem* top = win_->contentItem()->parentItem())
            for (QQuickItem* layer : top->childItems())
                if (layer != win_->contentItem() && layer->isVisible())
                    for (QQuickItem* c : layer->childItems())
                        if (c->isVisible() && c->contains(c->mapFromScene(p))) return false;
        for (auto* area : named) {
            if (area->objectName() == "maxButton") continue;
            if (!inside(area, p)) continue;
            if (interactive_at(area, area->mapFromScene(p), area)) return false;
            *result = HTCAPTION;
            return true;
        }
        return false;
    }

    QQuickWindow* win_;
};

}  // namespace

void make_frameless(QQuickWindow* win) {
    static Frameless* filter = nullptr;
    if (filter) return;
    filter = new Frameless(win);
    qGuiApp->installNativeEventFilter(filter);
    win->setProperty("frameless", true);
    if (win->handle()) apply_margins(win);
    QObject::connect(win, &QWindow::visibleChanged, win, [win](bool v) {
        if (v) apply_margins(win);
    });    QObject::connect(win, &QWindow::windowStateChanged, win, [win] { apply_margins(win); });
}
