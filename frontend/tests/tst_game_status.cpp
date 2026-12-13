// Game client status (F10), with the fake game port (offscreen): nothing here
// touches a real window, the keyboard, the clipboard or the game.
// Covers: running / foreground -> state, wording and dot colour role (in
// front implies running; the configured hotkey in the "in front" line); the
// command center following gameRunningChanged / gameForegroundChanged; the
// status never sends input or reads the clipboard; it doesn't widen the
// window's minimum size or clip at it.

#include "core/backend_connection.h"
#include "core/game_status.h"
#include "fake_game_port.h"
#include "ui/command_center_window.h"

#include <QLabel>
#include <QTest>

using namespace qs;
using namespace qs::test;
using namespace qs::gamestatus;

Q_DECLARE_METATYPE(qs::gamestatus::State)
Q_DECLARE_METATYPE(qs::gamestatus::Tone)

class TestGameStatus : public QObject {
    Q_OBJECT
private slots:
    // ---- Pure mapping ----

    void stateFor_data()
    {
        QTest::addColumn<bool>("running");
        QTest::addColumn<bool>("front");
        QTest::addColumn<State>("expected");
        QTest::newRow("not running") << false << false << State::NotRunning;
        QTest::newRow("background") << true << false << State::Background;
        QTest::newRow("in front") << true << true << State::InFront;
        // The foreground hook can report the game before the 2 s check does.
        QTest::newRow("front implies running") << false << true << State::InFront;
    }
    void stateFor()
    {
        QFETCH(bool, running);
        QFETCH(bool, front);
        QFETCH(State, expected);
        QCOMPARE(gamestatus::stateFor(running, front), expected);
    }

    void describe_data()
    {
        QTest::addColumn<State>("state");
        QTest::addColumn<QString>("hotkey");
        QTest::addColumn<Tone>("tone");
        QTest::addColumn<QString>("headline");
        QTest::addColumn<QString>("detail");
        QTest::addColumn<bool>("backendReady");
        QTest::newRow("not running") << State::NotRunning << "Ctrl+D" << Tone::Off
                                     << "Path of Exile: not running" << "use Windowed or Windowed Fullscreen" << true;
        QTest::newRow("background") << State::Background << "Ctrl+D" << Tone::Neutral
                                    << "Path of Exile: running in background" << "hotkeys off" << true;
        QTest::newRow("in front") << State::InFront << "Ctrl+D" << Tone::Good << "Path of Exile: in front"
                                  << "Ctrl+D and shortcuts active" << true;
        QTest::newRow("in front, other key") << State::InFront << "Alt+Q" << Tone::Good
                                             << "Path of Exile: in front" << "Alt+Q and shortcuts active" << true;
        QTest::newRow("in front, no key") << State::InFront << "" << Tone::Good << "Path of Exile: in front"
                                          << "price check and shortcuts active" << true;
        // H4: the backend is down, so Ctrl+D would only show "offline".
        QTest::newRow("in front, backend down") << State::InFront << "Ctrl+D" << Tone::Neutral
                                                << "Path of Exile: in front" << "Ctrl+D waits for the backend" << false;
        QTest::newRow("background, backend down") << State::Background << "Ctrl+D" << Tone::Neutral
                                                  << "Path of Exile: running in background" << "hotkeys off" << false;
    }
    void describe()
    {
        QFETCH(State, state);
        QFETCH(QString, hotkey);
        QFETCH(Tone, tone);
        QFETCH(QString, headline);
        QFETCH(QString, detail);
        QFETCH(bool, backendReady);
        const View v = gamestatus::describe(state, hotkey, backendReady);
        QCOMPARE(v.state, state);
        QCOMPARE(v.tone, tone);
        QCOMPARE(v.headline, headline);
        QCOMPARE(v.detail, detail);
    }

    // ---- Command center ----

    void commandCenter_hiddenUntilAttached()
    {
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        auto *box = w.findChild<QWidget *>(QStringLiteral("gameStatus"));
        QVERIFY(box);
        QVERIFY(box->isHidden());
    }

    void commandCenter_followsPortSignals()
    {
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        FakeGamePort port;
        port.running = false;
        port.front = false;
        w.attachGame(&port, QStringLiteral("Ctrl+D"));
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));

        auto *headline = w.findChild<QLabel *>(QStringLiteral("gameStatusHeadline"));
        auto *detail = w.findChild<QLabel *>(QStringLiteral("gameStatusDetail"));
        QVERIFY(headline && detail);
        QVERIFY(w.findChild<QWidget *>(QStringLiteral("gameStatus"))->isVisible());
        QCOMPARE(w.gameStatus().state, State::NotRunning);
        QCOMPARE(headline->text(), QStringLiteral("Path of Exile: not running"));

        port.setRunning(true);
        QCOMPARE(w.gameStatus().state, State::Background);
        QCOMPARE(headline->text(), QStringLiteral("Path of Exile: running in background"));
        QCOMPARE(detail->text(), QStringLiteral("hotkeys off"));

        port.setFront(true);
        QCOMPARE(w.gameStatus().state, State::InFront);
        QCOMPARE(headline->text(), QStringLiteral("Path of Exile: in front"));
        // Not connected to a backend in this test: it doesn't claim Ctrl+D works.
        QCOMPARE(detail->text(), QStringLiteral("Ctrl+D waits for the backend"));

        port.setFront(false);
        QCOMPARE(w.gameStatus().state, State::Background);

        port.setRunning(false);
        QCOMPARE(w.gameStatus().state, State::NotRunning);
        QCOMPARE(headline->text(), QStringLiteral("Path of Exile: not running"));

        // Foreground before the running check catches up: in front at once.
        port.setFront(true);
        QCOMPARE(w.gameStatus().state, State::InFront);

        // Showing the status never touches the game or the clipboard.
        QCOMPARE(port.sendAttempts, 0);
        QCOMPARE(port.chatAttempts, 0);
        QCOMPARE(port.openAttempts, 0);
    }

    void commandCenter_initialStateFromPort()
    {
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        FakeGamePort port; // running and in front
        w.attachGame(&port, QString());
        QCOMPARE(w.gameStatus().state, State::InFront);
        QCOMPARE(w.gameStatus().detail, QStringLiteral("price check waits for the backend"));
    }

    void commandCenter_minimumSizeUnchanged_noClipping()
    {
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        const QSize before = w.minimumSizeHint();
        FakeGamePort port;
        port.front = false; // the longest headline: "running in background"
        w.attachGame(&port, QStringLiteral("Ctrl+D"));
        const QSize after = w.minimumSizeHint();
        qInfo() << "minimum size" << before << "->" << after
                << "headline hint" << w.findChild<QLabel *>(QStringLiteral("gameStatusHeadline"))->sizeHint();
        QVERIFY2(after.width() <= before.width() && after.height() <= before.height(),
                 qPrintable(QStringLiteral("%1x%2 -> %3x%4")
                                .arg(before.width()).arg(before.height()).arg(after.width()).arg(after.height())));

        // At the minimum size every status label still gets its full text.
        w.resize(after);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        for (const State s : {State::Background, State::InFront}) {
            port.setRunning(true);
            port.setFront(s == State::InFront);
            QCoreApplication::processEvents();
            for (auto *label : {w.findChild<QLabel *>(QStringLiteral("gameStatusHeadline")),
                                w.findChild<QLabel *>(QStringLiteral("gameStatusDetail"))}) {
                QVERIFY2(label->width() >= label->sizeHint().width(), qPrintable(label->text()));
                QVERIFY2(label->height() >= label->sizeHint().height(), qPrintable(label->text()));
            }
        }
    }
};

QTEST_MAIN(TestGameStatus)
#include "tst_game_status.moc"
