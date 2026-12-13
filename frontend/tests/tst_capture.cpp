// Price-check capture logic (F4, capture half), no widgets and no Win32.
// Requirements: PC-1 (one Ctrl+C per keypress, then one clipboard read; key
// from the config file), COMPLIANCE.md (one game action per manual press, no
// retries, no repeat, only to the foreground game window, nothing on a timer),
// PC-5 / F3 (panel placement, click outside closes).

#include "core/capture_controller.h"
#include "core/capture_logic.h"
#include "core/client_config.h"
#include "core/overlay_geometry.h"
#include "fake_game_port.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace qs;
using namespace qs::capture;
using namespace qs::test;
using F = CaptureController::Failure;
using CK = ChordKey;

class TestCapture : public QObject {
    Q_OBJECT
private slots:
    // UX M7: "No item found" names the hotkey and the likely causes.
    void failureText_namesHotkeyAndCauses()
    {
        const QString t = CaptureController::failureText(CaptureController::Failure::Timeout, QStringLiteral("Ctrl+D"));
        QVERIFY2(t.contains(QStringLiteral("press Ctrl+D")), qPrintable(t));
        QVERIFY(t.contains(QStringLiteral("Hover the mouse over an item")));
        QVERIFY(t.contains(QStringLiteral("run Quicksilver as administrator too")));
        QVERIFY(CaptureController::failureText(CaptureController::Failure::Timeout).contains(QStringLiteral("the hotkey")));
        QVERIFY(CaptureController::failureText(CaptureController::Failure::ClipboardBusy, QStringLiteral("F2"))
                    .contains(QStringLiteral("Press F2 again")));
    }

    // --- CaptureController -------------------------------------------------

    void onePress_sendsOneCopy_readsOnce()
    {
        FakeGamePort port;
        CaptureController c(&port);
        QSignalSpy started(&c, &CaptureController::captureStarted);
        QSignalSpy captured(&c, &CaptureController::itemTextCaptured);
        QSignalSpy failed(&c, &CaptureController::captureFailed);

        port.pressHotkey();
        QCOMPARE(started.count(), 1);
        QCOMPARE(port.copiesSent, 1);
        QCOMPARE(c.state(), CaptureController::State::WaitingForClipboard);
        QCOMPARE(port.reads, 0); // nothing read before the clipboard changes

        port.gameCopies(sampleRareItemText());
        QCOMPARE(captured.count(), 1);
        QCOMPARE(captured.at(0).at(0).toString(), sampleRareItemText());
        QCOMPARE(port.reads, 1);
        QCOMPARE(c.state(), CaptureController::State::Idle);

        // Later clipboard changes (the user copying elsewhere) are not read.
        port.gameCopies(QStringLiteral("something else"));
        QCOMPARE(port.reads, 1);
        QCOMPARE(captured.count(), 1);
        QCOMPARE(failed.count(), 0);
        QCOMPARE(port.sendAttempts, 1);
    }

    void pressWhileWaiting_isIgnored()
    {
        FakeGamePort port;
        CaptureController c(&port);
        QSignalSpy ignored(&c, &CaptureController::pressIgnored);
        port.pressHotkey();
        port.pressHotkey();
        port.pressHotkey();
        QCOMPARE(port.sendAttempts, 1);
        QCOMPARE(ignored.count(), 2);
        QCOMPARE(ignored.at(0).at(0).toString(), QStringLiteral("busy"));
    }

    void autoRepeat_isIgnored()
    {
        FakeGamePort port;
        CaptureController c(&port);
        QSignalSpy started(&c, &CaptureController::captureStarted);
        c.onHotkeyPressed(true);
        QCOMPARE(port.sendAttempts, 0);
        QCOMPARE(started.count(), 0);
    }

    void notForeground_sendsNothing()
    {
        FakeGamePort port;
        port.front = false;
        CaptureController c(&port);
        QSignalSpy started(&c, &CaptureController::captureStarted);
        QSignalSpy ignored(&c, &CaptureController::pressIgnored);
        port.pressHotkey();
        QCOMPARE(port.sendAttempts, 0);
        QCOMPARE(started.count(), 0); // no overlay either
        QCOMPARE(ignored.count(), 1);
        QCOMPARE(ignored.at(0).at(0).toString(), QStringLiteral("not foreground"));
        QCOMPARE(c.state(), CaptureController::State::Idle);
    }

    void timeout_fails_withoutSecondSend()
    {
        FakeGamePort port;
        CaptureController c(&port);
        QCOMPARE(c.timeoutMs(), 500);
        c.setTimeoutMs(60);
        QSignalSpy captured(&c, &CaptureController::itemTextCaptured);
        QSignalSpy failed(&c, &CaptureController::captureFailed);

        port.pressHotkey();
        QVERIFY(failed.wait(2000));
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed.at(0).at(0).value<F>(), F::Timeout);
        QCOMPARE(c.state(), CaptureController::State::Idle);

        // No retry: nothing more is sent, and a late clipboard change is not read.
        QTest::qWait(200);
        port.gameCopies(sampleRareItemText());
        QCOMPARE(port.sendAttempts, 1);
        QCOMPARE(port.reads, 0);
        QCOMPARE(captured.count(), 0);
        QCOMPARE(failed.count(), 1);
    }

    void eachNewPress_sendsOneMore()
    {
        FakeGamePort port;
        CaptureController c(&port);
        for (int i = 1; i <= 3; ++i) {
            port.pressHotkey();
            port.gameCopies(sampleRareItemText());
            QCOMPARE(port.copiesSent, i);
            QCOMPARE(port.reads, i);
        }
    }

    void oldNotification_isNotAChange()
    {
        FakeGamePort port;
        CaptureController c(&port);
        port.pressHotkey();
        emit port.clipboardChanged(); // same sequence number as at the press
        QCOMPARE(port.reads, 0);
        QCOMPARE(c.state(), CaptureController::State::WaitingForClipboard);
    }

    void clipboardChange_withoutCapture_isNotRead()
    {
        FakeGamePort port;
        CaptureController c(&port);
        port.gameCopies(QStringLiteral("text"));
        QCOMPARE(port.reads, 0);
    }

    void sendFailure_endsAttempt()
    {
        FakeGamePort port;
        port.sendSucceeds = false;
        CaptureController c(&port);
        QSignalSpy failed(&c, &CaptureController::captureFailed);
        port.pressHotkey();
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed.at(0).at(0).value<F>(), F::SendFailed);
        QCOMPARE(c.state(), CaptureController::State::Idle);
        QTest::qWait(50);
        QCOMPARE(port.sendAttempts, 1); // no retry
    }

    void emptyClipboard_fails()
    {
        FakeGamePort port;
        CaptureController c(&port);
        QSignalSpy failed(&c, &CaptureController::captureFailed);
        port.pressHotkey();
        port.gameCopies(std::nullopt);
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed.at(0).at(0).value<F>(), F::NoText);
        QCOMPARE(port.reads, 1);
    }

    // The game still holds the clipboard open when the change arrives: the
    // open is retried, the content is read once, and there is one Ctrl+C.
    void clipboardBusy_thenOpens_readsOnce()
    {
        FakeGamePort port;
        CaptureController c(&port);
        QSignalSpy captured(&c, &CaptureController::itemTextCaptured);
        QSignalSpy failed(&c, &CaptureController::captureFailed);
        port.busyOpens = 5;
        port.pressHotkey();
        port.gameCopies(sampleRareItemText());
        QCOMPARE(port.openAttempts, 1); // the first try is immediate
        QCOMPARE(port.reads, 0);
        emit port.clipboardChanged();   // more notifications don't add reads
        QCOMPARE(port.openAttempts, 1);
        QVERIFY(captured.wait(1000));
        QCOMPARE(captured.count(), 1);
        QCOMPARE(captured.at(0).at(0).toString(), sampleRareItemText());
        QCOMPARE(port.openAttempts, 6);
        QCOMPARE(port.reads, 1);
        QCOMPARE(port.copiesSent, 1);
        QCOMPARE(port.sendAttempts, 1);
        QCOMPARE(failed.count(), 0);
        QCOMPARE(c.state(), CaptureController::State::Idle);
        QTest::qWait(60); // no more attempts afterwards
        QCOMPARE(port.openAttempts, 6);
    }

    void clipboardBusyPastDeadline_fails_noResend()
    {
        FakeGamePort port;
        CaptureController c(&port);
        c.setTimeoutMs(80);
        QSignalSpy captured(&c, &CaptureController::itemTextCaptured);
        QSignalSpy failed(&c, &CaptureController::captureFailed);
        port.busyOpens = 1'000'000;
        port.pressHotkey();
        port.gameCopies(sampleRareItemText());
        QVERIFY(failed.wait(2000));
        QCOMPARE(failed.at(0).at(0).value<F>(), F::ClipboardBusy);
        QVERIFY(failed.at(0).at(1).toString().contains(QStringLiteral("still writing to the clipboard")));
        QVERIFY(port.openAttempts >= 2);
        const int attempts = port.openAttempts;
        QTest::qWait(100);
        QCOMPARE(port.openAttempts, attempts); // stopped at the deadline
        QCOMPARE(port.reads, 0);
        QCOMPARE(port.sendAttempts, 1);        // never a second Ctrl+C
        QCOMPARE(captured.count(), 0);
        QCOMPARE(c.state(), CaptureController::State::Idle);
        // The next press is a fresh capture.
        port.busyOpens = 0;
        port.pressHotkey();
        port.gameCopies(sampleRareItemText());
        QCOMPARE(captured.count(), 1);
        QCOMPARE(port.sendAttempts, 2);
    }

    // --- Hotkey config ------------------------------------------------------

    void parseHotkey_accepts_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("normalized");
        QTest::newRow("default") << "Ctrl+D" << "Ctrl+D";
        QTest::newRow("spaces, case") << " ctrl + shift + d " << "Ctrl+Shift+D";
        QTest::newRow("control") << "Control+Alt+7" << "Ctrl+Alt+7";
        QTest::newRow("alt") << "Alt+Q" << "Alt+Q";
        QTest::newRow("fkey alone") << "F7" << "F7";
        QTest::newRow("f24") << "shift+f24" << "Shift+F24";
        QTest::newRow("order") << "D+Ctrl" << "Ctrl+D";
    }
    void parseHotkey_accepts()
    {
        QFETCH(QString, text);
        QFETCH(QString, normalized);
        QString error;
        const auto spec = parseHotkey(text, &error);
        QVERIFY2(spec.has_value(), qPrintable(error));
        QCOMPARE(spec->toString(), normalized);
    }

    void parseHotkey_refuses_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("errorPart");
        QTest::newRow("empty") << "" << "empty";
        QTest::newRow("bare letter") << "D" << "needs Ctrl or Alt";
        QTest::newRow("shift letter") << "Shift+D" << "needs Ctrl or Alt";
        QTest::newRow("ctrl+c") << "Ctrl+C" << "Ctrl+C";
        QTest::newRow("win") << "Win+D" << "Windows key";
        QTest::newRow("two keys") << "Ctrl+D+E" << "more than one key";
        QTest::newRow("only mods") << "Ctrl+Alt" << "no key";
        QTest::newRow("bad key") << "Ctrl+Space" << "supported key";
        QTest::newRow("f25") << "F25" << "supported key";
        QTest::newRow("dup mod") << "Ctrl+Ctrl+D" << "twice";
    }
    void parseHotkey_refuses()
    {
        QFETCH(QString, text);
        QFETCH(QString, errorPart);
        QString error;
        QVERIFY(!parseHotkey(text, &error).has_value());
        QVERIFY2(error.contains(errorPart), qPrintable(error));
    }

    void config_createsDefault_thenReads()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("sub/client.ini"));
        ClientConfig cfg = ClientConfig::load(path);
        QCOMPARE(cfg.priceCheckHotkey.toString(), QStringLiteral("Ctrl+D"));
        QVERIFY(cfg.warnings.isEmpty());
        QVERIFY(QFile::exists(path));

        auto write = [&](const QByteArray &value) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("[price_check]\nhotkey=" + value + "\n");
        };
        write("Alt+Q");
        QCOMPARE(ClientConfig::load(path).priceCheckHotkey.toString(), QStringLiteral("Alt+Q"));

        write("Ctrl+C");
        cfg = ClientConfig::load(path);
        QCOMPARE(cfg.priceCheckHotkey.toString(), QStringLiteral("Ctrl+D"));
        QCOMPARE(cfg.warnings.size(), 1);
        QVERIFY(cfg.warnings.first().contains(QStringLiteral("using Ctrl+D")));
    }

    void config_pathOverride()
    {
        QProcessEnvironment env;
        env.insert(QStringLiteral("APPDATA"), QStringLiteral("C:/Users/x/AppData/Roaming"));
        QCOMPARE(ClientConfig::defaultPath(env), QStringLiteral("C:/Users/x/AppData/Roaming/Quicksilver/client.ini"));
        env.insert(QStringLiteral("QUICKSILVER_CLIENT_CONFIG"), QStringLiteral("D:/c.ini"));
        QCOMPARE(ClientConfig::defaultPath(env), QStringLiteral("D:/c.ini"));
    }

    // --- Game window identification -----------------------------------------

    void isPoeWindow_data()
    {
        QTest::addColumn<QString>("cls");
        QTest::addColumn<QString>("exe");
        QTest::addColumn<bool>("expected");
        const QString poe = QStringLiteral("POEWindowClass");
        QTest::newRow("standalone") << poe << R"(C:\Program Files (x86)\Grinding Gear Games\Path of Exile\PathOfExile.exe)" << true;
        QTest::newRow("standalone x64") << poe << R"(C:\Games\PoE\PathOfExile_x64.exe)" << true;
        QTest::newRow("steam") << poe << R"(D:\Steam\steamapps\common\Path of Exile\PathOfExileSteam.exe)" << true;
        QTest::newRow("steam x64") << poe << "C:/Steam/PathOfExile_x64Steam.exe" << true;
        QTest::newRow("case") << poe << "pathofexile_x64.EXE" << true;
        QTest::newRow("bare name") << poe << "PathOfExile.exe" << true;
        QTest::newRow("wrong class") << "Chrome_WidgetWin_1" << "PathOfExile.exe" << false;
        QTest::newRow("class only") << poe << R"(C:\tools\notepad.exe)" << false;
        QTest::newRow("unknown exe") << poe << "" << false;
        QTest::newRow("lookalike") << poe << "PathOfExileTool.exe.bak" << false;
        QTest::newRow("prefix") << poe << "MyPathOfExile.exe" << false;
    }
    void isPoeWindow()
    {
        QFETCH(QString, cls);
        QFETCH(QString, exe);
        QFETCH(bool, expected);
        QCOMPARE(capture::isPoeWindow(cls, exe), expected);
    }

    // --- The Ctrl+C chord ---------------------------------------------------

    void copyChord_ctrlHeld_onlyC()
    {
        HeldModifiers held;
        held.ctrl = true; // the default Ctrl+D: Ctrl is still down
        const QList<Stroke> expected{{CK::C, true}, {CK::C, false}};
        QCOMPARE(copyChord(held), expected);
    }

    void copyChord_nothingHeld_pressesCtrl()
    {
        const QList<Stroke> expected{{CK::Control, true}, {CK::C, true}, {CK::C, false}, {CK::Control, false}};
        QCOMPARE(copyChord(HeldModifiers{}), expected);
    }

    void copyChord_releasesShiftAndAlt()
    {
        HeldModifiers held;
        held.ctrl = true;
        held.shift = true;
        held.alt = true;
        const QList<Stroke> expected{{CK::Shift, false}, {CK::Mask, true}, {CK::Mask, false}, {CK::Alt, false},
                                     {CK::C, true},      {CK::C, false}};
        QCOMPARE(copyChord(held), expected);
    }

    void copyChord_alwaysOneC_data()
    {
        QTest::addColumn<int>("mask");
        for (int m = 0; m < 8; ++m)
            QTest::addRow("mods %d", m) << m;
    }
    void copyChord_alwaysOneC()
    {
        QFETCH(int, mask);
        HeldModifiers held;
        held.ctrl = mask & 1;
        held.shift = mask & 2;
        held.alt = mask & 4;
        const auto chord = copyChord(held);
        int cDown = 0, cUp = 0, ctrlDown = 0, ctrlUp = 0;
        bool ctrlActiveAtC = held.ctrl, shiftOrAltAtC = false;
        bool shift = held.shift, alt = held.alt, ctrl = held.ctrl;
        for (const Stroke &s : chord) {
            switch (s.key) {
            case CK::C:
                (s.down ? cDown : cUp)++;
                if (s.down) {
                    ctrlActiveAtC = ctrl;
                    shiftOrAltAtC = shift || alt;
                }
                break;
            case CK::Control:
                (s.down ? ctrlDown : ctrlUp)++;
                ctrl = s.down;
                break;
            case CK::Shift:
                QVERIFY(!s.down); // never pressed
                shift = false;
                break;
            case CK::Alt:
                QVERIFY(!s.down);
                alt = false;
                break;
            case CK::Mask:
                break;
            }
        }
        QCOMPARE(cDown, 1);
        QCOMPARE(cUp, 1);
        QVERIFY(ctrlActiveAtC);
        QVERIFY(!shiftOrAltAtC);
        QCOMPARE(ctrlDown, ctrlUp); // we never leave Ctrl pressed
        QCOMPARE(ctrl, held.ctrl);
    }

    // --- Item summary (overlay placeholder) ---------------------------------

    void summary_rareItem()
    {
        const auto s = summarizeItemText(sampleRareItemText());
        QVERIFY(s.looksLikeItem);
        QCOMPARE(s.itemClass, QStringLiteral("Rings"));
        QCOMPARE(s.rarity, QStringLiteral("Rare"));
        QCOMPARE(s.nameLines, (QStringList{"Storm Loop", "Two-Stone Ring"}));
        QCOMPARE(s.lineCount, 14);
        QCOMPARE(s.charCount, int(sampleRareItemText().size()));
    }

    void summary_withoutItemClassLine()
    {
        const auto s = summarizeItemText(QStringLiteral("Rarity: Currency\nChaos Orb\n--------\nStack Size: 3/20"));
        QVERIFY(s.looksLikeItem);
        QCOMPARE(s.rarity, QStringLiteral("Currency"));
        QCOMPARE(s.nameLines, QStringList{"Chaos Orb"});
    }

    void summary_notAnItem()
    {
        auto s = summarizeItemText(QStringLiteral("hello world\nthis is a shopping list\nRarity: Rare"));
        QVERIFY(!s.looksLikeItem); // Rarity only counts in the header
        QCOMPARE(s.lineCount, 3);
        s = summarizeItemText(QString());
        QVERIFY(!s.looksLikeItem);
        QCOMPARE(s.lineCount, 0);
    }

    // --- Overlay placement and click-outside --------------------------------

    void placePanel_belowRightOfCursor()
    {
        const QRect screen(0, 0, 1920, 1080);
        const QRect r = overlay::placePanel(QSize(340, 160), QPoint(500, 400), screen, 18);
        QCOMPARE(r, QRect(518, 418, 340, 160));
        QVERIFY(!r.contains(QPoint(500, 400)));
    }

    void placePanel_flipsAndClamps_data()
    {
        QTest::addColumn<QRect>("screen");
        QTest::addColumn<QPoint>("cursor");
        const QRect primary(0, 0, 1920, 1080);
        const QRect left(-2560, -200, 2560, 1440); // a second monitor left of and above the primary
        QTest::newRow("right edge") << primary << QPoint(1900, 300);
        QTest::newRow("bottom edge") << primary << QPoint(600, 1070);
        QTest::newRow("bottom-right corner") << primary << QPoint(1919, 1079);
        QTest::newRow("top-left corner") << primary << QPoint(0, 0);
        QTest::newRow("other monitor") << left << QPoint(-10, 1230);
        QTest::newRow("other monitor top-left") << left << QPoint(-2560, -200);
    }
    void placePanel_flipsAndClamps()
    {
        QFETCH(QRect, screen);
        QFETCH(QPoint, cursor);
        const QRect r = overlay::placePanel(QSize(340, 160), cursor, screen);
        QVERIFY2(screen.contains(r), qPrintable(QStringLiteral("%1,%2 %3x%4").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height())));
        QVERIFY(!r.contains(cursor)); // doesn't cover the hovered item
    }

    void placePanel_tooBig_keepsTopLeftVisible()
    {
        const QRect r = overlay::placePanel(QSize(800, 900), QPoint(100, 100), QRect(0, 0, 640, 480));
        QCOMPARE(r.topLeft(), QPoint(0, 0));
    }

    void clickOutside_onlyPressEdgesOutside()
    {
        overlay::ClickOutsideDetector d;
        const QRect panel(100, 100, 200, 100);
        const QPoint outside(50, 50), inside(150, 150);
        d.reset();
        QVERIFY(!d.sample(true, outside, panel));  // already down when shown: priming only
        QVERIFY(!d.sample(true, outside, panel));  // still the same press
        QVERIFY(!d.sample(false, outside, panel));
        QVERIFY(!d.sample(true, inside, panel));   // click on the panel
        QVERIFY(!d.sample(false, inside, panel));
        QVERIFY(d.sample(true, outside, panel));   // new press outside
        QVERIFY(!d.sample(true, outside, panel));  // held: no second report
    }
};

QTEST_GUILESS_MAIN(TestCapture)
#include "tst_capture.moc"
