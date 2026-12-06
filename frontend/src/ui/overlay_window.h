#pragma once
// The overlay (F3 window, F5 content): a second top-level window, shown over
// the game.
//
// Design: the window is exactly as big as its panel. Everything outside the
// panel is simply not our window, so clicks there reach the game with no
// click-through tricks (no WS_EX_TRANSPARENT, no input regions). The rounded
// corners are fully transparent pixels of a layered window, which Windows
// also passes through.
//
// It never takes focus: Qt::WindowDoesNotAcceptFocus + WA_ShowWithoutActivating
// + Qt::Tool, and natively WS_EX_NOACTIVATE / WS_EX_TOOLWINDOW / HWND_TOPMOST
// (platform/overlay_native). Clicking the panel, its buttons included, doesn't
// activate it either: the buttons are Qt::NoFocus and react to the mouse
// alone, and the game stays the foreground window.
//
// Works over Path of Exile in Windowed or Windowed Fullscreen. Exclusive
// fullscreen is not supported (drawing over it would need injecting into the
// game, which COMPLIANCE.md forbids).
//
// Content (F5): render(PriceCheck::View) shows the check's state: reading,
// waiting / queued (PC-6), the price (PC-5: name, estimate in chaos and divine,
// source, confidence, listings, data age / stale), "no listings", the trade
// site link (PC-8), "not an item" (PC-7), "not supported", or an error. A
// strong crafting base (price.result `strong_base`) adds an accent line,
// "Strong base type! <note> · ilvl 85+", below the price (never instead of
// it), for every status that has an item. The two
// buttons only emit signals; the owner decides what a click does.

#include "core/price_check.h"

#include <QPointer>
#include <QUrl>
#include <QWidget>

class QLabel;
class QPushButton;

namespace qs {

class CurrencyIcons;

class OverlayWindow : public QWidget {
    Q_OBJECT
public:
    static constexpr int kPanelWidth = 360;

    explicit OverlayWindow(QWidget *parent = nullptr);

    // Currency icons (optional): the unit of each amount ("145.7 c") is drawn
    // as the currency's icon, after the number, and a priced currency item
    // gets its icon before its name. Re-renders when the icons change.
    void setCurrencyIcons(CurrencyIcons *icons);
    // Icons drawn in the price / title / extra / body lines (tests).
    int priceIconCount() const;
    int titleIconCount() const;
    int extraIconCount() const;

    // Panel content.
    void render(const PriceCheck::View &view, const QDateTime &now = QDateTime::currentDateTimeUtc());
    void showFailure(const QString &title, const QString &message);

    // Sizes the panel to its content, places it near cursor inside bounds
    // (overlay::placePanel) and shows it without activating it.
    void popUpNear(const QPoint &cursor, const QRect &bounds);

    // What is shown (empty when hidden), for tests.
    QString stateText() const;
    QString titleText() const;
    QString detailsText() const;
    QString priceText() const;
    QString extraText() const;
    QString strongBaseText() const;
    QString metaText() const;
    QString bodyText() const;
    bool staleShown() const;
    QPushButton *liveButton() const { return m_live; }
    QPushButton *tradeButton() const { return m_trade; }
    QUrl tradeUrl() const { return m_tradeUrl; }

signals:
    void checkLiveClicked();
    void openTradeSiteClicked(const QUrl &url);

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    struct Content {
        QString state;
        QString title;
        QStringList titleKeys; // registry keys of the item (currency icon before the name)
        QString titleColor;
        QString details;
        QString price;
        QString extra;
        QString strongBase;
        QString meta;
        bool stale = false;
        QString body;
        bool live = false;
        QUrl trade;
        QString tradeLabel; // empty = the default wording
    };
    void apply(const Content &c);
    void renderResult(const PriceCheck::View &view, const QDateTime &now, Content &c);

    QLabel *m_state = nullptr;
    QLabel *m_title = nullptr;
    QLabel *m_details = nullptr;
    QLabel *m_price = nullptr;
    QLabel *m_extra = nullptr;
    QLabel *m_strongBase = nullptr;
    QLabel *m_meta = nullptr;
    QLabel *m_stale = nullptr;
    QLabel *m_body = nullptr;
    QWidget *m_actions = nullptr;
    QPushButton *m_live = nullptr;
    QPushButton *m_trade = nullptr;
    QLabel *m_hint = nullptr;
    QUrl m_tradeUrl;
    QPointer<CurrencyIcons> m_icons;
    Content m_content;
};

} // namespace qs
