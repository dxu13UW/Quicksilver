// The overlay window and its price-check wiring (F3 window, F4 capture, F5
// result panel), offscreen.
// Requirements: NFR-UX-1 (never takes focus: window flags and attributes,
// buttons Qt::NoFocus), PC-5 (near the cursor, not over the item; name,
// chaos + divine, source, confidence, listings, age/stale; Esc / click outside
// closes), PC-6 (queued state), PC-7 ("Not an item"), PC-8 ("Open on trade
// site" opens the browser only on click), PC-9 ("Check live listings" only
// when offered; the click sends one mode "trade" request), F3 (closes when a
// new check starts or the game leaves the front), PROTOCOL price.cancel on
// dismiss. The native "doesn't become foreground" checks are
// tst_overlay_native. Also the command center's history tab (F5).

#include "core/capture_controller.h"
#include "core/price_check.h"
#include "core/price_history_model.h"
#include "core/protocol_client.h"
#include "fake_backend.h"
#include "fake_game_port.h"
#include "ui/overlay_window.h"
#include "ui/text_tone.h"
#include "ui/price_check_overlay.h"
#include "ui/price_history_panel.h"

#include <QDir>
#include <QGuiApplication>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QSignalSpy>
#include <QTableView>
#include <QTest>

using namespace qs;
using namespace qs::test;
using Phase = PriceCheck::Phase;

namespace {
struct Rig {
    FakeBackend fake;
    ProtocolClient client{QStringLiteral("0.1.0")};
    FakeGamePort port;
    CaptureController capture{&port};
    PriceCheck check;
    OverlayWindow window;
    PriceCheckOverlay overlay{&port, &check, &window};
    QList<QUrl> opened;

    Rig()
    {
        capture.setTimeoutMs(60);
        check.attach(&client);
        check.connectCapture(&capture);
        overlay.setUrlOpener([this](const QUrl &u) {
            opened.append(u);
            return true;
        });
        port.cursor = screen().center();
    }
    QRect screen() const { return QGuiApplication::primaryScreen()->geometry(); }
    bool connect()
    {
        client.open(fake.port(), QStringLiteral("t"));
        return QTest::qWaitFor([&] { return client.isReady(); }, 5000);
    }
    bool waitRequests(int n) { return QTest::qWaitFor([&] { return fake.countOf("price.request") >= n; }, 5000); }
    bool waitPhase(Phase p) { return QTest::qWaitFor([&] { return check.view().phase == p; }, 5000); }
    QJsonObject req(int i) const { return fake.requestsOf("price.request").at(i); }
    // Press, copy, and answer with this result.
    bool checkWith(const QJsonObject &result)
    {
        const int n = fake.countOf("price.request");
        port.pressHotkey();
        port.gameCopies(sampleRareItemText());
        if (!waitRequests(n + 1))
            return false;
        fake.priceResult(req(n), result);
        return waitPhase(Phase::Done);
    }
};

PriceCheck::View doneView(const QJsonObject &payload)
{
    PriceCheck::View v;
    v.phase = Phase::Done;
    v.result = price::Result::fromJson(payload);
    return v;
}

const QDateTime kNow(QDate(2026, 11, 23), QTime(18, 14), QTimeZone::UTC);
} // namespace

class TestOverlay : public QObject {
    Q_OBJECT
private slots:
    void flags_neverTakeFocus()
    {
        OverlayWindow w;
        const Qt::WindowFlags f = w.windowFlags();
        QVERIFY(f.testFlag(Qt::WindowDoesNotAcceptFocus));
        QVERIFY(f.testFlag(Qt::WindowStaysOnTopHint));
        QVERIFY(f.testFlag(Qt::FramelessWindowHint));
        QCOMPARE(w.windowType(), Qt::Tool); // no taskbar entry
        QVERIFY(w.testAttribute(Qt::WA_ShowWithoutActivating));
        QVERIFY(w.testAttribute(Qt::WA_TranslucentBackground));
        QVERIFY(!w.testAttribute(Qt::WA_QuitOnClose));
        QCOMPARE(w.focusPolicy(), Qt::NoFocus);
        const auto children = w.findChildren<QWidget *>();
        QVERIFY(children.contains(w.liveButton()));
        QVERIFY(children.contains(w.tradeButton()));
        for (QWidget *child : children)
            QCOMPARE(child->focusPolicy(), Qt::NoFocus);

        w.popUpNear(QPoint(100, 100), QRect(0, 0, 1280, 720));
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        // Not checked here: the offscreen plugin activates every window it
        // shows, whatever its flags. tst_overlay_native checks it for real.
        QVERIFY(!w.grab().isNull());
    }

    void popUp_placedNearCursor_insideScreen()
    {
        OverlayWindow w;
        const QRect bounds(0, 0, 1280, 720);
        w.popUpNear(QPoint(100, 100), bounds);
        QCOMPARE(w.width(), OverlayWindow::kPanelWidth);
        QVERIFY(w.height() > 40);
        QCOMPARE(w.pos(), QPoint(118, 118));

        QJsonObject p = priceResultPayload("priced");
        p.insert("can_check_live", true);
        w.render(doneView(p), kNow);
        w.popUpNear(QPoint(1275, 715), bounds); // bottom-right corner: flipped and clamped
        QVERIFY(bounds.contains(w.frameGeometry()));
        QVERIFY(!w.frameGeometry().contains(QPoint(1275, 715)));
    }

    // ---- Panel states (render) ----

    void panel_reading_waiting_queued()
    {
        OverlayWindow w;
        QCOMPARE(w.titleText(), QStringLiteral("Reading the item…"));
        QCOMPARE(w.stateText(), QStringLiteral("PRICE CHECK"));

        PriceCheck::View v;
        v.phase = Phase::Waiting;
        v.mode = "auto";
        v.waitingTitle = "Storm Loop";
        v.waitingDetails = "Two-Stone Ring · Rare";
        w.render(v);
        QCOMPARE(w.titleText(), QStringLiteral("Storm Loop"));
        QCOMPARE(w.detailsText(), QStringLiteral("Two-Stone Ring · Rare"));
        QCOMPARE(w.bodyText(), QStringLiteral("Looking up the price…"));
        QCOMPARE(w.stateText(), QStringLiteral("CHECKING"));
        QCOMPARE(w.priceText(), QString());
        QVERIFY(!w.liveButton()->isVisibleTo(&w));
        QVERIFY(!w.tradeButton()->isVisibleTo(&w));

        v.phase = Phase::Queued;
        v.pending = price::Pending::fromJson(QJsonObject{{"reason", "rate_limited"}, {"wait_s", 8.5}, {"position", 2}});
        w.render(v);
        QCOMPARE(w.stateText(), QStringLiteral("QUEUED"));
        QCOMPARE(w.bodyText(),
                 QStringLiteral("Queued behind the trade site's rate limit, ~9 s (number 2 in the queue)"));

        v.phase = Phase::Waiting;
        v.mode = "trade";
        w.render(v);
        QCOMPARE(w.bodyText(), QStringLiteral("Searching the trade site…"));
    }

    void panel_priced_ninja()
    {
        OverlayWindow w;
        w.render(doneView(priceResultPayload("priced")), kNow);
        QCOMPARE(w.titleText(), QStringLiteral("Headhunter"));
        QCOMPARE(w.detailsText(), QStringLiteral("Leather Belt · Unique"));
        QCOMPARE(w.priceText(), QStringLiteral("9,120 c  ·  43.8 div"));
        QCOMPARE(w.extraText(), QString());
        QCOMPARE(w.metaText(), QStringLiteral("poe.ninja · High confidence · 312 listings · data from 14 min ago"));
        QCOMPARE(w.stateText(), QStringLiteral("ESTIMATE"));
        QVERIFY(!w.staleShown());
        QVERIFY(!w.liveButton()->isVisibleTo(&w));
        QVERIFY(!w.tradeButton()->isVisibleTo(&w));
        QCOMPARE(w.bodyText(), QString());
    }

    void panel_priced_lowConfidence_stale_offersLive()
    {
        OverlayWindow w;
        QJsonObject p = priceResultPayload("priced");
        p.insert("confidence", "low");
        p.insert("listing_count", 3);
        p.insert("stale", true);
        p.insert("can_check_live", true);
        w.render(doneView(p), kNow);
        QVERIFY(w.staleShown());
        QVERIFY(w.metaText().contains(QStringLiteral("Low confidence · 3 listings")));
        QVERIFY(w.liveButton()->isVisibleTo(&w));
        QCOMPARE(w.liveButton()->text(), QStringLiteral("Check live listings"));
        QVERIFY(!w.tradeButton()->isVisibleTo(&w));
    }

    void panel_priced_trade_rangeStackAndLink()
    {
        OverlayWindow w;
        QJsonObject item = itemSummary("Gale Coil", "Two-Stone Ring", "rare", "Rings");
        QJsonObject p = priceResultPayload("priced");
        p.insert("item", item);
        p.insert("source", "trade_api");
        p.insert("confidence", "medium");
        p.insert("listing_count", 48);
        p.insert("price", QJsonObject{{"median", priceValue(110, 0.55)},
                                      {"low", priceValue(80, 0.4)},
                                      {"high", priceValue(140, 0.7)},
                                      {"stack_total", QJsonValue::Null}});
        p.insert("trade_url", "https://www.pathofexile.com/trade/search/Covens/Ab3dE9");
        w.render(doneView(p), kNow);
        QCOMPARE(w.stateText(), QStringLiteral("LIVE LISTINGS"));
        QCOMPARE(w.priceText(), QStringLiteral("110 c  ·  0.55 div"));
        QCOMPARE(w.extraText(), QStringLiteral("Range 80 – 140 c"));
        QVERIFY(w.metaText().startsWith(QStringLiteral("trade site listings · Medium confidence · 48 listings")));
        QVERIFY(w.tradeButton()->isVisibleTo(&w));
        QCOMPARE(w.tradeButton()->text(), QStringLiteral("Open on trade site"));

        QSignalSpy open(&w, &OverlayWindow::openTradeSiteClicked);
        w.tradeButton()->click();
        QCOMPARE(open.count(), 1);
        QCOMPARE(open.at(0).at(0).toUrl(), QUrl("https://www.pathofexile.com/trade/search/Covens/Ab3dE9"));

        // Stack total for stackables.
        QJsonObject stack = itemSummary("Divine Orb", "Divine Orb", "currency", "Stackable Currency");
        stack.insert("stack_size", 7);
        p = priceResultPayload("priced");
        p.insert("item", stack);
        p.insert("price", QJsonObject{{"median", priceValue(200, 1)}, {"stack_total", priceValue(1400, 7)}});
        w.render(doneView(p), kNow);
        QCOMPARE(w.titleText(), QStringLiteral("Divine Orb"));
        QCOMPARE(w.priceText(), QStringLiteral("200 c  ·  1 div"));
        QCOMPARE(w.extraText(), QStringLiteral("Whole stack of 7: 1,400 c · 7 div"));
    }

    // match "floor" (PROTOCOL, added 2026-11-24): too few close listings, so
    // the price is a floor from weaker items.
    void panel_priced_floor()
    {
        OverlayWindow w;
        QJsonObject p = priceResultPayload("priced");
        p.insert("item", itemSummary("Gale Coil", "Two-Stone Ring", "rare", "Rings"));
        p.insert("source", "trade_api");
        p.insert("confidence", "low");
        p.insert("listing_count", 12);
        p.insert("price", QJsonObject{{"median", priceValue(40, 0.2)},
                                      {"low", priceValue(15, 0.075)},
                                      {"high", priceValue(250, 1.25)},
                                      {"display", "chaos"}});
        p.insert("trade_url", "https://www.pathofexile.com/trade/search/Covens/Strict1");
        p.insert("match", "floor");
        w.render(doneView(p), kNow);
        QCOMPARE(w.stateText(), QStringLiteral("LIVE LISTINGS"));
        QCOMPARE(w.priceText(), QStringLiteral("≥ 40 c"));
        QVERIFY(w.extraText().isEmpty()); // the range is in the note
        QVERIFY(w.metaText().startsWith(QStringLiteral("trade site listings · Low confidence · 12 weaker listings")));
        QCOMPARE(w.bodyText(), QStringLiteral("No close matches listed. Weaker similar items sell for 15 – 250 c, "
                                              "so this is likely worth more."));
        QVERIFY(!w.liveButton()->isVisibleTo(&w));
        QVERIFY(w.tradeButton()->isVisibleTo(&w));
        QCOMPARE(w.tradeButton()->text(), QStringLiteral("Open strict search on trade site"));
        QSignalSpy open(&w, &OverlayWindow::openTradeSiteClicked);
        w.tradeButton()->click();
        QCOMPARE(open.count(), 1);
        QCOMPARE(open.at(0).at(0).toUrl(), QUrl("https://www.pathofexile.com/trade/search/Covens/Strict1"));

        // The same result as a close match (or an unknown match): shown as before.
        for (const QJsonValue &m : {QJsonValue("close"), QJsonValue("something_new")}) {
            p.insert("match", m);
            w.render(doneView(p), kNow);
            QCOMPARE(w.priceText(), QStringLiteral("40 c"));
            QCOMPARE(w.extraText(), QStringLiteral("Range 15 – 250 c"));
            QVERIFY(w.metaText().startsWith(QStringLiteral("trade site listings · Low confidence · 12 listings")));
            QVERIFY(w.bodyText().isEmpty());
            QCOMPARE(w.tradeButton()->text(), QStringLiteral("Open on trade site"));
        }
    }

    // strong_base (PROTOCOL, added 2026-11-26): an accent line next to (never
    // instead of) the price, for every status that has an item.
    static QJsonObject strongBase()
    {
        return QJsonObject{{"base_type", "Leviathan Gauntlets"}, {"min_item_level", 85}, {"note", "Highest pure Armour"}};
    }
    static QJsonObject gauntlets(const QString &status)
    {
        QJsonObject p = priceResultPayload(status);
        p.insert("item", itemSummary("Doom Grip", "Leviathan Gauntlets", "rare", "Gloves"));
        return p;
    }

    void panel_strongBase_everyStatusWithAnItem()
    {
        OverlayWindow w;
        const QString line = QStringLiteral("Strong base type! Highest pure Armour · ilvl 85+");
        QJsonObject p = gauntlets("priced");
        p.insert("strong_base", strongBase());
        w.render(doneView(p), kNow);
        QCOMPARE(w.strongBaseText(), line);
        QCOMPARE(w.priceText(), QStringLiteral("9,120 c  ·  43.8 div")); // the price stays
        QCOMPARE(w.titleText(), QStringLiteral("Doom Grip"));
        QVERIFY(!w.metaText().isEmpty());

        for (const char *status : {"no_matches", "trade_link", "unsupported"}) {
            p = gauntlets(QString::fromLatin1(status));
            p.insert("strong_base", strongBase());
            w.render(doneView(p), kNow);
            QCOMPARE(w.strongBaseText(), line);
            QVERIFY(!w.bodyText().isEmpty()); // the status's own message is still there
        }

        // Not an item: nothing, even if the backend sent one.
        p = priceResultPayload("not_an_item");
        p.insert("strong_base", strongBase());
        w.render(doneView(p), kNow);
        QVERIFY(w.strongBaseText().isEmpty());

        // The line goes away again for the next check, and in other phases.
        p = gauntlets("priced");
        p.insert("strong_base", strongBase());
        w.render(doneView(p), kNow);
        QVERIFY(!w.strongBaseText().isEmpty());
        w.render(PriceCheck::View{Phase::Reading});
        QVERIFY(w.strongBaseText().isEmpty());
    }

    void panel_strongBase_absentNullMalformed_showNothing_data()
    {
        QTest::addColumn<QJsonValue>("value");
        QTest::newRow("absent") << QJsonValue(QJsonValue::Undefined);
        QTest::newRow("null") << QJsonValue(QJsonValue::Null);
        QTest::newRow("string") << QJsonValue("Leviathan Gauntlets");
        QTest::newRow("no base_type") << QJsonValue(QJsonObject{{"min_item_level", 85}, {"note", "x"}});
        QTest::newRow("base_type not a string") << QJsonValue(QJsonObject{{"base_type", false}});
    }
    void panel_strongBase_absentNullMalformed_showNothing()
    {
        QFETCH(QJsonValue, value);
        OverlayWindow w;
        QJsonObject p = gauntlets("priced");
        p.remove("strong_base");
        if (!value.isUndefined())
            p.insert("strong_base", value);
        w.render(doneView(p), kNow);
        QVERIFY(w.strongBaseText().isEmpty());
        QCOMPARE(w.stateText(), QStringLiteral("ESTIMATE"));
        QCOMPARE(w.priceText(), QStringLiteral("9,120 c  ·  43.8 div"));
    }

    // It fits the fixed panel width: the panel doesn't widen, the line stays
    // inside it (a long note wraps), and the price is still shown above it.
    void panel_strongBase_fitsPanelWidth()
    {
        OverlayWindow w;
        QJsonObject p = gauntlets("priced");
        p.insert("can_check_live", true);
        p.insert("confidence", "low");
        p.insert("strong_base", strongBase());
        w.render(doneView(p), kNow);
        w.popUpNear(QPoint(100, 100), QRect(0, 0, 1280, 720));
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QCOMPARE(w.width(), OverlayWindow::kPanelWidth);
        auto *label = w.findChild<QLabel *>(QStringLiteral("strongBase"));
        QVERIFY(label && label->isVisible());
        QVERIFY(w.rect().contains(label->geometry()));
        QVERIFY(label->wordWrap());
        const int oneLine = label->height();

        QJsonObject longNote = strongBase();
        longNote.insert("note", "Highest pure Armour of any gloves base, and a common target for "
                                "influenced and fractured crafting projects");
        p.insert("strong_base", longNote);
        w.render(doneView(p), kNow);
        w.popUpNear(QPoint(100, 100), QRect(0, 0, 1280, 720));
        QCOMPARE(w.width(), OverlayWindow::kPanelWidth);
        QVERIFY(w.rect().contains(label->geometry()));
        QVERIFY(label->height() > oneLine); // wrapped, not clipped or widened
        QCOMPARE(w.priceText(), QStringLiteral("9,120 c  ·  43.8 div"));
        QVERIFY(w.liveButton()->isVisible());
        QVERIFY(w.rect().contains(w.liveButton()->geometry().translated(w.liveButton()->parentWidget()->pos())));
    }

    void panel_displayCurrency()
    {
        OverlayWindow w;
        QJsonObject item = itemSummary("Gale Coil", "Two-Stone Ring", "rare", "Rings");
        QJsonObject p = priceResultPayload("priced");
        p.insert("item", item);
        p.insert("source", "trade_api");
        p.insert("price", QJsonObject{{"median", priceValue(600, 3)},
                                      {"low", priceValue(400, 2)},
                                      {"high", priceValue(1000, 5)},
                                      {"display", "divine"}});
        w.render(doneView(p), kNow);
        QCOMPARE(w.priceText(), QStringLiteral("3 div"));
        QCOMPARE(w.extraText(), QStringLiteral("Range 2 – 5 div"));

        p.insert("price", QJsonObject{{"median", priceValue(110, 0.55)},
                                      {"low", priceValue(80, 0.4)},
                                      {"high", priceValue(140, 0.7)},
                                      {"display", "chaos"}});
        w.render(doneView(p), kNow);
        QCOMPARE(w.priceText(), QStringLiteral("110 c"));
        QCOMPARE(w.extraText(), QStringLiteral("Range 80 – 140 c"));

        QJsonObject stack = itemSummary("Chaos Orb", "Chaos Orb", "currency", "Stackable Currency");
        stack.insert("stack_size", 20);
        p = priceResultPayload("priced");
        p.insert("item", stack);
        p.insert("price", QJsonObject{{"median", priceValue(2.935, 0.0147)},
                                      {"stack_total", priceValue(58.7, 0.2935)},
                                      {"display", "chaos"}});
        w.render(doneView(p), kNow);
        QCOMPARE(w.priceText(), QStringLiteral("2.94 c"));
        QCOMPARE(w.extraText(), QStringLiteral("Whole stack of 20: 58.7 c"));

        // No display (older backend): both currencies.
        p.insert("price", QJsonObject{{"median", priceValue(2.935, 0.0147)}, {"stack_total", priceValue(58.7, 0.2935)}});
        w.render(doneView(p), kNow);
        QCOMPARE(w.priceText(), QStringLiteral("2.94 c  ·  0.0147 div"));
        QCOMPARE(w.extraText(), QStringLiteral("Whole stack of 20: 58.7 c · 0.2935 div"));
    }

    void panel_noMatches()
    {
        OverlayWindow w;
        w.render(doneView(priceResultPayload("no_matches")), kNow);
        QCOMPARE(w.stateText(), QStringLiteral("NO LISTINGS"));
        QCOMPARE(w.titleText(), QStringLiteral("Headhunter"));
        QCOMPARE(w.priceText(), QString());
        QVERIFY(!w.tradeButton()->isVisibleTo(&w));
        QJsonObject p = priceResultPayload("no_matches");
        p.insert("source", "trade_api");
        p.insert("trade_url", "https://www.pathofexile.com/trade/search/Covens/zz");
        w.render(doneView(p), kNow);
        QCOMPARE(w.bodyText(), QStringLiteral("Nothing on the trade site matches this item right now."));
        QVERIFY(w.tradeButton()->isVisibleTo(&w));
        p.insert("source", "poe_ninja");
        p.insert("trade_url", QJsonValue::Null);
        w.render(doneView(p), kNow);
        QCOMPARE(w.bodyText(), QStringLiteral("poe.ninja has no price for this item."));
    }

    void panel_tradeLink_reasons()
    {
        OverlayWindow w;
        QJsonObject p = priceResultPayload("trade_link");
        p.insert("item", itemSummary("Gale Coil", "Two-Stone Ring", "rare", "Rings"));
        p.insert("trade_url", "https://www.pathofexile.com/trade/search/Covens/q1");
        p.insert("reason", "trade_api_disabled");
        w.render(doneView(p), kNow);
        QCOMPARE(w.stateText(), QStringLiteral("TRADE SITE"));
        QCOMPARE(w.titleText(), QStringLiteral("Gale Coil"));
        QCOMPARE(w.bodyText(), price::tradeLinkReasonText("trade_api_disabled"));
        QVERIFY(w.tradeButton()->isVisibleTo(&w));
        QVERIFY(!w.liveButton()->isVisibleTo(&w));
        p.insert("reason", "trade_api_unavailable");
        w.render(doneView(p), kNow);
        QCOMPARE(w.bodyText(), price::tradeLinkReasonText("trade_api_unavailable"));

        // A link that isn't the trade site is never offered.
        p.insert("trade_url", "https://evil.example/trade/search/x");
        w.render(doneView(p), kNow);
        QVERIFY(!w.tradeButton()->isVisibleTo(&w));
        QSignalSpy open(&w, &OverlayWindow::openTradeSiteClicked);
        w.tradeButton()->click();
        QCOMPARE(open.count(), 0);
    }

    void panel_notAnItem_unsupported_unknown()
    {
        OverlayWindow w;
        w.render(doneView(priceResultPayload("not_an_item")), kNow);
        QCOMPARE(w.titleText(), QStringLiteral("Not an item"));
        QVERIFY(w.bodyText().startsWith(QStringLiteral("The copied text isn't a Path of Exile item.")));
        QCOMPARE(w.detailsText(), QString());

        QJsonObject p = priceResultPayload("unsupported");
        p.insert("message", "Quicksilver can't price Sentinels yet.");
        w.render(doneView(p), kNow);
        QCOMPARE(w.stateText(), QStringLiteral("NOT SUPPORTED"));
        QCOMPARE(w.titleText(), QStringLiteral("Headhunter"));
        QCOMPARE(w.bodyText(), QStringLiteral("Quicksilver can't price Sentinels yet."));

        w.render(doneView(QJsonObject{{"status", "from_the_future"}, {"item", QJsonValue::Null}}), kNow);
        QCOMPARE(w.stateText(), QStringLiteral("NOT SUPPORTED"));
        QCOMPARE(w.titleText(), QStringLiteral("Can't price this yet"));
        QCOMPARE(w.bodyText(), QStringLiteral("Quicksilver can't price this kind of item yet."));
    }

    void panel_errors()
    {
        OverlayWindow w;
        PriceCheck::View v;
        v.phase = Phase::Failed;
        v.errorCode = "not_connected";
        w.render(v);
        QCOMPARE(w.titleText(), QStringLiteral("Backend not connected"));
        QCOMPARE(w.stateText(), QStringLiteral("OFFLINE"));
        v.errorCode = "upstream_unavailable";
        v.errorMessage = "server words";
        w.render(v);
        QCOMPARE(w.titleText(), QStringLiteral("No price data"));
        QCOMPARE(w.stateText(), QStringLiteral("ERROR"));
        QVERIFY(!w.liveButton()->isVisibleTo(&w));
        QVERIFY(!w.tradeButton()->isVisibleTo(&w));
    }

    // UX M2: the footer hint is readable (>= 4.5:1 on the panel, >= 8 pt).
    void panel_hintReadable()
    {
        OverlayWindow w;
        auto *hint = w.findChild<QLabel *>(QStringLiteral("overlayHint"));
        QVERIFY(hint);
        QVERIFY(hint->text().startsWith(QStringLiteral("Esc or click outside to close")));
        hint->ensurePolished();
        QVERIFY(hint->font().pointSizeF() >= 8.0);
        const QColor fg = hint->palette().color(QPalette::WindowText);
        QVERIFY2(ui::contrastRatio(fg, QColor(18, 21, 26)) >= 4.5, qPrintable(fg.name()));
    }

    // Dev aid: QS_OVERLAY_SNAPSHOT_DIR=<dir> saves a PNG of each panel state.
    void snapshots()
    {
        const QString dir = qEnvironmentVariable("QS_OVERLAY_SNAPSHOT_DIR");
        if (dir.isEmpty())
            QSKIP("set QS_OVERLAY_SNAPSHOT_DIR to save panel pictures");
        QDir().mkpath(dir);
        OverlayWindow w;
        int n = 0;
        auto shot = [&](const QString &name) {
            w.popUpNear(QPoint(50, 50), QRect(0, 0, 1280, 720));
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            QVERIFY(w.grab().save(QDir(dir).filePath(QStringLiteral("%1-%2.png").arg(++n, 2, 10, QLatin1Char('0')).arg(name))));
        };
        PriceCheck::View v;
        v.phase = Phase::Queued;
        v.waitingTitle = "Gale Coil";
        v.waitingDetails = "Two-Stone Ring · Rare";
        v.pending = price::Pending::fromJson(QJsonObject{{"reason", "rate_limited"}, {"wait_s", 8.5}, {"position", 2}});
        w.render(v);
        shot("queued");
        w.render(doneView(priceResultPayload("priced")), kNow);
        shot("priced");
        QJsonObject p = priceResultPayload("priced");
        p.insert("confidence", "low");
        p.insert("listing_count", 3);
        p.insert("stale", true);
        p.insert("can_check_live", true);
        w.render(doneView(p), kNow);
        shot("low-confidence");
        p = priceResultPayload("priced");
        p.insert("item", itemSummary("Gale Coil", "Two-Stone Ring", "rare", "Rings"));
        p.insert("source", "trade_api");
        p.insert("confidence", "medium");
        p.insert("price", QJsonObject{{"median", priceValue(110, 0.55)},
                                      {"low", priceValue(80, 0.4)},
                                      {"high", priceValue(140, 0.7)}});
        p.insert("trade_url", "https://www.pathofexile.com/trade/search/Covens/Ab3dE9");
        w.render(doneView(p), kNow);
        shot("trade");
        p.insert("match", "floor");
        p.insert("confidence", "low");
        p.insert("listing_count", 12);
        p.insert("price", QJsonObject{{"median", priceValue(40, 0.2)},
                                      {"low", priceValue(15, 0.075)},
                                      {"high", priceValue(250, 1.25)},
                                      {"display", "chaos"}});
        w.render(doneView(p), kNow);
        shot("trade-floor");
        p.insert("strong_base", strongBase());
        w.render(doneView(p), kNow);
        shot("trade-floor-strong-base");
        p.remove("strong_base");
        p = priceResultPayload("trade_link");
        p.insert("item", itemSummary("Gale Coil", "Two-Stone Ring", "rare", "Rings"));
        p.insert("trade_url", "https://www.pathofexile.com/trade/search/Covens/q1");
        p.insert("reason", "trade_api_disabled");
        w.render(doneView(p), kNow);
        shot("trade-link");
        w.render(doneView(priceResultPayload("not_an_item")), kNow);
        shot("not-an-item");
        PriceCheck::View e;
        e.phase = Phase::Failed;
        e.errorCode = "not_connected";
        w.render(e);
        shot("offline");
    }

    // ---- Wiring (capture -> PriceCheck -> panel) ----

    void flow_press_result_escCloses()
    {
        Rig rig;
        QVERIFY(rig.connect());
        QVERIFY(!rig.overlay.isOpen());
        rig.port.pressHotkey();
        QVERIFY(rig.overlay.isOpen());
        QCOMPARE(rig.window.titleText(), QStringLiteral("Reading the item…"));
        QVERIFY(rig.port.escWanted);
        QVERIFY(!rig.window.frameGeometry().contains(rig.port.cursor));

        rig.port.gameCopies(sampleRareItemText());
        QCOMPARE(rig.window.titleText(), QStringLiteral("Storm Loop"));
        QCOMPARE(rig.window.bodyText(), QStringLiteral("Looking up the price…"));
        QVERIFY(rig.waitRequests(1));
        rig.fake.priceResult(rig.req(0), priceResultPayload("priced"));
        QVERIFY(rig.waitPhase(Phase::Done));
        QCOMPARE(rig.window.priceText(), QStringLiteral("9,120 c  ·  43.8 div"));
        QVERIFY(!rig.window.frameGeometry().contains(rig.port.cursor)); // re-laid out, still off the item
        QCOMPARE(rig.port.copiesSent, 1);

        QSignalSpy dismissed(&rig.overlay, &PriceCheckOverlay::dismissed);
        emit rig.port.escapePressed();
        QVERIFY(!rig.overlay.isOpen());
        QVERIFY(!rig.port.escWanted);
        QCOMPARE(dismissed.count(), 1);
        QCOMPARE(dismissed.at(0).at(0).toString(), QStringLiteral("Esc"));
        QCOMPARE(rig.check.view().phase, Phase::Idle);
        QTest::qWait(100);
        QCOMPARE(rig.fake.countOf("price.cancel"), 0); // it had finished
    }

    void flow_escWhileQueued_cancels_andLateResultDoesNotReopen()
    {
        Rig rig;
        QVERIFY(rig.connect());
        rig.fake.answerCancels(true);
        rig.port.pressHotkey();
        rig.port.gameCopies(sampleRareItemText());
        QVERIFY(rig.waitRequests(1));
        rig.fake.pricePending(rig.req(0), 12, 4);
        QVERIFY(rig.waitPhase(Phase::Queued));
        QVERIFY(rig.window.bodyText().startsWith(QStringLiteral("Queued behind the trade site's rate limit, ~12 s")));

        emit rig.port.escapePressed();
        QVERIFY(!rig.overlay.isOpen());
        QTRY_COMPARE_WITH_TIMEOUT(rig.fake.countOf("price.cancel"), 1, 5000);
        QCOMPARE(rig.fake.requestsOf("price.cancel")[0].value("payload").toObject().value("request_id"),
                 rig.req(0).value("id"));
        rig.fake.priceResult(rig.req(0), priceResultPayload("priced"));
        QTest::qWait(150);
        QVERIFY(!rig.overlay.isOpen());
    }

    void flow_clickOutsideWhileWaiting_cancels_clickInsideDoesNot()
    {
        Rig rig;
        QVERIFY(rig.connect());
        rig.port.pressHotkey();
        rig.port.gameCopies(sampleRareItemText());
        QVERIFY(rig.waitRequests(1));
        QVERIFY(rig.overlay.isOpen());
        const QRect panel = rig.window.frameGeometry();

        rig.overlay.pollMouse(); // primes (button up)
        rig.port.cursor = panel.center();
        rig.port.mouseDown = true;
        rig.overlay.pollMouse();
        QVERIFY(rig.overlay.isOpen()); // click on the panel
        rig.port.mouseDown = false;
        rig.overlay.pollMouse();

        rig.port.cursor = panel.topLeft() - QPoint(30, 30);
        rig.port.mouseDown = true;
        rig.overlay.pollMouse();
        QVERIFY(!rig.overlay.isOpen());
        QVERIFY(!rig.port.escWanted);
        QTRY_COMPARE_WITH_TIMEOUT(rig.fake.countOf("price.cancel"), 1, 5000);
        QCOMPARE(rig.port.copiesSent, 1); // closing sends nothing to the game
    }

    void flow_liveClick_sendsTradeRequest_panelStaysOpen()
    {
        Rig rig;
        QVERIFY(rig.connect());
        QJsonObject p = priceResultPayload("priced");
        p.insert("confidence", "low");
        p.insert("can_check_live", true);
        QVERIFY(rig.checkWith(p));
        QVERIFY(rig.window.liveButton()->isVisible());
        QCOMPARE(rig.fake.countOf("price.request"), 1);

        rig.window.liveButton()->click();
        QVERIFY(rig.overlay.isOpen());
        QCOMPARE(rig.window.bodyText(), QStringLiteral("Searching the trade site…"));
        QVERIFY(rig.waitRequests(2));
        QCOMPARE(rig.req(1).value("payload").toObject().value("mode").toString(), QStringLiteral("trade"));
        rig.window.liveButton()->click(); // hidden now; nothing more is sent
        QTest::qWait(100);
        QCOMPARE(rig.fake.countOf("price.request"), 2);

        QJsonObject live = priceResultPayload("priced");
        live.insert("source", "trade_api");
        live.insert("price", QJsonObject{{"median", priceValue(9000, 43)},
                                         {"low", priceValue(8800, 42)},
                                         {"high", priceValue(9500, 45)}});
        rig.fake.priceResult(rig.req(1), live);
        QVERIFY(rig.waitPhase(Phase::Done));
        QCOMPARE(rig.window.extraText(), QStringLiteral("Range 8,800 – 9,500 c"));
        QVERIFY(!rig.window.liveButton()->isVisible());
        QCOMPARE(rig.port.copiesSent, 1);
    }

    void flow_tradeLinkClick_opensBrowserOnlyOnClick()
    {
        Rig rig;
        QVERIFY(rig.connect());
        QJsonObject p = priceResultPayload("trade_link");
        p.insert("trade_url", "https://www.pathofexile.com/trade/search/Covens/q1");
        p.insert("reason", "trade_api_disabled");
        QVERIFY(rig.checkWith(p));
        QTest::qWait(50);
        QVERIFY(rig.opened.isEmpty());
        rig.window.tradeButton()->click();
        QCOMPARE(rig.opened, QList<QUrl>{QUrl("https://www.pathofexile.com/trade/search/Covens/q1")});
        QCOMPARE(rig.fake.countOf("price.request"), 1); // opening the link sends nothing
    }

    void flow_notConnected_saysSo()
    {
        Rig rig; // never connected
        rig.port.pressHotkey();
        rig.port.gameCopies(sampleRareItemText());
        QVERIFY(rig.overlay.isOpen());
        QCOMPARE(rig.window.titleText(), QStringLiteral("Backend not connected"));
    }

    void flow_buttonHeldAtOpen_doesNotClose()
    {
        Rig rig;
        rig.port.mouseDown = true; // e.g. still holding an item on the cursor
        rig.port.pressHotkey();
        rig.overlay.pollMouse();
        rig.overlay.pollMouse();
        QVERIFY(rig.overlay.isOpen());
    }

    void flow_pollTimerRunsWhileOpen()
    {
        Rig rig;
        rig.port.pressHotkey();
        QTest::qWait(3 * PriceCheckOverlay::kPollMs); // timer primes the detector
        rig.port.cursor = rig.window.frameGeometry().topLeft() - QPoint(20, 20);
        rig.port.mouseDown = true;
        QTRY_VERIFY_WITH_TIMEOUT(!rig.overlay.isOpen(), 2000);
    }

    void flow_newCheckReplacesPanel()
    {
        Rig rig;
        QVERIFY(rig.connect());
        QVERIFY(rig.checkWith(priceResultPayload("priced")));
        rig.port.cursor = rig.screen().center() - QPoint(200, 100);
        rig.port.pressHotkey();
        QVERIFY(rig.overlay.isOpen());
        QCOMPARE(rig.window.titleText(), QStringLiteral("Reading the item…"));
        QCOMPARE(rig.window.priceText(), QString());
        QVERIFY(!rig.window.frameGeometry().contains(rig.port.cursor));
        QCOMPARE(rig.port.copiesSent, 2);
    }

    void flow_timeoutShowsMessage()
    {
        Rig rig;
        rig.port.pressHotkey();
        QTRY_COMPARE_WITH_TIMEOUT(rig.window.titleText(), QStringLiteral("No item found"), 2000);
        QVERIFY(rig.overlay.isOpen());
        QCOMPARE(rig.port.sendAttempts, 1);
    }

    void flow_gameLeavesFront_closes()
    {
        Rig rig;
        rig.port.pressHotkey();
        QVERIFY(rig.overlay.isOpen());
        rig.port.setFront(false);
        QVERIFY(!rig.overlay.isOpen());
        QVERIFY(!rig.port.escWanted);
    }

    void flow_notForeground_noPanel()
    {
        Rig rig;
        rig.port.front = false;
        rig.port.pressHotkey();
        QVERIFY(!rig.overlay.isOpen());
        QCOMPARE(rig.port.sendAttempts, 0);
    }

    void flow_hotkeyUnavailable_explains()
    {
        Rig rig;
        emit rig.port.hotkeyUnavailable(QStringLiteral("Ctrl+D is already used by another program"));
        QVERIFY(rig.overlay.isOpen());
        QCOMPARE(rig.window.titleText(), QStringLiteral("Hotkey unavailable"));
        QVERIFY(rig.window.bodyText().contains(QStringLiteral("client.ini")));
        QCOMPARE(rig.port.sendAttempts, 0);
        // UX H2: with the path known, the message gives it in full.
        rig.overlay.setConfigPath(QStringLiteral("C:/Users/x/AppData/Roaming/Quicksilver/client.ini"));
        emit rig.port.hotkeyUnavailable(QStringLiteral("Ctrl+D is already used by another program"));
        QVERIFY2(rig.window.bodyText().contains(
                     QStringLiteral("C:\\Users\\x\\AppData\\Roaming\\Quicksilver\\client.ini")),
                 qPrintable(rig.window.bodyText()));
        QVERIFY(rig.window.bodyText().contains(QStringLiteral("Settings at the bottom of the sidebar > Open settings folder")));
    }

    // ---- Command center history tab ----

    void historyPanel_emptyThenRows()
    {
        PriceHistoryModel model;
        PriceHistoryPanel panel(&model);
        panel.setHotkeyName("Alt+Q");
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QVERIFY(panel.showingEmptyMessage());
        QVERIFY(panel.emptyText().contains(QStringLiteral("press Alt+Q")));
        QCOMPARE(panel.summaryText(), QString());

        model.add(price::Result::fromJson(priceResultPayload("priced")), QDateTime::currentDateTime());
        QVERIFY(!panel.showingEmptyMessage());
        QCOMPARE(panel.summaryText(), QStringLiteral("1 check"));
        QCOMPARE(panel.table()->model()->rowCount(), 1);
        model.add(price::Result::fromJson(priceResultPayload("not_an_item")), QDateTime::currentDateTime());
        QCOMPARE(panel.summaryText(), QStringLiteral("2 checks"));
        QCOMPARE(panel.table()->model()->index(0, PriceHistoryModel::ItemCol).data().toString(),
                 QStringLiteral("(not an item)"));

        auto *clear = panel.findChild<QPushButton *>();
        QVERIFY(clear && clear->isEnabled());
        clear->click();
        QVERIFY(panel.showingEmptyMessage());
        QVERIFY(!clear->isEnabled());
    }

    void history_fedByResults_only()
    {
        Rig rig;
        QVERIFY(rig.connect());
        PriceHistoryModel model;
        QObject::connect(&rig.check, &PriceCheck::resultReceived, &model, &PriceHistoryModel::add);
        QVERIFY(rig.checkWith(priceResultPayload("priced")));
        QVERIFY(rig.checkWith(priceResultPayload("no_matches")));
        // An error isn't a result.
        rig.port.pressHotkey();
        rig.port.gameCopies(sampleRareItemText());
        QVERIFY(rig.waitRequests(3));
        rig.fake.replyError(rig.req(2), "internal", "x");
        QVERIFY(rig.waitPhase(Phase::Failed));
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.entry(0).result.status, price::Status::NoMatches); // newest first
    }
};

QTEST_MAIN(TestOverlay)
#include "tst_overlay.moc"
