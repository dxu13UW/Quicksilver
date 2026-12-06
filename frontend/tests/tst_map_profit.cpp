// Map profit tracker (F11; REQUIREMENTS SES-3): the pure math and wording
// (mapprofit::) and the per-league store (MapProfitStore, an INI file in a
// temporary folder). No widgets, no game, no backend.

#include "core/map_profit.h"
#include "core/map_profit_store.h"

#include <QDir>
#include <QFile>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

using namespace qs;
using namespace qs::mapprofit;

namespace {
const QDateTime kT0 = QDateTime(QDate(2026, 12, 5), QTime(14, 0), QTimeZone::UTC);

// The SES-3 worked example: start 500 c, after buying 380 c, end 1 div +
// 400 c at 150 c/div, 10 maps, 1 h from buying to the end.
Session workedExample()
{
    Session s;
    s.maps = 10;
    [[maybe_unused]] QString e;
    e = record(s, Step::Start, 500, 0, 150.0, false, kT0);
    e = record(s, Step::Bought, 380, 0, 150.0, false, kT0.addSecs(300));
    e = record(s, Step::End, 400, 1, 150.0, false, kT0.addSecs(300 + 3600));
    return s;
}
} // namespace

class TestMapProfit : public QObject {
    Q_OBJECT
private slots:
    // ---- Math ----

    void workedExample_SES3()
    {
        const Session s = workedExample();
        QCOMPARE(s.divineRate.value(), 150.0);
        const Summary sum = summarize(s);
        QCOMPARE(sum.startValue.value(), 500.0);
        QCOMPARE(sum.boughtValue.value(), 380.0);
        QCOMPARE(sum.endValue.value(), 550.0);
        QCOMPARE(sum.investment.value(), 120.0);
        QCOMPARE(sum.profit.value(), 50.0);
        QCOMPARE(sum.perMap.value(), 5.0);
        QCOMPARE(sum.perHour.value(), 50.0);
        QCOMPARE(sum.seconds.value(), qint64(3600));
        QCOMPARE(chaosAmount(*sum.investment), QStringLiteral("120 c"));
        QCOMPARE(signedChaos(*sum.profit), QStringLiteral("+50 c"));
        QCOMPARE(signedChaos(*sum.perMap), QStringLiteral("+5 c"));
        QCOMPARE(signedChaos(*sum.perHour), QStringLiteral("+50 c"));
        QCOMPARE(statusLine(s, sum), QStringLiteral("1 h from buying to the end."));
    }

    void perHour_usesBoughtToEnd_notStart()
    {
        Session s = workedExample();
        // A long gap between start and buying doesn't change the hourly figure.
        s.point(Step::Start).at = kT0.addDays(-1);
        QCOMPARE(summarize(s).perHour.value(), 50.0);
        // Half an hour -> twice the rate.
        s.point(Step::End).at = s.point(Step::Bought).at.addSecs(1800);
        QCOMPARE(summarize(s).perHour.value(), 100.0);
    }

    void noMaps_noPerMap()
    {
        Session s = workedExample();
        s.maps = 0;
        const Summary sum = summarize(s);
        QVERIFY(!sum.perMap);
        QCOMPARE(sum.profit.value(), 50.0);
        QVERIFY(statusLine(s, sum).contains(QStringLiteral("enter the number of maps")));
    }

    void zeroOrNegativeDuration_noPerHour()
    {
        Session s = workedExample();
        s.point(Step::End).at = s.point(Step::Bought).at;
        Summary sum = summarize(s);
        QVERIFY(!sum.perHour);
        QCOMPARE(sum.seconds.value(), qint64(0));
        QCOMPARE(sum.profit.value(), 50.0);
        QVERIFY(statusLine(s, sum).contains(QStringLiteral("no hourly figure")));
        // Clock moved back: no duration, no hourly figure, no crash.
        s.point(Step::End).at = s.point(Step::Bought).at.addSecs(-60);
        sum = summarize(s);
        QVERIFY(!sum.perHour);
        QVERIFY(!sum.seconds);
    }

    void loss_isNegative()
    {
        Session s;
        QVERIFY(record(s, Step::Start, 500, 0, std::nullopt, false, kT0).isEmpty());
        QVERIFY(record(s, Step::Bought, 300, 0, std::nullopt, false, kT0.addSecs(60)).isEmpty());
        QVERIFY(record(s, Step::End, 420, 0, std::nullopt, false, kT0.addSecs(60 + 7200)).isEmpty());
        s.maps = 8;
        const Summary sum = summarize(s);
        QCOMPARE(sum.profit.value(), -80.0);
        QCOMPARE(signedChaos(*sum.profit), QStringLiteral("−80 c"));
        QCOMPARE(signedChaos(*sum.perMap), QStringLiteral("−10 c"));
        QCOMPARE(signedChaos(*sum.perHour), QStringLiteral("−40 c"));
        QVERIFY(!s.divineRate); // chaos only: no rate needed or kept
    }

    void partialSessions()
    {
        Session s;
        QVERIFY(!summarize(s).investment);
        QCOMPARE(statusLine(s, summarize(s)), QStringLiteral("Record the start before you buy maps."));
        QVERIFY(record(s, Step::Start, 500, 0, 150.0, false, kT0).isEmpty());
        QVERIFY(!summarize(s).investment);
        QCOMPARE(statusLine(s, summarize(s)), QStringLiteral("Buy your maps, then record what you hold."));
        QVERIFY(record(s, Step::Bought, 380, 0, 150.0, false, kT0).isEmpty());
        QCOMPARE(summarize(s).investment.value(), 120.0);
        QVERIFY(!summarize(s).profit);
        QVERIFY(!summarize(s).perHour);
        QCOMPARE(statusLine(s, summarize(s)),
                 QStringLiteral("Run the maps and sell the loot, then record the end."));
    }

    // ---- Recording rules ----

    void stepsGoInOrder()
    {
        Session s;
        QVERIFY(canRecord(s, Step::Start));
        QVERIFY(!canRecord(s, Step::Bought));
        QVERIFY(!canRecord(s, Step::End));
        QCOMPARE(record(s, Step::End, 1, 0, 150.0, false, kT0), QStringLiteral("Record \"after buying\" first."));
        QCOMPARE(record(s, Step::Bought, 1, 0, 150.0, false, kT0), QStringLiteral("Record the start first."));
        QVERIFY(!s.point(Step::End).recorded && !s.point(Step::Bought).recorded);

        QVERIFY(record(s, Step::Start, 500, 0, 150.0, false, kT0).isEmpty());
        QVERIFY(canRecord(s, Step::Start)); // may be corrected until maps are bought
        QVERIFY(record(s, Step::Start, 510, 0, 150.0, false, kT0.addSecs(5)).isEmpty());
        QCOMPARE(s.point(Step::Start).chaos, 510.0);
        QVERIFY(record(s, Step::Bought, 380, 0, 150.0, false, kT0.addSecs(60)).isEmpty());
        QVERIFY(!canRecord(s, Step::Start));
        QVERIFY(!record(s, Step::Start, 1, 0, 150.0, false, kT0).isEmpty());
        QCOMPARE(s.point(Step::Start).chaos, 510.0);
        QVERIFY(record(s, Step::End, 600, 0, 150.0, false, kT0.addSecs(3600)).isEmpty());
        QVERIFY(!canRecord(s, Step::Bought));
        QVERIFY(canRecord(s, Step::End)); // the end can be recorded again
        QVERIFY(s.isComplete());
    }

    void negativeOrNonFinite_refused()
    {
        Session s;
        QVERIFY(!record(s, Step::Start, -1, 0, 150.0, false, kT0).isEmpty());
        QVERIFY(!record(s, Step::Start, 1, -1, 150.0, false, kT0).isEmpty());
        QVERIFY(!record(s, Step::Start, qQNaN(), 0, 150.0, false, kT0).isEmpty());
        QVERIFY(s.isEmpty());
        QVERIFY(!s.divineRate);
    }

    void rate_keptWithSession()
    {
        Session s;
        QVERIFY(record(s, Step::Start, 500, 2, 150.0, false, kT0).isEmpty());
        QCOMPARE(s.divineRate.value(), 150.0);
        QVERIFY(!s.rateTyped);
        // Later steps offer a different rate (the dashboard moved on): ignored.
        QVERIFY(record(s, Step::Bought, 380, 2, 180.0, false, kT0).isEmpty());
        QVERIFY(record(s, Step::End, 400, 3, 200.0, true, kT0.addSecs(3600)).isEmpty());
        QCOMPARE(s.divineRate.value(), 150.0);
        QVERIFY(!s.rateTyped);
        QCOMPARE(summarize(s).startValue.value(), 800.0);
        QCOMPARE(summarize(s).endValue.value(), 850.0);
    }

    void noRate_divinesRefused_chaosAllowed()
    {
        Session s;
        const QString why = record(s, Step::Start, 500, 1, std::nullopt, false, kT0);
        QVERIFY(why.contains(QStringLiteral("no divine rate")));
        QVERIFY(s.isEmpty());
        // A bad offered rate counts as none.
        QVERIFY(!record(s, Step::Start, 500, 1, 0.0, true, kT0).isEmpty());
        QVERIFY(!record(s, Step::Start, 500, 1, -3.0, true, kT0).isEmpty());
        // Chaos only works without a rate; the rate is taken when one is offered.
        QVERIFY(record(s, Step::Start, 500, 0, std::nullopt, false, kT0).isEmpty());
        QVERIFY(!s.divineRate);
        QVERIFY(record(s, Step::Bought, 380, 0, 160.0, true, kT0).isEmpty());
        QCOMPARE(s.divineRate.value(), 160.0);
        QVERIFY(s.rateTyped);
    }

    void valueOf_rules()
    {
        Checkpoint p;
        QVERIFY(!valueOf(p, 150.0)); // not recorded
        p.recorded = true;
        p.chaos = 12;
        QCOMPARE(valueOf(p, std::nullopt).value(), 12.0);
        p.divines = 2;
        QVERIFY(!valueOf(p, std::nullopt));
        QVERIFY(!valueOf(p, 0.0));
        QCOMPARE(valueOf(p, 100.0).value(), 212.0);
    }

    // ---- Wording ----

    void parseRate_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<double>("expected"); // 0 = refused
        QTest::newRow("int") << "150" << 150.0;
        QTest::newRow("decimal") << "150.5" << 150.5;
        QTest::newRow("thousands") << "1,234" << 1234.0;
        QTest::newRow("spaces and c") << "  98 c " << 98.0;
        QTest::newRow("empty") << "" << 0.0;
        QTest::newRow("zero") << "0" << 0.0;
        QTest::newRow("negative") << "-5" << 0.0;
        QTest::newRow("word") << "lots" << 0.0;
        QTest::newRow("two points") << "1.2.3" << 0.0;
    }
    void parseRate()
    {
        QFETCH(QString, text);
        QFETCH(double, expected);
        const auto r = mapprofit::parseRate(text);
        if (expected == 0)
            QVERIFY(!r);
        else
            QCOMPARE(r.value(), expected);
    }

    void wording()
    {
        QCOMPARE(chaosAmount(1234), QStringLiteral("1,234 c"));
        QCOMPARE(chaosAmount(4.5), QStringLiteral("4.5 c"));
        QCOMPARE(chaosAmount(0), QStringLiteral("0 c"));
        QCOMPARE(signedChaos(0), QStringLiteral("0 c"));
        QCOMPARE(signedChaos(0.001), QStringLiteral("0 c"));
        QCOMPARE(signedChaos(2.25), QStringLiteral("+2.25 c"));
        Checkpoint p;
        p.chaos = 400;
        QCOMPARE(holdingText(p), QStringLiteral("400 c"));
        p.divines = 1;
        QCOMPARE(holdingText(p), QStringLiteral("400 c + 1 div"));
        QCOMPARE(rateText(150), QStringLiteral("150 c per divine"));
        QCOMPARE(stepTitle(Step::Bought), QStringLiteral("2. After buying"));
    }

    // ---- Store ----

    void store_roundTrip_survivesRestart()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("map_profit.ini"));
        {
            MapProfitStore store(path);
            store.setLeague(QStringLiteral("Covens"));
            QSignalSpy spy(&store, &MapProfitStore::changed);
            QVERIFY(store.record(Step::Start, 500, 0, 150.0, false, kT0).isEmpty());
            QVERIFY(store.record(Step::Bought, 380, 0, 999.0, false, kT0.addSecs(300)).isEmpty());
            QVERIFY(store.setMaps(10).isEmpty());
            QCOMPARE(spy.count(), 3);
        }
        MapProfitStore again(path);
        QCOMPARE(again.lastLeague(), QStringLiteral("Covens"));
        again.setLeague(QStringLiteral("Covens"));
        const Session &s = again.current();
        QVERIFY(s.point(Step::Start).recorded);
        QVERIFY(s.point(Step::Bought).recorded);
        QVERIFY(!s.point(Step::End).recorded);
        QCOMPARE(s.point(Step::Bought).chaos, 380.0);
        QCOMPARE(s.point(Step::Bought).at, kT0.addSecs(300));
        QCOMPARE(s.divineRate.value(), 150.0);
        QCOMPARE(s.maps, 10);
        // Finish it after the "restart": the SES-3 numbers.
        QVERIFY(again.record(Step::End, 400, 1, 200.0, false, kT0.addSecs(3900)).isEmpty());
        QVERIFY(again.finish().isEmpty());
        QVERIFY(again.current().isEmpty());
        QCOMPARE(again.history().size(), 1);
        const Summary sum = summarize(again.history().first());
        QCOMPARE(sum.profit.value(), 50.0);
        QCOMPARE(sum.perHour.value(), 50.0);
    }

    void store_perLeague_historyNewestFirst()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("sub/map_profit.ini")); // folder made on save
        MapProfitStore store(path);
        QVERIFY(!store.record(Step::Start, 1, 0, 150.0, false, kT0).isEmpty()); // no league yet
        store.setLeague(QStringLiteral("Covens"));
        for (int i = 0; i < 3; ++i) {
            QVERIFY(store.record(Step::Start, 100, 0, 150.0, false, kT0).isEmpty());
            QVERIFY(store.record(Step::Bought, 90, 0, 150.0, false, kT0).isEmpty());
            QVERIFY(store.record(Step::End, 100 + 10 * i, 0, 150.0, false, kT0.addSecs(3600)).isEmpty());
            QVERIFY(store.setMaps(i + 1).isEmpty());
            QVERIFY(store.finish().isEmpty());
        }
        QCOMPARE(store.history().size(), 3);
        QCOMPARE(store.history().at(0).maps, 3); // newest first
        QCOMPARE(store.history().at(2).maps, 1);

        // Another league (with a space and a slash in its id) starts empty.
        store.setLeague(QStringLiteral("Ruthless Covens/x"));
        QVERIFY(store.history().isEmpty());
        QVERIFY(store.current().isEmpty());
        QVERIFY(store.record(Step::Start, 42, 0, std::nullopt, false, kT0).isEmpty());
        store.setLeague(QStringLiteral("Covens"));
        QCOMPARE(store.history().size(), 3);
        QVERIFY(store.current().isEmpty());
        store.setLeague(QStringLiteral("Ruthless Covens/x"));
        QCOMPARE(store.current().point(Step::Start).chaos, 42.0);

        // Remove, discard.
        store.setLeague(QStringLiteral("Covens"));
        QVERIFY(store.removeHistory(1).isEmpty());
        QCOMPARE(store.history().size(), 2);
        QCOMPARE(store.history().at(1).maps, 1);
        QVERIFY(!store.removeHistory(5).isEmpty());
        QVERIFY(!store.finish().isEmpty()); // nothing finished
        store.setLeague(QStringLiteral("Ruthless Covens/x"));
        QVERIFY(store.discard().isEmpty());
        QVERIFY(store.current().isEmpty());
        MapProfitStore again(path);
        QCOMPARE(again.lastLeague(), QStringLiteral("Ruthless Covens/x"));
        again.setLeague(QStringLiteral("Ruthless Covens/x"));
        QVERIFY(again.current().isEmpty());
        again.setLeague(QStringLiteral("Covens"));
        QCOMPARE(again.history().size(), 2);
    }

    void store_saveFailure_changesNothing()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("map_profit.ini"));
        MapProfitStore store(path);
        store.setLeague(QStringLiteral("Covens"));
        QVERIFY(store.record(Step::Start, 500, 0, 150.0, false, kT0).isEmpty());
        QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::ReadUser));
        QSignalSpy spy(&store, &MapProfitStore::changed);
        const QString error = store.record(Step::Bought, 380, 0, 150.0, false, kT0);
        QVERIFY2(error.contains(QStringLiteral("nothing was saved")), qPrintable(error));
        QVERIFY(!store.current().point(Step::Bought).recorded);
        QCOMPARE(spy.count(), 0);
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }

    void store_lenientLoad()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("map_profit.ini"));
        {
            QSettings ini(path, QSettings::IniFormat);
            ini.beginGroup(QStringLiteral("league.Covens/current"));
            ini.setValue(QStringLiteral("rate"), QStringLiteral("abc"));
            ini.setValue(QStringLiteral("maps"), -4);
            ini.setValue(QStringLiteral("start/chaos"), 500);
            ini.setValue(QStringLiteral("start/divines"), 0);
            ini.setValue(QStringLiteral("start/at"), QStringLiteral("not a time"));
            // After a gap: dropped.
            ini.setValue(QStringLiteral("bought/chaos"), 380);
            ini.setValue(QStringLiteral("bought/divines"), 0);
            ini.setValue(QStringLiteral("bought/at"), QStringLiteral("2026-12-05T14:00:00.000Z"));
            ini.endGroup();
            ini.beginGroup(QStringLiteral("league.Covens/history"));
            ini.setValue(QStringLiteral("size"), 1);
            ini.setValue(QStringLiteral("1/maps"), 3); // never finished: skipped
            ini.endGroup();
        }
        MapProfitStore store(path);
        store.setLeague(QStringLiteral("Covens"));
        QVERIFY(store.current().isEmpty());
        QVERIFY(!store.current().divineRate);
        QVERIFY(store.history().isEmpty());
    }

    void store_pathNextToClientConfig()
    {
        QCOMPARE(QDir::fromNativeSeparators(MapProfitStore::pathNextTo(QStringLiteral("C:/x/Quicksilver/client.ini"))),
                 QStringLiteral("C:/x/Quicksilver/map_profit.ini"));
    }
};

QTEST_GUILESS_MAIN(TestMapProfit)
#include "tst_map_profit.moc"
