#include "win_effects.h"

#include <qt_windows.h>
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

bool fullscreenAppRunning()
{
    QUERY_USER_NOTIFICATION_STATE st{};
    if (FAILED(SHQueryUserNotificationState(&st))) return false;
    return st == QUNS_BUSY || st == QUNS_RUNNING_D3D_FULL_SCREEN || st == QUNS_PRESENTATION_MODE;
}

}
