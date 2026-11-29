#include "platform/overlay_native.h"

// Non-Windows stub: nothing to set.

namespace qs::platform {

void applyOverlayWindowStyle(WId) {}
void raiseOverlayNoActivate(WId) {}
OverlayNativeInfo overlayNativeInfo(WId) { return {}; }
quintptr foregroundWindowHandle() { return 0; }

} // namespace qs::platform
