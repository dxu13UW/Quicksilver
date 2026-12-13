#pragma once
// F4 capture state machine: hotkey press -> one Ctrl+C to the game -> read the
// clipboard once when it changes -> itemTextCaptured(text), or captureFailed.
//
// COMPLIANCE.md rules enforced here (tested in tst_capture):
// - one Ctrl+C per manual press, never a retry: a press while a capture is in
//   flight is ignored, and a failure just ends the attempt;
// - auto-repeat presses are ignored (the platform also registers the hotkey
//   with MOD_NOREPEAT);
// - nothing is sent unless Path of Exile is the foreground window;
// - the clipboard is read once, and only after it changed since the press;
// - the timers only end a capture or retry OPENING the clipboard; they never
//   send anything.
//
// Clipboard busy: the game can still hold the clipboard open when its change
// notification arrives, so OpenClipboard fails. Then the open is tried again
// every kOpenRetryMs until it works or the capture's deadline (timeoutMs,
// counted from the press) passes. This doesn't break COMPLIANCE.md's "read
// the clipboard once per manual key press": that rule is about the content,
// and a failed open reads nothing. The content is still read exactly once,
// after the one Ctrl+C, and nothing is ever sent again.
//
// The captured text goes to PriceCheck (price.request); this class never
// talks to the backend itself.

#include "core/game_port.h"

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

namespace qs {

class CaptureController : public QObject {
    Q_OBJECT
public:
    enum class State { Idle, WaitingForClipboard };
    Q_ENUM(State)
    enum class Failure {
        SendFailed,      // the game left the foreground, or SendInput failed
        Timeout,         // the clipboard didn't change (no item under the cursor?)
        NoText,          // it changed, but there was no text to read
        ClipboardBusy,   // it changed, but stayed locked by the game until the deadline
    };
    Q_ENUM(Failure)

    static constexpr int kDefaultTimeoutMs = 500;
    static constexpr int kOpenRetryMs = 10;

    explicit CaptureController(GamePort *port, QObject *parent = nullptr);

    State state() const { return m_state; }
    void setTimeoutMs(int ms) { m_timer.setInterval(ms); }
    int timeoutMs() const { return m_timer.interval(); }

    // Wording for the overlay and the log. `hotkey` names the price-check
    // key ("Ctrl+D"); empty says "the hotkey".
    static QString failureText(Failure failure, const QString &hotkey = QString());
    // The price-check key, for failureText (main.cpp sets it from client.ini).
    void setHotkeyText(const QString &hotkey) { m_hotkeyText = hotkey; }

public slots:
    void onHotkeyPressed(bool autoRepeat = false);
    void onClipboardChanged();

signals:
    void captureStarted();
    void itemTextCaptured(const QString &text);
    void captureFailed(qs::CaptureController::Failure failure, const QString &message);
    // A press that did nothing, with the reason (for the log and tests).
    void pressIgnored(const QString &reason);

private:
    QString m_hotkeyText;
    void finishTimeout();
    void tryRead();

    GamePort *m_port;
    State m_state = State::Idle;
    quint32 m_seqAtSend = 0;
    QTimer m_timer;
    QTimer m_openRetry;
    QElapsedTimer m_elapsed;
    int m_openAttempts = 0;
    bool m_changed = false; // the clipboard changed since the press
};

} // namespace qs
