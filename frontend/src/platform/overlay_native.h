#pragma once
// Platform layer for the overlay window (F3): the native window styles that
// keep it from ever taking focus from the game.
//
// Windows: WS_EX_NOACTIVATE (clicks don't activate it and it never becomes the
// foreground window, so keys keep going to the game), WS_EX_TOOLWINDOW (no
// taskbar or Alt+Tab entry), and HWND_TOPMOST set with SWP_NOACTIVATE.
// Qt's Qt::WindowDoesNotAcceptFocus / WA_ShowWithoutActivating cover most of
// this already; these calls make it explicit and independent of Qt internals.
//
// Elsewhere: no-ops.

#include <QtGui/qwindowdefs.h>

namespace qs::platform {

// Call once the native window exists (after winId()), and again on show.
void applyOverlayWindowStyle(WId window);
// Brings the window to the top of the topmost band without activating it.
void raiseOverlayNoActivate(WId window);

struct OverlayNativeInfo {
    bool noActivate = false;
    bool toolWindow = false;
    bool topmost = false;
};
OverlayNativeInfo overlayNativeInfo(WId window);
// The current foreground window handle (0 if none or not on Windows).
quintptr foregroundWindowHandle();

} // namespace qs::platform
