#include "platform/overlay_native.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace qs::platform {

void applyOverlayWindowStyle(WId window)
{
    HWND hwnd = reinterpret_cast<HWND>(window);
    if (!hwnd)
        return;
    const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    const LONG_PTR want = ex | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    if (want != ex)
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, want);
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void raiseOverlayNoActivate(WId window)
{
    HWND hwnd = reinterpret_cast<HWND>(window);
    if (hwnd)
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

OverlayNativeInfo overlayNativeInfo(WId window)
{
    OverlayNativeInfo info;
    HWND hwnd = reinterpret_cast<HWND>(window);
    if (!hwnd || !IsWindow(hwnd))
        return info;
    const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    info.noActivate = (ex & WS_EX_NOACTIVATE) != 0;
    info.toolWindow = (ex & WS_EX_TOOLWINDOW) != 0;
    info.topmost = (ex & WS_EX_TOPMOST) != 0;
    return info;
}

quintptr foregroundWindowHandle() { return reinterpret_cast<quintptr>(GetForegroundWindow()); }

} // namespace qs::platform
