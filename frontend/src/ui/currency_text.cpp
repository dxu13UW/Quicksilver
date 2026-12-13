#include "ui/currency_text.h"
#include "ui/icon_magnifier.h"

#include "core/currency_icons.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QStyle>

namespace qs::ui {

namespace {
const char *const kPlainProp = "qsPlainText";
const char *const kIconsProp = "qsCurrencyIcons";

qreal ratioOf(const QWidget *w)
{
    if (w)
        return w->devicePixelRatioF();
    return qApp ? qApp->devicePixelRatio() : 1.0;
}

QString escapeRun(const QString &text)
{
    QString s = text.toHtmlEscaped();
    s.replace(QLatin1Char('\n'), QStringLiteral("<br>"));
    return s;
}

QString imgTag(const QString &url, int px)
{
    return QStringLiteral("<img src=\"%1\" width=\"%2\" height=\"%2\" style=\"vertical-align: middle\">")
        .arg(url)
        .arg(px);
}
} // namespace

int currencyIconPx(const QWidget *widget)
{
    if (!widget)
        return 16;
    const_cast<QWidget *>(widget)->ensurePolished(); // style-sheet fonts apply on polish
    return qMax(8, widget->fontMetrics().height());
}

QString currencyHtml(const QString &plain, const CurrencyIcons *icons, int px, qreal dpr,
                     const QStringList &leadingKeys)
{
    if (!icons || icons->entryCount() == 0 || plain.isEmpty())
        return {};
    QString html;
    int drawn = 0;
    if (!leadingKeys.isEmpty()) {
        const QString url = icons->dataUrl(leadingKeys, px, dpr);
        if (!url.isEmpty()) {
            html += imgTag(url, px) + QStringLiteral("&nbsp;");
            ++drawn;
        }
    }
    for (const currency::Segment &seg : currency::split(plain)) {
        if (seg.isIcon()) {
            const QString url = icons->dataUrl(seg.keys, px, dpr);
            if (!url.isEmpty()) {
                html += imgTag(url, px);
                ++drawn;
                continue;
            }
        }
        html += escapeRun(seg.text);
    }
    if (drawn == 0)
        return {};
    // pre-wrap keeps runs of spaces ("145 c  ·  0.7 div") and still wraps.
    return QStringLiteral("<span style=\"white-space: pre-wrap\">") + html + QStringLiteral("</span>");
}

void setCurrencyText(QLabel *label, const QString &plain, const CurrencyIcons *icons, const QStringList &leadingKeys)
{
    if (!label)
        return;
    label->setProperty(kPlainProp, plain);
    QString html;
    if (icons && !plain.isEmpty())
        html = currencyHtml(plain, icons, currencyIconPx(label), ratioOf(label), leadingKeys);
    if (html.isEmpty()) {
        label->setProperty(kIconsProp, 0);
        label->setTextFormat(Qt::PlainText);
        label->setText(plain);
        return;
    }
    label->setProperty(kIconsProp, int(html.count(QLatin1String("<img "))));
    label->setTextFormat(Qt::RichText);
    label->setText(html);
}

QString plainText(const QLabel *label)
{
    if (!label)
        return {};
    const QVariant v = label->property(kPlainProp);
    return v.isValid() ? v.toString() : label->text();
}

int iconCount(const QLabel *label)
{
    return label ? label->property(kIconsProp).toInt() : 0;
}

namespace {
// Space between a unit and its icon in table cells.
int iconGap(int px) { return qMax(2, px / 5); }
} // namespace

CurrencyItemDelegate::CurrencyItemDelegate(CurrencyIcons *icons, QObject *parent)
    : QStyledItemDelegate(parent), m_icons(icons)
{
}

void CurrencyItemDelegate::initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const
{
    QStyledItemDelegate::initStyleOption(option, index);
    if (!m_icons || m_icons->entryCount() == 0)
        return;
    const QStringList keys = index.data(kCurrencyKeysRole).toStringList();
    if (keys.isEmpty())
        return;
    const int px = qMax(8, option->fontMetrics.height());
    const QImage img = m_icons->scaled(keys, px, ratioOf(option->widget));
    if (img.isNull())
        return;
    option->features |= QStyleOptionViewItem::HasDecoration;
    option->icon = QIcon(QPixmap::fromImage(img));
    option->decorationSize = QSize(px, px);
}

void CurrencyItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);
    const QString text = opt.text;
    QVector<IconHit> &hits = m_hits[hitKey(index)];
    hits.clear();
    if (opt.features & QStyleOptionViewItem::HasDecoration) {
        const QStringList keys = index.data(kCurrencyKeysRole).toStringList();
        if (!keys.isEmpty() && m_icons && m_icons->has(keys)) {
            const QWidget *w = opt.widget;
            QStyle *st = w ? w->style() : QApplication::style();
            hits.append({st->subElementRect(QStyle::SE_ItemViewItemDecoration, &opt, w), keys});
        }
    }
    if (!m_icons || m_icons->entryCount() == 0 || !currency::hasUnits(text)) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }
    const int px = qMax(8, opt.fontMetrics.height());
    const qreal dpr = ratioOf(opt.widget);
    struct Piece {
        QString text;
        QImage image;
        QStringList keys;
    };
    QVector<Piece> pieces;
    bool any = false;
    for (const currency::Segment &seg : currency::split(text)) {
        if (seg.isIcon()) {
            const QImage img = m_icons->scaled(seg.keys, px, dpr);
            if (!img.isNull()) {
                // UX M3: at table size the chaos and divine icons look alike,
                // so the unit text stays and the icon follows it ("110 c [icon]").
                if (!pieces.isEmpty() && pieces.last().image.isNull())
                    pieces.last().text += seg.text;
                else
                    pieces.append(Piece{seg.text, QImage()});
                pieces.append(Piece{QString(), img, seg.keys});
                any = true;
                continue;
            }
        }
        if (!pieces.isEmpty() && pieces.last().image.isNull())
            pieces.last().text += seg.text;
        else
            pieces.append(Piece{seg.text, QImage()});
    }
    if (!any) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }

    // Background, selection and decoration by the style; the text by hand.
    const QWidget *widget = opt.widget;
    QStyle *style = widget ? widget->style() : QApplication::style();
    opt.text.clear();
    style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);
    const int margin = style->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, widget) + 1;
    QRect r = style->subElementRect(QStyle::SE_ItemViewItemText, &opt, widget).adjusted(margin, 0, -margin, 0);

    const int gap = iconGap(px);
    int width = 0;
    for (const Piece &p : pieces)
        width += p.image.isNull() ? opt.fontMetrics.horizontalAdvance(p.text) : px + gap;
    int x = r.left();
    if (opt.displayAlignment & Qt::AlignRight)
        x = qMax(r.left(), r.right() + 1 - width);
    else if (opt.displayAlignment & Qt::AlignHCenter)
        x = qMax(r.left(), r.left() + (r.width() - width) / 2);

    const QPalette::ColorGroup cg = !(opt.state & QStyle::State_Enabled) ? QPalette::Disabled
                                    : (opt.state & QStyle::State_Active) ? QPalette::Normal
                                                                          : QPalette::Inactive;
    const QColor color = (opt.state & QStyle::State_Selected) ? opt.palette.color(cg, QPalette::HighlightedText)
                                                              : opt.palette.color(cg, QPalette::Text);
    painter->save();
    painter->setClipRect(r);
    painter->setFont(opt.font);
    painter->setPen(color);
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    for (const Piece &p : pieces) {
        if (p.image.isNull()) {
            const int w = opt.fontMetrics.horizontalAdvance(p.text);
            painter->drawText(QRect(x, r.top(), w + 1, r.height()), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                              p.text);
            x += w;
        } else {
            const int y = r.top() + (r.height() - px) / 2;
            painter->drawImage(QRect(x + gap, y, px, px), p.image);
            hits.append({QRect(x + gap, y, px, px).intersected(r), p.keys});
            x += px + gap;
        }
    }
    painter->restore();
}

QSize CurrencyItemDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QSize size = QStyledItemDelegate::sizeHint(option, index); // includes a leading icon
    if (!m_icons || m_icons->entryCount() == 0)
        return size;
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);
    const int px = qMax(8, opt.fontMetrics.height());
    const qreal dpr = ratioOf(opt.widget);
    int extra = 0;
    for (const currency::Segment &seg : currency::split(opt.text))
        if (seg.isIcon() && !m_icons->scaled(seg.keys, px, dpr).isNull())
            extra += px + iconGap(px); // the unit text stays; the icon is added
    if (extra > 0)
        size.rwidth() += extra;
    size.setHeight(qMax(size.height(), px));
    return size;
}

void attachCurrencyIcons(QAbstractItemView *view, CurrencyIcons *icons)
{
    if (!view)
        return;
    auto *delegate = qobject_cast<CurrencyItemDelegate *>(view->itemDelegate());
    if (!delegate) {
        delegate = new CurrencyItemDelegate(icons, view);
        view->setItemDelegate(delegate);
    } else {
        if (delegate->icons())
            QObject::disconnect(delegate->icons(), nullptr, view, nullptr);
        delegate->setIcons(icons);
    }
    IconMagnifier::attach(view, delegate, icons);
    if (icons) {
        QPointer<QAbstractItemView> v(view);
        QObject::connect(icons, &CurrencyIcons::changed, view, [v] {
            if (v)
                v->viewport()->update();
        });
    }
    view->viewport()->update();
}

} // namespace qs::ui
