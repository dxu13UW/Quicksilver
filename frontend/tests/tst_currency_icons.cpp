// Currency icons (Stretch "Currency icons"; PROTOCOL `icons.update`): the
// registry (id and name lookup, case-insensitive; full-list replace; missing,
// unreadable, relative and UNC paths give no icon; scaling), the unit finder
// for UI text, the models' icon keys, and the push arriving through the
// Dashboard's ProtocolClient (with and without a rates subscription).
// Rule 1: the client only reads local files the backend names. The PNGs here
// are coloured squares the test makes; no game artwork.

#include "core/currency_icons.h"
#include "core/dashboard.h"
#include "core/price_history_model.h"
#include "core/protocol_client.h"
#include "core/rates_model.h"
#include "fake_backend.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace qs;
using namespace qs::test;

namespace {
QString makePng(const QTemporaryDir &dir, const QString &name, QColor color, int size = 64)
{
    QImage img(size, size, QImage::Format_ARGB32);
    img.fill(color);
    const QString path = dir.filePath(name);
    img.save(path, "PNG");
    return path;
}

QString joined(const QVector<currency::Segment> &segs)
{
    QString out;
    for (const auto &s : segs)
        out += s.isIcon() ? QStringLiteral("[%1]").arg(s.keys.first()) : s.text;
    return out;
}
} // namespace

class TestCurrencyIcons : public QObject {
    Q_OBJECT
private slots:
    void lookup_byIdAndName_caseInsensitive()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CurrencyIcons icons;
        QSignalSpy changed(&icons, &CurrencyIcons::changed);
        icons.setIcons({{"chaos", "Chaos Orb", makePng(dir, "chaos.png", Qt::red)},
                        {"divine", "Divine Orb", makePng(dir, "divine.png", Qt::blue)}});
        QCOMPARE(changed.count(), 1);
        QCOMPARE(icons.entryCount(), 2);
        QVERIFY(icons.has({"chaos"}));
        QVERIFY(icons.has({"CHAOS ORB"}));
        QVERIFY(icons.has({" divine orb "}));
        QCOMPARE(icons.image("Divine").pixelColor(10, 10), QColor(Qt::blue));
        QCOMPARE(icons.image("chaos orb").pixelColor(10, 10), QColor(Qt::red));
        QVERIFY(!icons.has({"exalted"}));
        // First key that has an icon wins.
        QCOMPARE(icons.image(QStringList{"nope", "Divine Orb"}).pixelColor(1, 1), QColor(Qt::blue));
    }

    void fullListReplacesPrevious()
    {
        QTemporaryDir dir;
        CurrencyIcons icons;
        icons.setIcons({{"chaos", "Chaos Orb", makePng(dir, "c.png", Qt::red)}});
        QVERIFY(icons.has({"chaos"}));
        const int gen = icons.generation();
        icons.setIcons({{"exalted", "Exalted Orb", makePng(dir, "e.png", Qt::green)}});
        QVERIFY(icons.generation() > gen);
        QVERIFY(!icons.has({"chaos"}));
        QVERIFY(icons.has({"Exalted Orb"}));
        icons.setIcons({});
        QCOMPARE(icons.entryCount(), 0);
        QVERIFY(!icons.has({"exalted"}));
    }

    void missingUnreadableOrNonLocal_noIcon()
    {
        QTemporaryDir dir;
        QFile junk(dir.filePath("junk.png"));
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write("not a png at all");
        junk.close();
        CurrencyIcons icons;
        icons.setIcons({{"a", "A", dir.filePath("missing.png")},
                        {"b", "B", junk.fileName()},
                        {"c", "C", QStringLiteral("relative/icon.png")},
                        {"d", "D", QStringLiteral("\\\\server\\share\\icon.png")},
                        {"e", "E", QStringLiteral("//server/share/icon.png")},
                        {"f", "F", QStringLiteral("https://web.poecdn.com/x.png")},
                        {"g", "G", makePng(dir, "ok.png", Qt::yellow)}});
        for (const char *k : {"a", "b", "c", "d", "e", "f"})
            QVERIFY2(!icons.has({QString::fromLatin1(k)}), k);
        QVERIFY(icons.has({"g"}));
        QVERIFY(icons.scaled({"a"}, 16, 1.0).isNull());
        QVERIFY(icons.dataUrl({"a"}, 16, 1.0).isEmpty());

        QVERIFY(!CurrencyIcons::isLocalPath(QString()));
        QVERIFY(!CurrencyIcons::isLocalPath(QStringLiteral("\\\\?\\UNC\\server\\x.png")));
        QVERIFY(CurrencyIcons::isLocalPath(dir.filePath("x.png")));
    }

    void parse_lenient()
    {
        QVERIFY(!CurrencyIcons::parse(QJsonObject{}).has_value());
        QVERIFY(!CurrencyIcons::parse(QJsonObject{{"icons", "nope"}}).has_value());
        const auto list = CurrencyIcons::parse(QJsonObject{
            {"icons", QJsonArray{QJsonObject{{"id", "chaos"}, {"name", "Chaos Orb"}, {"path", "C:/x/c.png"},
                                             {"size", 64}, {"future", QJsonObject{}}}, // unknown fields ignored
                                 QJsonObject{{"id", "nopath"}},                       // skipped
                                 QJsonObject{{"path", "C:/x/n.png"}},                 // no id or name: skipped
                                 QJsonObject{{"name", "Divine Orb"}, {"path", "C:/x/d.png"}}, "junk"}},
            {"extra", true}});
        QVERIFY(list.has_value());
        QCOMPARE(list->size(), 2);
        QCOMPARE(list->at(0).id, QStringLiteral("chaos"));
        QCOMPARE(list->at(1).name, QStringLiteral("Divine Orb"));

        // A malformed push keeps the current list.
        QTemporaryDir dir;
        CurrencyIcons icons;
        icons.setIcons({{"chaos", "Chaos Orb", makePng(dir, "c.png", Qt::red)}});
        QSignalSpy changed(&icons, &CurrencyIcons::changed);
        icons.apply(QJsonObject{{"icons", 3}});
        QCOMPARE(changed.count(), 0);
        QVERIFY(icons.has({"chaos"}));
    }

    void scaled_sizeAndRatio()
    {
        QTemporaryDir dir;
        CurrencyIcons icons;
        // A non-square source is fitted into a square.
        QImage wide(80, 40, QImage::Format_ARGB32);
        wide.fill(Qt::green);
        wide.save(dir.filePath("wide.png"));
        icons.setIcons({{"chaos", "Chaos Orb", makePng(dir, "c.png", Qt::red, 78)},
                        {"wide", "Wide", dir.filePath("wide.png")}});
        const QImage one = icons.scaled({"chaos"}, 17, 1.0);
        QCOMPARE(one.size(), QSize(17, 17));
        QCOMPARE(one.pixelColor(8, 8), QColor(Qt::red));
        const QImage two = icons.scaled({"chaos"}, 17, 2.0);
        QCOMPARE(two.size(), QSize(34, 34)); // device pixels
        QCOMPARE(two.devicePixelRatio(), 2.0);
        const QImage w = icons.scaled({"wide"}, 20, 1.0);
        QCOMPARE(w.size(), QSize(20, 20));
        QCOMPARE(w.pixelColor(10, 1).alpha(), 0); // letterboxed
        QCOMPARE(w.pixelColor(10, 10), QColor(Qt::green));
        const QString url = icons.dataUrl({"chaos"}, 16, 1.0);
        QVERIFY(url.startsWith(QStringLiteral("data:image/png;base64,")));
        QImage back;
        QVERIFY(back.loadFromData(QByteArray::fromBase64(url.mid(22).toLatin1()), "PNG"));
        QCOMPARE(back.size(), QSize(16, 16));
    }

    void split_units()
    {
        QCOMPARE(joined(currency::split("145.7 c")), QStringLiteral("145.7 [chaos]"));
        QCOMPARE(joined(currency::split("9,120 c  ·  43.8 div")), QStringLiteral("9,120 [chaos]  ·  43.8 [divine]"));
        QCOMPARE(joined(currency::split("Range 2 – 5 div")), QStringLiteral("Range 2 – 5 [divine]"));
        QCOMPARE(joined(currency::split("≥ 40 c")), QStringLiteral("≥ 40 [chaos]"));
        QCOMPARE(joined(currency::split("−20 c")), QStringLiteral("−20 [chaos]"));
        QCOMPARE(joined(currency::split("12.3k c")), QStringLiteral("12.3k [chaos]"));
        QCOMPARE(joined(currency::split("1 divine = 200 chaos")), QStringLiteral("1 [divine] = 200 [chaos]"));
        QCOMPARE(joined(currency::split("Rate: 145 c per divine (typed).")),
                 QStringLiteral("Rate: 145 [chaos] per [divine] (typed)."));
        QCOMPARE(joined(currency::split("c per divine")), QStringLiteral("[chaos] per [divine]"));
        QCOMPARE(joined(currency::split("Recorded 12:00 · 500 c + 2 div")),
                 QStringLiteral("Recorded 12:00 · 500 [chaos] + 2 [divine]"));
        QCOMPARE(joined(currency::split("Saved 3 divines.")), QStringLiteral("Saved 3 [divine]."));
        // Not units: no number before, or the start of a longer word.
        for (const char *t : {"Type the chaos value of one divine", "3 cards", "20 divination cards", "4 copies",
                              "Chaos held", "ilvl 84", "–"})
            QVERIFY2(!currency::hasUnits(QString::fromUtf8(t)), t);
        // The texts always add up to the input.
        const QString s = QStringLiteral("a 1 c b 2 div c 3 chaos");
        QString back;
        for (const auto &seg : currency::split(s))
            back += seg.text;
        QCOMPARE(back, s);
        QVERIFY(currency::split(QString()).isEmpty());
    }

    void models_carryIconKeys()
    {
        RatesModel rates;
        RatesSnapshot snap;
        snap.league = "Covens";
        snap.rows = {RateRow{"divine", "Divine Orb", 200, 1, {}, {}}};
        rates.setSnapshot(snap);
        QCOMPARE(rates.index(0, RatesModel::Name).data(kCurrencyKeysRole).toStringList(),
                 (QStringList{"divine", "Divine Orb"}));
        QVERIFY(!rates.index(0, RatesModel::Chaos).data(kCurrencyKeysRole).isValid());

        PriceHistoryModel history;
        auto r = price::Result::fromJson(priceResultPayload());
        r.item->name = QString();
        r.item->baseType = QStringLiteral("Exalted Orb");
        r.item->rarity = QStringLiteral("currency");
        history.add(r, QDateTime::currentDateTimeUtc());
        QCOMPARE(history.index(0, PriceHistoryModel::ItemCol).data(kCurrencyKeysRole).toStringList(),
                 QStringList{"Exalted Orb"});
        QVERIFY(!history.index(0, PriceHistoryModel::EstimateCol).data(kCurrencyKeysRole).isValid());
    }

    // The push through the client that Dashboard attaches (the "router").
    void dashboard_receivesIconsUpdate()
    {
        QTemporaryDir dir;
        FakeBackend fake;
        ProtocolClient client{QStringLiteral("0.1.0")};
        Dashboard dash;
        dash.attach(&client);
        client.open(fake.port(), QStringLiteral("t"));
        QVERIFY(QTest::qWaitFor([&] { return fake.countOf("rates.subscribe") == 1 && client.isReady(); }, 5000));
        fake.reply(fake.requestsOf("rates.subscribe").last(), "rates.update", sampleRates("Covens"));
        QSignalSpy changed(dash.icons(), &CurrencyIcons::changed);
        fake.pushIcons(iconsUpdate({iconEntry("chaos", "Chaos Orb", makePng(dir, "c.png", Qt::red)),
                                    iconEntry("divine", "Divine Orb", makePng(dir, "d.png", Qt::blue))}));
        QVERIFY(changed.wait(5000));
        QVERIFY(dash.icons()->has({"chaos"}));
        QVERIFY(dash.icons()->has({"Divine Orb"}));
        // A second push replaces the list.
        fake.pushIcons(iconsUpdate({iconEntry("exalted", "Exalted Orb", makePng(dir, "e.png", Qt::green))}));
        QVERIFY(changed.wait(5000));
        QVERIFY(!dash.icons()->has({"chaos"}));
        QVERIFY(dash.icons()->has({"exalted"}));
        // Nothing is ever requested for icons.
        for (const QJsonObject &req : fake.requests)
            QVERIFY(!req.value("type").toString().startsWith(QLatin1String("icons")));
        // Rates are untouched.
        QCOMPARE(dash.rates()->model()->rowCount(), 3);
    }

    // Before any subscription (or with nothing listening for it), the push is
    // harmless: no state change elsewhere, no error.
    void iconsUpdate_withoutSubscription_isHarmless()
    {
        QTemporaryDir dir;
        FakeBackend fake;
        ProtocolClient client{QStringLiteral("0.1.0")};
        QSignalSpy pushes(&client, &ProtocolClient::pushReceived);
        client.open(fake.port(), QStringLiteral("t"));
        QVERIFY(QTest::qWaitFor([&] { return client.isReady(); }, 5000));
        fake.pushIcons(iconsUpdate({iconEntry("chaos", "Chaos Orb", makePng(dir, "c.png", Qt::red))}));
        fake.pushIcons(QJsonObject{{"icons", "garbage"}});
        QVERIFY(QTest::qWaitFor([&] {
            int n = 0;
            for (const auto &args : pushes)
                n += args.at(0).toString() == QLatin1String("icons.update");
            return n == 2;
        }, 5000));
        QVERIFY(client.isReady());

        // A Dashboard attached mid-session also ignores a malformed one.
        Dashboard dash;
        dash.attach(&client);
        fake.pushIcons(QJsonObject{{"unexpected", 1}});
        fake.pushIcons(iconsUpdate({iconEntry("chaos", "Chaos Orb", makePng(dir, "c2.png", Qt::red))}));
        QVERIFY(QTest::qWaitFor([&] { return dash.icons()->has({"chaos"}); }, 5000));
        QVERIFY(client.isReady());
    }
};

QTEST_GUILESS_MAIN(TestCurrencyIcons)
#include "tst_currency_icons.moc"
