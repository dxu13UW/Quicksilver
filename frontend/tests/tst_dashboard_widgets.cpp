// Dashboard widgets against a fake backend (offscreen platform).
// Requirements: DASH-2 (only a user choice sends league.set; pending state;
// revert on error), DASH-1 (table vs empty/loading/error states; refreshes
// keep sort and scroll), NFR-REL-3 (STALE marker), DASH-3 (health panel),
// NFR-UX-3 (plain-language messages).

#include "core/backend_connection.h"
#include "core/dashboard.h"
#include "core/protocol_client.h"
#include "fake_backend.h"
#include "ui/command_center_window.h"
#include "ui/health_panel.h"
#include "ui/league_selector.h"
#include "ui/rates_panel.h"
#include "ui/text_tone.h"
#include "core/rates_model.h"

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QLabel>
#include <QLineEdit>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QHeaderView>
#include <QScrollBar>
#include <QSettings>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTableView>
#include <QTest>

using namespace qs;
using namespace qs::test;
using LS = LeagueController::ListState;
using RS = RatesFeed::State;

namespace {
struct Rig {
    FakeBackend fake;
    ProtocolClient client{QStringLiteral("0.1.0")};
    Dashboard dash;

    Rig() { dash.attach(&client); }
    QJsonObject last(const QString &type) const { return fake.requestsOf(type).last(); }
    bool connect()
    {
        client.open(fake.port(), QStringLiteral("t"));
        return QTest::qWaitFor([&] { return fake.countOf("rates.subscribe") > 0; }, 5000);
    }
    bool connectLoaded(const QJsonObject &rates = sampleRates("Covens"))
    {
        if (!connect())
            return false;
        fake.reply(last("leagues.list"), "leagues.result",
                   leaguesResult({"Covens", "Standard", "Ruthless Covens"}, "Covens"));
        fake.reply(last("rates.subscribe"), "rates.update", rates);
        return QTest::qWaitFor([&] {
            return dash.leagues()->listState() == LS::Loaded && dash.rates()->state() == RS::Ready;
        }, 5000);
    }
};

QJsonObject manyRates(const QString &league, double factor, int n = 60)
{
    QJsonArray rows;
    for (int i = 0; i < n; ++i)
        rows.append(rateRow(QStringLiteral("c%1").arg(i), QStringLiteral("Currency %1").arg(i, 2, 10, QLatin1Char('0')),
                            (n - i) * 10.0 * factor, 200, double(i % 5) - 2.0, double(i * 100)));
    return ratesUpdate(league, rows);
}
} // namespace

class TestDashboardWidgets : public QObject {
    Q_OBJECT
private slots:
    void leagueSelector_fillFromCode_sendsNothing()
    {
        Rig rig;
        LeagueSelector sel(rig.dash.leagues());
        sel.show();
        QVERIFY(!sel.combo()->isEnabled()); // not connected
        QVERIFY(rig.connectLoaded());
        QComboBox *combo = sel.combo();
        QCOMPARE(combo->count(), 3);
        QCOMPARE(combo->currentText(), QStringLiteral("Covens"));
        QVERIFY(combo->isEnabled());
        // Programmatic changes (and further fills) never send league.set.
        combo->setCurrentIndex(1);
        rig.dash.leagues()->reload();
        QTRY_COMPARE_WITH_TIMEOUT(rig.fake.countOf("leagues.list"), 2, 5000);
        rig.fake.reply(rig.last("leagues.list"), "leagues.result",
                       leaguesResult({"Covens", "Standard", "Ruthless Covens", "Hardcore Covens"}, "Covens"));
        QTRY_COMPARE_WITH_TIMEOUT(combo->count(), 4, 5000);
        QCOMPARE(combo->currentText(), QStringLiteral("Covens"));
        QTest::qWait(100);
        QCOMPARE(rig.fake.countOf("league.set"), 0);
    }

    void leagueSelector_beforeList_showsWelcomeLeague()
    {
        Rig rig;
        LeagueSelector sel(rig.dash.leagues());
        QVERIFY(rig.connect());
        QCOMPARE(sel.combo()->currentText(), QStringLiteral("Covens"));
        QVERIFY(!sel.combo()->isEnabled());
        QCOMPARE(sel.noteText(), QStringLiteral("Loading leagues…"));
        rig.fake.replyError(rig.last("leagues.list"), "upstream_unavailable", "The league list can't be fetched right now.");
        QTRY_VERIFY_WITH_TIMEOUT(sel.noteText().startsWith("League list unavailable"), 5000);
        QCOMPARE(sel.combo()->currentText(), QStringLiteral("Covens"));
        QVERIFY(!sel.combo()->isEnabled());
    }

    void leagueSelector_userChoice_sendsLeagueSet_success()
    {
        Rig rig;
        LeagueSelector sel(rig.dash.leagues());
        sel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&sel));
        QVERIFY(rig.connectLoaded());
        QComboBox *combo = sel.combo();
        combo->setFocus();
        QTest::keyClick(combo, Qt::Key_Down); // user picks the next league
        QTRY_COMPARE_WITH_TIMEOUT(rig.fake.countOf("league.set"), 1, 5000);
        QCOMPARE(rig.last("league.set").value("payload").toObject().value("league").toString(),
                 QStringLiteral("Standard"));
        // Pending: shows the choice and says so; the combo keeps focus.
        QCOMPARE(combo->currentText(), QStringLiteral("Standard"));
        QCOMPARE(sel.noteText(), QStringLiteral("Switching to Standard…"));
        QVERIFY(combo->hasFocus());
        // Another choice while pending is refused and the combo snaps back.
        QTest::keyClick(combo, Qt::Key_Down);
        QCOMPARE(combo->currentText(), QStringLiteral("Standard"));
        QTest::qWait(100);
        QCOMPARE(rig.fake.countOf("league.set"), 1);

        rig.fake.reply(rig.last("league.set"), "league.changed", QJsonObject{{"league", "Standard"}});
        QTRY_VERIFY_WITH_TIMEOUT(sel.noteText().startsWith("Switched to Standard."), 5000);
        QVERIFY(combo->isEnabled());
        QCOMPARE(combo->currentText(), QStringLiteral("Standard"));
        QCOMPARE(rig.fake.countOf("league.set"), 1);
    }

    void leagueSelector_error_revertsCombo()
    {
        Rig rig;
        LeagueSelector sel(rig.dash.leagues());
        sel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&sel));
        QVERIFY(rig.connectLoaded());
        QComboBox *combo = sel.combo();
        combo->setFocus();
        QTest::keyClick(combo, Qt::Key_End); // last item
        QTRY_COMPARE_WITH_TIMEOUT(rig.fake.countOf("league.set"), 1, 5000);
        QCOMPARE(combo->currentText(), QStringLiteral("Ruthless Covens"));
        rig.fake.replyError(rig.last("league.set"), "unknown_league", "League 'Ruthless Covens' isn't available.");
        QTRY_COMPARE_WITH_TIMEOUT(combo->currentText(), QStringLiteral("Covens"), 5000);
        QVERIFY(combo->isEnabled());
        QCOMPARE(sel.noteText(),
                 QStringLiteral("Couldn't switch to Ruthless Covens: League 'Ruthless Covens' isn't available."));
        QCOMPARE(rig.fake.countOf("league.set"), 1);
    }

    void leagueSelector_backendPush_updatesComboWithoutSending()
    {
        Rig rig;
        LeagueSelector sel(rig.dash.leagues());
        sel.show();
        QVERIFY(rig.connectLoaded());
        rig.fake.push("league.changed", QJsonObject{{"league", "Standard"}});
        QTRY_COMPARE_WITH_TIMEOUT(sel.combo()->currentText(), QStringLiteral("Standard"), 5000);
        QCOMPARE(sel.noteText(), QStringLiteral("Backend switched to Standard"));
        QVERIFY(sel.combo()->isEnabled());
        QTest::qWait(150);
        QCOMPARE(rig.fake.countOf("league.set"), 0);
    }

    void leagueSelector_pushDuringPending_keepsChoiceShown()
    {
        Rig rig;
        LeagueSelector sel(rig.dash.leagues());
        sel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&sel));
        QVERIFY(rig.connectLoaded());
        sel.combo()->setFocus();
        QTest::keyClick(sel.combo(), Qt::Key_End); // Ruthless Covens
        QTRY_COMPARE_WITH_TIMEOUT(rig.fake.countOf("league.set"), 1, 5000);
        rig.fake.push("league.changed", QJsonObject{{"league", "Standard"}});
        QTRY_COMPARE_WITH_TIMEOUT(rig.dash.leagues()->current(), QStringLiteral("Standard"), 5000);
        QCOMPARE(sel.combo()->currentText(), QStringLiteral("Ruthless Covens"));
        QCOMPARE(sel.noteText(), QStringLiteral("Switching to Ruthless Covens…"));
    }

    void ratesPanel_states()
    {
        Rig rig;
        RatesPanel panel(rig.dash.rates());
        QVERIFY(!panel.showingTable());
        QVERIFY(panel.messageText().startsWith("Waiting for the backend"));

        QVERIFY(rig.connect());
        QVERIFY(panel.messageText().startsWith("Loading rates for Covens"));

        rig.fake.reply(rig.last("rates.subscribe"), "rates.update", sampleRates("Covens", true));
        QTRY_VERIFY_WITH_TIMEOUT(panel.showingTable(), 5000);
        QCOMPARE(panel.headingText(), QStringLiteral("Currency rates · Covens"));
        QVERIFY(panel.staleMarkerVisible());
        QVERIFY2(panel.metaText().contains("poe.ninja · updated "), qPrintable(panel.metaText()));
        QVERIFY(panel.metaText().contains("ago"));
        QVERIFY(panel.metaText().contains("1 divine = 200 chaos"));
        QVERIFY(panel.metaText().contains("cached data"));
        QCOMPARE(panel.table()->model()->rowCount(), 3);

        rig.fake.push("rates.update", sampleRates("Covens", false));
        QTRY_VERIFY_WITH_TIMEOUT(!panel.staleMarkerVisible(), 5000);

        rig.fake.send("error", QJsonValue::Null, ratesErrorPush("Ruthless Covens"));
        QTRY_VERIFY_WITH_TIMEOUT(!panel.showingTable(), 5000);
        QVERIFY(panel.messageText().startsWith("No rates for Ruthless Covens\npoe.ninja has no prices for this league."));
        QCOMPARE(panel.headingText(), QStringLiteral("Currency rates · Ruthless Covens"));
        QVERIFY(!panel.staleMarkerVisible());
        QCOMPARE(panel.table()->model()->rowCount(), 0);
    }

    void ratesPanel_emptyList()
    {
        Rig rig;
        RatesPanel panel(rig.dash.rates());
        QVERIFY(rig.connect());
        rig.fake.reply(rig.last("rates.subscribe"), "rates.update", ratesUpdate("Covens", QJsonArray{}));
        QTRY_COMPARE_WITH_TIMEOUT(rig.dash.rates()->state(), RS::Ready, 5000);
        QVERIFY(!panel.showingTable());
        QVERIFY(panel.messageText().startsWith("No rates in this update"));
    }

    void ratesPanel_refreshKeepsSortAndScroll()
    {
        Rig rig;
        RatesPanel panel(rig.dash.rates());
        panel.resize(600, 300);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QVERIFY(rig.connectLoaded(manyRates("Covens", 1.0)));
        QTableView *t = panel.table();
        QTRY_VERIFY_WITH_TIMEOUT(t->verticalScrollBar()->maximum() > 10, 5000);

        // The user sorts by name, descending, and scrolls down.
        t->sortByColumn(RatesModel::Name, Qt::DescendingOrder);
        t->verticalScrollBar()->setValue(20);
        const int scroll = t->verticalScrollBar()->value();
        QVERIFY(scroll > 0);
        const QString topName = t->model()->index(t->rowAt(0), RatesModel::Name).data().toString();

        // A refresh with new prices.
        const int before = rig.dash.rates()->updates();
        rig.fake.push("rates.update", manyRates("Covens", 1.2));
        QTRY_COMPARE_WITH_TIMEOUT(rig.dash.rates()->updates(), before + 1, 5000);
        QCoreApplication::processEvents();

        QCOMPARE(t->horizontalHeader()->sortIndicatorSection(), int(RatesModel::Name));
        QCOMPARE(t->horizontalHeader()->sortIndicatorOrder(), Qt::DescendingOrder);
        QCOMPARE(t->verticalScrollBar()->value(), scroll);
        QCOMPARE(t->model()->index(t->rowAt(0), RatesModel::Name).data().toString(), topName);
        // Prices did change.
        QCOMPARE(t->model()->index(0, RatesModel::Name).data().toString(), QStringLiteral("Currency 59"));
        QCOMPARE(t->model()->index(0, RatesModel::Chaos).data(RatesModel::SortRole).toDouble(), 12.0);
    }

    void ratesPanel_defaultSortIsChaosDescending()
    {
        Rig rig;
        RatesPanel panel(rig.dash.rates());
        QVERIFY(rig.connectLoaded());
        QTableView *t = panel.table();
        QCOMPARE(t->horizontalHeader()->sortIndicatorSection(), int(RatesModel::Chaos));
        QCOMPARE(t->horizontalHeader()->sortIndicatorOrder(), Qt::DescendingOrder);
        QCOMPARE(t->model()->index(0, RatesModel::Name).data().toString(), QStringLiteral("Divine Orb"));
    }

    void healthPanel_rendersBadges()
    {
        Rig rig;
        rig.fake.healthPayload = QJsonObject{
            {"uptime_s", 300},
            {"sources", QJsonArray{QJsonObject{{"name", "poe_ninja"}, {"status", "ok"}},
                                   QJsonObject{{"name", "trade_leagues"}, {"status", "down"},
                                               {"detail", "no route to host"}}}}};
        HealthPanel panel(rig.dash.health());
        panel.resize(700, 200);
        panel.show();
        QCOMPARE(panel.summaryText(), QStringLiteral("waiting for the first report"));
        QVERIFY(rig.connect());
        QTRY_VERIFY_WITH_TIMEOUT(rig.dash.health()->hasReport(), 5000);
        QCOMPARE(panel.summaryText(), QStringLiteral("2 sources: 1 ok, 1 down · backend up 5 min"));
        QCOMPARE(panel.table()->model()->index(0, HealthModel::Source).data().toString(),
                 QStringLiteral("poe.ninja prices"));
        QVERIFY(!panel.grab().isNull()); // paints the badge delegate
        QCOMPARE(StatusBadgeDelegate::colorFor("ok"), QColor(0x2f, 0x9e, 0x62));
        QVERIFY(StatusBadgeDelegate::colorFor("down") != StatusBadgeDelegate::colorFor("degraded"));

        rig.client.close();
        rig.dash.connectionLost();
        QVERIFY(panel.summaryText().startsWith("not connected; last report"));
    }

    void commandCenter_smoke()
    {
        // Not started: the dashboard shows its waiting states.
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto *tabs = w.findChild<QTabWidget *>();
        QVERIFY(tabs);
        QCOMPARE(tabs->count(), 3);
        QCOMPARE(tabs->tabText(0), QStringLiteral("Dashboard"));
        QCOMPARE(tabs->tabText(1), QStringLiteral("Price checks"));
        QCOMPARE(tabs->tabText(2), QStringLiteral("Backend log"));
        QVERIFY(w.ratesPanel()->messageText().startsWith("Waiting for the backend"));
        QVERIFY(!w.leagueSelector()->combo()->isEnabled());
        QVERIFY(!w.grab().isNull());
    }

    // UX H4: a failed backend says so on the dashboard, with actions; the
    // detail is full contrast; the log wraps.
    void commandCenter_failedBackend_saysSo()
    {
        BackendCommand cmd;
        cmd.mode = QStringLiteral("release");
        cmd.error = QStringLiteral("The backend that came with Quicksilver is missing (x). Reinstall Quicksilver.");
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.ratesPanel()->messageText().startsWith("Waiting for the backend"));
        QVERIFY(!w.ratesPanel()->backendFailedShown());
        conn.start();
        QTRY_COMPARE_WITH_TIMEOUT(conn.status().phase, BackendConnection::Phase::Failed, 5000);
        QVERIFY2(w.ratesPanel()->messageText().startsWith("The backend didn't start"),
                 qPrintable(w.ratesPanel()->messageText()));
        QVERIFY(w.ratesPanel()->backendFailedShown());
        QVERIFY(w.ratesPanel()->restartButton()->isVisible());
        QVERIFY(w.ratesPanel()->openLogButton()->isVisible());
        QSignalSpy restart(w.ratesPanel(), &RatesPanel::restartRequested);
        w.ratesPanel()->restartButton()->click();
        QCOMPARE(restart.count(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(conn.status().phase, BackendConnection::Phase::Failed, 5000);
        // The error detail isn't muted.
        bool found = false;
        for (QLabel *l : w.findChildren<QLabel *>())
            if (l->text().contains("Reinstall Quicksilver") && l->text().contains("missing (x)")) {
                found = true;
                QVERIFY2(l->styleSheet().isEmpty(), qPrintable(l->styleSheet()));
            }
        QVERIFY(found);
        auto *log = w.findChild<QPlainTextEdit *>();
        QCOMPARE(log->lineWrapMode(), QPlainTextEdit::WidgetWidth);
    }

    // UX H5: the first size fits the screen; size and position are kept in
    // client.ini across runs.
    void commandCenter_geometry_fitsScreen_andIsRemembered()
    {
        QCOMPARE(CommandCenterWindow::defaultSizeFor(QRect(0, 0, 1920, 1040)), QSize(1100, 800));
        QCOMPARE(CommandCenterWindow::defaultSizeFor(QRect(0, 0, 1280, 680)), QSize(1100, 612)); // 1080p at 150 %
        QCOMPARE(CommandCenterWindow::defaultSizeFor(QRect()), QSize(1100, 800));

        QTemporaryDir dir;
        const QString ini = dir.filePath("client.ini");
        BackendCommand cmd;
        BackendConnection conn(cmd);
        QSize saved;
        {
            CommandCenterWindow w(&conn);
            w.setSettingsPath(ini);
            w.resize(790, 700); // the offscreen screen is 800x800
            w.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            saved = w.size();
            qInfo() << "minimum" << w.minimumSizeHint() << "saved" << saved;
            QVERIFY(saved != CommandCenterWindow::defaultSizeFor(QRect(0, 0, 800, 800)));
            w.close(); // saves
        }
        QSettings s(ini, QSettings::IniFormat);
        QVERIFY(!s.value("window/geometry").toByteArray().isEmpty());
        CommandCenterWindow again(&conn);
        again.setSettingsPath(ini);
        QCOMPARE(again.size(), saved);
    }

    // UX H1 / H2: Getting started card (hidden for good once dismissed), Help >
    // How to use with the same text, File > Open settings folder.
    void commandCenter_gettingStarted_andHowToUse()
    {
        QTemporaryDir dir;
        const QString ini = dir.filePath("client.ini");
        BackendCommand cmd;
        BackendConnection conn(cmd);
        const QString text = CommandCenterWindow::howToUseText(QStringLiteral("Ctrl+D"), ini);
        for (const char *part : {"Windowed or Windowed Fullscreen", "press Ctrl+D", "F5 sends /hideout",
                                 "Shortcuts tab", "administrator", "Settings at the bottom of the sidebar > Open settings folder"})
            QVERIFY2(text.contains(QLatin1String(part)), part);
        QVERIFY(text.contains(QDir::toNativeSeparators(ini)));
        QVERIFY(!text.contains(QStringLiteral("Client.txt")));
        QVERIFY(!text.contains(QStringLiteral("File >"))); // 0.4.0: no menu bar by default
        QVERIFY(CommandCenterWindow::howToUseText(QString(), QString()).contains(QStringLiteral("press Ctrl+D")));
        {
            CommandCenterWindow w(&conn);
            w.setSettingsPath(ini);
            QVERIFY(w.gettingStartedShown());
            auto *label = w.findChild<QLabel *>(QStringLiteral("gettingStartedText"));
            QVERIFY(label);
            QCOMPARE(label->textFormat(), Qt::PlainText);
            QCOMPARE(label->text(), CommandCenterWindow::howToUseText(QString(), ini));
            w.findChild<QPushButton *>(QStringLiteral("gettingStartedHide"))->click();
            QVERIFY(!w.gettingStartedShown());

            // Help > How to use shows the same steps, without blocking.
            QAction *how = nullptr;
            QAction *settings = nullptr;
            for (QAction *a : w.menuBar()->actions())
                if (a->menu())
                    for (QAction *b : a->menu()->actions()) {
                        if (b->text().contains(QStringLiteral("How to use")))
                            how = b;
                        if (b->text().contains(QStringLiteral("settings folder")))
                            settings = b;
                    }
            QVERIFY(how && settings);
            how->trigger();
            auto *box = w.findChild<QMessageBox *>(QStringLiteral("howToUseBox"));
            QVERIFY(box);
            QCOMPARE(box->informativeText(), label->text());
            box->close();
        }
        QSettings s(ini, QSettings::IniFormat);
        QVERIFY(s.value("ui/getting_started_hidden").toBool());
        CommandCenterWindow again(&conn);
        QVERIFY(again.gettingStartedShown()); // no settings file: shown
        again.setSettingsPath(ini);
        QVERIFY(!again.gettingStartedShown());
    }

    // UX M9: About names the version, the project, the licences, what the app
    // reads (COMPLIANCE), and the not-affiliated line. It doesn't block.
    void commandCenter_aboutText()
    {
        const QString t = CommandCenterWindow::aboutText();
        for (const char *part : {QS_CLIENT_VERSION, "https://github.com/dxu13UW/Quicksilver", "MIT License", "LGPL v3",
                                 "reads the clipboard once", "never reads game memory, network traffic or game files",
                                 "isn't affiliated with or endorsed by Grinding Gear Games"})
            QVERIFY2(t.contains(QLatin1String(part)), part);
        QVERIFY(!t.contains(QStringLiteral("Client.txt")));
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        for (QAction *a : w.menuBar()->actions())
            if (a->menu())
                for (QAction *b : a->menu()->actions())
                    if (b->text() == QStringLiteral("&About Quicksilver"))
                        b->trigger();
        auto *box = w.findChild<QMessageBox *>(QStringLiteral("aboutBox"));
        QVERIFY(box);
        QVERIFY(!box->isModal());
        QCOMPARE(box->textFormat(), Qt::RichText);
        box->close();
    }

    // UX M10: an empty filter result says so; the placeholder isn't clipped.
    void ratesFilter_noMatch_message()
    {
        Rig rig;
        RatesPanel panel(rig.dash.rates());
        panel.resize(900, 500);
        panel.show();
        QVERIFY(rig.connectLoaded());
        QVERIFY(panel.showingTable());
        QLineEdit *filter = panel.filterEdit();
        QVERIFY(filter->width() >= filter->fontMetrics().horizontalAdvance(filter->placeholderText()));
        filter->setText("zzz");
        QVERIFY(!panel.showingTable());
        QVERIFY2(panel.messageText().startsWith(QStringLiteral("No currency matches “zzz”")),
                 qPrintable(panel.messageText()));
        QVERIFY(!panel.backendFailedShown());
        filter->setText("exalt");
        QVERIFY(panel.showingTable());
        QCOMPARE(panel.proxy()->rowCount(), 1);
        filter->clear();
        QVERIFY(panel.showingTable());
    }

    // UX M1: every text tone is at least 4.5:1 on light and dark backgrounds.
    void textTones_readableOnBothPalettes()
    {
        const QList<QColor> light{QColor("#ffffff"), QColor("#f3f3f3"), QColor("#f0f0f0"), QColor("#e5e5e5")};
        const QList<QColor> dark{QColor("#1e1e1e"), QColor("#202020"), QColor("#2b2b2b"), QColor("#323232")};
        for (ui::Tone t : {ui::Tone::Muted, ui::Tone::Amber, ui::Tone::Red, ui::Tone::Green, ui::Tone::Accent}) {
            for (const QColor &bg : light)
                QVERIFY2(ui::contrastRatio(ui::toneColor(t, false), bg) >= 4.5,
                         qPrintable(QStringLiteral("light %1 on %2: %3").arg(ui::toneColor(t, false).name(), bg.name())
                                        .arg(ui::contrastRatio(ui::toneColor(t, false), bg))));
            for (const QColor &bg : dark)
                QVERIFY2(ui::contrastRatio(ui::toneColor(t, true), bg) >= 4.5,
                         qPrintable(QStringLiteral("dark %1 on %2: %3").arg(ui::toneColor(t, true).name(), bg.name())
                                        .arg(ui::contrastRatio(ui::toneColor(t, true), bg))));
        }
        // The old muted grey failed on dark (the reason for this helper).
        QVERIFY(ui::contrastRatio(QColor("#6b7280"), QColor("#1e1e1e")) < 4.5);
        QPalette p;
        p.setColor(QPalette::Window, QColor("#202020"));
        QVERIFY(ui::isDarkPalette(p));
        p.setColor(QPalette::Window, QColor("#f0f0f0"));
        QVERIFY(!ui::isDarkPalette(p));
    }

    // SECURITY_REVIEW #5: strings from the backend (league ids, error
    // messages, status details) are shown as plain text, never rich text.
    void commandCenter_serverStrings_arePlainText()
    {
        FakeBackend fake;
        fake.welcomeLeague = QStringLiteral("<b>Evil</b>");
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        conn.client()->open(fake.port(), QStringLiteral("t"));
        QVERIFY(QTest::qWaitFor([&] { return fake.countOf("rates.subscribe") == 1; }, 5000));
        fake.replyError(fake.requestsOf("leagues.list").last(), "upstream_unavailable", "<i>boom</i>");
        fake.replyError(fake.requestsOf("rates.subscribe").last(), "upstream_unavailable",
                        "<img src=\"file:///C:/x.png\">no rates");
        QTRY_VERIFY_WITH_TIMEOUT(w.ratesPanel()->messageText().contains("no rates"), 5000);
        int checked = 0;
        for (QLabel *l : w.findChildren<QLabel *>()) {
            const QString t = l->text();
            if (t.contains("Evil") || t.contains("boom") || t.contains("img src")) {
                ++checked;
                QVERIFY2(l->textFormat() == Qt::PlainText, qPrintable(t));
            }
        }
        QVERIFY2(checked >= 3, qPrintable(QString::number(checked))); // heading, league note, rates message
    }

    // Ctrl+F: the rates filter, Dashboard tab only, a window shortcut (no OS
    // hotkey); Esc in the box clears it.
    void commandCenter_ctrlF_focusesFilter_onDashboardOnly()
    {
        FakeBackend fake;
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        conn.client()->open(fake.port(), QStringLiteral("t"));
        QVERIFY(QTest::qWaitFor([&] { return fake.countOf("rates.subscribe") == 1; }, 5000));
        fake.reply(fake.requestsOf("rates.subscribe").last(), "rates.update", sampleRates("Covens"));
        QTRY_VERIFY_WITH_TIMEOUT(w.ratesPanel()->showingTable(), 5000);
        w.show();
        w.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&w));

        auto *find = w.findChild<QShortcut *>(QStringLiteral("findShortcut"));
        QVERIFY(find);
        QCOMPARE(find->context(), Qt::WindowShortcut);
        QCOMPARE(find->key(), QKeySequence(QKeySequence::Find));
        QLineEdit *filter = w.ratesPanel()->filterEdit();
        QVERIFY(filter->placeholderText().contains(QStringLiteral("Ctrl+F")));
        filter->setText(QStringLiteral("orb"));

        // Another tab: Ctrl+F does nothing.
        w.tabs()->setCurrentIndex(1);
        w.tabs()->currentWidget()->setFocus();
        QTest::keyClick(&w, Qt::Key_F, Qt::ControlModifier);
        QVERIFY(!filter->hasFocus());
        QVERIFY(!filter->hasSelectedText());

        // Dashboard: focus + all text selected.
        w.tabs()->setCurrentIndex(0);
        w.ratesPanel()->table()->setFocus();
        QVERIFY(!filter->hasFocus());
        QTest::keyClick(w.ratesPanel()->table(), Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(filter->hasFocus());
        QCOMPARE(filter->selectedText(), QStringLiteral("orb"));
        // Typing replaces the selection.
        QTest::keyClicks(filter, QStringLiteral("div"));
        QCOMPARE(filter->text(), QStringLiteral("div"));
        QCOMPARE(w.ratesPanel()->proxy()->rowCount(), 1);
        // Esc in the box clears it.
        QTest::keyClick(filter, Qt::Key_Escape);
        QCOMPARE(filter->text(), QString());
        QCOMPARE(w.ratesPanel()->proxy()->rowCount(), 3);
        // Nothing was sent to the backend for any of this.
        QCOMPARE(fake.requests.size(), fake.countOf("rates.subscribe") + fake.countOf("leagues.list") +
                                           fake.countOf("update.check")); // 0.5.0: once per welcome
    }
};

QTEST_MAIN(TestDashboardWidgets)
#include "tst_dashboard_widgets.moc"
