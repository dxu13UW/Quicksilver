#pragma once
// Hover magnifier for currency icons in the command center's tables (0.4.0,
// owner-approved handoff). With the mouse over an icon a table draws (not
// the rest of the cell) for ~150 ms, a small tooltip-type popup shows the
// icon at its native size, at most 48 × 48 *device* pixels and never
// upscaled, with the currency's name under it. It hides when the mouse
// leaves the icon, on scroll, when the view is hidden (page switch), when
// the window is deactivated, and on Esc. It never takes focus or activates.
// Not used by the in-game overlay. Labels with icons (setCurrencyText) are
// not covered.

#include "ui/currency_text.h"

#include <QFrame>
#include <QObject>
#include <QPointer>
#include <QTimer>

class QAbstractItemView;
class QLabel;

namespace qs {
class CurrencyIcons;

namespace ui {

class IconMagnifierPopup : public QFrame {
    Q_OBJECT
public:
    IconMagnifierPopup();
    void showFor(const QPixmap &pixmap, const QString &caption, const QRect &iconGlobal);
    QLabel *imageLabel() const { return m_image; }
    QLabel *captionLabel() const { return m_caption; }

private:
    QLabel *m_image;
    QLabel *m_caption;
};

class IconMagnifier : public QObject {
    Q_OBJECT
public:
    static constexpr int kDevicePx = 48;
    static constexpr int kDelayMs = 150;

    // Installs one on the view (once; later calls update the icons).
    static IconMagnifier *attach(QAbstractItemView *view, CurrencyItemDelegate *delegate, CurrencyIcons *icons);
    static IconMagnifier *of(const QAbstractItemView *view);

    // The icon at its native size in device pixels, scaled down to at most
    // kDevicePx, never up; carries `dpr` so it is drawn 1:1.
    static QPixmap magnified(const QImage &source, qreal dpr);

    void setDelayMs(int ms) { m_timer.setInterval(ms); }
    bool isShown() const;
    IconMagnifierPopup *popup() const { return m_popup; }
    QString shownName() const { return m_shownName; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    IconMagnifier(QAbstractItemView *view, CurrencyItemDelegate *delegate, CurrencyIcons *icons);
    // The icon under a viewport position, if any.
    bool hitAt(const QPoint &pos, CurrencyItemDelegate::IconHit *hit) const;
    void onMove(const QPoint &pos);
    void showPending();
    void hide();

    QPointer<QAbstractItemView> m_view;
    QPointer<CurrencyItemDelegate> m_delegate;
    QPointer<CurrencyIcons> m_icons;
    QPointer<QWidget> m_watchedWindow;
    IconMagnifierPopup *m_popup = nullptr;
    QTimer m_timer;
    CurrencyItemDelegate::IconHit m_pending;
    QRect m_shownRect; // viewport coordinates of the icon being shown or waited on
    QString m_shownName;
};

} // namespace ui
} // namespace qs
