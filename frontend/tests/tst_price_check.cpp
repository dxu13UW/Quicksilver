// The price-check flow (PriceCheck: capture -> price.request -> pending ->
// result) against a fake backend over a real WebSocket, with the fake game
// port (no Win32, no real input).
// Requirements: PC-1 + COMPLIANCE.md (one price.request per hotkey press or
// click; never on a timer, reconnect or as a retry), PC-6 (price.pending ->
// queued state), PC-7/PC-8/PC-9 (statuses; "check live listings" sends mode
// "trade" only on click), PROTOCOL "Price check" (final v1: reply sequence,
// price.cancel on a new check or dismiss, late messages ignored, replies
// matched by id), NFR-REL (disconnected: no queueing).

#include "core/capture_controller.h"
#include "core/price_check.h"
#include "core/protocol_client.h"
#include "fake_backend.h"
#include "fake_game_port.h"

#include <QSignalSpy>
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

    Rig()
    {
        check.attach(&client);
        check.connectCapture(&capture);
    }
    bool connect()
    {
        client.open(fake.port(), QStringLiteral("t"));
        return QTest::qWaitFor([&] { return client.isReady(); }, 5000);
    }
    // One hotkey press + the game answering with text.
    void pressAndCopy(const QString &text = sampleRareItemText())
    {
        port.pressHotkey();
        port.gameCopies(text);
    }
    bool waitRequests(int n) { return QTest::qWaitFor([&] { return fake.countOf("price.request") >= n; }, 5000); }
    bool waitPhase(Phase p) { return QTest::qWaitFor([&] { return check.view().phase == p; }, 5000); }
    QJsonObject req(int i) const { return fake.requestsOf("price.request").at(i); }
};
} // namespace

class TestPriceCheck : public QObject {
    Q_OBJECT
private slots:
    void onePress_oneRequest_withTextAndAutoMode()
    {
        Rig rig;
        QVERIFY(rig.connect());
        QSignalSpy changed(&rig.check, &PriceCheck::changed);
        rig.port.pressHotkey();
        QCOMPARE(rig.check.view().phase, Phase::Reading);
        QCOMPARE(rig.check.view().serial, 1);
        rig.port.gameCopies(sampleRareItemText());
        QCOMPARE(rig.check.view().phase, Phase::Waiting);
        QCOMPARE(rig.check.view().waitingTitle, QStringLiteral("Storm Loop"));
        QVERIFY(rig.waitRequests(1));
        QTest::qWait(150); // nothing else goes out
        QCOMPARE(rig.fake.countOf("price.request"), 1);
        QCOMPARE(rig.fake.requests.size(), 1);
        const QJsonObject p = rig.req(0).value("payload").toObject();
        QCOMPARE(p.value("text").toString(), sampleRareItemText()); // exactly as read (CRLF kept)
        QCOMPARE(p.value("mode").toString(), QStringLiteral("auto"));
        QCOMPARE(rig.check.openRequestId(), rig.req(0).value("id").toString());
        QCOMPARE(rig.port.copiesSent, 1);
    }

    void pendingThenResult_showsQueuedThenDone_andRecordsHistoryOnce()
    {
        Rig rig;
        QVERIFY(rig.connect());
        QSignalSpy results(&rig.check, &PriceCheck::resultReceived);
        rig.pressAndCopy();
        QVERIFY(rig.waitRequests(1));
        const QJsonObject r = rig.req(0);

        rig.fake.pricePending(r, 8.5, 2, itemSummary("Gale Coil", "Two-Stone Ring", "rare", "Rings"));
        QVERIFY(rig.waitPhase(Phase::Queued));
        QCOMPARE(rig.check.view().pending.waitS.value_or(-1), 8.5);
        QCOMPARE(rig.check.view().pending.position.value_or(-1), 2);
        QCOMPARE(rig.check.view().waitingTitle, QStringLiteral("Gale Coil"));
        QVERIFY(rig.check.isOpen());

        rig.fake.pricePending(r, QJsonValue::Null, QJsonValue::Null); // partial is fine
        QVERIFY(QTest::qWaitFor([&] { return !rig.check.view().pending.waitS.has_value(); }, 5000));
        QCOMPARE(rig.check.view().phase, Phase::Queued);

        QJsonObject res = priceResultPayload("priced");
        res.insert("source", "trade_api");
        rig.fake.priceResult(r, res);
        QVERIFY(rig.waitPhase(Phase::Done));
        QVERIFY(!rig.check.isOpen());
        QCOMPARE(rig.check.view().result.status, price::Status::Priced);
        QCOMPARE(rig.check.view().result.median->chaos, 9120.0);
        QCOMPARE(results.count(), 1);
        QCOMPARE(rig.fake.countOf("price.cancel"), 0); // finished checks aren't cancelled
        QCOMPARE(rig.fake.countOf("price.request"), 1);
    }

    void newCheck_cancelsOpenOne_andIgnoresItsLateMessages()
    {
        Rig rig;
        QVERIFY(rig.connect());
        rig.fake.answerCancels(false); // backend says: too late, result may still come
        QSignalSpy results(&rig.check, &PriceCheck::resultReceived);
        rig.pressAndCopy();
        QVERIFY(rig.waitRequests(1));
        const QJsonObject first = rig.req(0);
        rig.fake.pricePending(first, 5, 1);
        QVERIFY(rig.waitPhase(Phase::Queued));

        // Next hotkey press: the old check is cancelled right away.
        rig.port.pressHotkey();
        QCOMPARE(rig.check.view().phase, Phase::Reading);
        QVERIFY(QTest::qWaitFor([&] { return rig.fake.countOf("price.cancel") == 1; }, 5000));
        QCOMPARE(rig.fake.requestsOf("price.cancel")[0].value("payload").toObject().value("request_id").toString(),
                 first.value("id").toString());
        rig.port.gameCopies(QStringLiteral("Item Class: Belts\nRarity: Unique\nHeadhunter\nLeather Belt\n"));
        QVERIFY(rig.waitRequests(2));
        const QJsonObject second = rig.req(1);
        QVERIFY(second.value("id") != first.value("id"));

        // Late messages for the first one, out of order with the second's.
        rig.fake.pricePending(first, 1, 1);
        rig.fake.priceResult(second, priceResultPayload("priced"));
        rig.fake.priceResult(first, priceResultPayload("no_matches"));
        rig.fake.replyError(first, "internal", "late");
        QVERIFY(rig.waitPhase(Phase::Done));
        QTest::qWait(150);
        QCOMPARE(rig.check.view().phase, Phase::Done);
        QCOMPARE(rig.check.view().result.status, price::Status::Priced);
        QCOMPARE(results.count(), 1); // only the live check reaches the history
        QCOMPARE(rig.fake.countOf("price.request"), 2);
        QCOMPARE(rig.fake.countOf("price.cancel"), 1);
    }

    void newCheck_whileWaitingWithoutPending_alsoCancels()
    {
        Rig rig;
        QVERIFY(rig.connect());
        rig.fake.answerCancels(true);
        rig.pressAndCopy();
        QVERIFY(rig.waitRequests(1));
        QSignalSpy cancels(&rig.check, &PriceCheck::cancelSent);
        rig.pressAndCopy();
        QCOMPARE(cancels.count(), 1);
        QVERIFY(rig.waitRequests(2));
        QTRY_COMPARE_WITH_TIMEOUT(rig.fake.countOf("price.cancel"), 1, 5000);
    }

    void dismiss_whilePending_cancels_thenIgnoresResult()
    {
        Rig rig;
        QVERIFY(rig.connect());
        rig.fake.answerCancels(true);
        QSignalSpy results(&rig.check, &PriceCheck::resultReceived);
        rig.pressAndCopy();
        QVERIFY(rig.waitRequests(1));
        const QJsonObject r = rig.req(0);
        rig.fake.pricePending(r, 9, 3);
        QVERIFY(rig.waitPhase(Phase::Queued));

        rig.check.dismiss();
        QCOMPARE(rig.check.view().phase, Phase::Idle);
        QVERIFY(!rig.check.isOpen());
        QTRY_COMPARE_WITH_TIMEOUT(rig.fake.countOf("price.cancel"), 1, 5000);
        rig.fake.pricePending(r, 1, 1);
        rig.fake.priceResult(r, priceResultPayload("priced"));
        QTest::qWait(150);
        QCOMPARE(rig.check.view().phase, Phase::Idle);
        QCOMPARE(results.count(), 0);

        // Dismissing a finished check sends nothing.
        rig.pressAndCopy();
        QVERIFY(rig.waitRequests(2));
        rig.fake.priceResult(rig.req(1), priceResultPayload("priced"));
        QVERIFY(rig.waitPhase(Phase::Done));
        rig.check.dismiss();
        QTest::qWait(100);
        QCOMPARE(rig.fake.countOf("price.cancel"), 1);
    }

    void dismissWhileReading_sendsNothing()
    {
        Rig rig;
        QVERIFY(rig.connect());
        rig.port.pressHotkey();
        rig.check.dismiss();
        rig.port.gameCopies(sampleRareItemText());
        QTest::qWait(100);
        QCOMPARE(rig.fake.countOf("price.request"), 0);
        QCOMPARE(rig.check.view().phase, Phase::Idle);
    }

    void error_isFinal_andNeverRetried()
    {
        Rig rig;
        QVERIFY(rig.connect());
        rig.pressAndCopy();
        QVERIFY(rig.waitRequests(1));
        rig.fake.pricePending(rig.req(0), 3, 1);
        rig.fake.replyError(rig.req(0), "upstream_unavailable", "poe.ninja unreachable");
        QVERIFY(rig.waitPhase(Phase::Failed));
        QCOMPARE(rig.check.view().errorCode, QStringLiteral("upstream_unavailable"));
        QVERIFY(!rig.check.isOpen());
        QTest::qWait(300);
        QCOMPARE(rig.fake.countOf("price.request"), 1);
        QVERIFY(!rig.check.checkLive()); // nothing to re-send from an error
        QCOMPARE(rig.fake.countOf("price.request"), 1);
    }

    void checkLive_onlyWhenOffered_sendsTradeModeOnce()
    {
        Rig rig;
        QVERIFY(rig.connect());
        const QString text = QStringLiteral("Item Class: Belts\nRarity: Unique\nMageblood\nHeavy Belt\n");
        rig.pressAndCopy(text);
        QVERIFY(rig.waitRequests(1));
        QVERIFY(!rig.check.checkLive()); // no result yet
        QJsonObject res = priceResultPayload("priced");
        res.insert("confidence", "low");
        res.insert("listing_count", 2);
        res.insert("can_check_live", true);
        rig.fake.priceResult(rig.req(0), res);
        QVERIFY(rig.waitPhase(Phase::Done));
        QTest::qWait(150);
        QCOMPARE(rig.fake.countOf("price.request"), 1); // nothing until the click

        QVERIFY(rig.check.checkLive()); // the click
        QCOMPARE(rig.check.view().phase, Phase::Waiting);
        QCOMPARE(rig.check.view().mode, QStringLiteral("trade"));
        QCOMPARE(rig.check.view().waitingTitle, QStringLiteral("Headhunter")); // from the shown result
        QVERIFY(rig.waitRequests(2));
        const QJsonObject p = rig.req(1).value("payload").toObject();
        QCOMPARE(p.value("mode").toString(), QStringLiteral("trade"));
        QCOMPARE(p.value("text").toString(), text);
        QVERIFY(!rig.check.checkLive()); // a second click while it runs does nothing

        QJsonObject live = priceResultPayload("priced");
        live.insert("source", "trade_api");
        rig.fake.priceResult(rig.req(1), live);
        QVERIFY(rig.waitPhase(Phase::Done));
        QVERIFY(!rig.check.checkLive()); // can_check_live false now
        QCOMPARE(rig.fake.countOf("price.request"), 2);
        QCOMPARE(rig.port.copiesSent, 1); // the click sends nothing to the game
    }

    void everyStatus_parsed_data()
    {
        QTest::addColumn<QString>("status");
        QTest::addColumn<int>("expected");
        QTest::newRow("priced") << "priced" << int(price::Status::Priced);
        QTest::newRow("no_matches") << "no_matches" << int(price::Status::NoMatches);
        QTest::newRow("trade_link") << "trade_link" << int(price::Status::TradeLink);
        QTest::newRow("not_an_item") << "not_an_item" << int(price::Status::NotAnItem);
        QTest::newRow("unsupported") << "unsupported" << int(price::Status::Unsupported);
        QTest::newRow("unknown") << "something_new" << int(price::Status::Unsupported);
    }
    void everyStatus_parsed()
    {
        QFETCH(QString, status);
        QFETCH(int, expected);
        Rig rig;
        QVERIFY(rig.connect());
        QSignalSpy results(&rig.check, &PriceCheck::resultReceived);
        rig.pressAndCopy();
        QVERIFY(rig.waitRequests(1));
        rig.fake.priceResult(rig.req(0), priceResultPayload(status));
        QVERIFY(rig.waitPhase(Phase::Done));
        QCOMPARE(int(rig.check.view().result.status), expected);
        QCOMPARE(results.count(), 1);
    }

    // match "floor" reaches the view and the history; the floor's trade link
    // is not opened or searched by itself (one request, no extra traffic).
    void floorResult_reachesViewAndHistory()
    {
        Rig rig;
        QVERIFY(rig.connect());
        QSignalSpy results(&rig.check, &PriceCheck::resultReceived);
        rig.pressAndCopy();
        QVERIFY(rig.waitRequests(1));
        QJsonObject p = priceResultPayload("priced");
        p.insert("source", "trade_api");
        p.insert("confidence", "low");
        p.insert("price", QJsonObject{{"median", priceValue(40, 0.2)},
                                      {"low", priceValue(15, 0.075)},
                                      {"high", priceValue(250, 1.25)},
                                      {"display", "chaos"}});
        p.insert("trade_url", "https://www.pathofexile.com/trade/search/Covens/Strict1");
        p.insert("match", "floor");
        rig.fake.priceResult(rig.req(0), p);
        QVERIFY(rig.waitPhase(Phase::Done));
        QCOMPARE(rig.check.view().result.match, price::Match::Floor);
        QCOMPARE(results.count(), 1);
        QCOMPARE(results.at(0).at(0).value<price::Result>().match, price::Match::Floor);
        QCOMPARE(rig.fake.countOf("price.request"), 1);
        QCOMPARE(rig.port.copiesSent, 1);
    }

    // strong_base (PROTOCOL, added 2026-11-26) reaches the view and the
    // history when present; absent / null / malformed is just "not set" (the
    // check still completes normally, never an error), and nothing extra is
    // sent either way.
    void strongBase_reachesViewAndHistory_data()
    {
        QTest::addColumn<QJsonValue>("value");
        QTest::addColumn<bool>("set");
        QTest::newRow("present") << QJsonValue(QJsonObject{{"base_type", "Leviathan Gauntlets"},
                                                           {"min_item_level", 85},
                                                           {"note", "Highest pure Armour"}})
                                 << true;
        QTest::newRow("absent") << QJsonValue(QJsonValue::Undefined) << false;
        QTest::newRow("null") << QJsonValue(QJsonValue::Null) << false;
        QTest::newRow("malformed string") << QJsonValue("yes") << false;
        QTest::newRow("malformed object") << QJsonValue(QJsonObject{{"base", "Leviathan Gauntlets"}}) << false;
    }
    void strongBase_reachesViewAndHistory()
    {
        QFETCH(QJsonValue, value);
        QFETCH(bool, set);
        Rig rig;
        QVERIFY(rig.connect());
        QSignalSpy results(&rig.check, &PriceCheck::resultReceived);
        rig.pressAndCopy();
        QVERIFY(rig.waitRequests(1));
        QJsonObject p = priceResultPayload("no_matches");
        p.insert("item", itemSummary("Doom Grip", "Leviathan Gauntlets", "rare", "Gloves"));
        p.remove("strong_base");
        if (!value.isUndefined())
            p.insert("strong_base", value);
        rig.fake.priceResult(rig.req(0), p);
        QVERIFY(rig.waitPhase(Phase::Done));
        QCOMPARE(rig.check.view().result.status, price::Status::NoMatches);
        QCOMPARE(rig.check.view().result.strongBase.has_value(), set);
        if (set)
            QCOMPARE(rig.check.view().result.strongBase->baseType, QStringLiteral("Leviathan Gauntlets"));
        QCOMPARE(results.count(), 1);
        QCOMPARE(results.at(0).at(0).value<price::Result>().strongBase.has_value(), set);
        QCOMPARE(rig.fake.countOf("price.request"), 1);
        QCOMPARE(rig.port.copiesSent, 1);
    }

    void notConnected_showsOffline_andQueuesNothing()
    {
        Rig rig; // never connected
        rig.pressAndCopy();
        QCOMPARE(rig.check.view().phase, Phase::Failed);
        QCOMPARE(rig.check.view().errorCode, QStringLiteral("not_connected"));
        // Connecting later sends nothing by itself.
        QVERIFY(rig.connect());
        QTest::qWait(200);
        QCOMPARE(rig.fake.countOf("price.request"), 0);
        // The next press works.
        rig.pressAndCopy();
        QVERIFY(rig.waitRequests(1));
    }

    void connectionDrops_whileWaiting_failsWithoutRetry()
    {
        Rig rig;
        QVERIFY(rig.connect());
        rig.pressAndCopy();
        QVERIFY(rig.waitRequests(1));
        rig.fake.dropConnection();
        QVERIFY(rig.waitPhase(Phase::Failed));
        QCOMPARE(rig.check.view().errorCode, QStringLiteral("disconnected"));
        // Reconnect: no re-send, no cancel.
        QVERIFY(rig.connect());
        QTest::qWait(200);
        QCOMPARE(rig.fake.countOf("price.request"), 1);
        QCOMPARE(rig.fake.countOf("price.cancel"), 0);
    }

    void hugeText_notSent_shownAsNotAnItem()
    {
        Rig rig;
        QVERIFY(rig.connect());
        QSignalSpy results(&rig.check, &PriceCheck::resultReceived);
        // Exactly at the limit: sent.
        QString atLimit = QStringLiteral("Rarity: Rare\n");
        atLimit += QString(PriceCheck::kMaxTextBytes - atLimit.size(), QLatin1Char('x'));
        QCOMPARE(atLimit.toUtf8().size(), PriceCheck::kMaxTextBytes);
        rig.pressAndCopy(atLimit);
        QVERIFY(rig.waitRequests(1));
        // One byte over (counted in UTF-8: "é" is 2 bytes): not sent.
        QString over = QString(PriceCheck::kMaxTextBytes / 2, QChar(0x00E9)) + QLatin1Char('x');
        QCOMPARE(over.toUtf8().size(), PriceCheck::kMaxTextBytes + 1);
        rig.pressAndCopy(over);
        QCOMPARE(rig.check.view().phase, Phase::Done);
        QCOMPARE(rig.check.view().result.status, price::Status::NotAnItem);
        QVERIFY(!rig.check.isOpen());
        QVERIFY(!rig.check.checkLive());
        // A 2 MiB clipboard: still nothing sent, and the connection stays up.
        rig.pressAndCopy(QString(2 * 1024 * 1024, QLatin1Char('a')));
        QCOMPARE(rig.check.view().result.status, price::Status::NotAnItem);
        QTest::qWait(150);
        QCOMPARE(rig.fake.countOf("price.request"), 1);
        QVERIFY(rig.client.isReady());
        QCOMPARE(results.count(), 0); // local answers aren't history rows
    }

    void captureFailure_sendsNothing()
    {
        Rig rig;
        QVERIFY(rig.connect());
        rig.capture.setTimeoutMs(40);
        rig.port.pressHotkey();
        QVERIFY(rig.waitPhase(Phase::CaptureFailed));
        QCOMPARE(rig.check.view().captureTitle, QStringLiteral("No item found"));
        QCOMPARE(rig.fake.countOf("price.request"), 0);
    }
};

QTEST_MAIN(TestPriceCheck)
#include "tst_price_check.moc"
