#include "win_effects.h"

#include <QAbstractNativeEventFilter>
#include <QGuiApplication>
#include <QSet>

#include <qt_windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>

namespace {

// Undocumented but long-stable user32 API behind the Windows 10 "blur behind".
enum AccentState { ACCENT_DISABLED = 0, ACCENT_ENABLE_BLURBEHIND = 3, ACCENT_ENABLE_ACRYLICBLURBEHIND = 4 };
struct AccentPolicy { int state; int flags; DWORD gradient; int animation; };
struct CompositionData { int attribute; void *data; SIZE_T size; };
using SetWca = BOOL(WINAPI *)(HWND, CompositionData *);

bool setAccent(HWND hwnd, int state)
{
    static SetWca fn = reinterpret_cast<SetWca>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    if (!fn) return false;
    AccentPolicy policy{state, 2, 0x01000000, 0}; // nearly clear tint: the QML draws its own smoke
    CompositionData data{19 /* WCA_ACCENT_POLICY */, &policy, sizeof(policy)};
    return fn(hwnd, &data);
}

constexpr DWORD kImmersiveDarkMode = 20;  // DWMWA_USE_IMMERSIVE_DARK_MODE
constexpr DWORD kSystemBackdrop = 38;     // DWMWA_SYSTEMBACKDROP_TYPE (Windows 11 22H2+)
constexpr int kBackdropNone = 1, kBackdropMica = 2, kBackdropAcrylic = 3;

// Windows with a custom frame: the whole window is client area, and the edges
// still resize it.
class FrameFilter : public QAbstractNativeEventFilter {
public:
    QSet<HWND> windows;

    bool nativeEventFilter(const QByteArray &, void *message, qintptr *result) override
    {
        const MSG *msg = static_cast<MSG *>(message);
        if (!windows.contains(msg->hwnd)) return false;
        switch (msg->message) {
        case WM_NCCALCSIZE:
            // No non-client area. A maximised window hangs its (invisible) frame
            // over the monitor's edges, so keep it to the work area instead.
            if (msg->wParam && IsZoomed(msg->hwnd)) {
                auto *p = reinterpret_cast<NCCALCSIZE_PARAMS *>(msg->lParam);
                MONITORINFO mi{sizeof(mi)};
                if (GetMonitorInfoW(MonitorFromRect(&p->rgrc[0], MONITOR_DEFAULTTONEAREST), &mi))
                    p->rgrc[0] = mi.rcWork;
            }
            *result = 0;
            return true;
        case WM_NCHITTEST: {
            *result = HTCLIENT;
            if (IsZoomed(msg->hwnd)) return true;
            RECT r;
            GetWindowRect(msg->hwnd, &r);
            const POINT pt{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
            const UINT dpi = GetDpiForWindow(msg->hwnd);
            const int b = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            const bool l = pt.x < r.left + b, ri = pt.x >= r.right - b;
            const bool t = pt.y < r.top + b, bo = pt.y >= r.bottom - b;
            if (t) *result = l ? HTTOPLEFT : ri ? HTTOPRIGHT : HTTOP;
            else if (bo) *result = l ? HTBOTTOMLEFT : ri ? HTBOTTOMRIGHT : HTBOTTOM;
            else if (l) *result = HTLEFT;
            else if (ri) *result = HTRIGHT;
            return true;
        }
        }
        return false;
    }
};

}

namespace WinEffects {

void setDarkTitleBar(QWindow *w)
{
    if (!w) return;
    const HWND hwnd = reinterpret_cast<HWND>(w->winId());
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, kImmersiveDarkMode, &dark, sizeof(dark));
}

void setBlurBehind(QWindow *w, bool on)
{
    if (!w) return;
    const HWND hwnd = reinterpret_cast<HWND>(w->winId());
    setDarkTitleBar(w);
    QByteArray mode = qgetenv("AFTERGLOW_BLUR").toLower();
    if (mode.isEmpty()) mode = "acrylic";
    if (!on || mode == "none") {
        int none = kBackdropNone;
        DwmSetWindowAttribute(hwnd, kSystemBackdrop, &none, sizeof(none));
        setAccent(hwnd, ACCENT_DISABLED);
        return;
    }
    if (mode == "blur") {
        setAccent(hwnd, ACCENT_ENABLE_BLURBEHIND);
        return;
    }
    // Windows 11: the system backdrop under a client area that is see-through.
    const MARGINS all{-1, -1, -1, -1};
    DwmExtendFrameIntoClientArea(hwnd, &all);
    int type = mode == "mica" ? kBackdropMica : kBackdropAcrylic;
    if (FAILED(DwmSetWindowAttribute(hwnd, kSystemBackdrop, &type, sizeof(type))))
        setAccent(hwnd, ACCENT_ENABLE_BLURBEHIND); // Windows 10 / early 11
}

void useCustomFrame(QWindow *w)
{
    if (!w) return;
    static FrameFilter *filter = [] {
        auto *f = new FrameFilter;
        QGuiApplication::instance()->installNativeEventFilter(f);
        return f;
    }();
    const HWND hwnd = reinterpret_cast<HWND>(w->winId());
    filter->windows.insert(hwnd);
    // Qt made it a borderless popup; the frame styles bring back resizing, snap,
    // the shadow and the animations (the caption itself is cut by WM_NCCALCSIZE).
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    style = (style & ~LONG_PTR(WS_POPUP)) | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    SetWindowLongPtrW(hwnd, GWL_STYLE, style);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & ~LONG_PTR(WS_EX_LAYERED));
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
}

bool fullscreenAppRunning()
{
    QUERY_USER_NOTIFICATION_STATE st{};
    if (FAILED(SHQueryUserNotificationState(&st))) return false;
    return st == QUNS_BUSY || st == QUNS_RUNNING_D3D_FULL_SCREEN || st == QUNS_PRESENTATION_MODE;
}

}
