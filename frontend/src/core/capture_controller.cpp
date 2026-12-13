#include "core/capture_controller.h"

#include <QDebug>

namespace qs {

CaptureController::CaptureController(GamePort *port, QObject *parent) : QObject(parent), m_port(port)
{
    m_timer.setSingleShot(true);
    m_timer.setInterval(kDefaultTimeoutMs);
    connect(&m_timer, &QTimer::timeout, this, &CaptureController::finishTimeout);
    m_openRetry.setSingleShot(true);
    m_openRetry.setInterval(kOpenRetryMs);
    connect(&m_openRetry, &QTimer::timeout, this, &CaptureController::tryRead);
    connect(port, &GamePort::hotkeyPressed, this, [this] { onHotkeyPressed(false); });
    connect(port, &GamePort::clipboardChanged, this, &CaptureController::onClipboardChanged);
}

QString CaptureController::failureText(Failure failure, const QString &hotkey)
{
    const QString key = hotkey.trimmed().isEmpty() ? QStringLiteral("the hotkey") : hotkey.trimmed();
    switch (failure) {
    case Failure::SendFailed:
        return QStringLiteral("Couldn't send the copy key to the game. If Path of Exile runs as administrator, "
                              "run Quicksilver as administrator too.");
    case Failure::Timeout:
        // UX M7: the two usual causes, with what to do about each.
        return QStringLiteral("No item text arrived. Hover the mouse over an item in the game, then press %1. "
                              "If it keeps happening over items, Path of Exile may be running as administrator, "
                              "which blocks Quicksilver's copy key: run Quicksilver as administrator too.")
            .arg(key);
    case Failure::NoText:
        return QStringLiteral("The clipboard changed but held no text. Hover over an item and press %1 again.")
            .arg(key);
    case Failure::ClipboardBusy:
        return QStringLiteral("The game is still writing to the clipboard. Press %1 again.").arg(key);
    }
    return QString();
}

void CaptureController::onHotkeyPressed(bool autoRepeat)
{
    if (autoRepeat) {
        emit pressIgnored(QStringLiteral("auto-repeat"));
        return;
    }
    if (m_state != State::Idle) {
        qInfo() << "price check: press ignored, a capture is already running";
        emit pressIgnored(QStringLiteral("busy"));
        return;
    }
    if (!m_port->isGameForeground()) {
        qInfo() << "price check: press ignored, Path of Exile isn't the foreground window";
        emit pressIgnored(QStringLiteral("not foreground"));
        return;
    }

    m_seqAtSend = m_port->clipboardSequence();
    emit captureStarted();
    m_elapsed.start();
    if (!m_port->sendCopyToGame()) {
        qWarning() << "price check: Ctrl+C not sent";
        emit captureFailed(Failure::SendFailed, failureText(Failure::SendFailed, m_hotkeyText));
        return;
    }
    m_state = State::WaitingForClipboard;
    m_changed = false;
    m_openAttempts = 0;
    m_timer.start();
}

void CaptureController::onClipboardChanged()
{
    if (m_state != State::WaitingForClipboard)
        return;
    if (m_changed)
        return; // already opening it (a retry is scheduled)
    if (m_port->clipboardSequence() == m_seqAtSend)
        return; // a notification for an older change
    m_changed = true;
    tryRead();
}

void CaptureController::tryRead()
{
    if (m_state != State::WaitingForClipboard)
        return;
    ++m_openAttempts;
    const ClipboardRead r = m_port->readClipboardText();
    if (r.status == ClipboardRead::Status::Busy) {
        // Nothing was read. Try to open it again shortly, within the deadline
        // (finishTimeout ends the capture). Never a second Ctrl+C.
        m_openRetry.start();
        return;
    }
    m_timer.stop();
    m_openRetry.stop();
    m_state = State::Idle;
    if (r.status == ClipboardRead::Status::NoText || r.text.isEmpty()) {
        qWarning().noquote() << QStringLiteral("price check: clipboard changed but has no text (opened on attempt %1)")
                                    .arg(m_openAttempts);
        emit captureFailed(Failure::NoText, failureText(Failure::NoText, m_hotkeyText));
        return;
    }
    // Length only: item text stays out of the log.
    qInfo().noquote() << QStringLiteral("price check: captured %1 characters in %2 ms (clipboard opened on attempt %3)")
                             .arg(r.text.size())
                             .arg(m_elapsed.elapsed())
                             .arg(m_openAttempts);
    emit itemTextCaptured(r.text);
}

void CaptureController::finishTimeout()
{
    if (m_state != State::WaitingForClipboard)
        return;
    m_state = State::Idle;
    m_openRetry.stop();
    if (m_changed) {
        qWarning().noquote() << QStringLiteral("price check: clipboard still locked after %1 open attempts in %2 ms")
                                    .arg(m_openAttempts)
                                    .arg(m_elapsed.elapsed());
        emit captureFailed(Failure::ClipboardBusy, failureText(Failure::ClipboardBusy, m_hotkeyText));
        return;
    }
    qInfo().noquote() << QStringLiteral("price check: clipboard unchanged after %1 ms").arg(m_timer.interval());
    emit captureFailed(Failure::Timeout, failureText(Failure::Timeout, m_hotkeyText));
}

} // namespace qs
