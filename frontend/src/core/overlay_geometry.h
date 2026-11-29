#pragma once
// Overlay placement and "click outside closes" logic (F3), kept free of
// widgets and Win32 so it is unit-tested.

#include <QPoint>
#include <QRect>
#include <QSize>

namespace qs::overlay {

// Where the panel goes: below-right of the cursor with a gap, so it doesn't
// cover the hovered item (PC-5). If it would leave the bounds (the screen the
// cursor, and so the game, is on), it flips to the left / above, and is then
// clamped inside. A panel larger than the bounds is pinned to their top-left.
QRect placePanel(const QSize &panel, const QPoint &cursor, const QRect &bounds, int gap = 18);

// Turns mouse-button samples into "the user clicked outside the panel". The
// overlay never has focus, so it can't get a focus-out; instead it samples the
// button state while the panel is shown. Only a press that starts after the
// panel appeared counts (the button may already be down when it opens).
class ClickOutsideDetector {
public:
    // Call when the panel is shown; the next sample only primes the state.
    void reset() { m_primed = false; }
    // True on a press edge (up -> down) with the cursor outside the panel.
    bool sample(bool buttonDown, const QPoint &cursor, const QRect &panel);

private:
    bool m_primed = false;
    bool m_wasDown = false;
};

} // namespace qs::overlay
