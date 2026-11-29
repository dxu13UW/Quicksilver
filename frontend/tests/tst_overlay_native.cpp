// The overlay as a real Windows window (QPA "windows", not offscreen).
// Requirement: NFR-UX-1, the overlay never takes keyboard focus from the game,
// also when its buttons are clicked (F5). Shows a small panel in the corner of
// the primary screen for a moment. Sends no input anywhere: sendCopyToGame is
// never called, and the click test posts window messages to our own overlay
// window only (no SendInput). Skips on other platforms.

#include "platform/game_input.h"
#include "platform/overlay_native.h"
#include "ui/overlay_window.h"

#include <QApplication>
#include <QGuiApplication>
#include <QJsonObject>
#include <QPushButton>
#include <QScreen>
#include <QSignalSpy>
#include <QTest>
#include <QWindow>

#ifdef Q_OS_WIN
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

using namespace qs;

class TestOverlayNative : public QObject {
    Q_OBJECT
private slots:
    void overlay_isNonActivating_andNeverForeground()
    {
        if (QGuiApplication::platformName() != QLatin1String("windows"))
            QSKIP("needs the native Windows platform");

        OverlayWindow w;
        const QRect screen = QGuiApplication::primaryScreen()->availableGeometry();
        w.popUpNear(screen.topLeft() + QPoint(4, 4), screen);
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTest::qWait(150);

        const auto info = platform::overlayNativeInfo(w.winId());
        QVERIFY(info.noActivate);
        QVERIFY(info.toolWindow);
        QVERIFY(info.topmost);

        const quintptr overlayHwnd = quintptr(w.winId());
        QVERIFY(platform::foregroundWindowHandle() != overlayHwnd);
        // (Not compared with the foreground before the test: the owner may
        // switch windows while it runs. Being the foreground is what matters.)
        QVERIFY(!w.isActiveWindow());

        // New content and a move keep it inactive too.
        w.showFailure(QStringLiteral("Test"), QStringLiteral("Some longer content\non two lines"));
        w.popUpNear(screen.topLeft() + QPoint(40, 40), screen);
        QTest::qWait(100);
        QVERIFY(platform::foregroundWindowHandle() != overlayHwnd);
        w.hide();
    }

    // F5: the panel's buttons work by mouse without activating the window.
    // Windows asks a window whether a click may activate it (WM_MOUSEACTIVATE);
    // the overlay must answer "no". Then a click posted to the overlay's own
    // window reaches the button, and the overlay still isn't the foreground.
    void buttonClick_doesNotActivate()
    {
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() != QLatin1String("windows"))
            QSKIP("needs the native Windows platform");
        OverlayWindow w;
        PriceCheck::View v;
        v.phase = PriceCheck::Phase::Done;
        v.result = price::Result::fromJson(QJsonObject{
            {"status", "priced"},
            {"item", QJsonObject{{"name", "Test Unique"}, {"rarity", "unique"}}},
            {"source", "poe_ninja"},
            {"price", QJsonObject{{"median", QJsonObject{{"chaos", 5.0}, {"divine", 0.025}}}}},
            {"confidence", "low"},
            {"listing_count", 2},
            {"can_check_live", true}});
        w.render(v);
        const QRect screen = QGuiApplication::primaryScreen()->availableGeometry();
        w.popUpNear(screen.topLeft() + QPoint(4, 4), screen);
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTest::qWait(100);
        QVERIFY(w.liveButton()->isVisible());

        const HWND hwnd = reinterpret_cast<HWND>(w.winId());
        const LRESULT ma = SendMessageW(hwnd, WM_MOUSEACTIVATE, WPARAM(hwnd), MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN));
        QVERIFY2(ma == MA_NOACTIVATE || ma == MA_NOACTIVATEANDEAT, qPrintable(QString::number(ma)));

        QSignalSpy clicked(&w, &OverlayWindow::checkLiveClicked);
        const QPoint p = w.liveButton()->mapTo(&w, w.liveButton()->rect().center());
        const qreal dpr = w.devicePixelRatioF();
        const LPARAM pos = MAKELPARAM(int(p.x() * dpr), int(p.y() * dpr));
        PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, pos);
        PostMessageW(hwnd, WM_LBUTTONUP, 0, pos);
        QTRY_COMPARE_WITH_TIMEOUT(clicked.count(), 1, 2000);
        QVERIFY(platform::foregroundWindowHandle() != quintptr(w.winId()));
        QVERIFY(!w.isActiveWindow());
        QCOMPARE(QApplication::focusWidget(), nullptr);
        w.hide();
#else
        QSKIP("Windows only");
#endif
    }

    // The real Win32 side sets up (message window, clipboard listener,
    // foreground hook). Only reads state; never sends input and never asks for
    // Esc, so a game running during the build is unaffected.
    void gameInput_setsUp()
    {
        if (QGuiApplication::platformName() != QLatin1String("windows"))
            QSKIP("needs the native Windows platform");
        platform::GameInput input;
        QVERIFY2(input.isValid(), qPrintable(input.error()));
        QVERIFY(input.clipboardSequence() > 0);
        (void)input.isGameForeground(); // depends on the desktop; must just not crash
        input.setCaptureHotkey(*capture::parseHotkey(QStringLiteral("Ctrl+D")));
        // A second instance is refused (the foreground hook is per process).
        platform::GameInput second;
        QVERIFY(!second.isValid());
    }
};

QTEST_MAIN(TestOverlayNative)
#include "tst_overlay_native.moc"
