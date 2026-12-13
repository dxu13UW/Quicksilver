#include "ui/nav_rail.h"
#include "ui/text_tone.h"

#include <QDir>
#include <QEnterEvent>
#include <QFocusEvent>
#include <QFile>
#include <QPainter>
#include <QPainterPath>
#include <QTabWidget>
#include <QVBoxLayout>

namespace qs::ui {

NavColors navColors(bool dark)
{
    if (dark)
        return {QColor(0x18191b), QColor(0x34373b), QColor(0x2a2d31), QColor(0x243446),
                QColor(0xe8eaed), toneColor(Tone::Accent, true), QColor(0x33373c)};
    return {QColor(0xe9ebee), QColor(0xc9cdd2), QColor(0xdce0e5), QColor(0xd3e2f4),
            QColor(0x1b1f24), toneColor(Tone::Accent, false), QColor(0xd2d7dd)};
}

QPixmap tintedPixmap(const QImage &white, const QColor &color, int px, qreal dpr)
{
    const int dev = qMax(1, qRound(px * dpr));
    QImage img = white.convertToFormat(QImage::Format_ARGB32_Premultiplied)
                     .scaled(dev, dev, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPainter p(&img);
    p.setCompositionMode(QPainter::CompositionMode_SourceIn); // keep the shape, take the colour
    p.fillRect(img.rect(), color);
    p.end();
    QPixmap pm = QPixmap::fromImage(img);
    pm.setDevicePixelRatio(dpr);
    return pm;
}

namespace {
constexpr int kItemHeight = 44;
constexpr int kBarWidth = 3;

QPixmap monogramPixmap(const QString &letters, const QColor &fill, const QColor &ink, const QFont &base, int px,
                       qreal dpr)
{
    QPixmap pm(qMax(1, qRound(px * dpr)), qMax(1, qRound(px * dpr)));
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath path;
    path.addRoundedRect(QRectF(0.5, 0.5, px - 1, px - 1), px * 0.25, px * 0.25);
    p.fillPath(path, fill);
    QFont f = base;
    f.setBold(true);
    f.setPixelSize(qMax(6, qRound(px * (letters.size() > 1 ? 0.40 : 0.52))));
    p.setFont(f);
    p.setPen(ink);
    p.drawText(QRectF(0, 0, px, px), Qt::AlignCenter, letters);
    return pm;
}
} // namespace

// ---- NavButton ----

NavButton::NavButton(const QString &name, const QString &iconName, const QString &monogram, QWidget *parent)
    : QAbstractButton(parent), m_name(name), m_iconName(iconName), m_monogram(monogram)
{
    setObjectName(QStringLiteral("nav:") + name);
    setText(name);
    setAccessibleName(name);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_Hover);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    refreshTooltip();
}

void NavButton::loadIcon(const QString &dir)
{
    m_cache.clear();
    m_source = QImage();
    const QString path = QDir(dir).filePath(m_iconName);
    if (QFile::exists(path))
        m_source.load(path);
    update();
}

void NavButton::setGlyph(const QString &iconName, const QString &monogram, const QString &dir)
{
    m_iconName = iconName;
    m_monogram = monogram;
    loadIcon(dir);
}

void NavButton::setExpanded(bool expanded)
{
    m_expanded = expanded;
    refreshTooltip();
    update();
}

void NavButton::setShortcutText(const QString &text)
{
    m_shortcut = text;
    refreshTooltip();
}

void NavButton::refreshTooltip()
{
    if (property("ownTooltip").toBool())
        return;
    // Collapsed: the name (the rail shows no text). Expanded: just the key.
    if (m_expanded)
        setToolTip(m_shortcut);
    else
        setToolTip(m_shortcut.isEmpty() ? m_name : QStringLiteral("%1 (%2)").arg(m_name, m_shortcut));
}

int NavButton::iconPx() const { return 24; }

QPixmap NavButton::iconPixmap(bool selected) const
{
    const NavColors c = navColors(isDarkPalette(palette()));
    const qreal dpr = devicePixelRatioF();
    const QString key = QStringLiteral("%1|%2").arg(selected).arg(dpr);
    auto it = m_cache.constFind(key);
    if (it != m_cache.constEnd())
        return *it;
    QPixmap pm = m_source.isNull()
                     ? monogramPixmap(m_monogram, selected ? c.accent : c.monogramFill, selected ? c.rail : c.text,
                                      font(), iconPx(), dpr)
                     : tintedPixmap(m_source, selected ? c.accent : c.text, iconPx(), dpr);
    m_cache.insert(key, pm);
    return pm;
}

QSize NavButton::sizeHint() const
{
    int w = NavRail::kCollapsedWidth;
    if (m_expanded) {
        QFont f = font();
        f.setBold(true);
        w += QFontMetrics(f).horizontalAdvance(m_name) + 18;
    }
    return {w, qMax(kItemHeight, fontMetrics().height() + 16)};
}

void NavButton::paintEvent(QPaintEvent *)
{
    const NavColors c = navColors(isDarkPalette(palette()));
    const bool selected = isChecked();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRect r = rect();
    const QRectF bg = QRectF(r).adjusted(4, 2, -4, -2);
    if (selected || underMouse() || isDown()) {
        QPainterPath path;
        path.addRoundedRect(bg, 6, 6);
        p.fillPath(path, selected ? c.selected : c.hover);
    }
    if (selected)
        p.fillRect(QRect(0, r.top() + 8, kBarWidth, r.height() - 16), c.accent);
    if (hasFocus() && m_keyboardFocus) {
        p.setPen(QPen(c.accent, 1.5));
        p.drawRoundedRect(bg.adjusted(0.75, 0.75, -0.75, -0.75), 6, 6);
    }
    const int px = iconPx();
    const int x = (NavRail::kCollapsedWidth - px) / 2;
    p.drawPixmap(x, r.top() + (r.height() - px) / 2, iconPixmap(selected));
    if (m_expanded) {
        QFont f = font();
        f.setBold(selected);
        p.setFont(f);
        p.setPen(c.text);
        const QRect tr(NavRail::kCollapsedWidth, r.top(), r.width() - NavRail::kCollapsedWidth - 8, r.height());
        p.drawText(tr, Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetrics(f).elidedText(m_name, Qt::ElideRight, tr.width()));
    }
}

void NavButton::enterEvent(QEnterEvent *event)
{
    QAbstractButton::enterEvent(event);
    update();
}

void NavButton::focusInEvent(QFocusEvent *event)
{
    m_keyboardFocus = event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason;
    QAbstractButton::focusInEvent(event);
    update();
}

void NavButton::focusOutEvent(QFocusEvent *event)
{
    m_keyboardFocus = false;
    QAbstractButton::focusOutEvent(event);
    update();
}

void NavButton::leaveEvent(QEvent *event)
{
    QAbstractButton::leaveEvent(event);
    update();
}

// ---- NavRail ----

QString NavRail::iconFileFor(const QString &name)
{
    if (name == QLatin1String("Passive tree"))
        return QStringLiteral("nav-tree.png");
    QString slug = name.toLower();
    slug.replace(QLatin1Char(' '), QLatin1Char('-')).remove(QLatin1Char('&'));
    return QStringLiteral("nav-%1.png").arg(slug);
}

QString NavRail::monogramFor(const QString &name)
{
    static const QHash<QString, QString> known{
        {QStringLiteral("Dashboard"), QStringLiteral("D")},   {QStringLiteral("Price checks"), QStringLiteral("PC")},
        {QStringLiteral("Map profit"), QStringLiteral("MP")}, {QStringLiteral("Shortcuts"), QStringLiteral("S")},
        {QStringLiteral("Backend log"), QStringLiteral("L")}, {QStringLiteral("Build"), QStringLiteral("B")},
        {QStringLiteral("Passive tree"), QStringLiteral("T")},
        {QStringLiteral("Help"), QStringLiteral("?")},        {QStringLiteral("Settings"), QStringLiteral("St")},
    };
    const auto it = known.constFind(name);
    if (it != known.constEnd())
        return *it;
    QString letters;
    for (const QString &word : name.split(QLatin1Char(' '), Qt::SkipEmptyParts))
        if (letters.size() < 2)
            letters += word.at(0).toUpper();
    return letters;
}

NavRail::NavRail(QTabWidget *pages, QWidget *parent) : QWidget(parent), m_pages(pages)
{
    setObjectName(QStringLiteral("navRail"));
    setAccessibleName(QStringLiteral("Pages"));

    m_toggle = new NavButton(QStringLiteral("Expand navigation"), QStringLiteral("nav-expand.png"),
                             QStringLiteral("»"));
    m_toggle->setObjectName(QStringLiteral("navToggle"));
    m_toggle->setProperty("ownTooltip", true); // refreshToggle sets it
    connect(m_toggle, &QAbstractButton::clicked, this, &NavRail::toggle);

    m_help = new NavButton(QStringLiteral("Help"), QStringLiteral("nav-help.png"), monogramFor(QStringLiteral("Help")));
    m_help->setObjectName(QStringLiteral("navHelp"));
    m_help->setShortcutText(QStringLiteral("How to use, About"));
    connect(m_help, &QAbstractButton::clicked, this, &NavRail::helpRequested);
    m_settings = new NavButton(QStringLiteral("Settings"), QStringLiteral("nav-settings.png"),
                               monogramFor(QStringLiteral("Settings")));
    m_settings->setObjectName(QStringLiteral("navSettings"));
    m_settings->setShortcutText(QStringLiteral("Settings and log folders, Exit"));
    connect(m_settings, &QAbstractButton::clicked, this, &NavRail::settingsRequested);

    m_pageBox = new QVBoxLayout;
    m_pageBox->setContentsMargins(0, 0, 0, 0);
    m_pageBox->setSpacing(2);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 6, 0, 6);
    layout->setSpacing(2);
    layout->addWidget(m_toggle);
    layout->addSpacing(8);
    layout->addLayout(m_pageBox);
    layout->addStretch(1); // room for a future "Build" page above Help
    layout->addWidget(m_help);
    layout->addWidget(m_settings);

    connect(m_pages, &QTabWidget::currentChanged, this, &NavRail::showCurrent);
    setIconDir(m_iconDir);
    syncPages();
    refreshToggle();
    applyWidth();
}

void NavRail::setIconDir(const QString &dir)
{
    m_iconDir = dir;
    m_toggle->loadIcon(dir);
    m_help->loadIcon(dir);
    m_settings->loadIcon(dir);
    for (NavButton *b : std::as_const(m_pageButtons))
        b->loadIcon(dir);
    refreshToggle();
}

void NavRail::syncPages()
{
    qDeleteAll(m_pageButtons);
    m_pageButtons.clear();
    for (int i = 0; i < m_pages->count(); ++i) {
        const QString name = m_pages->tabText(i).remove(QLatin1Char('&'));
        auto *b = new NavButton(name, iconFileFor(name), monogramFor(name));
        b->setCheckable(true);
        if (i < kMaxPages)
            b->setShortcutText(QStringLiteral("Ctrl+%1").arg(i + 1));
        b->setExpanded(m_expanded);
        b->loadIcon(m_iconDir);
        connect(b, &QAbstractButton::clicked, this, [this, b] {
            const int index = m_pageButtons.indexOf(b);
            if (index >= 0)
                m_pages->setCurrentIndex(index);
            b->setChecked(m_pages->currentIndex() == index); // a click on the current page keeps it checked
        });
        m_pageBox->addWidget(b);
        m_pageButtons.append(b);
    }
    showCurrent(m_pages->currentIndex());
    applyWidth();
}

void NavRail::showCurrent(int index)
{
    for (int i = 0; i < m_pageButtons.size(); ++i)
        m_pageButtons.at(i)->setChecked(i == index);
}

void NavRail::setExpanded(bool expanded)
{
    if (expanded == m_expanded)
        return;
    m_expanded = expanded;
    for (NavButton *b : std::as_const(m_pageButtons))
        b->setExpanded(expanded);
    m_help->setExpanded(expanded);
    m_settings->setExpanded(expanded);
    refreshToggle();
    applyWidth();
    emit expandedChanged(expanded);
}

void NavRail::refreshToggle()
{
    // The toggle shows what a press does: expand when collapsed.
    const QString name = m_expanded ? QStringLiteral("Collapse navigation") : QStringLiteral("Expand navigation");
    m_toggle->setAccessibleName(name);
    m_toggle->setToolTip(name + QStringLiteral(" (Ctrl+B)"));
    m_toggle->setGlyph(m_expanded ? QStringLiteral("nav-collapse.png") : QStringLiteral("nav-expand.png"),
                       m_expanded ? QStringLiteral("«") : QStringLiteral("»"), m_iconDir);
}

int NavRail::expandedWidth() const
{
    int w = kCollapsedWidth;
    QList<NavButton *> all = m_pageButtons;
    all << m_help << m_settings;
    for (NavButton *b : all) {
        QFont f = b->font();
        f.setBold(true);
        w = qMax(w, kCollapsedWidth + QFontMetrics(f).horizontalAdvance(b->name()) + 18);
    }
    return w;
}

void NavRail::applyWidth()
{
    // No animation: the change is instant (the request allows ≤150 ms or none).
    setFixedWidth(m_expanded ? expandedWidth() : kCollapsedWidth);
}

void NavRail::paintEvent(QPaintEvent *)
{
    const NavColors c = navColors(isDarkPalette(palette()));
    QPainter p(this);
    p.fillRect(rect(), c.rail);
    p.fillRect(QRect(width() - 1, 0, 1, height()), c.border);
}

} // namespace qs::ui
