// Currency icons in the views (Stretch "Currency icons"), offscreen against
// fake_backend.h: the dashboard rates table (icon beside the name, header
// icons, the meta line), the overlay price panel (icon after each amount, a
// currency item's icon before its name), the Price checks tab (amounts and
// currency item names), the Map profit tab (field labels, figures, rate
// line). Icons are as tall as the font. Without icons, or before they arrive,
// the text is unchanged. The PNGs are coloured squares made by the test.

#include "core/currency_icons.h"
#include "core/dashboard.h"
#include "core/map_profit_store.h"
#include "core/price_history_model.h"
#include "core/protocol_client.h"
#include "fake_backend.h"
#include "ui/currency_text.h"
#include "ui/map_profit_panel.h"
#include "ui/overlay_window.h"
#include "ui/price_history_panel.h"
#include "ui/rates_panel.h"

#include <QApplication>
#include <QDir>
#include <QHeaderView>
#include <QTimeZone>
#include <QIcon>
#include <QLabel>
#include <QSignalSpy>
#include <QTableView>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>

using namespace qs;
using namespace qs::test;

namespace {
const QColor kChaos(255, 0, 0);
const QColor kDivine(0, 0, 255);
const QColor kExalted(0, 255, 0);

QString makePng(const QTemporaryDir &dir, const QString &name, QColor color, int size = 64)
{
    QImage img(size, size, QImage::Format_ARGB32);
    img.fill(color);
    const QString path = dir.filePath(name);
    img.save(path, "PNG");
    return path;
}

QJsonObject sampleIcons(const QTemporaryDir &dir)
{
    return iconsUpdate({iconEntry("chaos", "Chaos Orb", makePng(dir, "chaos.png", kChaos)),
                        iconEntry("divine", "Divine Orb", makePng(dir, "divine.png", kDivine)),
                        iconEntry("exalted", "Exalted Orb", makePng(dir, "exalted.png", kExalted, 47))});
}

int countColor(const QImage &img, const QRect &area, const QColor &c)
{
    int n = 0;
    const QRect r = area.intersected(img.rect());
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x) {
            const QColor p = img.pixelColor(x, y);
            if (std::abs(p.red() - c.red()) < 8 && std::abs(p.green() - c.green()) < 8
                && std::abs(p.blue() - c.blue()) < 8)
                ++n;
        }
    return n;
}

QImage grabImage(QWidget *w) { return w->grab().toImage().convertToFormat(QImage::Format_ARGB32); }

// QS_ICONS_SNAPSHOT_DIR=<dir> + QT_QPA_PLATFORM=windows keeps real-font PNGs
// of each view with icons (offscreen has no fonts).
void snapshot(QWidget *w, const QString &name)
{
    const QString dir = qEnvironmentVariable("QS_ICONS_SNAPSHOT_DIR");
    if (!dir.isEmpty())
        w->grab().save(QDir(dir).filePath(name + QStringLiteral(".png")));
}

QLabel *labelWithPlain(QWidget *root, const QString &needle)
{
    for (QLabel *l : root->findChildren<QLabel *>())
        if (ui::plainText(l).contains(needle))
            return l;
    return nullptr;
}

struct Rig {
    FakeBackend fake;
    ProtocolClient client{QStringLiteral("0.1.0")};
    Dashboard dash;
    Rig() { dash.attach(&client); }
    bool connectWithRates()
    {
        client.open(fake.port(), QStringLiteral("t"));
        if (!QTest::qWaitFor([&] { return fake.countOf("rates.subscribe") == 1 && client.isReady(); }, 5000))
            return false;
        fake.reply(fake.requestsOf("rates.subscribe").last(), "rates.update", sampleRates("Covens"));
        return QTest::qWaitFor([&] { return dash.rates()->state() == RatesFeed::State::Ready; }, 5000);
    }
    bool pushIcons(const QJsonObject &payload)
    {
        const int gen = dash.icons()->generation();
        fake.pushIcons(payload);
        return QTest::qWaitFor([&] { return dash.icons()->generation() > gen; }, 5000);
    }
};

PriceCheck::View doneView(const QJsonObject &payload)
{
    PriceCheck::View v;
    v.phase = PriceCheck::Phase::Done;
    v.result = price::Result::fromJson(payload);
    return v;
}
} // namespace

class TestCurrencyIconsWidgets : public QObject {
    Q_OBJECT
private slots:
    void ratesTable_iconBesideName_andHeaders()
    {
        QTemporaryDir dir;
        Rig rig;
        RatesPanel panel(rig.dash.rates());
        panel.setCurrencyIcons(rig.dash.icons());
        panel.resize(700, 400);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QVERIFY(rig.connectWithRates());
        QTRY_VERIFY_WITH_TIMEOUT(panel.showingTable(), 5000);

        QTableView *table = panel.table();
        QVERIFY(qobject_cast<ui::CurrencyItemDelegate *>(table->itemDelegate()));
        // Row 0 is Divine Orb (sorted by chaos, highest first).
        const QModelIndex name = table->model()->index(0, RatesModel::Name);
        QCOMPARE(name.data().toString(), QStringLiteral("Divine Orb"));
        const QRect cell = table->visualRect(name);

        // Before icons arrive: no icon pixels, text fallback in the meta line.
        QCOMPARE(countColor(grabImage(table->viewport()), cell, kDivine), 0);
        QLabel *meta = labelWithPlain(&panel, QStringLiteral("1 divine = 200 chaos"));
        QVERIFY(meta);
        QCOMPARE(ui::iconCount(meta), 0);
        QCOMPARE(meta->textFormat(), Qt::PlainText);
        QVERIFY(!table->model()->headerData(RatesModel::Chaos, Qt::Horizontal, Qt::DecorationRole).isValid());

        QVERIFY(rig.pushIcons(sampleIcons(dir)));
        QApplication::processEvents();
        const QImage after = grabImage(table->viewport());
        const int px = table->fontMetrics().height();
        const int blue = countColor(after, cell, kDivine);
        // One square icon, font height tall, at the left of the name cell.
        QVERIFY2(blue >= (px - 2) * (px - 2) && blue <= (px + 1) * (px + 1),
                 qPrintable(QStringLiteral("%1 blue pixels, font height %2").arg(blue).arg(px)));
        // The other rows have no icon (Exalted is green and has one; Alchemy none).
        const QRect exRow = table->visualRect(table->model()->index(1, RatesModel::Name));
        QVERIFY(countColor(after, exRow, kExalted) > 0);
        const QRect alchRow = table->visualRect(table->model()->index(2, RatesModel::Name));
        QCOMPARE(countColor(after, alchRow, kExalted) + countColor(after, alchRow, kDivine)
                     + countColor(after, alchRow, kChaos),
                 0);

        snapshot(&panel, QStringLiteral("rates"));
        // Header icons on Chaos and Divine.
        QVERIFY(table->model()->headerData(RatesModel::Chaos, Qt::Horizontal, Qt::DecorationRole)
                    .value<QIcon>()
                    .availableSizes()
                    .size()
                > 0);
        QVERIFY(table->model()->headerData(RatesModel::Divine, Qt::Horizontal, Qt::DecorationRole).isValid());
        QVERIFY(!table->model()->headerData(RatesModel::Volume, Qt::Horizontal, Qt::DecorationRole).isValid());

        // Meta line: "1 [div] = 200 [c]", plain text kept for tests/fallback.
        QCOMPARE(ui::iconCount(meta), 2);
        QVERIFY(panel.metaText().contains(QStringLiteral("1 divine = 200 chaos")));
        QVERIFY(meta->text().contains(QStringLiteral("width=\"%1\"").arg(ui::currencyIconPx(meta))));

        // Icons go away with an empty list: back to text.
        QVERIFY(rig.pushIcons(iconsUpdate({})));
        QApplication::processEvents();
        QCOMPARE(ui::iconCount(meta), 0);
        QCOMPARE(countColor(grabImage(table->viewport()), cell, kDivine), 0);
    }

    void overlay_amountsAndCurrencyName()
    {
        QTemporaryDir dir;
        CurrencyIcons icons;
        OverlayWindow w;
        w.setCurrencyIcons(&icons);
        w.render(doneView(priceResultPayload("priced")));
        w.popUpNear(QPoint(100, 100), QRect(0, 0, 1920, 1080));
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        // No icons yet: plain text as before.
        QCOMPARE(w.priceText(), QStringLiteral("9,120 c  ·  43.8 div"));
        QCOMPARE(w.priceIconCount(), 0);

        // Icons arrive while the panel is open: it re-renders.
        icons.apply(sampleIcons(dir));
        QCOMPARE(w.priceIconCount(), 2);
        QCOMPARE(w.priceText(), QStringLiteral("9,120 c  ·  43.8 div")); // plain text unchanged
        QCOMPARE(w.titleIconCount(), 0);                                 // Headhunter isn't a currency
        auto *price = w.findChildren<QLabel *>().value(0);
        for (QLabel *l : w.findChildren<QLabel *>())
            if (ui::plainText(l) == w.priceText())
                price = l;
        // Font-height icons in the 16pt price line, drawn (data: URL loaded).
        const int px = ui::currencyIconPx(price);
        QCOMPARE(px, price->fontMetrics().height());
        QVERIFY(price->text().contains(QStringLiteral("width=\"%1\" height=\"%1\"").arg(px)));
        QApplication::processEvents();
        const QImage img = grabImage(&w);
        const QRect area = price->geometry();
        QVERIFY2(countColor(img, area, kChaos) >= (px - 2) * (px - 2),
                 qPrintable(QStringLiteral("chaos pixels %1, px %2").arg(countColor(img, area, kChaos)).arg(px)));
        QVERIFY(countColor(img, area, kDivine) >= (px - 2) * (px - 2));
        snapshot(&w, QStringLiteral("overlay-priced"));

        // A priced currency item: its icon before the name; range + stack lines too.
        QJsonObject ex = priceResultPayload("priced");
        ex.insert("item", itemSummary("Exalted Orb", "Exalted Orb", "currency", "Stackable Currency"));
        QJsonObject p = ex.value("price").toObject();
        p.insert("low", priceValue(14, 0.07));
        p.insert("high", priceValue(16, 0.08));
        ex.insert("price", p);
        w.render(doneView(ex));
        QCOMPARE(w.titleText(), QStringLiteral("Exalted Orb"));
        QCOMPARE(w.titleIconCount(), 1);
        QCOMPARE(w.extraText(), QStringLiteral("Range 14 – 16 c"));
        QCOMPARE(w.extraIconCount(), 1);
        w.popUpNear(QPoint(100, 100), QRect(0, 0, 1920, 1080));
        QApplication::processEvents();
        const QImage img2 = grabImage(&w);
        snapshot(&w, QStringLiteral("overlay-currency"));
        QLabel *title = labelWithPlain(&w, QStringLiteral("Exalted Orb"));
        QVERIFY(title);
        QVERIFY(countColor(img2, title->geometry(), kExalted) > 0);

        // Rich text never interprets item text: markup is shown as text.
        QJsonObject odd = priceResultPayload("priced");
        odd.insert("item", itemSummary("<b>Exalted Orb</b>", "Exalted Orb", "currency"));
        w.render(doneView(odd));
        QCOMPARE(w.titleText(), QStringLiteral("<b>Exalted Orb</b>"));
        QVERIFY(title->text().contains(QStringLiteral("&lt;b&gt;")));

        // Without a registry the panel is exactly as before.
        OverlayWindow plain;
        plain.render(doneView(priceResultPayload("priced")));
        QCOMPARE(plain.priceIconCount(), 0);
        QCOMPARE(plain.priceText(), QStringLiteral("9,120 c  ·  43.8 div"));
    }

    void historyTab_amountsAndCurrencyItem()
    {
        QTemporaryDir dir;
        CurrencyIcons icons;
        icons.apply(sampleIcons(dir));
        PriceHistoryModel model;
        PriceHistoryPanel panel(&model);
        panel.setCurrencyIcons(&icons);
        panel.resize(900, 300);
        QJsonObject ex = priceResultPayload("priced");
        ex.insert("item", itemSummary("Exalted Orb", "Exalted Orb", "currency", "Stackable Currency"));
        model.add(price::Result::fromJson(ex), QDateTime::currentDateTime());
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QTableView *table = panel.table();
        table->setColumnWidth(PriceHistoryModel::EstimateCol, 300);
        QApplication::processEvents();
        snapshot(&panel, QStringLiteral("history"));
        const QImage img = grabImage(table->viewport());
        const QRect item = table->visualRect(model.index(0, PriceHistoryModel::ItemCol));
        const QRect est = table->visualRect(model.index(0, PriceHistoryModel::EstimateCol));
        QVERIFY(countColor(img, item, kExalted) > 0);
        QVERIFY(countColor(img, est, kChaos) > 0);
        QVERIFY(countColor(img, est, kDivine) > 0);
        // Model text is unchanged (copy / tooltips / tests).
        QCOMPARE(model.index(0, PriceHistoryModel::EstimateCol).data().toString(),
                 QStringLiteral("9,120 c  ·  43.8 div"));
    }

    void mapProfitTab_labelsFiguresAndRate()
    {
        QTemporaryDir dir;
        CurrencyIcons icons;
        MapProfitStore store(dir.filePath("map_profit.ini"));
        store.setLeague("Covens");
        const QDateTime t0(QDate(2026, 12, 5), QTime(12, 0), QTimeZone::UTC);
        QVERIFY(store.record(mapprofit::Step::Start, 500, 2, 150.0, true, t0).isEmpty());
        QVERIFY(store.record(mapprofit::Step::Bought, 300, 2, std::nullopt, false, t0.addSecs(60)).isEmpty());
        MapProfitPanel panel(&store, nullptr, nullptr);
        panel.setCurrencyIcons(&icons);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QCOMPARE(panel.investmentText(), QStringLiteral("200 c"));
        auto *chaosHead = panel.findChild<QLabel *>(QStringLiteral("mapProfitChaosHead"));
        auto *investment = panel.findChild<QLabel *>(QStringLiteral("investment"));
        auto *rate = panel.findChild<QLabel *>(QStringLiteral("mapProfitRate"));
        QVERIFY(chaosHead && investment && rate);
        QCOMPARE(ui::iconCount(chaosHead), 0);
        QCOMPARE(ui::iconCount(investment), 0);

        icons.apply(sampleIcons(dir));
        QCOMPARE(ui::iconCount(chaosHead), 1);
        QCOMPARE(ui::iconCount(panel.findChild<QLabel *>(QStringLiteral("mapProfitDivinesHead"))), 1);
        QCOMPARE(ui::iconCount(investment), 1);
        // "Divine rate for this session: 150 [c] per [div] (typed by you)."
        QCOMPARE(ui::iconCount(rate), 2);
        QVERIFY(panel.rateText().startsWith(QStringLiteral("Divine rate for this session: 150 c per divine")));
        QCOMPARE(panel.investmentText(), QStringLiteral("200 c"));
        // The figure's icon follows its bigger font.
        QVERIFY(investment->text().contains(QStringLiteral("width=\"%1\"").arg(investment->fontMetrics().height())));
        QApplication::processEvents();
        const QImage img = grabImage(&panel);
        QVERIFY(countColor(img, investment->geometry().translated(investment->parentWidget()->mapTo(&panel, QPoint())),
                           kChaos)
                > 0);

        panel.resize(900, 700);
        QApplication::processEvents();
        snapshot(&panel, QStringLiteral("map-profit-session"));
        // Saved sessions table draws icons for its amounts.
        QVERIFY(store.record(mapprofit::Step::End, 900, 2, std::nullopt, false, t0.addSecs(3600)).isEmpty());
        QVERIFY(store.finish().isEmpty());
        panel.resize(900, 700);
        QApplication::processEvents();
        snapshot(&panel, QStringLiteral("map-profit"));
        QVERIFY(qobject_cast<ui::CurrencyItemDelegate *>(panel.historyTable()->itemDelegate()));
    }
};

QTEST_MAIN(TestCurrencyIconsWidgets)
#include "tst_currency_icons_widgets.moc"
