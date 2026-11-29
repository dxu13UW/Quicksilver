#pragma once
// The price-check flow (F4 -> backend -> F5), without widgets. The overlay
// panel only renders view() and forwards the user's clicks.
//
// PROTOCOL "Price check" (final v1) and COMPLIANCE.md rules enforced here
// (tested in tst_price_check):
// - price.request is sent only from a user action: once per captured item text
//   (one hotkey press -> one capture -> one request), or once per click on
//   "Check live listings" (mode "trade"). Never on a timer, on reconnect, or as
//   a retry: after an error the user presses the hotkey again.
// - Zero or more price.pending (same id) update the "queued" state; the one
//   final price.result or error completes the check.
// - A new check (the next hotkey press) or dismissing the panel while a check
//   is still open sends price.cancel {request_id} for it, and every later
//   message for that id is ignored (ProtocolClient::abandon).
// - Not connected: "backend not connected" at once; nothing is queued.
// - Text over 16 KiB (kMaxTextBytes) isn't sent: "Not an item" locally.
// - Each final price.result of a live check is emitted once as
//   resultReceived() (the session history).
// The item text is kept in memory only for the current check (for the "Check
// live listings" click) and is never logged.

#include "core/price_result.h"

#include <QDateTime>
#include <QObject>
#include <QPointer>

namespace qs {

class CaptureController;
class ProtocolClient;
struct Reply;

class PriceCheck : public QObject {
    Q_OBJECT
public:
    enum class Phase {
        Idle,          // nothing to show (dismissed, or never used)
        Reading,       // hotkey pressed; waiting for the clipboard
        CaptureFailed, // the copy didn't produce item text
        Waiting,       // price.request sent, no reply yet
        Queued,        // a price.pending arrived
        Done,          // price.result arrived
        Failed,        // an error reply, or not connected
    };
    Q_ENUM(Phase)

    struct View {
        Phase phase = Phase::Idle;
        int serial = 0;        // bumped for every new check (hotkey press)
        QString mode;          // "auto" or "trade" for the current request
        QString captureTitle;  // CaptureFailed
        QString captureMessage;
        // While Reading/Waiting/Queued: a best-effort name from the copied
        // text (or the pending item), so the panel isn't blank.
        QString waitingTitle;
        QString waitingDetails;
        price::Pending pending;  // Queued
        price::Result result;    // Done
        QString errorCode;       // Failed
        QString errorMessage;
    };

    // Item text larger than this (UTF-8 bytes) is never sent: PROTOCOL treats
    // it as not_an_item, so the client shows that itself.
    static constexpr int kMaxTextBytes = 16 * 1024;

    explicit PriceCheck(QObject *parent = nullptr);

    void attach(ProtocolClient *client);
    void connectCapture(CaptureController *capture);

    const View &view() const { return m_view; }
    QString openRequestId() const { return m_requestId; }
    bool isOpen() const { return !m_requestId.isEmpty(); }

public slots:
    // Hotkey pressed (CaptureController::captureStarted): a new check begins;
    // an open one is cancelled.
    void onCaptureStarted();
    void onCaptureFailed(const QString &title, const QString &message);
    // The item text was read: send one price.request (mode "auto"). Only
    // after onCaptureStarted() (phase Reading); ignored once dismissed.
    void onItemText(const QString &text);
    // "Check live listings" click: one price.request (mode "trade") for the
    // same text. Only when the shown result offers it. Returns true if sent.
    bool checkLive();
    // The panel was closed: cancel an open check; the view becomes Idle.
    void dismiss();

signals:
    void changed();
    // A final price.result for a check that wasn't cancelled.
    void resultReceived(const qs::price::Result &result, const QDateTime &at);
    // For tests and the log: a price.cancel was sent for this request id.
    void cancelSent(const QString &requestId);

private:
    void send(const QString &mode);
    void cancelOpen();
    void onInterim(const Reply &reply);
    void onFinal(const Reply &reply);

    QPointer<ProtocolClient> m_client;
    View m_view;
    QString m_text;      // the current check's item text (memory only)
    QString m_requestId; // the open request, or empty
};

} // namespace qs

Q_DECLARE_METATYPE(qs::price::Result)
