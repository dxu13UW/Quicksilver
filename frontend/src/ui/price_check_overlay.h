#pragma once
// Wires the price check (F4 capture -> PriceCheck flow) to the overlay panel
// (F3 window, F5 content):
// - a new check (the hotkey press) replaces whatever the panel showed and
//   opens it near the cursor, on the cursor's screen (the game's screen);
// - every change of the check (reading, waiting/queued, result, error) is
//   rendered there;
// - "Check live listings" calls PriceCheck::checkLive() (one request per
//   click); "Open on trade site" opens the browser, only on that click;
// - the panel closes on Esc (a hotkey held only while it is open and the game
//   is in front), on a mouse click outside it (button state sampled every
//   kPollMs while open, since the overlay never has focus to lose), or when
//   the game leaves the foreground.
// - closing the panel tells PriceCheck, which cancels a check still open.
// Nothing here sends input to the game; the sampling timer only reads the
// mouse button state and only ever hides our own window.

#include "core/overlay_geometry.h"

#include <QObject>
#include <QPoint>
#include <QTimer>
#include <QUrl>

#include <functional>

namespace qs {

class GamePort;
class OverlayWindow;
class PriceCheck;

class PriceCheckOverlay : public QObject {
    Q_OBJECT
public:
    static constexpr int kPollMs = 30;

    using UrlOpener = std::function<bool(const QUrl &)>;

    PriceCheckOverlay(GamePort *port, PriceCheck *check, OverlayWindow *window, QObject *parent = nullptr);

    // How "Open on trade site" opens the link (default QDesktopServices).
    void setUrlOpener(UrlOpener opener) { m_openUrl = std::move(opener); }
    // client.ini's full path, named in "Hotkey unavailable" (UX H2).
    void setConfigPath(const QString &path) { m_configPath = path; }

    bool isOpen() const;
    // One sample of the mouse state (the timer calls it; tests call it directly).
    void pollMouse();
    void dismiss(const QString &why);

signals:
    void dismissed(const QString &why);

private:
    void popUp();
    void onCheckChanged();

    GamePort *m_port;
    PriceCheck *m_check;
    OverlayWindow *m_window;
    UrlOpener m_openUrl;
    QString m_configPath;
    int m_serial = -1;
    QPoint m_anchor;
    QTimer m_poll;
    overlay::ClickOutsideDetector m_clicks;
};

} // namespace qs
