// 0.4.0 (owner-approved handoff "hide the menu bar"): no menu bar by
// default; the rail's Help and Settings buttons open pop-up menus with the
// same actions; a lone Alt press + release (window-local Qt key events,
// nothing registered with the OS) shows the bar with File open; it hides
// again on close, Esc and focus loss; Alt in a chord does nothing; Ctrl+Q
// is a window action that works with the bar hidden.

#include "core/backend_connection.h"
#include "core/backend_locator.h"
#include "ui/command_center_window.h"
#include "ui/nav_rail.h"

#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QMenuBar>
#include <QSignalSpy>
#include <QTest>

using namespace qs;

namespace {
QStringList texts(const QMenu *m)
{
    QStringList out;
    for (QAction *a : m->actions())
        out << (a->isSeparator() ? QStringLiteral("-") : a->text().remove(QLatin1Char('&')));
    return out;
}
} // namespace

class TestMenus : public QObject {
    Q_OBJECT
private slots:
    void barHidden_railMenusHaveTheActions()
    {
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(!w.menuBar()->isVisible());
        QCOMPARE(texts(w.railHelpMenu()), (QStringList{"How to use Quicksilver", "Check for updates now", "-", "About Quicksilver", "About Qt"}));
        QCOMPARE(texts(w.railSettingsMenu()), (QStringList{"Open settings folder", "Open log folder", "-", "Exit"}));
        // The same QAction objects as the (hidden) bar's menus: one slot each.
        QMenu *file = w.menuBar()->actions().at(0)->menu();
        QMenu *help = w.menuBar()->actions().at(1)->menu();
        QCOMPARE(file->actions().first(), w.railSettingsMenu()->actions().first());
        QCOMPARE(help->actions().first(), w.railHelpMenu()->actions().first());

        // Settings button → its menu beside the rail; How to use → the window.
        QTest::mouseClick(w.navRail()->settingsButton(), Qt::LeftButton);
        QTRY_VERIFY(w.railSettingsMenu()->isVisible());
        QVERIFY(w.railSettingsMenu()->geometry().left() >= w.navRail()->mapToGlobal(QPoint(0, 0)).x()
                                                              + w.navRail()->width() - 1);
        w.railSettingsMenu()->close();
        w.railHelpMenu()->actions().first()->trigger();
        QVERIFY(w.findChild<QWidget *>(QStringLiteral("howToUseBox")));
    }

    void loneAlt_revealsBar_andItHidesAgain()
    {
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        w.show();
        QVERIFY(QTest::qWaitForWindowActive(&w));
        QTest::keyPress(&w, Qt::Key_Alt, Qt::AltModifier);
        QTest::keyRelease(&w, Qt::Key_Alt, Qt::NoModifier);
        QVERIFY(w.menuBar()->isVisible());
        QMenu *file = w.menuBar()->actions().at(0)->menu();
        QCOMPARE(w.menuBar()->activeAction(), file->menuAction());
        QTRY_VERIFY(file->isVisible());
        // Closing the menu (Esc, a pick, a click elsewhere) hides the bar.
        file->close();
        QTRY_VERIFY(!w.menuBar()->isVisible());

        // Esc with the bar shown but no menu open hides it too.
        w.menuBar()->show();
        QTest::keyClick(&w, Qt::Key_Escape);
        QVERIFY(!w.menuBar()->isVisible());

        // Focus loss hides it.
        w.activateWindow();
        QTRY_VERIFY(w.isActiveWindow());
        w.menuBar()->show();
        QVERIFY(w.menuBar()->isVisible());
        QWidget other;
        other.show();
        other.activateWindow();
        QTRY_VERIFY(!w.isActiveWindow());
        QTRY_VERIFY(!w.menuBar()->isVisible());
    }

    void altChord_doesNothing()
    {
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        w.show();
        QVERIFY(QTest::qWaitForWindowActive(&w));
        for (Qt::Key k : {Qt::Key_F4, Qt::Key_Tab, Qt::Key_D}) {
            QTest::keyPress(&w, Qt::Key_Alt, Qt::AltModifier);
            QTest::keyPress(&w, k, Qt::AltModifier);
            QTest::keyRelease(&w, k, Qt::AltModifier);
            QTest::keyRelease(&w, Qt::Key_Alt, Qt::NoModifier);
            QVERIFY2(!w.menuBar()->isVisible(), qPrintable(QKeySequence(k).toString()));
        }
        // Key events for another window don't count.
        QWidget other;
        QTest::keyPress(&other, Qt::Key_Alt, Qt::AltModifier);
        QTest::keyRelease(&other, Qt::Key_Alt, Qt::NoModifier);
        QVERIFY(!w.menuBar()->isVisible());
    }

    void ctrlQ_quits_withBarHidden()
    {
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        w.show();
        QVERIFY(QTest::qWaitForWindowActive(&w));
        QVERIFY(!w.menuBar()->isVisible());
        QCOMPARE(w.exitAction()->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_Q));
        QVERIFY(w.actions().contains(w.exitAction())); // on the window, not only in a menu
        QSignalSpy quit(qApp, &QCoreApplication::aboutToQuit);
        // The action fires quit() queued; intercept it before the loop exits.
        bool triggered = false;
        connect(w.exitAction(), &QAction::triggered, this, [&] { triggered = true; });
        QTest::keyClick(&w, Qt::Key_Q, Qt::ControlModifier);
        QVERIFY(triggered);
        // Let the queued quit() not end the test run: drain nothing further.
        QCoreApplication::removePostedEvents(qApp);
    }
};

QTEST_MAIN(TestMenus)
#include "tst_menus.moc"
