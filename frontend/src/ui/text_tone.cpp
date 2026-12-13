#include "ui/text_tone.h"

#include <QApplication>
#include <QPalette>

#include <cmath>

namespace qs::ui {

bool isDarkPalette(const QPalette &palette)
{
    return palette.color(QPalette::Window).lightness() < 128;
}

bool isDarkPalette()
{
    return isDarkPalette(QApplication::palette());
}

QColor toneColor(Tone tone, bool dark)
{
    switch (tone) {
    case Tone::Muted: return QColor(dark ? 0x9aa3ad : 0x5b6470);
    case Tone::Amber: return QColor(dark ? 0xf0a43a : 0x8a4b00);
    case Tone::Red: return QColor(dark ? 0xff7b7b : 0xb42323);
    case Tone::Green: return QColor(dark ? 0x4cc38a : 0x17663a);
    case Tone::Accent: return QColor(dark ? 0x6cb6ff : 0x0b5cad);
    }
    return {};
}

QColor toneColor(Tone tone) { return toneColor(tone, isDarkPalette()); }

QString toneHex(Tone tone) { return toneColor(tone).name(QColor::HexRgb); }

QString toneStyle(Tone tone, const QString &extra)
{
    return QStringLiteral("QLabel { color: %1;%2 }")
        .arg(toneHex(tone), extra.isEmpty() ? QString() : QLatin1Char(' ') + extra);
}

double contrastRatio(const QColor &a, const QColor &b)
{
    auto lum = [](const QColor &c) {
        auto ch = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        return 0.2126 * ch(c.redF()) + 0.7152 * ch(c.greenF()) + 0.0722 * ch(c.blueF());
    };
    const double la = lum(a), lb = lum(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

} // namespace qs::ui
