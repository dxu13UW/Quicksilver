// The command center's navigation rail (0.3.0): pages in order, click and
// Ctrl+1…6 switch, Ctrl+B / the toggle expand and collapse, the state is
// kept in client.ini, a missing icon file gives a monogram, a present one is
// tinted, accessible names / tooltips, readable colours.

#include "core/backend_connection.h"
#include "core/backend_locator.h"
#include "core/chat_shortcuts.h"
#include "core/map_profit_store.h"
#include "ui/command_center_window.h"
#include "ui/nav_rail.h"
#include "ui/text_tone.h"

#include <QImage>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QSettings>
#include <QShortcut>
#include <QSignalSpy>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>

using namespace qs;
using qs::ui::NavRail;

namespace {
QShortcut *shortcut(QWidget *w, const QString &name)
{
    return w->findChild<QShortcut *>(name);
}
} // namespace

class TestNavRail : public QObject {
    Q_OBJECT
private slots:
    void pages_inOrder_tabBarHidden()
    {
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        QTemporaryDir dir;
        MapProfitStore profit(dir.filePath("map_profit.ini"));
        ChatShortcutStore chat(QList<chat::Shortcut>{}, capture::HotkeySpec{}, [](const QList<chat::Shortcut> &, QString *) { return true; });
        w.addShortcutsTab(&chat);
        w.addMapProfitTab(&profit);
        NavRail *rail = w.navRail();
        QVERIFY(rail);
        QCOMPARE(rail->pageCount(), 5);
        const QStringList names{"Dashboard", "Price checks", "Map profit", "Shortcuts", "Backend log"};
        for (int i = 0; i < names.size(); ++i) {
            QCOMPARE(rail->pageButton(i)->name(), names.at(i));
            QCOMPARE(rail->pageButton(i)->accessibleName(), names.at(i));
            QCOMPARE(rail->pageButton(i)->focusPolicy(), Qt::StrongFocus);
            QCOMPARE(w.tabs()->tabText(i), names.at(i));
        }
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(!w.tabs()->tabBar()->isVisible());
        QVERIFY(rail->isVisible());
        QVERIFY(rail->pageButton(0)->isChecked());
    }

    void click_andCtrlNumber_switchPages()
    {
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        QTemporaryDir dir;
        MapProfitStore profit(dir.filePath("map_profit.ini"));
        w.addMapProfitTab(&profit);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        NavRail *rail = w.navRail();
        QTest::mouseClick(rail->pageButton(2), Qt::LeftButton);
        QCOMPARE(w.tabs()->currentIndex(), 2);
        QVERIFY(rail->pageButton(2)->isChecked());
        QVERIFY(!rail->pageButton(0)->isChecked());
        // A click on the current page keeps it selected.
        QTest::mouseClick(rail->pageButton(2), Qt::LeftButton);
        QVERIFY(rail->pageButton(2)->isChecked());

        for (int n = 1; n <= NavRail::kMaxPages; ++n)
            QVERIFY(shortcut(&w, QStringLiteral("navPage%1Shortcut").arg(n)));
        QCOMPARE(shortcut(&w, "navPage1Shortcut")->key(), QKeySequence(Qt::CTRL | Qt::Key_1));
        emit shortcut(&w, "navPage4Shortcut")->activated(); // Backend log (no Shortcuts tab here)
        QCOMPARE(w.tabs()->currentIndex(), 3);
        QVERIFY(rail->pageButton(3)->isChecked());
        emit shortcut(&w, "navPage6Shortcut")->activated(); // no sixth page yet: nothing happens
        QCOMPARE(w.tabs()->currentIndex(), 3);
        QTest::keyClick(&w, Qt::Key_1, Qt::ControlModifier);
        QCOMPARE(w.tabs()->currentIndex(), 0);
        // Selecting a tab from code (tests, snapshots) moves the highlight too.
        w.tabs()->setCurrentIndex(1);
        QVERIFY(rail->pageButton(1)->isChecked());
    }

    void toggle_ctrlB_widths_andPersistence()
    {
        QTemporaryDir dir;
        const QString ini = dir.filePath("client.ini");
        BackendCommand cmd;
        BackendConnection conn(cmd);
        {
            CommandCenterWindow w(&conn);
            w.setSettingsPath(ini);
            NavRail *rail = w.navRail();
            QVERIFY(!rail->isExpanded()); // collapsed by default
            QCOMPARE(rail->width(), NavRail::kCollapsedWidth);
            QCOMPARE(rail->pageButton(0)->toolTip(), QStringLiteral("Dashboard (Ctrl+1)"));
            QCOMPARE(rail->toggleButton()->accessibleName(), QStringLiteral("Expand navigation"));
            QVERIFY(rail->toggleButton()->toolTip().contains(QStringLiteral("Ctrl+B")));
            QVERIFY(!QSettings(ini, QSettings::IniFormat).contains("ui/nav_expanded")); // restore isn't a save

            QSignalSpy spy(rail, &NavRail::expandedChanged);
            QTest::mouseClick(rail->toggleButton(), Qt::LeftButton);
            QVERIFY(rail->isExpanded());
            QCOMPARE(spy.count(), 1);
            QCOMPARE(rail->toggleButton()->accessibleName(), QStringLiteral("Collapse navigation"));
            QCOMPARE(rail->pageButton(0)->toolTip(), QStringLiteral("Ctrl+1"));
            QVERIFY(rail->width() > NavRail::kCollapsedWidth);
            QFont bold = rail->pageButton(0)->font();
            bold.setBold(true);
            QVERIFY(rail->width() >= NavRail::kCollapsedWidth + QFontMetrics(bold).horizontalAdvance("Price checks"));
            QVERIFY(QSettings(ini, QSettings::IniFormat).value("ui/nav_expanded").toBool());

            emit w.findChild<QShortcut *>("navToggleShortcut")->activated();
            QVERIFY(!rail->isExpanded());
            QCOMPARE(w.findChild<QShortcut *>("navToggleShortcut")->key(), QKeySequence(Qt::CTRL | Qt::Key_B));
            QVERIFY(!QSettings(ini, QSettings::IniFormat).value("ui/nav_expanded").toBool());
            rail->setExpanded(true);
        }
        CommandCenterWindow again(&conn);
        QVERIFY(!again.navRail()->isExpanded());
        again.setSettingsPath(ini);
        QVERIFY(again.navRail()->isExpanded()); // remembered
    }

    void helpAndSettings_entries()
    {
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        NavRail *rail = w.navRail();
        QCOMPARE(rail->helpButton()->accessibleName(), QStringLiteral("Help"));
        QCOMPARE(rail->settingsButton()->accessibleName(), QStringLiteral("Settings"));
        QSignalSpy settings(rail, &NavRail::settingsRequested);
        Q_UNUSED(settings);
        // 0.4.0: they open pop-up menus (tst_menus checks the contents).
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTest::mouseClick(rail->helpButton(), Qt::LeftButton);
        QTRY_VERIFY(w.railHelpMenu()->isVisible());
        w.railHelpMenu()->close();
    }

    void icons_monogramWhenMissing_tintedWhenPresent()
    {
        QCOMPARE(NavRail::iconFileFor("Price checks"), QStringLiteral("nav-price-checks.png"));
        QCOMPARE(NavRail::iconFileFor("Backend log"), QStringLiteral("nav-backend-log.png"));
        QCOMPARE(NavRail::monogramFor("Dashboard"), QStringLiteral("D"));
        QCOMPARE(NavRail::monogramFor("Map profit"), QStringLiteral("MP"));
        QCOMPARE(NavRail::monogramFor("Price checks"), QStringLiteral("PC"));
        QCOMPARE(NavRail::monogramFor("Brand new page"), QStringLiteral("BN"));

        QTemporaryDir dir;
        // A white-on-transparent test square (not artwork): only nav-dashboard.
        QImage white(256, 256, QImage::Format_ARGB32_Premultiplied);
        white.fill(Qt::transparent);
        {
            QPainter p(&white);
            p.fillRect(64, 64, 128, 128, Qt::white);
        }
        QVERIFY(white.save(dir.filePath("nav-dashboard.png")));

        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        NavRail *rail = w.navRail();
        // The shipped pack (resources/nav, compiled into :/nav).
        QVERIFY(rail->pageButton(0)->hasIcon());
        QVERIFY(rail->toggleButton()->hasIcon());
        QVERIFY(rail->helpButton()->hasIcon() && rail->settingsButton()->hasIcon());
        rail->setIconDir(dir.path());
        QVERIFY(rail->pageButton(0)->hasIcon());
        QVERIFY(!rail->pageButton(1)->hasIcon());
        QVERIFY(!rail->toggleButton()->hasIcon());

        const bool dark = ui::isDarkPalette(rail->palette());
        const ui::NavColors c = ui::navColors(dark);
        auto centre = [](const QPixmap &pm) { return pm.toImage().pixelColor(pm.width() / 2, pm.height() / 2); };
        // Present: tinted to the text colour, accent when selected; transparent outside the shape.
        QCOMPARE(centre(rail->pageButton(0)->iconPixmap(false)).rgb(), c.text.rgb());
        QCOMPARE(centre(rail->pageButton(0)->iconPixmap(true)).rgb(), c.accent.rgb());
        QCOMPARE(rail->pageButton(0)->iconPixmap(false).toImage().pixelColor(1, 1).alpha(), 0);
        // Missing: a filled rounded square (monogram), not blank.
        const QImage mono = rail->pageButton(1)->iconPixmap(false).toImage();
        QVERIFY(!mono.isNull());
        QCOMPARE(mono.pixelColor(mono.width() / 2, 2).rgb(), c.monogramFill.rgb());
        QCOMPARE(mono.pixelColor(0, 0).alpha(), 0); // rounded corner
    }

    // The shipped icon pack: every page and tool has its file, except the
    // Passive tree (no nav-tree.png yet: monogram).
    void shippedIcons_present()
    {
        for (const char *f : {"nav-dashboard.png", "nav-price-checks.png", "nav-map-profit.png", "nav-build.png",
                              "nav-shortcuts.png", "nav-backend-log.png", "nav-help.png", "nav-settings.png",
                              "nav-expand.png", "nav-collapse.png"}) {
            const QImage img(QStringLiteral(":/nav/") + QLatin1String(f));
            QVERIFY2(!img.isNull(), f);
            QCOMPARE(img.size(), QSize(256, 256));
            QVERIFY2(img.hasAlphaChannel(), f);
        }
    }

    // The connection strip's status marks stay coloured dots (the state
    // icons are unreadable at 16 px); the kind follows the backend phase.
    void statusMarks_areDots()
    {
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        auto *mark = w.findChild<QLabel *>(QStringLiteral("backendStatusMark"));
        QVERIFY(mark);
        QCOMPARE(mark->property("statusKind").toString(), QStringLiteral("disconnected")); // idle
        QVERIFY(!mark->pixmap().isNull());
        QCOMPARE(mark->size(), QSize(16, 16));
    }

    void colours_readable()
    {
        for (bool dark : {false, true}) {
            const ui::NavColors c = ui::navColors(dark);
            for (const QColor &bg : {c.rail, c.hover, c.selected}) {
                QVERIFY2(ui::contrastRatio(c.text, bg) >= 4.5, qPrintable(c.text.name() + " on " + bg.name()));
                QVERIFY2(ui::contrastRatio(c.accent, bg) >= 4.5, qPrintable(c.accent.name() + " on " + bg.name()));
            }
            QVERIFY(ui::contrastRatio(c.text, c.monogramFill) >= 4.5);
            QVERIFY(ui::contrastRatio(c.rail, c.accent) >= 4.5); // selected monogram
        }
    }
};

QTEST_MAIN(TestNavRail)
#include "tst_nav_rail.moc"
