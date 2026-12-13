// 0.4.0 (owner-approved handoff "currency icon hover magnifier"): over an
// icon a table drew, after a short delay, a tooltip-type popup shows the
// icon at its native size (≤ 48 device px, never upscaled) with the
// currency's name; off the icon / leave / scroll / view hidden / window
// deactivated / Esc → hidden; no icon → nothing; the cell tooltip is held
// back over an icon; the popup never becomes the active window.
// Test PNGs are plain coloured squares made here, never game art.

#include "core/currency_icons.h"
#include "ui/currency_text.h"
#include "ui/icon_magnifier.h"

#include <QApplication>
#include <QHelpEvent>
#include <QLabel>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QTableView>
#include <QTemporaryDir>
#include <QTest>

using namespace qs;
using qs::ui::IconMagnifier;

namespace {
QString makePng(const QTemporaryDir &dir, const QString &name, int size, QColor color)
{
    QImage img(size, size, QImage::Format_ARGB32);
    img.fill(color);
    const QString path = dir.filePath(name);
    img.save(path);
    return path;
}

struct Rig {
    QTemporaryDir dir;
    CurrencyIcons icons;
    QStandardItemModel model{40, 2};
    QTableView view;
    IconMagnifier *mag = nullptr;
    explicit Rig(bool withIcons = true)
    {
        if (withIcons)
            icons.setIcons({CurrencyIcon{"chaos", "Chaos Orb", makePng(dir, "chaos.png", 48, Qt::darkYellow)},
                            CurrencyIcon{"divine", "Divine Orb", makePng(dir, "divine.png", 48, Qt::darkCyan)}});
        for (int r = 0; r < 40; ++r) {
            model.setItem(r, 0, new QStandardItem(QStringLiteral("Row %1").arg(r)));
            auto *price = new QStandardItem(QStringLiteral("145.7 c"));
            price->setToolTip(QStringLiteral("cell tooltip"));
            model.setItem(r, 1, price);
        }
        view.setModel(&model);
        view.setColumnWidth(1, 220);
        ui::attachCurrencyIcons(&view, &icons);
        mag = IconMagnifier::of(&view);
        mag->setDelayMs(30);
        view.resize(420, 300);
        view.show();
        QVERIFY(QTest::qWaitForWindowActive(&view));
        QTest::qWait(50); // painted: the delegate knows where the icons are
    }
    auto delegate() const { return qobject_cast<ui::CurrencyItemDelegate *>(view.itemDelegate()); }
    QRect iconRect(int row = 0) const
    {
        const auto hits = delegate()->iconHits(model.index(row, 1));
        return hits.isEmpty() ? QRect() : hits.first().rect;
    }
    void moveTo(const QPoint &p)
    {
        // Qt drops a move to the position it already has: nudge first.
        QTest::mouseMove(view.viewport(), p + QPoint(0, 1));
        QTest::mouseMove(view.viewport(), p);
    }
};
} // namespace

class TestIconMagnifier : public QObject {
    Q_OBJECT
private slots:
    void magnified_nativeSize_neverUpscaled()
    {
        for (qreal dpr : {1.0, 1.5, 2.0}) {
            QImage src(48, 48, QImage::Format_ARGB32);
            src.fill(Qt::red);
            const QPixmap pm = IconMagnifier::magnified(src, dpr);
            QCOMPARE(pm.size(), QSize(48, 48)); // device pixels
            QCOMPARE(pm.devicePixelRatio(), dpr);
            QCOMPARE(pm.deviceIndependentSize(), QSizeF(48 / dpr, 48 / dpr));
        }
        QImage big(96, 96, QImage::Format_ARGB32);
        big.fill(Qt::red);
        QCOMPARE(IconMagnifier::magnified(big, 1.5).size(), QSize(48, 48)); // down
        QImage small(32, 32, QImage::Format_ARGB32);
        small.fill(Qt::red);
        QCOMPARE(IconMagnifier::magnified(small, 2.0).size(), QSize(32, 32)); // never up
        QVERIFY(IconMagnifier::magnified(QImage(), 1.0).isNull());
    }

    void overIcon_showsAfterDelay_withName()
    {
        Rig rig;
        const QRect icon = rig.iconRect();
        QVERIFY(icon.isValid());
        rig.moveTo(icon.center());
        QVERIFY(!rig.mag->isShown()); // not at once
        QTRY_VERIFY(rig.mag->isShown());
        QCOMPARE(rig.mag->shownName(), QStringLiteral("Chaos Orb"));
        QCOMPARE(rig.mag->popup()->captionLabel()->text(), QStringLiteral("Chaos Orb"));
        QCOMPARE(rig.mag->popup()->captionLabel()->textFormat(), Qt::PlainText);
        const QPixmap pm = rig.mag->popup()->imageLabel()->pixmap();
        QCOMPARE(pm.size(), QSize(48, 48));
        QVERIFY(rig.mag->popup()->windowFlags() & Qt::ToolTip);
        QVERIFY(rig.mag->popup()->windowFlags() & Qt::WindowDoesNotAcceptFocus);
        QVERIFY(rig.mag->popup()->testAttribute(Qt::WA_ShowWithoutActivating));
        QVERIFY(QApplication::activeWindow() != rig.mag->popup());
        // Beside the icon, not over it.
        const QRect global(rig.view.viewport()->mapToGlobal(icon.topLeft()), icon.size());
        QVERIFY(!rig.mag->popup()->geometry().intersects(global));
    }

    void offIcon_sameCell_none_andLeaveHides()
    {
        Rig rig;
        const QRect icon = rig.iconRect();
        const QRect cell = rig.view.visualRect(rig.model.index(0, 1));
        rig.moveTo(QPoint(cell.left() + 4, cell.center().y())); // the "145.7 c" text
        QTest::qWait(120);
        QVERIFY(!rig.mag->isShown());
        rig.moveTo(icon.center());
        QTRY_VERIFY(rig.mag->isShown());
        rig.moveTo(QPoint(cell.left() + 4, cell.center().y())); // off the icon
        QVERIFY(!rig.mag->isShown());
        rig.moveTo(icon.center());
        QTRY_VERIFY(rig.mag->isShown());
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(rig.view.viewport(), &leave);
        QVERIFY(!rig.mag->isShown());
    }

    void scroll_esc_hide_deactivate_hide()
    {
        Rig rig;
        auto show = [&] {
            rig.moveTo(rig.iconRect(rig.view.indexAt(QPoint(5, 5)).row()).center());
            return QTest::qWaitFor([&] { return rig.mag->isShown(); }, 2000);
        };
        QVERIFY(show());
        rig.view.verticalScrollBar()->setValue(3);
        QVERIFY(!rig.mag->isShown());
        QTest::qWait(50);
        QVERIFY(show());
        QTest::keyClick(&rig.view, Qt::Key_Escape);
        QVERIFY(!rig.mag->isShown());
        QVERIFY(show());
        QWidget other;
        other.show();
        other.activateWindow();
        QTRY_VERIFY(!rig.mag->isShown());
        rig.view.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&rig.view));
        QVERIFY(show());
        rig.view.hide(); // e.g. a page switch
        QVERIFY(!rig.mag->isShown());
    }

    void tooltipHeldBack_overIcon()
    {
        Rig rig;
        const QRect icon = rig.iconRect();
        QHelpEvent over(QEvent::ToolTip, icon.center(), rig.view.viewport()->mapToGlobal(icon.center()));
        QVERIFY(QApplication::sendEvent(rig.view.viewport(), &over)); // eaten
    }

    void noIcon_noPopup()
    {
        Rig rig(false);
        QVERIFY(rig.iconRect().isNull());
        const QRect cell = rig.view.visualRect(rig.model.index(0, 1));
        rig.moveTo(cell.center());
        QTest::qWait(120);
        QVERIFY(!rig.mag->isShown());
    }
};

QTEST_MAIN(TestIconMagnifier)
#include "tst_icon_magnifier.moc"
