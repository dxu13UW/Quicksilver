#include "ui/icon_magnifier.h"

#include "core/currency_icons.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QScreen>
#include <QScrollBar>
#include <QVBoxLayout>

namespace qs::ui {

// ---- popup ----

IconMagnifierPopup::IconMagnifierPopup()
    : QFrame(nullptr, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus)
{
    setObjectName(QStringLiteral("iconMagnifier"));
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    setFrameShape(QFrame::Box);
    setForegroundRole(QPalette::ToolTipText);
    setBackgroundRole(QPalette::ToolTipBase);
    setAutoFillBackground(true);
    m_image = new QLabel;
    m_image->setObjectName(QStringLiteral("iconMagnifierImage"));
    m_image->setAlignment(Qt::AlignCenter);
    m_caption = new QLabel;
    m_caption->setObjectName(QStringLiteral("iconMagnifierCaption"));
    m_caption->setTextFormat(Qt::PlainText);
    m_caption->setAlignment(Qt::AlignCenter);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(8, 8, 8, 6);
    v->setSpacing(4);
    v->addWidget(m_image, 0, Qt::AlignHCenter);
    v->addWidget(m_caption, 0, Qt::AlignHCenter);
}

void IconMagnifierPopup::showFor(const QPixmap &pixmap, const QString &caption, const QRect &iconGlobal)
{
    m_image->setPixmap(pixmap);
    m_image->setFixedSize(pixmap.deviceIndependentSize().toSize());
    m_caption->setText(caption);
    m_caption->setVisible(!caption.isEmpty());
    adjustSize();
    // Beside the icon (right, vertically centred), flipped left and kept on
    // the screen.
    QPoint at(iconGlobal.right() + 8, iconGlobal.center().y() - height() / 2);
    if (QScreen *screen = QGuiApplication::screenAt(iconGlobal.center())) {
        const QRect avail = screen->availableGeometry();
        if (at.x() + width() > avail.right())
            at.setX(iconGlobal.left() - 8 - width());
        at.setX(qBound(avail.left(), at.x(), qMax(avail.left(), avail.right() - width())));
        at.setY(qBound(avail.top(), at.y(), qMax(avail.top(), avail.bottom() - height())));
    }
    move(at);
    show();
}

// ---- magnifier ----

IconMagnifier *IconMagnifier::of(const QAbstractItemView *view)
{
    return view ? view->findChild<IconMagnifier *>(QStringLiteral("iconMagnifierFilter"), Qt::FindDirectChildrenOnly)
                : nullptr;
}

IconMagnifier *IconMagnifier::attach(QAbstractItemView *view, CurrencyItemDelegate *delegate, CurrencyIcons *icons)
{
    if (!view)
        return nullptr;
    if (IconMagnifier *m = of(view)) {
        m->m_delegate = delegate;
        m->m_icons = icons;
        m->hide();
        return m;
    }
    return new IconMagnifier(view, delegate, icons);
}

IconMagnifier::IconMagnifier(QAbstractItemView *view, CurrencyItemDelegate *delegate, CurrencyIcons *icons)
    : QObject(view), m_view(view), m_delegate(delegate), m_icons(icons)
{
    setObjectName(QStringLiteral("iconMagnifierFilter"));
    m_popup = new IconMagnifierPopup;
    connect(this, &QObject::destroyed, m_popup, &QObject::deleteLater);
    m_timer.setSingleShot(true);
    m_timer.setInterval(kDelayMs); // UI only: delays showing a picture
    connect(&m_timer, &QTimer::timeout, this, &IconMagnifier::showPending);
    view->viewport()->setMouseTracking(true);
    view->viewport()->installEventFilter(this);
    view->installEventFilter(this);
    for (QScrollBar *bar : {view->horizontalScrollBar(), view->verticalScrollBar()})
        connect(bar, &QScrollBar::valueChanged, this, &IconMagnifier::hide);
}

QPixmap IconMagnifier::magnified(const QImage &source, qreal dpr)
{
    if (source.isNull())
        return {};
    if (!(dpr > 0))
        dpr = 1.0;
    QImage img = source;
    const int side = qMax(img.width(), img.height());
    if (side > kDevicePx) // down only
        img = img.scaled(kDevicePx, kDevicePx, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPixmap pm = QPixmap::fromImage(img);
    pm.setDevicePixelRatio(dpr); // 1:1 in device pixels
    return pm;
}

bool IconMagnifier::isShown() const { return m_popup && m_popup->isVisible(); }

bool IconMagnifier::hitAt(const QPoint &pos, CurrencyItemDelegate::IconHit *hit) const
{
    if (!m_view || !m_delegate || !m_icons)
        return false;
    const QModelIndex index = m_view->indexAt(pos);
    if (!index.isValid())
        return false;
    for (const CurrencyItemDelegate::IconHit &h : m_delegate->iconHits(index))
        if (h.rect.contains(pos) && m_icons->has(h.keys)) {
            *hit = h;
            return true;
        }
    return false;
}

void IconMagnifier::onMove(const QPoint &pos)
{
    CurrencyItemDelegate::IconHit hit;
    if (!hitAt(pos, &hit)) {
        hide();
        return;
    }
    if (hit.rect == m_shownRect && (isShown() || m_timer.isActive()))
        return; // still over the same icon
    hide();
    m_pending = hit;
    m_shownRect = hit.rect;
    m_timer.start();
}

void IconMagnifier::showPending()
{
    if (!m_view || !m_icons || !m_view->isVisible() || !m_view->window()->isActiveWindow())
        return;
    const QImage source = m_icons->image(m_pending.keys);
    if (source.isNull())
        return;
    const qreal dpr = m_view->viewport()->devicePixelRatioF();
    m_shownName = m_icons->nameFor(m_pending.keys);
    const QRect global(m_view->viewport()->mapToGlobal(m_pending.rect.topLeft()), m_pending.rect.size());
    m_popup->showFor(magnified(source, dpr), m_shownName, global);
    qApp->installEventFilter(this); // Esc anywhere in the app, only while shown
    if (m_watchedWindow != m_view->window()) {
        if (m_watchedWindow)
            m_watchedWindow->removeEventFilter(this);
        m_watchedWindow = m_view->window();
        m_watchedWindow->installEventFilter(this);
    }
}

void IconMagnifier::hide()
{
    m_timer.stop();
    m_shownRect = QRect();
    m_shownName.clear();
    if (m_popup)
        m_popup->hide();
    qApp->removeEventFilter(this);
}

bool IconMagnifier::eventFilter(QObject *watched, QEvent *event)
{
    const QEvent::Type t = event->type();
    if (t == QEvent::KeyPress && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape && isShown()) {
        hide();
        return QObject::eventFilter(watched, event); // Esc still does its usual job
    }
    if (m_view && watched == m_view->viewport()) {
        switch (t) {
        case QEvent::MouseMove: onMove(static_cast<QMouseEvent *>(event)->position().toPoint()); break;
        case QEvent::Leave:
        case QEvent::Wheel:
        case QEvent::MouseButtonPress: hide(); break;
        case QEvent::ToolTip: {
            // No cell tooltip over an icon or while the magnifier shows.
            CurrencyItemDelegate::IconHit hit;
            if (isShown() || hitAt(static_cast<QHelpEvent *>(event)->pos(), &hit))
                return true;
            break;
        }
        default: break;
        }
    } else if (watched == m_view || watched == m_watchedWindow) { // the view can be its own window
        if (t == QEvent::Hide || t == QEvent::WindowDeactivate)
            hide();
    }
    return QObject::eventFilter(watched, event);
}

} // namespace qs::ui
