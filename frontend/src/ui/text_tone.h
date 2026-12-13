#pragma once
// Text colours for the command center (UX audit M1). The window follows the
// Windows light or dark palette, so each tone has a light and a dark value,
// both at least 4.5:1 (WCAG AA) against the window, base and button
// backgrounds of that palette:
//   Muted  secondary text (intros, details, captions)
//   Amber  warnings ("no rate yet", a key held by another program)
//   Red    refusals and errors
//   Green  confirmations and gains
//   Accent the navigation rail's selected item (bar, icon, focus ring)
// Dots and chips (non-text) keep their own colours. The overlay is always
// dark and sets its colours itself.

#include <QColor>
#include <QString>

class QPalette;

namespace qs::ui {

enum class Tone { Muted, Amber, Red, Green, Accent };

// True when the palette's window colour is dark.
bool isDarkPalette(const QPalette &palette);
// For the application's current palette.
bool isDarkPalette();

QColor toneColor(Tone tone, bool dark);
QColor toneColor(Tone tone); // the application's palette

// "#rrggbb" for rich text spans.
QString toneHex(Tone tone);
// "QLabel { color: #rrggbb; }" (plus `extra` declarations, e.g. "padding: 24px;").
QString toneStyle(Tone tone, const QString &extra = {});

// WCAG relative-luminance contrast ratio (1 … 21), for tests.
double contrastRatio(const QColor &a, const QColor &b);

} // namespace qs::ui
