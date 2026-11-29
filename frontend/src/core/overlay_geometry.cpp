#include "core/overlay_geometry.h"

#include <algorithm>

namespace qs::overlay {

QRect placePanel(const QSize &panel, const QPoint &cursor, const QRect &bounds, int gap)
{
    const int w = panel.width();
    const int h = panel.height();

    int x = cursor.x() + gap;
    if (x + w - 1 > bounds.right())
        x = cursor.x() - gap - w + 1;
    int y = cursor.y() + gap;
    if (y + h - 1 > bounds.bottom())
        y = cursor.y() - gap - h + 1;

    // Clamp; std::max last so an oversized panel keeps its top-left visible.
    x = std::max(bounds.left(), std::min(x, bounds.right() - w + 1));
    y = std::max(bounds.top(), std::min(y, bounds.bottom() - h + 1));
    return QRect(QPoint(x, y), panel);
}

bool ClickOutsideDetector::sample(bool buttonDown, const QPoint &cursor, const QRect &panel)
{
    if (!m_primed) {
        m_primed = true;
        m_wasDown = buttonDown;
        return false;
    }
    const bool pressEdge = buttonDown && !m_wasDown;
    m_wasDown = buttonDown;
    return pressEdge && !panel.contains(cursor);
}

} // namespace qs::overlay
