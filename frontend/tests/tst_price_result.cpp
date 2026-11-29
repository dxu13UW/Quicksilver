// price.* payload parsing, the overlay/history wording, and the history model.
// Requirements: PC-5 (name, chaos + divine estimate, source, confidence,
// listing count), PC-6 (queued wording), PC-8 (trade link only to
// pathofexile.com/trade), PROTOCOL "price.result" (per-unit values, stack
// total, low/high for trade, unknown status = unsupported, unknown fields
// ignored), F5 history (newest first, session only).

#include "core/price_history_model.h"
#include "core/price_result.h"
#include "fake_backend.h"

#include <QSignalSpy>
#include <QTest>

using namespace qs;
using namespace qs::test;

class TestPriceResult : public QObject {
    Q_OBJECT
private slots:
    void parse_fullPricedResult()
    {
        QJsonObject p = priceResultPayload("priced");
        p.insert("future_field", 1); // ignored
        const price::Result r = price::Result::fromJson(p);
        QCOMPARE(r.status, price::Status::Priced);
        QCOMPARE(r.league, QStringLiteral("Covens"));
        QVERIFY(r.item);
        QCOMPARE(r.item->name, QStringLiteral("Headhunter"));
        QCOMPARE(r.item->baseType, QStringLiteral("Leather Belt"));
        QCOMPARE(r.item->itemLevel.value_or(0), 84);
        QVERIFY(!r.item->links);
        QCOMPARE(r.source, QStringLiteral("poe_ninja"));
        QCOMPARE(r.median->chaos, 9120.0);
        QCOMPARE(r.median->divine, 43.8);
        QVERIFY(!r.low && !r.high && !r.stackTotal);
        QCOMPARE(r.confidence, QStringLiteral("high"));
        QCOMPARE(r.listingCount.value_or(0), 312);
        QCOMPARE(r.fetchedAt, QDateTime(QDate(2026, 11, 23), QTime(18, 0), QTimeZone::UTC));
        QVERIFY(!r.stale);
        QVERIFY(!r.tradeUrl.isValid());
        QVERIFY(!r.canCheckLive);
    }

    void parse_notAnItem_andUnknownStatus()
    {
        const price::Result n = price::Result::fromJson(priceResultPayload("not_an_item"));
        QCOMPARE(n.status, price::Status::NotAnItem);
        QVERIFY(!n.item);
        QVERIFY(n.league.isEmpty());
        const price::Result u = price::Result::fromJson(QJsonObject{{"status", "brand_new"}});
        QCOMPARE(u.status, price::Status::Unsupported);
        QCOMPARE(u.rawStatus, QStringLiteral("brand_new"));
        const price::Result e = price::Result::fromJson(QJsonObject{});
        QCOMPARE(e.status, price::Status::Unsupported);
    }

    void tradeUrl_onlyPathOfExileTrade_data()
    {
        QTest::addColumn<QString>("url");
        QTest::addColumn<bool>("accepted");
        QTest::newRow("search") << "https://www.pathofexile.com/trade/search/Covens/Ab3dE9" << true;
        QTest::newRow("http") << "http://www.pathofexile.com/trade/search/Covens/x" << false;
        QTest::newRow("other host") << "https://evil.example/trade/search/Covens/x" << false;
        QTest::newRow("lookalike") << "https://www.pathofexile.com.evil.example/trade/x" << false;
        QTest::newRow("userinfo") << "https://a@www.pathofexile.com/trade/x" << false;
        QTest::newRow("not trade") << "https://www.pathofexile.com/forum" << false;
        QTest::newRow("file") << "file:///C:/Windows/system32/calc.exe" << false;
    }
    void tradeUrl_onlyPathOfExileTrade()
    {
        QFETCH(QString, url);
        QFETCH(bool, accepted);
        QCOMPARE(price::safeTradeUrl(url).isValid(), accepted);
        QVERIFY(!price::safeTradeUrl(QJsonValue::Null).isValid());
    }

    void wording_estimateRangeStack()
    {
        QCOMPARE(price::estimateText({9120.0, 43.8}), QStringLiteral("9,120 c  ·  43.8 div"));
        QCOMPARE(price::estimateText({0.25, 0.00125}), QStringLiteral("0.25 c  ·  0.00125 div"));
        QCOMPARE(price::estimateText({9.5, 0.0475}), QStringLiteral("9.5 c  ·  0.0475 div"));
        QCOMPARE(price::estimateText({20, 0.1}), QStringLiteral("20 c  ·  0.1 div"));

        QJsonObject p = priceResultPayload("priced");
        p.insert("source", "trade_api");
        p.insert("price", QJsonObject{{"median", priceValue(110, 0.55)},
                                      {"low", priceValue(80, 0.4)},
                                      {"high", priceValue(140, 0.7)},
                                      {"stack_total", QJsonValue::Null}});
        price::Result r = price::Result::fromJson(p);
        QCOMPARE(price::rangeText(r), QStringLiteral("Range 80 – 140 c"));
        QCOMPARE(price::stackText(r), QString());

        QJsonObject item = itemSummary("Chaos Orb", "Chaos Orb", "currency", "Stackable Currency");
        item.insert("stack_size", 20);
        p = priceResultPayload("priced");
        p.insert("item", item);
        p.insert("price", QJsonObject{{"median", priceValue(1, 0.005)}, {"stack_total", priceValue(20, 0.1)}});
        r = price::Result::fromJson(p);
        QCOMPARE(price::rangeText(r), QString());
        QCOMPARE(price::stackText(r), QStringLiteral("Whole stack of 20: 20 c · 0.1 div"));
    }

    void display_singleCurrency()
    {
        // divine: median, range and stack in divine only.
        QJsonObject p = priceResultPayload("priced");
        p.insert("source", "trade_api");
        p.insert("price", QJsonObject{{"median", priceValue(600, 3.0)},
                                      {"low", priceValue(400, 2.0)},
                                      {"high", priceValue(1000, 5.0)},
                                      {"display", "divine"}});
        price::Result r = price::Result::fromJson(p);
        QCOMPARE(r.display, price::Display::Divine);
        QCOMPARE(price::estimateText(r), QStringLiteral("3 div"));
        QCOMPARE(price::rangeText(r), QStringLiteral("Range 2 – 5 div"));
        p.insert("price", QJsonObject{{"median", priceValue(9120, 43.8)}, {"display", "divine"}});
        QCOMPARE(price::estimateText(price::Result::fromJson(p)), QStringLiteral("43.8 div"));
        p.insert("price", QJsonObject{{"median", priceValue(246913.6, 1234.5678)}, {"display", "divine"}});
        QCOMPARE(price::estimateText(price::Result::fromJson(p)), QStringLiteral("1,234.57 div"));

        // chaos: median, range and stack in chaos only.
        QJsonObject item = itemSummary("Chaos Orb", "Chaos Orb", "currency", "Stackable Currency");
        item.insert("stack_size", 20);
        p = priceResultPayload("priced");
        p.insert("item", item);
        p.insert("price", QJsonObject{{"median", priceValue(2.935, 0.0147)},
                                      {"low", priceValue(2.5, 0.0125)},
                                      {"high", priceValue(3.25, 0.01625)},
                                      {"stack_total", priceValue(58.7, 0.2935)},
                                      {"display", "chaos"}});
        r = price::Result::fromJson(p);
        QCOMPARE(r.display, price::Display::Chaos);
        QCOMPARE(price::estimateText(r), QStringLiteral("2.94 c"));
        QCOMPARE(price::rangeText(r), QStringLiteral("Range 2.5 – 3.25 c"));
        QCOMPARE(price::stackText(r), QStringLiteral("Whole stack of 20: 58.7 c"));

        // A divine stack.
        QJsonObject div = itemSummary("Divine Orb", "Divine Orb", "currency", "Stackable Currency");
        div.insert("stack_size", 7);
        p.insert("item", div);
        p.insert("price", QJsonObject{{"median", priceValue(200, 1)}, {"stack_total", priceValue(1400, 7)},
                                      {"display", "divine"}});
        r = price::Result::fromJson(p);
        QCOMPARE(price::estimateText(r), QStringLiteral("1 div"));
        QCOMPARE(price::stackText(r), QStringLiteral("Whole stack of 7: 7 div"));

        // Missing (older backend) or unknown display: both, as before.
        p.insert("price", QJsonObject{{"median", priceValue(200, 1)}, {"stack_total", priceValue(1400, 7)}});
        r = price::Result::fromJson(p);
        QCOMPARE(r.display, price::Display::Both);
        QCOMPARE(price::estimateText(r), QStringLiteral("200 c  ·  1 div"));
        QCOMPARE(price::stackText(r), QStringLiteral("Whole stack of 7: 1,400 c · 7 div"));
        p.insert("price", QJsonObject{{"median", priceValue(200, 1)}, {"display", "exalted"}});
        QCOMPARE(price::Result::fromJson(p).display, price::Display::Both);

        QCOMPARE(price::divineAmount(0.0046), QStringLiteral("0.0046"));
        QCOMPARE(price::divineAmount(0), QStringLiteral("0"));
        QCOMPARE(price::divineAmount(2.5), QStringLiteral("2.5"));
    }

    void history_singleCurrency()
    {
        PriceHistoryModel m;
        QJsonObject p = priceResultPayload("priced");
        p.insert("price", QJsonObject{{"median", priceValue(600, 3)},
                                      {"low", priceValue(400, 2)},
                                      {"high", priceValue(1000, 5)},
                                      {"display", "divine"}});
        m.add(price::Result::fromJson(p), QDateTime::currentDateTime());
        p.insert("price", QJsonObject{{"median", priceValue(45, 0.225)}, {"display", "chaos"}});
        m.add(price::Result::fromJson(p), QDateTime::currentDateTime());
        QCOMPARE(m.data(m.index(1, PriceHistoryModel::EstimateCol)).toString(), QStringLiteral("3 div  (2 – 5 div)"));
        QCOMPARE(m.data(m.index(0, PriceHistoryModel::EstimateCol)).toString(), QStringLiteral("45 c"));
    }

    // price.result `match` (PROTOCOL, added 2026-11-24).
    static QJsonObject floorPayload(const QJsonValue &match)
    {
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
        if (!match.isUndefined())
            p.insert("match", match);
        return p;
    }

    void match_parse_closeFloorMissingUnknown_data()
    {
        QTest::addColumn<QJsonValue>("match");
        QTest::addColumn<bool>("floor");
        QTest::newRow("close") << QJsonValue("close") << false;
        QTest::newRow("floor") << QJsonValue("floor") << true;
        QTest::newRow("null") << QJsonValue(QJsonValue::Null) << false;
        QTest::newRow("missing") << QJsonValue(QJsonValue::Undefined) << false;
        QTest::newRow("unknown") << QJsonValue("ceiling") << false;
        QTest::newRow("not a string") << QJsonValue(1) << false;
    }

    void match_parse_closeFloorMissingUnknown()
    {
        QFETCH(QJsonValue, match);
        QFETCH(bool, floor);
        const price::Result r = price::Result::fromJson(floorPayload(match));
        QCOMPARE(r.match, floor ? price::Match::Floor : price::Match::Close);
        QCOMPARE(price::isFloor(r), floor);
        QCOMPARE(price::estimateText(r), floor ? QStringLiteral("≥ 40 c") : QStringLiteral("40 c"));
        QCOMPARE(price::rangeText(r), QStringLiteral("Range 15 – 250 c"));
    }

    void match_floor_wording()
    {
        price::Result r = price::Result::fromJson(floorPayload("floor"));
        QCOMPARE(price::floorNoteText(r), QStringLiteral("No close matches listed. Weaker similar items sell for "
                                                         "15 – 250 c, so this is likely worth more."));
        QCOMPARE(price::weakerListingText(12), QStringLiteral("12 weaker listings"));
        QCOMPARE(price::weakerListingText(1), QStringLiteral("1 weaker listing"));
        QVERIFY(price::weakerListingText(std::nullopt).isEmpty());
        // Divine display.
        QJsonObject p = floorPayload("floor");
        p.insert("price", QJsonObject{{"median", priceValue(600, 3)},
                                      {"low", priceValue(400, 2)},
                                      {"high", priceValue(1000, 5)},
                                      {"display", "divine"}});
        r = price::Result::fromJson(p);
        QCOMPARE(price::estimateText(r), QStringLiteral("≥ 3 div"));
        QCOMPARE(price::floorNoteText(r), QStringLiteral("No close matches listed. Weaker similar items sell for "
                                                         "2 – 5 div, so this is likely worth more."));
        // No range.
        p.insert("price", QJsonObject{{"median", priceValue(40, 0.2)}, {"display", "chaos"}});
        r = price::Result::fromJson(p);
        QCOMPARE(price::floorNoteText(r), QStringLiteral("No close matches listed. This price comes from weaker "
                                                         "similar items, so this is likely worth more."));
        // "floor" on a status other than priced is not a floor (PROTOCOL: null there).
        p = priceResultPayload("no_matches");
        p.insert("match", "floor");
        QVERIFY(!price::isFloor(price::Result::fromJson(p)));
    }

    void history_floor()
    {
        PriceHistoryModel m;
        m.add(price::Result::fromJson(floorPayload("close")), QDateTime::currentDateTime());
        m.add(price::Result::fromJson(floorPayload("floor")), QDateTime::currentDateTime());
        auto cell = [&](int row, int col, int role = Qt::DisplayRole) { return m.data(m.index(row, col), role).toString(); };
        QCOMPARE(cell(0, PriceHistoryModel::EstimateCol), QStringLiteral("≥ 40 c  (15 – 250 c)"));
        QCOMPARE(cell(0, PriceHistoryModel::StatusCol), QStringLiteral("Floor price, low confidence"));
        QCOMPARE(cell(0, PriceHistoryModel::EstimateCol, Qt::ToolTipRole),
                 QStringLiteral("No close matches listed. Weaker similar items sell for 15 – 250 c, so this is "
                                "likely worth more."));
        QCOMPARE(cell(1, PriceHistoryModel::EstimateCol), QStringLiteral("40 c  (15 – 250 c)"));
        QCOMPARE(cell(1, PriceHistoryModel::StatusCol), QStringLiteral("Priced, low confidence"));
        QCOMPARE(cell(1, PriceHistoryModel::EstimateCol, Qt::ToolTipRole), QStringLiteral("League: Covens"));
    }

    // price.result `strong_base` (PROTOCOL, added 2026-11-26): optional;
    // missing / null / malformed = not set, never an error.
    static QJsonObject strongBasePayload(const QString &status, const QJsonValue &strongBase)
    {
        QJsonObject p = priceResultPayload(status);
        QJsonObject item = itemSummary("Doom Grip", "Leviathan Gauntlets", "rare", "Gloves");
        item.insert("item_level", 86);
        p.insert("item", item);
        if (!strongBase.isUndefined())
            p.insert("strong_base", strongBase);
        else
            p.remove("strong_base");
        return p;
    }
    static QJsonObject leviathan()
    {
        return QJsonObject{{"base_type", "Leviathan Gauntlets"}, {"min_item_level", 85}, {"note", "Highest pure Armour"}};
    }

    void strongBase_parse_data()
    {
        QTest::addColumn<QJsonValue>("strongBase");
        QTest::addColumn<QString>("text");
        const QString full = QStringLiteral("Strong base type! Highest pure Armour · ilvl 85+");
        QTest::newRow("present") << QJsonValue(leviathan()) << full;
        QTest::newRow("missing") << QJsonValue(QJsonValue::Undefined) << QString();
        QTest::newRow("null") << QJsonValue(QJsonValue::Null) << QString();
        QTest::newRow("string") << QJsonValue("Leviathan Gauntlets") << QString();
        QTest::newRow("number") << QJsonValue(85) << QString();
        QTest::newRow("array") << QJsonValue(QJsonArray{leviathan()}) << QString();
        QTest::newRow("empty object") << QJsonValue(QJsonObject{}) << QString();
        QTest::newRow("base_type not a string")
            << QJsonValue(QJsonObject{{"base_type", 3}, {"min_item_level", 85}, {"note", "x"}}) << QString();
        QTest::newRow("base_type blank")
            << QJsonValue(QJsonObject{{"base_type", "  "}, {"min_item_level", 85}}) << QString();
        QTest::newRow("note null")
            << QJsonValue(QJsonObject{{"base_type", "Leviathan Gauntlets"}, {"min_item_level", 85}, {"note", QJsonValue::Null}})
            << QStringLiteral("Strong base type! ilvl 85+");
        QTest::newRow("note not a string")
            << QJsonValue(QJsonObject{{"base_type", "Leviathan Gauntlets"}, {"min_item_level", 85}, {"note", 7}})
            << QStringLiteral("Strong base type! ilvl 85+");
        QTest::newRow("level missing")
            << QJsonValue(QJsonObject{{"base_type", "Leviathan Gauntlets"}, {"note", "Highest pure Armour"}})
            << QStringLiteral("Strong base type! Highest pure Armour");
        QTest::newRow("level a string")
            << QJsonValue(QJsonObject{{"base_type", "Leviathan Gauntlets"}, {"min_item_level", "85"}, {"note", "Highest pure Armour"}})
            << QStringLiteral("Strong base type! Highest pure Armour");
        QTest::newRow("level out of range")
            << QJsonValue(QJsonObject{{"base_type", "Leviathan Gauntlets"}, {"min_item_level", 1e300}})
            << QStringLiteral("Strong base type!");
    }

    void strongBase_parse()
    {
        QFETCH(QJsonValue, strongBase);
        QFETCH(QString, text);
        const price::Result r = price::Result::fromJson(strongBasePayload("priced", strongBase));
        QCOMPARE(r.strongBase.has_value(), !text.isEmpty());
        QCOMPARE(price::strongBaseText(r), text);
        // Never changes how the rest of the result reads.
        QCOMPARE(r.status, price::Status::Priced);
        QCOMPARE(price::estimateText(r), QStringLiteral("9,120 c  ·  43.8 div"));
    }

    void strongBase_fields_andEveryStatusWithAnItem()
    {
        price::Result r = price::Result::fromJson(strongBasePayload("priced", leviathan()));
        QVERIFY(r.strongBase);
        QCOMPARE(r.strongBase->baseType, QStringLiteral("Leviathan Gauntlets"));
        QCOMPARE(r.strongBase->minItemLevel, std::optional<int>(85));
        QCOMPARE(r.strongBase->note, QStringLiteral("Highest pure Armour"));
        for (const char *status : {"priced", "no_matches", "trade_link", "unsupported"}) {
            r = price::Result::fromJson(strongBasePayload(QString::fromLatin1(status), leviathan()));
            QCOMPARE(price::strongBaseText(r), QStringLiteral("Strong base type! Highest pure Armour · ilvl 85+"));
        }
        // No item (not_an_item, or an item that failed to parse): nothing shown.
        QJsonObject p = priceResultPayload("not_an_item");
        p.insert("strong_base", leviathan());
        QVERIFY(price::strongBaseText(price::Result::fromJson(p)).isEmpty());
        p = strongBasePayload("unsupported", leviathan());
        p.insert("item", QJsonValue::Null);
        QVERIFY(price::strongBaseText(price::Result::fromJson(p)).isEmpty());
    }

    void history_strongBase()
    {
        PriceHistoryModel m;
        m.add(price::Result::fromJson(strongBasePayload("priced", QJsonValue::Null)), QDateTime::currentDateTime());
        m.add(price::Result::fromJson(strongBasePayload("priced", QJsonValue("bad"))), QDateTime::currentDateTime());
        m.add(price::Result::fromJson(strongBasePayload("no_matches", leviathan())), QDateTime::currentDateTime());
        auto cell = [&](int row, int role = Qt::DisplayRole) {
            return m.data(m.index(row, PriceHistoryModel::ItemCol), role).toString();
        };
        QCOMPARE(cell(0), QStringLiteral("Doom Grip (Leviathan Gauntlets · Rare · item level 86) · Strong base"));
        QCOMPARE(cell(0, Qt::ToolTipRole), QStringLiteral("Strong base type! Highest pure Armour · ilvl 85+"));
        for (int row : {1, 2}) {
            QCOMPARE(cell(row), QStringLiteral("Doom Grip (Leviathan Gauntlets · Rare · item level 86)"));
            QCOMPARE(cell(row, Qt::ToolTipRole), QStringLiteral("League: Covens"));
        }
    }

    void wording_itemDetails()
    {
        price::ItemSummary s;
        s.name = QStringLiteral("Gale Coil");
        s.baseType = QStringLiteral("Two-Stone Ring");
        s.rarity = QStringLiteral("rare");
        s.itemLevel = 84;
        s.corrupted = true;
        QCOMPARE(price::itemTitle(s), QStringLiteral("Gale Coil"));
        QCOMPARE(price::itemDetails(s), QStringLiteral("Two-Stone Ring · Rare · item level 84 · corrupted"));

        price::ItemSummary gem;
        gem.name = QStringLiteral("Vaal Grace");
        gem.baseType = QStringLiteral("Vaal Grace");
        gem.rarity = QStringLiteral("gem");
        gem.gemLevel = 21;
        gem.gemQuality = 20;
        QCOMPARE(price::itemDetails(gem), QStringLiteral("Gem · level 21 · 20% quality"));

        price::ItemSummary body;
        body.baseType = QStringLiteral("Astral Plate");
        body.rarity = QStringLiteral("unique");
        body.links = 6;
        QCOMPARE(price::itemTitle(body), QStringLiteral("Astral Plate"));
        QCOMPARE(price::itemDetails(body), QStringLiteral("Unique · 6 links"));
        QCOMPARE(price::rarityName("divination_card"), QStringLiteral("Divination card"));
        QCOMPARE(price::itemTitle({}), QStringLiteral("Unnamed item"));
    }

    void wording_metaPendingReasonsErrors()
    {
        QCOMPARE(price::sourceText("poe_ninja"), QStringLiteral("poe.ninja"));
        QCOMPARE(price::sourceText("trade_api"), QStringLiteral("trade site listings"));
        QCOMPARE(price::confidenceText("low"), QStringLiteral("Low confidence"));
        QCOMPARE(price::confidenceText(""), QString());
        QCOMPARE(price::listingText(312), QStringLiteral("312 listings"));
        QCOMPARE(price::listingText(12345), QStringLiteral("12,345 listings"));
        QCOMPARE(price::listingText(1), QStringLiteral("1 listing"));
        QCOMPARE(price::listingText(std::nullopt), QString());
        const QDateTime t(QDate(2026, 11, 23), QTime(18, 0), QTimeZone::UTC);
        QCOMPARE(price::ageText(t, t.addSecs(14 * 60)), QStringLiteral("data from 14 min ago"));
        QCOMPARE(price::ageText({}, t), QString());

        price::Pending p = price::Pending::fromJson(
            QJsonObject{{"reason", "rate_limited"}, {"wait_s", 8.2}, {"position", 2}});
        QCOMPARE(price::pendingText(p),
                 QStringLiteral("Queued behind the trade site's rate limit, ~9 s (number 2 in the queue)"));
        p = price::Pending::fromJson(QJsonObject{{"reason", "rate_limited"}, {"wait_s", QJsonValue::Null}});
        QCOMPARE(price::pendingText(p), QStringLiteral("Queued behind the trade site's rate limit"));
        p = price::Pending::fromJson(QJsonObject{{"reason", "something_else"}, {"wait_s", 0.2}});
        QCOMPARE(price::pendingText(p), QStringLiteral("Waiting for the trade site, ~1 s"));

        QVERIFY(price::tradeLinkReasonText("trade_api_disabled").contains(QStringLiteral("switched off")));
        QVERIFY(price::tradeLinkReasonText("trade_api_unavailable").contains(QStringLiteral("right now")));
        QVERIFY(!price::tradeLinkReasonText("").isEmpty());

        QCOMPARE(price::errorText("not_connected", {}).title, QStringLiteral("Backend not connected"));
        QCOMPARE(price::errorText("disconnected", {}).title, QStringLiteral("Backend not connected"));
        QCOMPARE(price::errorText("upstream_unavailable", "ignored").title, QStringLiteral("No price data"));
        QVERIFY(!price::errorText("upstream_unavailable", "SERVER TEXT").body.contains("SERVER TEXT"));
        QCOMPARE(price::errorText("internal", {}).title, QStringLiteral("Price check failed"));
        QCOMPARE(price::errorText("weird", "Shown as is.").body, QStringLiteral("Shown as is."));
    }

    void history_newestFirst_cells()
    {
        PriceHistoryModel m;
        QCOMPARE(m.columnCount(), int(PriceHistoryModel::ColumnCount));
        QCOMPARE(m.headerData(PriceHistoryModel::EstimateCol, Qt::Horizontal).toString(),
                 QStringLiteral("Estimate (each)"));
        const QDateTime t0(QDate(2026, 11, 23), QTime(20, 1, 2));
        m.add(price::Result::fromJson(priceResultPayload("priced")), t0);
        QJsonObject trade = priceResultPayload("priced");
        trade.insert("item", itemSummary("Gale Coil", "Two-Stone Ring", "rare", "Rings"));
        trade.insert("source", "trade_api");
        trade.insert("stale", true);
        trade.insert("confidence", "medium");
        trade.insert("price", QJsonObject{{"median", priceValue(110, 0.55)},
                                          {"low", priceValue(80, 0.4)},
                                          {"high", priceValue(140, 0.7)}});
        QSignalSpy inserted(&m, &QAbstractItemModel::rowsInserted);
        m.add(price::Result::fromJson(trade), t0.addSecs(30));
        m.add(price::Result::fromJson(priceResultPayload("not_an_item")), t0.addSecs(60));
        QCOMPARE(inserted.count(), 2);
        QCOMPARE(inserted.at(0).at(1).toInt(), 0); // inserted at the top
        QCOMPARE(m.rowCount(), 3);

        auto cell = [&](int row, int col) { return m.data(m.index(row, col)).toString(); };
        // Row 0: newest (not an item).
        QCOMPARE(cell(0, PriceHistoryModel::TimeCol), QStringLiteral("20:02:02"));
        QCOMPARE(cell(0, PriceHistoryModel::ItemCol), QStringLiteral("(not an item)"));
        QCOMPARE(cell(0, PriceHistoryModel::EstimateCol), QStringLiteral("–"));
        QCOMPARE(cell(0, PriceHistoryModel::SourceCol), QStringLiteral("–"));
        QCOMPARE(cell(0, PriceHistoryModel::StatusCol), QStringLiteral("Not an item"));
        // Row 1: the trade result.
        QCOMPARE(cell(1, PriceHistoryModel::ItemCol),
                 QStringLiteral("Gale Coil (Two-Stone Ring · Rare · item level 84)"));
        QCOMPARE(cell(1, PriceHistoryModel::EstimateCol), QStringLiteral("110 c  ·  0.55 div  (80 – 140 c)"));
        QCOMPARE(cell(1, PriceHistoryModel::SourceCol), QStringLiteral("trade site listings (stale)"));
        QCOMPARE(cell(1, PriceHistoryModel::StatusCol), QStringLiteral("Priced, medium confidence"));
        // Row 2: oldest.
        QCOMPARE(cell(2, PriceHistoryModel::TimeCol), QStringLiteral("20:01:02"));
        QCOMPARE(cell(2, PriceHistoryModel::ItemCol), QStringLiteral("Headhunter (Leather Belt · Unique)"));
        QCOMPARE(cell(2, PriceHistoryModel::SourceCol), QStringLiteral("poe.ninja"));
        QCOMPARE(m.data(m.index(2, PriceHistoryModel::ItemCol), Qt::ToolTipRole).toString(),
                 QStringLiteral("League: Covens"));

        m.clear();
        QCOMPARE(m.rowCount(), 0);
    }

    void history_capped()
    {
        PriceHistoryModel m;
        const QDateTime t0 = QDateTime::currentDateTime();
        for (int i = 0; i < PriceHistoryModel::kMaxRows + 5; ++i) {
            QJsonObject p = priceResultPayload("priced");
            p.insert("listing_count", i);
            m.add(price::Result::fromJson(p), t0.addSecs(i));
        }
        QCOMPARE(m.rowCount(), PriceHistoryModel::kMaxRows);
        QCOMPARE(m.entry(0).result.listingCount.value_or(-1), PriceHistoryModel::kMaxRows + 4); // newest kept
    }
};

QTEST_MAIN(TestPriceResult)
#include "tst_price_result.moc"
