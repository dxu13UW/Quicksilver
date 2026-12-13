// Command center text size (owner request, 2026-12-05): the first
// CommandCenterWindow raises the application font (and the platform's
// per-class fonts) by 2 pt before building its widgets, so every tab, the
// status bar and menus follow, relative sizes (headings x1.25, figures x1.35)
// scale from it, the log's fixed font gets +2, and fixed column widths and
// row heights scale; currency icons follow the bigger font; nothing clips at
// the default size, which fits a 1920x1080 screen; the overlay's text sizes
// (all in its style sheets) are unchanged.
// QS_TEXT_SIZE_SNAPSHOT_DIR=<dir> + QT_QPA_PLATFORM=windows keeps a
// real-font PNG of every tab (offscreen has no fonts).

#include "core/backend_connection.h"
#include "core/chat_shortcuts.h"
#include "core/map_profit_store.h"
#include "core/price_history_model.h"
#include "core/protocol_client.h"
#include "fake_backend.h"
#include "ui/command_center_window.h"
#include "ui/currency_text.h"
#include "ui/map_profit_panel.h"
#include "ui/overlay_window.h"
#include "ui/price_history_panel.h"
#include "ui/rates_panel.h"
#include "ui/shortcuts_panel.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDir>
#include <QFontDatabase>
#include <QTabBar>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

using namespace qs;
using namespace qs::test;

namespace {
QString makePng(const QTemporaryDir &dir, const QString &name, QColor color)
{
    QImage img(64, 64, QImage::Format_ARGB32);
    img.fill(color);
    const QString path = dir.filePath(name);
    img.save(path, "PNG");
    return path;
}

bool near(qreal a, qreal b) { return std::abs(a - b) < 0.05; }
} // namespace

class TestTextSize : public QObject {
    Q_OBJECT
private slots:
    void commandCenter_twoPointsBigger_everyTab()
    {
        QTemporaryDir dir;
        const qreal base = QApplication::font().pointSizeF();
        const qreal big = base + CommandCenterWindow::kExtraPointSize;

        FakeBackend fake;
        BackendCommand cmd;
        BackendConnection conn(cmd);
        MapProfitStore store(dir.filePath("map_profit.ini"));
        ChatShortcutStore shortcuts({}, *capture::parseHotkey("Ctrl+D"), [](const QList<chat::Shortcut> &, QString *) {
            return true;
        });
        QVERIFY(shortcuts.add("F5", "/hideout").isEmpty());

        // The overlay before the command center exists, to compare later.
        auto overlayFonts = [] {
            OverlayWindow o;
            PriceCheck::View v;
            v.phase = PriceCheck::Phase::Done;
            v.result = price::Result::fromJson(priceResultPayload("priced"));
            o.render(v);
            QList<qreal> sizes;
            for (QLabel *l : o.findChildren<QLabel *>()) {
                l->ensurePolished();
                sizes << l->font().pointSizeF();
            }
            for (QAbstractButton *b : o.findChildren<QAbstractButton *>()) {
                b->ensurePolished();
                sizes << b->font().pointSizeF();
            }
            return sizes;
        };
        const QList<qreal> overlayBefore = overlayFonts();

        CommandCenterWindow w(&conn);
        w.addMapProfitTab(&store);
        w.addShortcutsTab(&shortcuts);

        // Live data: rates, icons, a price check, a map session.
        conn.client()->open(fake.port(), QStringLiteral("t"));
        QVERIFY(QTest::qWaitFor([&] { return fake.countOf("rates.subscribe") == 1; }, 5000));
        fake.reply(fake.requestsOf("leagues.list").last(), "leagues.result", leaguesResult({"Covens"}, "Covens"));
        fake.reply(fake.requestsOf("rates.subscribe").last(), "rates.update", sampleRates("Covens"));
        fake.pushIcons(iconsUpdate({iconEntry("chaos", "Chaos Orb", makePng(dir, "c.png", Qt::red)),
                                    iconEntry("divine", "Divine Orb", makePng(dir, "d.png", Qt::blue)),
                                    iconEntry("exalted", "Exalted Orb", makePng(dir, "e.png", Qt::green))}));
        QVERIFY(QTest::qWaitFor([&] { return w.dashboard()->icons()->entryCount() == 3; }, 5000));
        QJsonObject ex = priceResultPayload("priced");
        ex.insert("item", itemSummary("Exalted Orb", "Exalted Orb", "currency", "Stackable Currency"));
        QJsonObject p = ex.value("price").toObject();
        p.insert("low", priceValue(1234.5, 6.17));
        p.insert("high", priceValue(23456, 117.3));
        ex.insert("price", p);
        w.priceHistory()->add(price::Result::fromJson(ex), QDateTime::currentDateTime());
        w.priceHistory()->add(price::Result::fromJson(priceResultPayload("priced")), QDateTime::currentDateTime());
        const QDateTime t0(QDate(2026, 12, 5), QTime(12, 0), QTimeZone::UTC);
        QVERIFY(store.record(mapprofit::Step::Start, 1500, 3, 150.0, true, t0).isEmpty());
        QVERIFY(store.record(mapprofit::Step::Bought, 1200, 3, std::nullopt, false, t0.addSecs(60)).isEmpty());
        QVERIFY(store.record(mapprofit::Step::End, 2400, 4, std::nullopt, false, t0.addSecs(3700)).isEmpty());
        QVERIFY(store.setMaps(10).isEmpty());

        // One place: the window's font; children, status bar and menus follow.
        QVERIFY(near(w.font().pointSizeF(), big));
        QVERIFY(near(w.statusBar()->font().pointSizeF(), big));
        QVERIFY(near(w.tabs()->tabBar()->font().pointSizeF(), big));
        QVERIFY(near(QApplication::font().pointSizeF(), big));
        QVERIFY2(w.menuBar()->font().pointSizeF() >= big - 0.05, qPrintable(QString::number(w.menuBar()->font().pointSizeF())));
        for (QMenu *m : w.menuBar()->findChildren<QMenu *>())
            QVERIFY2(near(m->font().pointSizeF(), big), qPrintable(m->title()));
        QVERIFY(near(w.ratesPanel()->table()->font().pointSizeF(), big));
        QVERIFY(near(w.priceHistoryPanel()->table()->font().pointSizeF(), big));
        QVERIFY(near(w.mapProfitPanel()->rateEdit()->font().pointSizeF(), big));
        QVERIFY(near(w.shortcutsPanel()->font().pointSizeF(), big));
        // Relative sizes keep their ratio to the new base.
        auto *heading = w.ratesPanel()->findChildren<QLabel *>().first(); // the heading is created first
        QVERIFY2(near(heading->font().pointSizeF(), big * 1.25), qPrintable(QString::number(heading->font().pointSizeF())));
        auto *figure = w.mapProfitPanel()->findChild<QLabel *>("investment");
        QVERIFY(near(figure->font().pointSizeF(), big * 1.35));
        auto *log = w.findChild<QPlainTextEdit *>();
        QVERIFY(near(log->font().pointSizeF(),
                     QFontDatabase::systemFont(QFontDatabase::FixedFont).pointSizeF() + CommandCenterWindow::kExtraPointSize));
        // Bold-only labels follow the base (not scaled twice).
        QVERIFY(near(w.findChild<QLabel *>("gameStatusHeadline")->font().pointSizeF(), big));

        // Labels with a colour style sheet (muted lines) follow too.
        QVERIFY(near(w.findChild<QLabel *>("mapProfitRate")->font().pointSizeF(), big));
        QVERIFY(near(w.findChild<QLabel *>("mapProfitStatus")->font().pointSizeF(), big));
        QVERIFY(near(w.findChild<QLabel *>("gameStatusDetail")->font().pointSizeF(), big));
        for (QLabel *l : w.findChildren<QLabel *>())
            QVERIFY2(l->font().pointSizeF() >= big - 0.05 || l->text().isEmpty(),
                     qPrintable(QStringLiteral("%1 \"%2\" %3 pt in %4").arg(l->objectName(), ui::plainText(l)).arg(l->font().pointSizeF()).arg(l->parentWidget()->metaObject()->className())));

        // Fixed widths scale; the Estimate column too.
        const qreal scale = CommandCenterWindow::textScale();
        // (it also grows to fit its longest estimate)
        QVERIFY(w.priceHistoryPanel()->table()->columnWidth(PriceHistoryModel::EstimateCol) >= qRound(210 * scale));
        QCOMPARE(w.priceHistoryPanel()->table()->columnWidth(PriceHistoryModel::TimeCol), qRound(80 * scale));

        // The default size fits 1920x1080 (with taskbar and title bar), and
        // the window can be that small.
        QVERIFY(w.width() <= 1920 && w.height() <= 1000);
        const QSize minimum = w.minimumSizeHint();
        qInfo() << "default" << w.size() << "minimum" << minimum << "scale" << scale;

        // The size a 1920x1080 screen gets (the offscreen screen is only
        // 800x800, so the window started smaller: UX H5 clamps to the screen;
        // with the 0.3.0 navigation rail the minimum is a little wider than
        // 90 % of that tiny screen, and Qt applies the minimum when shown).
        w.resize(CommandCenterWindow::defaultSizeFor(QRect(0, 0, 1920, 1040)));
        QVERIFY(minimum.width() <= w.width() && minimum.height() <= w.height());
        QCOMPARE(w.size(), QSize(1100, 800));
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        const QString shots = qEnvironmentVariable("QS_TEXT_SIZE_SNAPSHOT_DIR");
        for (int i = 0; i < w.tabs()->count(); ++i) {
            w.tabs()->setCurrentIndex(i);
            QApplication::processEvents();
            QWidget *page = w.tabs()->currentWidget();
            const QString name = w.tabs()->tabText(i);
            // Rows tall enough for the text; buttons and one-line labels
            // that are on screen get their full width.
            for (QTableView *t : page->findChildren<QTableView *>()) {
                if (!t->isVisible())
                    continue;
                const int need = t->fontMetrics().height() + 4;
                for (int r = 0; r < t->model()->rowCount(); ++r)
                    QVERIFY2(t->rowHeight(r) >= need, qPrintable(name + ": row height"));
            }
            for (QAbstractButton *b : page->findChildren<QAbstractButton *>())
                if (b->isVisible() && !qobject_cast<QScrollArea *>(page))
                    QVERIFY2(b->width() >= b->sizeHint().width(), qPrintable(name + ": " + b->text()));
            for (QLabel *l : page->findChildren<QLabel *>())
                if (l->isVisible() && !l->wordWrap() && !l->text().isEmpty() && !qobject_cast<QScrollArea *>(page))
                    QVERIFY2(l->width() >= l->sizeHint().width(), qPrintable(name + ": " + ui::plainText(l)));
            if (!shots.isEmpty()) {
                QDir().mkpath(shots);
                w.grab().save(QDir(shots).filePath(name.toLower().replace(' ', '-') + QStringLiteral(".png")));
            }
        }

        // Currency icons follow the bigger font (figure: its own 1.35x font).
        QVERIFY(figure->text().contains(QStringLiteral("width=\"%1\"").arg(figure->fontMetrics().height())));
        QVERIFY(ui::iconCount(figure) == 1);
        // Price checks: the Estimate column fits its longest text with icons.
        QTableView *history = w.priceHistoryPanel()->table();
        for (int r = 0; r < history->model()->rowCount(); ++r) {
            const QModelIndex idx = history->model()->index(r, PriceHistoryModel::EstimateCol);
            QStyleOptionViewItem opt;
            opt.initFrom(history);
            opt.font = history->font();
            opt.fontMetrics = history->fontMetrics();
            const int need = history->itemDelegate()->sizeHint(opt, idx).width();
            QVERIFY2(history->columnWidth(PriceHistoryModel::EstimateCol) >= need,
                     qPrintable(QStringLiteral("%1 < %2: %3").arg(history->columnWidth(PriceHistoryModel::EstimateCol))
                                    .arg(need).arg(idx.data().toString())));
        }

        // The overlay is untouched: every text size comes from its style sheets.
        QCOMPARE(overlayFonts(), overlayBefore);
        QVERIFY(near(CommandCenterWindow::defaultPointSize(), base));
    }
};

QTEST_MAIN(TestTextSize)
#include "tst_text_size.moc"
