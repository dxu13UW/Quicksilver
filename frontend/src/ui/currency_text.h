#pragma once
// Drawing currency icons next to currency names and amounts (Stretch
// "Currency icons"). One style everywhere:
// - an amount's unit is replaced by the icon, after the number: "145.7 [c]",
//   "3 [div]", "1 [div] = 200 [c]", "145 [c] per [div]";
// - a currency's name gets the icon before it: "[icon] Exalted Orb";
// - the icon is as tall as the text's font (QFontMetrics::height()), scaled
//   smoothly for the screen's device pixel ratio, so it stays crisp;
// - without an icon (none sent yet, offline, unreadable file) the text is
//   shown exactly as before ("145.7 c").
//
// Labels: setCurrencyText() switches the label to rich text only when an icon
// is actually drawn (images as data: URLs, the rest HTML-escaped) and keeps
// the plain text for plainText(). Item views: CurrencyItemDelegate draws the
// icons for units in a cell's text and before cells that carry
// kCurrencyKeysRole.

#include "core/currency_icons.h"

#include <QPointer>
#include <QString>
#include <QStringList>
#include <QHash>
#include <QStyledItemDelegate>
#include <QVector>

class QAbstractItemView;
class QLabel;
class QWidget;

namespace qs {



namespace ui {

// The icon size for text drawn with this widget's font (after style sheets).
int currencyIconPx(const QWidget *widget);

// Rich text for plain, with icons; empty when no icon would be drawn.
QString currencyHtml(const QString &plain, const CurrencyIcons *icons, int px, qreal dpr,
                     const QStringList &leadingKeys = {});

// Sets the label's text: plain (Qt::PlainText) when no icon applies, else rich
// text with icons. leadingKeys: the registry keys of a currency the text names
// (icon before it).
void setCurrencyText(QLabel *label, const QString &plain, const CurrencyIcons *icons,
                     const QStringList &leadingKeys = {});
// The plain text last given to setCurrencyText (else the label's text).
QString plainText(const QLabel *label);
// How many icons setCurrencyText drew in the label (tests).
int iconCount(const QLabel *label);

class CurrencyItemDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    explicit CurrencyItemDelegate(CurrencyIcons *icons, QObject *parent = nullptr);

    void setIcons(CurrencyIcons *icons) { m_icons = icons; }
    CurrencyIcons *icons() const { return m_icons; }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;

    // Where the last paint drew icons in a cell (viewport coordinates), with
    // the registry keys of each, for the hover magnifier.
    struct IconHit {
        QRect rect;
        QStringList keys;
    };
    QVector<IconHit> iconHits(const QModelIndex &index) const
    {
        return m_hits.value(hitKey(index));
    }
    // Wider by what the icons add over their text units (columns that size
    // to their contents don't clip them).
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

protected:
    void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override;

private:
    static quint64 hitKey(const QModelIndex &i) { return (quint64(quint32(i.row())) << 32) | quint32(i.column()); }
    QPointer<CurrencyIcons> m_icons;
    mutable QHash<quint64, QVector<IconHit>> m_hits;
};

// Gives the view a CurrencyItemDelegate (once) using icons, and repaints it
// whenever the icons change. icons may be null (no icons).
void attachCurrencyIcons(QAbstractItemView *view, CurrencyIcons *icons);

} // namespace ui
} // namespace qs
