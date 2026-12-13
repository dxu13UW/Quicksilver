#include "ui/overlay_window.h"

#include "core/currency_icons.h"
#include "core/overlay_geometry.h"
#include "core/price_result.h"
#include "platform/overlay_native.h"
#include "ui/currency_text.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>

namespace qs {

namespace {
constexpr int kRadius = 10;
const char *kTitleDefault = "#eef1f4";

QLabel *makeLabel(const QString &style, QWidget *parent)
{
    auto *l = new QLabel(parent);
    l->setStyleSheet(style);
    l->setWordWrap(true);
    l->setFocusPolicy(Qt::NoFocus);
    l->setTextFormat(Qt::PlainText);
    l->setTextInteractionFlags(Qt::NoTextInteraction);
    return l;
}

QPushButton *makeButton(const QString &text, QWidget *parent)
{
    auto *b = new QPushButton(text, parent);
    // Mouse only: no focus, so a click never moves keyboard focus anywhere.
    b->setFocusPolicy(Qt::NoFocus);
    b->setAutoDefault(false);
    b->setCursor(Qt::PointingHandCursor);
    b->setStyleSheet(QStringLiteral(
        "QPushButton { color:#d9f2f1; background:rgba(70,150,148,60); border:1px solid rgba(143,211,209,120);"
        " border-radius:5px; padding:4px 10px; font-size:9pt; }"
        "QPushButton:hover { background:rgba(70,150,148,110); }"
        "QPushButton:pressed { background:rgba(70,150,148,160); }"));
    return b;
}

// A soft tint per rarity, our own palette.
QString rarityColor(const QString &rarity)
{
    if (rarity == QLatin1String("unique"))
        return QStringLiteral("#e3ad74");
    if (rarity == QLatin1String("rare"))
        return QStringLiteral("#ece08e");
    if (rarity == QLatin1String("magic"))
        return QStringLiteral("#9fb4ff");
    if (rarity == QLatin1String("gem"))
        return QStringLiteral("#6fd0c0");
    if (rarity == QLatin1String("divination_card"))
        return QStringLiteral("#a9d8ee");
    if (rarity == QLatin1String("currency"))
        return QStringLiteral("#dcd3bb");
    return QLatin1String(kTitleDefault);
}

void setItem(const std::optional<price::ItemSummary> &item, QString &title, QStringList &keys, QString &color,
             QString &details)
{
    if (!item)
        return;
    title = price::itemTitle(*item);
    for (const QString &k : {item->name, item->baseType})
        if (!k.isEmpty())
            keys << k;
    color = rarityColor(item->rarity);
    details = price::itemDetails(*item);
}
} // namespace

OverlayWindow::OverlayWindow(QWidget *parent) : QWidget(parent)
{
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus
                   | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_QuitOnClose, false); // closing the command center still quits
    setFocusPolicy(Qt::NoFocus);
    setWindowTitle(QStringLiteral("Quicksilver overlay"));
    setFixedWidth(kPanelWidth);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 12, 16, 10);
    layout->setSpacing(4);

    auto *header = new QHBoxLayout;
    auto *brand = makeLabel(QStringLiteral("color:#8fd3d1; font-size:8pt; font-weight:600; letter-spacing:1px;"), this);
    brand->setText(QStringLiteral("QUICKSILVER"));
    brand->setWordWrap(false);
    m_state = makeLabel(QStringLiteral("color:#9aa3ad; font-size:8pt; letter-spacing:1px;"), this);
    m_state->setWordWrap(false);
    m_state->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    header->addWidget(brand);
    header->addStretch(1);
    header->addWidget(m_state);
    layout->addLayout(header);
    layout->addSpacing(2);

    m_title = makeLabel(QString(), this);
    m_details = makeLabel(QStringLiteral("color:#9aa3ad; font-size:9pt;"), this);
    m_price = makeLabel(QStringLiteral("color:#f4f6f8; font-size:16pt; font-weight:600;"), this);
    m_extra = makeLabel(QStringLiteral("color:#c3c9d0; font-size:9pt;"), this);
    // Strong base: an accent line with a bar on its left, our own mint green
    // (distinct from the rarity tints and the teal buttons). Wraps, so a long
    // note grows the panel downwards instead of widening it.
    m_strongBase = makeLabel(QStringLiteral("color:#8ee6b4; font-size:9pt; font-weight:600;"
                                            " border-left:2px solid #8ee6b4; padding-left:6px;"),
                             this);
    m_strongBase->setObjectName(QStringLiteral("strongBase"));
    m_strongBase->setToolTip(QStringLiteral("A good base for crafting at this item level, whatever its price."));

    auto *metaRow = new QHBoxLayout;
    metaRow->setSpacing(6);
    m_meta = makeLabel(QStringLiteral("color:#8a949e; font-size:8pt;"), this);
    m_stale = makeLabel(QStringLiteral("color:#1a1d22; background:#e0a800; border-radius:3px; padding:0px 4px;"
                                       " font-size:7pt; font-weight:700;"),
                        this);
    m_stale->setText(QStringLiteral("STALE"));
    m_stale->setWordWrap(false);
    m_stale->setToolTip(QStringLiteral("The last refresh failed; this is older saved data."));
    metaRow->addWidget(m_meta, 1);
    metaRow->addWidget(m_stale, 0, Qt::AlignTop);

    m_body = makeLabel(QStringLiteral("color:#c3c9d0; font-size:9pt;"), this);

    m_actions = new QWidget(this);
    m_actions->setFocusPolicy(Qt::NoFocus);
    auto *actions = new QHBoxLayout(m_actions);
    actions->setContentsMargins(0, 4, 0, 0);
    actions->setSpacing(8);
    m_live = makeButton(QStringLiteral("Check live listings"), m_actions);
    m_live->setToolTip(QStringLiteral("Search the trade site for this item now (one search)"));
    m_trade = makeButton(QStringLiteral("Open on trade site"), m_actions);
    m_trade->setToolTip(QStringLiteral("Opens this search in your browser"));
    actions->addWidget(m_live);
    actions->addWidget(m_trade);
    actions->addStretch(1);
    connect(m_live, &QPushButton::clicked, this, &OverlayWindow::checkLiveClicked);
    connect(m_trade, &QPushButton::clicked, this, [this] {
        if (m_tradeUrl.isValid())
            emit openTradeSiteClicked(m_tradeUrl);
    });

    // UX M2: 8 pt in the meta colour (about 5.9:1 on the panel), not 7 pt grey.
    m_hint = makeLabel(QStringLiteral("color:#8a949e; font-size:8pt;"), this);
    m_hint->setObjectName(QStringLiteral("overlayHint"));
    m_hint->setText(QStringLiteral("Esc or click outside to close · Esc won't reach the game"));

    layout->addWidget(m_title);
    layout->addWidget(m_details);
    layout->addWidget(m_price);
    layout->addWidget(m_extra);
    layout->addWidget(m_strongBase);
    layout->addLayout(metaRow);
    layout->addWidget(m_body);
    layout->addWidget(m_actions);
    layout->addSpacing(2);
    layout->addWidget(m_hint);

    render(PriceCheck::View{PriceCheck::Phase::Reading});
}

void OverlayWindow::setCurrencyIcons(CurrencyIcons *icons)
{
    if (m_icons)
        disconnect(m_icons, nullptr, this, nullptr);
    m_icons = icons;
    if (icons)
        connect(icons, &CurrencyIcons::changed, this, [this] {
            apply(m_content);
            if (isVisible()) {
                // Keep the panel fitted to its content where it is.
                if (layout())
                    layout()->activate();
                const int h = heightForWidth(kPanelWidth);
                resize(kPanelWidth, h > 0 ? h : sizeHint().height());
            }
        });
    apply(m_content);
}

int OverlayWindow::priceIconCount() const { return ui::iconCount(m_price); }
int OverlayWindow::titleIconCount() const { return ui::iconCount(m_title); }
int OverlayWindow::extraIconCount() const { return ui::iconCount(m_extra); }

void OverlayWindow::apply(const Content &c)
{
    if (&c != &m_content)
        m_content = c;
    // Plain text, or rich text with currency icons (all other text escaped).
    auto set = [this](QLabel *l, const QString &text, const QStringList &keys = {}) {
        ui::setCurrencyText(l, text, m_icons, keys);
        l->setVisible(!text.isEmpty());
    };
    m_state->setText(c.state.toUpper());
    m_title->setStyleSheet(QStringLiteral("color:%1; font-size:12pt; font-weight:600;")
                               .arg(c.titleColor.isEmpty() ? QLatin1String(kTitleDefault) : c.titleColor));
    set(m_title, c.title, c.titleKeys);
    set(m_details, c.details);
    set(m_price, c.price);
    set(m_extra, c.extra);
    set(m_strongBase, c.strongBase);
    set(m_meta, c.meta);
    m_stale->setVisible(c.stale);
    set(m_body, c.body);
    m_tradeUrl = c.trade;
    m_live->setVisible(c.live);
    m_trade->setText(c.tradeLabel.isEmpty() ? QStringLiteral("Open on trade site") : c.tradeLabel);
    m_trade->setVisible(c.trade.isValid());
    m_actions->setVisible(c.live || c.trade.isValid());
}

void OverlayWindow::render(const PriceCheck::View &v, const QDateTime &now)
{
    using P = PriceCheck::Phase;
    Content c;
    switch (v.phase) {
    case P::Idle:
    case P::Reading:
        c.state = QStringLiteral("price check");
        c.title = QStringLiteral("Reading the item…");
        break;
    case P::CaptureFailed:
        c.state = QStringLiteral("price check");
        c.title = v.captureTitle;
        c.body = v.captureMessage;
        break;
    case P::Waiting:
    case P::Queued:
        c.state = v.phase == P::Queued ? QStringLiteral("queued") : QStringLiteral("checking");
        c.title = v.waitingTitle.isEmpty() ? QStringLiteral("Checking the price…") : v.waitingTitle;
        c.details = v.waitingDetails;
        if (v.phase == P::Queued)
            c.body = price::pendingText(v.pending);
        else
            c.body = v.mode == QLatin1String("trade") ? QStringLiteral("Searching the trade site…")
                                                      : QStringLiteral("Looking up the price…");
        break;
    case P::Done:
        renderResult(v, now, c);
        break;
    case P::Failed: {
        const price::ErrorText e = price::errorText(v.errorCode, v.errorMessage);
        const bool offline =
            v.errorCode == QLatin1String("not_connected") || v.errorCode == QLatin1String("disconnected");
        c.state = offline ? QStringLiteral("offline") : QStringLiteral("error");
        c.title = e.title;
        c.body = e.body;
        break;
    }
    }
    apply(c);
}

void OverlayWindow::renderResult(const PriceCheck::View &v, const QDateTime &now, Content &c)
{
    const price::Result &r = v.result;
    setItem(r.item, c.title, c.titleKeys, c.titleColor, c.details);
    c.strongBase = price::strongBaseText(r); // empty without an item / strong_base
    c.trade = r.tradeUrl;
    switch (r.status) {
    case price::Status::Priced: {
        c.state = r.source == QLatin1String("trade_api") ? QStringLiteral("live listings")
                                                          : QStringLiteral("estimate");
        const bool floor = price::isFloor(r);
        c.price = r.median ? price::estimateText(r) : QStringLiteral("No single estimate");
        QStringList extra;
        const QString range = price::rangeText(r);
        if (!range.isEmpty() && !floor) // a floor's range is in its note
            extra << range;
        const QString stack = price::stackText(r);
        if (!stack.isEmpty())
            extra << stack;
        c.extra = extra.join(QLatin1Char('\n'));
        QStringList meta;
        for (const QString &part : {price::sourceText(r.source), price::confidenceText(r.confidence),
                                    floor ? price::weakerListingText(r.listingCount)
                                          : price::listingText(r.listingCount),
                                    price::ageText(r.fetchedAt, now)})
            if (!part.isEmpty())
                meta << part;
        c.meta = meta.join(QStringLiteral(" · "));
        c.stale = r.stale;
        c.live = r.canCheckLive;
        if (r.canCheckLive)
            c.body = QStringLiteral("Few listings back this estimate.");
        if (floor) {
            c.body = price::floorNoteText(r);
            c.tradeLabel = QStringLiteral("Open strict search on trade site");
        }
        break;
    }
    case price::Status::NoMatches:
        c.state = QStringLiteral("no listings");
        c.body = r.source == QLatin1String("trade_api")
                     ? QStringLiteral("Nothing on the trade site matches this item right now.")
                     : QStringLiteral("%1 has no price for this item.")
                           .arg(r.source.isEmpty() ? QStringLiteral("The price source") : price::sourceText(r.source));
        break;
    case price::Status::TradeLink:
        c.state = QStringLiteral("trade site");
        if (c.title.isEmpty())
            c.title = QStringLiteral("No in-app price");
        c.body = price::tradeLinkReasonText(r.reason);
        break;
    case price::Status::NotAnItem:
        c.state = QStringLiteral("price check");
        c.title = QStringLiteral("Not an item");
        c.titleKeys.clear();
        c.titleColor.clear();
        c.details.clear();
        c.body = QStringLiteral("The copied text isn't a Path of Exile item. Hover over an item in the game and "
                                "press the hotkey again.");
        break;
    case price::Status::Unsupported:
        c.state = QStringLiteral("not supported");
        if (c.title.isEmpty())
            c.title = QStringLiteral("Can't price this yet");
        c.body = r.message.isEmpty() ? QStringLiteral("Quicksilver can't price this kind of item yet.") : r.message;
        break;
    }
}

void OverlayWindow::showFailure(const QString &title, const QString &message)
{
    Content c;
    c.state = QStringLiteral("price check");
    c.title = title;
    c.body = message;
    apply(c);
}

void OverlayWindow::popUpNear(const QPoint &cursor, const QRect &bounds)
{
    // Lay out for the new content at the fixed width, then place.
    if (layout())
        layout()->activate();
    resize(kPanelWidth, heightForWidth(kPanelWidth) > 0 ? heightForWidth(kPanelWidth) : sizeHint().height());
    const QRect r = overlay::placePanel(size(), cursor, bounds);
    setGeometry(r);
    if (!isVisible())
        show();
    platform::raiseOverlayNoActivate(winId());
}

namespace {
QString shown(const QWidget *owner, const QLabel *l)
{
    return l->isVisibleTo(owner) ? ui::plainText(l) : QString();
}
} // namespace

QString OverlayWindow::stateText() const { return m_state->text(); }
QString OverlayWindow::titleText() const { return shown(this, m_title); }
QString OverlayWindow::detailsText() const { return shown(this, m_details); }
QString OverlayWindow::priceText() const { return shown(this, m_price); }
QString OverlayWindow::extraText() const { return shown(this, m_extra); }
QString OverlayWindow::strongBaseText() const { return shown(this, m_strongBase); }
QString OverlayWindow::metaText() const { return shown(this, m_meta); }
QString OverlayWindow::bodyText() const { return shown(this, m_body); }
bool OverlayWindow::staleShown() const { return m_stale->isVisibleTo(this); }

void OverlayWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    platform::applyOverlayWindowStyle(winId());
}

void OverlayWindow::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath path;
    path.addRoundedRect(r, kRadius, kRadius);
    p.fillPath(path, QColor(18, 21, 26, 238));

    // A thin liquid-metal rim: silver at the top fading to teal.
    QLinearGradient rim(r.topLeft(), r.bottomLeft());
    rim.setColorAt(0.0, QColor(214, 222, 230, 220));
    rim.setColorAt(0.5, QColor(120, 140, 150, 160));
    rim.setColorAt(1.0, QColor(70, 150, 148, 180));
    p.setPen(QPen(QBrush(rim), 1.0));
    p.drawPath(path);
}

} // namespace qs
