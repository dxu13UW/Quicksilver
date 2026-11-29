#include "core/price_check.h"

#include "core/capture_controller.h"
#include "core/capture_logic.h"
#include "core/protocol_client.h"

#include <QElapsedTimer>
#include <QLoggingCategory>
#include <QStringList>

#include <memory>

Q_LOGGING_CATEGORY(lcPrice, "qs.price")

namespace qs {

namespace {
const QString kRequest = QStringLiteral("price.request");
const QString kPending = QStringLiteral("price.pending");
const QString kResult = QStringLiteral("price.result");
const QString kCancel = QStringLiteral("price.cancel");
} // namespace

PriceCheck::PriceCheck(QObject *parent) : QObject(parent)
{
    qRegisterMetaType<qs::price::Result>();
}

void PriceCheck::attach(ProtocolClient *client)
{
    m_client = client;
}

void PriceCheck::connectCapture(CaptureController *capture)
{
    connect(capture, &CaptureController::captureStarted, this, &PriceCheck::onCaptureStarted);
    connect(capture, &CaptureController::itemTextCaptured, this, &PriceCheck::onItemText);
    connect(capture, &CaptureController::captureFailed, this,
            [this](CaptureController::Failure failure, const QString &message) {
                onCaptureFailed(failure == CaptureController::Failure::Timeout ? QStringLiteral("No item found")
                                                                               : QStringLiteral("Price check failed"),
                                message);
            });
}

void PriceCheck::cancelOpen()
{
    if (m_requestId.isEmpty())
        return;
    const QString id = m_requestId;
    m_requestId.clear();
    if (m_client) {
        m_client->abandon(id); // late pending/result/error for it are dropped
        if (m_client->isReady()) {
            m_client->request(kCancel, QJsonObject{{QStringLiteral("request_id"), id}}, [id](const Reply &r) {
                if (r.isError())
                    qCInfo(lcPrice).noquote() << "price.cancel" << id << "->" << r.errorCode();
                else
                    qCInfo(lcPrice).noquote()
                        << "price.cancel" << id << "-> cancelled:"
                        << r.payload.value(QLatin1String("cancelled")).toBool();
            });
            emit cancelSent(id);
        }
    }
}

void PriceCheck::onCaptureStarted()
{
    cancelOpen();
    m_text.clear();
    View v;
    v.phase = Phase::Reading;
    v.serial = m_view.serial + 1;
    m_view = v;
    emit changed();
}

void PriceCheck::onCaptureFailed(const QString &title, const QString &message)
{
    if (m_view.phase != Phase::Reading)
        return; // dismissed while reading
    cancelOpen();
    m_view.phase = Phase::CaptureFailed;
    m_view.captureTitle = title;
    m_view.captureMessage = message;
    emit changed();
}

void PriceCheck::onItemText(const QString &text)
{
    if (m_view.phase != Phase::Reading) {
        // The panel was closed while the clipboard was being read: the user
        // doesn't want this check any more, so nothing is sent.
        qCInfo(lcPrice) << "price check: text arrived after the panel closed; not sent";
        return;
    }
    cancelOpen(); // nothing is open here: captureStarted already cancelled it
    if (text.toUtf8().size() > kMaxTextBytes) {
        // PROTOCOL: text over 16 KiB isn't an item. Answered here, so a huge
        // clipboard never goes over the socket (the gateway's frame limit
        // would close the connection). Not a backend result: no history row.
        qCInfo(lcPrice) << "price check: copied text is over 16 KiB; not sent, shown as not an item";
        m_text.clear();
        m_view.mode = QStringLiteral("auto");
        m_view.result = {};
        m_view.result.status = price::Status::NotAnItem;
        m_view.result.rawStatus = QStringLiteral("not_an_item");
        m_view.phase = Phase::Done;
        emit changed();
        return;
    }
    m_text = text;
    // Something to show until the backend answers (its summary replaces it).
    const capture::ItemTextSummary s = capture::summarizeItemText(text);
    m_view.waitingTitle = s.looksLikeItem && !s.nameLines.isEmpty() ? s.nameLines.first() : QString();
    QStringList details;
    if (s.looksLikeItem && s.nameLines.size() > 1)
        details << s.nameLines.at(1);
    if (!s.rarity.isEmpty())
        details << s.rarity;
    m_view.waitingDetails = details.join(QStringLiteral(" · "));
    send(QStringLiteral("auto"));
}

bool PriceCheck::checkLive()
{
    if (m_view.phase != Phase::Done || !m_view.result.canCheckLive || m_text.isEmpty())
        return false;
    if (m_view.result.item) {
        m_view.waitingTitle = price::itemTitle(*m_view.result.item);
        m_view.waitingDetails = price::itemDetails(*m_view.result.item);
    }
    send(QStringLiteral("trade"));
    return true;
}

void PriceCheck::send(const QString &mode)
{
    m_view.mode = mode;
    m_view.pending = {};
    m_view.result = {};
    m_view.errorCode.clear();
    m_view.errorMessage.clear();
    if (!m_client || !m_client->isReady()) {
        // Don't queue: the user presses again once the backend is back.
        qCInfo(lcPrice) << "price check: backend not connected; nothing sent";
        m_view.phase = Phase::Failed;
        m_view.errorCode = QStringLiteral("not_connected");
        emit changed();
        return;
    }
    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    // The handlers act only while their request is still the open one.
    auto idp = std::make_shared<QString>();
    QPointer<PriceCheck> guard(this);
    const QString id = m_client->requestWithInterim(
        kRequest, QJsonObject{{QStringLiteral("text"), m_text}, {QStringLiteral("mode"), mode}}, {kPending},
        [guard, idp](const Reply &r) {
            if (guard && !idp->isEmpty() && *idp == guard->m_requestId)
                guard->onInterim(r);
        },
        [guard, idp, clock, mode](const Reply &r) {
            qCInfo(lcPrice).noquote() << QStringLiteral("price check %1 (%2): %3 %4 after %5 ms")
                                             .arg(*idp, mode, r.type,
                                                  r.isError() ? r.errorCode()
                                                              : r.payload.value(QLatin1String("status")).toString())
                                             .arg(clock->elapsed());
            if (guard && !idp->isEmpty() && *idp == guard->m_requestId)
                guard->onFinal(r);
        });
    *idp = id;
    m_requestId = id;
    m_view.phase = Phase::Waiting;
    qCInfo(lcPrice).noquote() << "price.request" << id << "mode" << mode << "(" << m_text.size() << "characters)";
    emit changed();
}

void PriceCheck::onInterim(const Reply &reply)
{
    // Only the open request's handlers can run: abandoned ones are dropped by
    // the client.
    m_view.pending = price::Pending::fromJson(reply.payload);
    if (m_view.pending.item) {
        m_view.waitingTitle = price::itemTitle(*m_view.pending.item);
        m_view.waitingDetails = price::itemDetails(*m_view.pending.item);
    }
    m_view.phase = Phase::Queued;
    emit changed();
}

void PriceCheck::onFinal(const Reply &reply)
{
    m_requestId.clear();
    if (reply.isError()) {
        m_view.phase = Phase::Failed;
        m_view.errorCode = reply.errorCode();
        m_view.errorMessage = reply.payload.value(QLatin1String("message")).toString();
        emit changed();
        return;
    }
    if (reply.type != kResult) {
        qCWarning(lcPrice).noquote() << "unexpected final reply" << reply.type << "to price.request";
        m_view.phase = Phase::Failed;
        m_view.errorCode = QStringLiteral("unexpected_reply");
        emit changed();
        return;
    }
    m_view.result = price::Result::fromJson(reply.payload);
    m_view.phase = Phase::Done;
    emit changed();
    emit resultReceived(m_view.result, QDateTime::currentDateTime());
}

void PriceCheck::dismiss()
{
    cancelOpen();
    if (m_view.phase == Phase::Idle)
        return;
    m_view.phase = Phase::Idle;
    m_text.clear();
    emit changed();
}

} // namespace qs
