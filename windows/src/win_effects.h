#pragma once
#include <QWindow>

// Native window touches for Windows: the frosted glass behind the main window
// (stands in for Wayland's ext-background-effect) and a dark title bar.
namespace WinEffects {
// AFTERGLOW_BLUR picks the look: "acrylic" (default), "mica", "blur" (classic
// blur-behind, also on Windows 10) or "none".
void setBlurBehind(QWindow *w, bool on);
void setDarkTitleBar(QWindow *w);
// Drop the system title bar but keep a real resizable window: native resize
// edges, Aero Snap, the shadow and the min/max animations. The QML draws its
// own caption buttons. Call on a window with Qt::FramelessWindowHint, once shown.
void useCustomFrame(QWindow *w);
// A full-screen window is showing on the monitor of `w` (game, video, slides).
bool fullscreenAppRunning();
}
