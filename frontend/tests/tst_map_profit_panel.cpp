// The "Map profit" tab (F11; REQUIREMENTS SES-3) against a fake backend
// (offscreen platform). Covers: the SES-3 worked example typed in through the
// tab; the divine rate taken from the dashboard's rates for the same league
// and kept with the session when the rates change; no rate yet -> a plain
// note, divines refused until the player types a rate; steps in order; a
// session in progress survives a restart (new store and panel on the same
// file); save to history (newest first), discard and remove with the
// confirmation; sessions follow the selected league; the tab's place in the
// command center and its snapshot. The tab never sends anything to the
// backend (only the dashboard's own requests appear) and has no game port.

#include "core/backend_connection.h"
#include "core/dashboard.h"
#include "core/map_profit_store.h"
#include "core/protocol_client.h"
#include "fake_backend.h"
#include "ui/command_center_window.h"
#include "ui/map_profit_panel.h"

#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

using namespace qs;
using namespace qs::test;
using mapprofit::Step;
using RS = RatesFeed::State;

namespace {
const QDateTime kT0 = QDateTime(QDate(2026, 12, 5), QTime(14, 0), QTimeZone::UTC);

struct Rig {
    FakeBackend fake;
    ProtocolClient client{QStringLiteral("0.1.0")};
    Dashboard dash;
    QTemporaryDir dir;
    QString path = dir.filePath(QStringLiteral("map_profit.ini"));

    Rig() { dash.attach(&client); }
    QJsonObject last(const QString &type) const { return fake.requestsOf(type).last(); }
    bool connect(double divineChaos = 150.0, const QString &league = QStringLiteral("Covens"))
    {
        fake.welcomeLeague = league;
        client.open(fake.port(), QStringLiteral("t"));
        if (!QTest::qWaitFor([&] { return fake.countOf("rates.subscribe") > 0; }, 5000))
            return false;
        fake.reply(last("leagues.list"), "leagues.result", leaguesResult({"Covens", "Standard"}, league));
        fake.reply(last("rates.subscribe"), "rates.update",
                   ratesUpdate(league, QJsonArray{rateRow("divine", "Divine Orb", divineChaos, 1)}, false,
                               QStringLiteral("2026-12-05T13:59:00.000Z"), divineChaos));
        return QTest::qWaitFor([&] {
            return dash.leagues()->current() == league && dash.rates()->state() == RS::Ready;
        }, 5000);
    }
    // Requests not sent by the dashboard itself.
    int foreignRequests() const
    {
        int n = 0;
        for (const QJsonObject &r : fake.requests) {
            const QString t = r.value("type").toString();
            if (t != "leagues.list" && t != "rates.subscribe" && t != "league.set")
                ++n;
        }
        return n;
    }
};

struct Clock {
    QDateTime now = kT0;
    std::function<QDateTime()> fn() { return [this] { return now; }; }
};

void type(MapProfitPanel &p, Step s, int chaos, int divines)
{
    p.chaosEdit(s)->setValue(chaos);
    p.divinesEdit(s)->setValue(divines);
}
} // namespace

class TestMapProfitPanel : public QObject {
    Q_OBJECT
private slots:
    void workedExample_SES3_throughTheTab()
    {
        Rig rig;
        QVERIFY(rig.connect(150.0));
        MapProfitStore store(rig.path);
        MapProfitPanel panel(&store, rig.dash.leagues(), rig.dash.rates());
        Clock clock;
        panel.setClock(clock.fn());
        panel.show();

        QCOMPARE(panel.headingText(), QStringLiteral("Map profit · Covens"));
        QVERIFY(panel.rateText().contains(QStringLiteral("150 c per divine")));
        QVERIFY(panel.recordButton(Step::Start)->isEnabled());
        QVERIFY(!panel.recordButton(Step::Bought)->isEnabled());
        QVERIFY(!panel.recordButton(Step::End)->isEnabled());
        QVERIFY(!panel.finishButton()->isEnabled());

        type(panel, Step::Start, 500, 0);
        panel.recordButton(Step::Start)->click();
        QVERIFY(!panel.messageIsError());
        QVERIFY(panel.recordedText(Step::Start).contains(QStringLiteral("500 c")));
        QVERIFY(panel.rateText().startsWith(QStringLiteral("Divine rate for this session: 150 c per divine")));
        QVERIFY(!panel.rateEdit()->isVisibleTo(&panel));

        clock.now = kT0.addSecs(600);
        type(panel, Step::Bought, 380, 0);
        panel.recordButton(Step::Bought)->click();
        QCOMPARE(panel.investmentText(), QStringLiteral("120 c"));
        QCOMPARE(panel.profitText(), QStringLiteral("–"));
        QVERIFY(!panel.recordButton(Step::Start)->isEnabled());

        // The rate moves on the dashboard: the session keeps its own.
        rig.fake.push("rates.update",
                      ratesUpdate("Covens", QJsonArray{rateRow("divine", "Divine Orb", 300, 1)}, false,
                                  QStringLiteral("2026-12-05T14:30:00.000Z"), 300.0));
        QTRY_COMPARE_WITH_TIMEOUT(rig.dash.rates()->divineChaos().value_or(0), 300.0, 5000);
        QVERIFY(panel.rateText().contains(QStringLiteral("150 c per divine")));

        clock.now = kT0.addSecs(600 + 3600);
        type(panel, Step::End, 400, 1);
        panel.recordButton(Step::End)->click();
        panel.mapsEdit()->setValue(10);
        QCOMPARE(panel.investmentText(), QStringLiteral("120 c"));
        QCOMPARE(panel.profitText(), QStringLiteral("+50 c"));
        QCOMPARE(panel.perMapText(), QStringLiteral("+5 c"));
        QCOMPARE(panel.perHourText(), QStringLiteral("+50 c"));
        QCOMPARE(panel.statusText(), QStringLiteral("1 h from buying to the end."));
        QVERIFY(panel.finishButton()->isEnabled());

        // Saved to history, newest first, and the form starts over.
        panel.finishButton()->click();
        QCOMPARE(panel.historyTable()->rowCount(), 1);
        QCOMPARE(panel.historyTable()->item(0, 1)->text(), QStringLiteral("10"));
        QCOMPARE(panel.historyTable()->item(0, 2)->text(), QStringLiteral("120 c"));
        QCOMPARE(panel.historyTable()->item(0, 3)->text(), QStringLiteral("+50 c"));
        QCOMPARE(panel.historyTable()->item(0, 4)->text(), QStringLiteral("+5 c"));
        QCOMPARE(panel.historyTable()->item(0, 5)->text(), QStringLiteral("+50 c"));
        QCOMPARE(panel.historyTable()->item(0, 6)->text(), QStringLiteral("1 h"));
        QCOMPARE(panel.historyTable()->item(0, 7)->text(), QStringLiteral("150 c per divine"));
        QCOMPARE(panel.profitText(), QStringLiteral("–"));
        QCOMPARE(panel.chaosEdit(Step::End)->value(), 0);
        QCOMPARE(panel.mapsEdit()->value(), 0);
        QVERIFY(panel.recordButton(Step::Start)->isEnabled());
        // A new session takes today's rate.
        QVERIFY(panel.rateText().contains(QStringLiteral("300 c per divine")));

        // The tab talked to nobody.
        QCOMPARE(rig.foreignRequests(), 0);
    }

    void noRate_saysSo_andTypedRateWorks()
    {
        Rig rig; // never connected: no league from the backend, no rates
        {
            MapProfitStore seed(rig.path);
            seed.setLeague(QStringLiteral("Covens")); // the league used last time
        }
        MapProfitStore store(rig.path);
        MapProfitPanel panel(&store, rig.dash.leagues(), rig.dash.rates());
        panel.setClock(Clock().fn());
        QCOMPARE(panel.headingText(), QStringLiteral("Map profit · Covens"));
        QVERIFY(panel.rateText().startsWith(QStringLiteral("No divine rate from poe.ninja yet")));
        QVERIFY(panel.rateEdit()->isVisibleTo(&panel));

        type(panel, Step::Start, 500, 2);
        panel.recordButton(Step::Start)->click();
        QVERIFY(panel.messageIsError());
        QVERIFY(panel.messageText().contains(QStringLiteral("no divine rate")));
        QVERIFY(!store.current().point(Step::Start).recorded);

        panel.rateEdit()->setText(QStringLiteral("abc"));
        QVERIFY(panel.rateText().contains(QStringLiteral("above zero")));
        panel.recordButton(Step::Start)->click();
        QVERIFY(panel.messageIsError());
        QVERIFY(!store.current().point(Step::Start).recorded);

        panel.rateEdit()->setText(QStringLiteral("160"));
        QVERIFY(panel.rateText().contains(QStringLiteral("Using your rate: 160 c per divine")));
        panel.recordButton(Step::Start)->click();
        QVERIFY(!panel.messageIsError());
        QVERIFY(store.current().point(Step::Start).recorded);
        QCOMPARE(store.current().divineRate.value(), 160.0);
        QVERIFY(store.current().rateTyped);
        QVERIFY(panel.rateText().contains(QStringLiteral("typed by you")));
    }

    void noLeague_inputsDisabled()
    {
        Rig rig;
        MapProfitStore store(rig.path); // no file, no league
        MapProfitPanel panel(&store, rig.dash.leagues(), rig.dash.rates());
        QCOMPARE(panel.headingText(), QStringLiteral("Map profit"));
        QVERIFY(panel.statusText().startsWith(QStringLiteral("No league yet")));
        QVERIFY(!panel.recordButton(Step::Start)->isEnabled());
        QVERIFY(!panel.mapsEdit()->isEnabled());
        // The backend names the league: the tab follows.
        QVERIFY(rig.connect());
        QTRY_COMPARE_WITH_TIMEOUT(panel.headingText(), QStringLiteral("Map profit · Covens"), 5000);
        QVERIFY(panel.recordButton(Step::Start)->isEnabled());
    }

    void sessionInProgress_survivesRestart()
    {
        Rig rig;
        QVERIFY(rig.connect(150.0));
        Clock clock;
        {
            MapProfitStore store(rig.path);
            MapProfitPanel panel(&store, rig.dash.leagues(), rig.dash.rates());
            panel.setClock(clock.fn());
            type(panel, Step::Start, 500, 1);
            panel.recordButton(Step::Start)->click();
            type(panel, Step::Bought, 380, 0);
            panel.recordButton(Step::Bought)->click();
            panel.mapsEdit()->setValue(7);
        }
        MapProfitStore store(rig.path);
        MapProfitPanel panel(&store, rig.dash.leagues(), rig.dash.rates());
        panel.setClock(clock.fn());
        QCOMPARE(panel.chaosEdit(Step::Start)->value(), 500);
        QCOMPARE(panel.divinesEdit(Step::Start)->value(), 1);
        QCOMPARE(panel.chaosEdit(Step::Bought)->value(), 380);
        QCOMPARE(panel.mapsEdit()->value(), 7);
        QVERIFY(panel.recordedText(Step::Bought).contains(QStringLiteral("380 c")));
        QCOMPARE(panel.investmentText(), QStringLiteral("270 c")); // 500 + 150 - 380
        QVERIFY(!panel.recordButton(Step::Start)->isEnabled());
        QVERIFY(panel.recordButton(Step::End)->isEnabled());
        QCOMPARE(panel.recordButton(Step::Bought)->text(), QStringLiteral("Record again"));
    }

    void discard_and_remove_askFirst()
    {
        Rig rig;
        QVERIFY(rig.connect(150.0));
        MapProfitStore store(rig.path);
        MapProfitPanel panel(&store, rig.dash.leagues(), rig.dash.rates());
        Clock clock;
        panel.setClock(clock.fn());
        bool answer = false;
        int asked = 0;
        panel.setConfirm([&](const QString &) {
            ++asked;
            return answer;
        });
        QVERIFY(!panel.discardButton()->isEnabled());
        type(panel, Step::Start, 100, 0);
        panel.recordButton(Step::Start)->click();
        QVERIFY(panel.discardButton()->isEnabled());
        panel.discardButton()->click();
        QCOMPARE(asked, 1);
        QVERIFY(store.current().point(Step::Start).recorded); // said no
        answer = true;
        panel.discardButton()->click();
        QVERIFY(store.current().isEmpty());
        QCOMPARE(panel.chaosEdit(Step::Start)->value(), 0);

        // Two finished sessions; newest first; remove the selected one.
        for (int i = 1; i <= 2; ++i) {
            type(panel, Step::Start, 100, 0);
            panel.recordButton(Step::Start)->click();
            type(panel, Step::Bought, 90, 0);
            panel.recordButton(Step::Bought)->click();
            clock.now = clock.now.addSecs(3600);
            type(panel, Step::End, 100 + 100 * i, 0);
            panel.recordButton(Step::End)->click();
            panel.finishButton()->click();
        }
        QCOMPARE(panel.historyTable()->rowCount(), 2);
        QCOMPARE(panel.historyTable()->item(0, 3)->text(), QStringLiteral("+200 c"));
        QCOMPARE(panel.historyTable()->item(1, 3)->text(), QStringLiteral("+100 c"));
        QVERIFY(!panel.removeButton()->isEnabled());
        panel.historyTable()->selectRow(0);
        QVERIFY(panel.removeButton()->isEnabled());
        answer = false;
        panel.removeButton()->click();
        QCOMPARE(panel.historyTable()->rowCount(), 2);
        answer = true;
        panel.historyTable()->selectRow(0);
        panel.removeButton()->click();
        QCOMPARE(panel.historyTable()->rowCount(), 1);
        QCOMPARE(panel.historyTable()->item(0, 3)->text(), QStringLiteral("+100 c"));
        QCOMPARE(rig.foreignRequests(), 0);
    }

    void followsSelectedLeague()
    {
        Rig rig;
        QVERIFY(rig.connect(150.0));
        MapProfitStore store(rig.path);
        MapProfitPanel panel(&store, rig.dash.leagues(), rig.dash.rates());
        panel.setClock(Clock().fn());
        type(panel, Step::Start, 500, 0);
        panel.recordButton(Step::Start)->click();
        QVERIFY(store.current().point(Step::Start).recorded);

        // The backend switches league (push): the tab shows that league's
        // (empty) session; the Covens session is kept.
        rig.fake.push("league.changed", QJsonObject{{"league", "Standard"}});
        QTRY_COMPARE_WITH_TIMEOUT(panel.headingText(), QStringLiteral("Map profit · Standard"), 5000);
        QVERIFY(store.current().isEmpty());
        QCOMPARE(panel.chaosEdit(Step::Start)->value(), 0);
        // Covens rates don't count for Standard.
        QVERIFY(!panel.offeredRate());
        rig.fake.push("league.changed", QJsonObject{{"league", "Covens"}});
        QTRY_COMPARE_WITH_TIMEOUT(panel.headingText(), QStringLiteral("Map profit · Covens"), 5000);
        QCOMPARE(panel.chaosEdit(Step::Start)->value(), 500);
    }

    void commandCenter_tabPlace_andSnapshot()
    {
        QTemporaryDir dir;
        MapProfitStore store(dir.filePath(QStringLiteral("map_profit.ini")));
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        const QSize before = w.minimumSizeHint();
        // QS_MAP_PROFIT_SNAPSHOT_DIR=<dir> + QT_QPA_PLATFORM=windows keeps a
        // real-font PNG of the tab (offscreen has no fonts).
        QString shots = qEnvironmentVariable("QS_MAP_PROFIT_SNAPSHOT_DIR");
        if (shots.isEmpty())
            shots = dir.filePath(QStringLiteral("shots"));
        const QStringList pattern{QStringLiteral("map-profit-*.png")};
        for (const QString &old : QDir(shots).entryList(pattern, QDir::Files))
            QFile::remove(QDir(shots).filePath(old));
        w.setSnapshotDir(shots);
        MapProfitPanel *p = w.addMapProfitTab(&store);
        QVERIFY(p);
        QCOMPARE(w.addMapProfitTab(&store), p); // once
        QCOMPARE(w.mapProfitPanel(), p);
        auto *tabs = w.tabs();
        QCOMPARE(tabs->count(), 4);
        QCOMPARE(tabs->tabText(0), QStringLiteral("Dashboard"));
        QCOMPARE(tabs->tabText(1), QStringLiteral("Price checks"));
        QCOMPARE(tabs->tabText(2), QStringLiteral("Map profit"));
        QCOMPARE(tabs->tabText(3), QStringLiteral("Backend log"));
        // The tab doesn't make the window's minimum size wider, and it still
        // fits the default size.
        const QSize after = w.minimumSizeHint();
        qInfo() << "minimum size" << before << "-> with the map profit tab" << after;
        QVERIFY(after.width() <= qMax(before.width(), 960));
        QVERIFY(after.height() <= 720);

        // The SES-3 example, typed in (a league from last time, a typed rate),
        // plus one saved session, so the picture has every part filled in.
        store.setLeague(QStringLiteral("Covens"));
        Clock clock;
        p->setClock(clock.fn());
        p->rateEdit()->setText(QStringLiteral("150"));
        for (int round = 0; round < 2; ++round) {
            type(*p, Step::Start, 500, 0);
            p->recordButton(Step::Start)->click();
            clock.now = clock.now.addSecs(300);
            type(*p, Step::Bought, 380, 0);
            p->recordButton(Step::Bought)->click();
            clock.now = clock.now.addSecs(3600);
            type(*p, Step::End, 400 + 60 * round, 1);
            p->recordButton(Step::End)->click();
            p->mapsEdit()->setValue(10);
            if (round == 0)
                p->finishButton()->click();
        }
        QCOMPARE(p->profitText(), QStringLiteral("+110 c"));

        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        tabs->setCurrentIndex(2);
        // Named after the visible tab. The recordings above queue a snapshot
        // too, which may land on "Dashboard" first, so the number can vary.
        QTRY_VERIFY_WITH_TIMEOUT(!QDir(shots).entryList(pattern, QDir::Files).isEmpty(), 5000);
    }
};

QTEST_MAIN(TestMapProfitPanel)
#include "tst_map_profit_panel.moc"
