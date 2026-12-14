#pragma once
// A scriptable stand-in for the backend gateway, for dashboard and price-check
// tests.
// - Answers `hello` with `welcome` (league configurable) and one `health`.
// - Every other request is recorded in `requests` and left unanswered, unless
//   a handler for its type is set in `handlers`. Tests answer later with
//   reply(), which makes out-of-order replies easy to stage.
// - Price check (PROTOCOL "Price check"): pricePending() / priceResult() send
//   the interim and final messages for a price.request in any order;
//   answerCancels(true|false) makes price.cancel reply price.cancelled.
// - Icons: pushIcons(iconsUpdate({iconEntry(id, name, path), ...})).
// No Q_OBJECT: it only uses lambda connections.

#include "core/protocol_codec.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QTest>
#include <QWebSocket>
#include <QWebSocketServer>

#include <functional>
#include <map>

namespace qs::test {

class FakeBackend : public QObject {
public:
    using Handler = std::function<void(const QJsonObject &msg)>;

    FakeBackend()
    {
        m_ok = m_server.listen(QHostAddress::LocalHost, 0);
        connect(&m_server, &QWebSocketServer::newConnection, this, [this] {
            QWebSocket *s = m_server.nextPendingConnection();
            m_socket = s;
            ++connections;
            connect(s, &QWebSocket::textMessageReceived, this, [this, s](const QString &t) {
                if (s != m_socket)
                    return;
                const QJsonObject msg = QJsonDocument::fromJson(t.toUtf8()).object();
                const QString type = msg.value("type").toString();
                if (type == "hello") {
                    QJsonObject w{{"server_version", serverVersion},
                                  {"protocol_version", 1},
                                  {"league", welcomeLeague.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                                     : QJsonValue(welcomeLeague)},
                                  {"features", QJsonObject{{"trade_api_enabled", true}}},
                                  {"health_interval_s", 5}};
                    send("welcome", msg.value("id"), w);
                    send("health", QJsonValue::Null, healthPayload);
                    return;
                }
                requests.append(msg);
                auto it = handlers.find(type.toStdString());
                if (it != handlers.end() && it->second)
                    it->second(msg);
            });
        });
    }

    bool listening() const { return m_ok; }
    quint16 port() const { return m_server.serverPort(); }

    void send(const QString &type, const QJsonValue &id, const QJsonObject &payload)
    {
        if (!m_socket)
            return;
        QJsonObject o{{"type", type}, {"id", id}, {"ts", qs::protocol::timestampNow()}, {"payload", payload}};
        m_socket->sendTextMessage(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
    }
    void reply(const QJsonObject &request, const QString &type, const QJsonObject &payload)
    {
        send(type, request.value("id"), payload);
    }
    void replyError(const QJsonObject &request, const QString &code, const QString &message)
    {
        send("error", request.value("id"), QJsonObject{{"code", code}, {"message", message}});
    }
    void push(const QString &type, const QJsonObject &payload) { send(type, QJsonValue::Null, payload); }
    // The `icons.update` push (see iconsUpdate() below for the payload).
    void pushIcons(const QJsonObject &payload) { push("icons.update", payload); }

    // --- price.* ---
    void pricePending(const QJsonObject &request, const QJsonValue &waitS, const QJsonValue &position,
                      const QJsonValue &item = QJsonValue::Null)
    {
        reply(request, "price.pending",
              QJsonObject{{"reason", "rate_limited"}, {"wait_s", waitS}, {"position", position},
                          {"league", welcomeLeague}, {"item", item}});
    }
    void priceResult(const QJsonObject &request, const QJsonObject &payload) { reply(request, "price.result", payload); }
    // price.cancel -> price.cancelled {request_id, cancelled}.
    void answerCancels(bool cancelled)
    {
        handlers["price.cancel"] = [this, cancelled](const QJsonObject &msg) {
            const QString rid = msg.value("payload").toObject().value("request_id").toString();
            reply(msg, "price.cancelled", QJsonObject{{"request_id", rid}, {"cancelled", cancelled}});
        };
    }
    QString lastPriceRequestId() const
    {
        const auto r = requestsOf("price.request");
        return r.isEmpty() ? QString() : r.last().value("id").toString();
    }
    void dropConnection()
    {
        if (m_socket)
            m_socket->close(QWebSocketProtocol::CloseCodeGoingAway);
    }

    // Requests of one type, in arrival order.
    QList<QJsonObject> requestsOf(const QString &type) const
    {
        QList<QJsonObject> out;
        for (const QJsonObject &r : requests)
            if (r.value("type").toString() == type)
                out.append(r);
        return out;
    }
    int countOf(const QString &type) const { return int(requestsOf(type).size()); }

    QString welcomeLeague = QStringLiteral("Covens");
    QString serverVersion = QStringLiteral("9.9.9"); // welcome.server_version
    QJsonObject healthPayload{{"uptime_s", 3},
                              {"sources", QJsonArray{QJsonObject{{"name", "poe_ninja"}, {"status", "ok"}}}}};
    std::map<std::string, Handler> handlers;
    QList<QJsonObject> requests;
    int connections = 0;

private:
    QWebSocketServer m_server{QStringLiteral("fake"), QWebSocketServer::NonSecureMode};
    QPointer<QWebSocket> m_socket;
    bool m_ok = false;
};

// Payload builders.
inline QJsonObject leaguesResult(const QStringList &ids, const QJsonValue &current)
{
    QJsonArray arr;
    for (const QString &id : ids)
        arr.append(QJsonObject{{"id", id}, {"text", id}});
    return QJsonObject{{"leagues", arr}, {"current", current}};
}

inline QJsonObject rateRow(const QString &id, const QString &name, double chaos, double divineChaos,
                           const QJsonValue &change = QJsonValue::Null, const QJsonValue &volume = QJsonValue::Null)
{
    return QJsonObject{{"id", id},           {"name", name},       {"chaos", chaos},
                       {"divine", chaos / divineChaos}, {"change_7d", change}, {"volume_chaos", volume}};
}

inline QJsonObject ratesUpdate(const QString &league, const QJsonArray &rows, bool stale = false,
                               const QString &fetchedAt = QStringLiteral("2026-11-19T21:00:00.000Z"),
                               double divineChaos = 200.0)
{
    return QJsonObject{{"league", league}, {"source", "poe_ninja"}, {"fetched_at", fetchedAt},
                       {"stale", stale},   {"divine_chaos", divineChaos}, {"rates", rows}};
}

inline QJsonObject sampleRates(const QString &league, bool stale = false)
{
    return ratesUpdate(league,
                       QJsonArray{rateRow("divine", "Divine Orb", 200, 200, -2.1, 120345.6),
                                  rateRow("exalted", "Exalted Orb", 15, 200, 3.5, 5000),
                                  rateRow("alch", "Orb of Alchemy", 0.5, 200, QJsonValue::Null, 800)},
                       stale);
}

inline QJsonObject ratesErrorPush(const QString &league)
{
    return QJsonObject{{"code", "upstream_unavailable"},
                       {"message", "poe.ninja has no prices for this league."},
                       {"topic", "rates"},
                       {"league", league}};
}

// --- icons.update (PROTOCOL; full list each time). Tests make their own
// coloured PNGs in a temp dir; no game artwork is ever committed. ---
inline QJsonObject iconEntry(const QString &id, const QString &name, const QString &path)
{
    return QJsonObject{{"id", id}, {"name", name}, {"path", path}};
}
inline QJsonObject iconsUpdate(const QJsonArray &entries) { return QJsonObject{{"icons", entries}}; }

// --- price.* payload builders (shapes from PROTOCOL "Price check") ---
inline QJsonObject itemSummary(const QString &name, const QString &base, const QString &rarity,
                               const QString &itemClass = QStringLiteral("Belts"))
{
    return QJsonObject{{"name", name},        {"base_type", base},     {"rarity", rarity},
                       {"item_class", itemClass}, {"item_level", 84},     {"corrupted", false},
                       {"links", QJsonValue::Null}, {"stack_size", QJsonValue::Null},
                       {"gem_level", QJsonValue::Null}, {"gem_quality", QJsonValue::Null},
                       {"map_tier", QJsonValue::Null}, {"variant", QJsonValue::Null}};
}

inline QJsonObject priceValue(double chaos, double divine) { return QJsonObject{{"chaos", chaos}, {"divine", divine}}; }

// A full price.result; tests override fields with insert().
inline QJsonObject priceResultPayload(const QString &status = QStringLiteral("priced"))
{
    const bool priced = status == QLatin1String("priced");
    const bool item = status != QLatin1String("not_an_item");
    return QJsonObject{
        {"status", status},
        {"league", item ? QJsonValue("Covens") : QJsonValue(QJsonValue::Null)},
        {"item", item ? QJsonValue(itemSummary("Headhunter", "Leather Belt", "unique")) : QJsonValue(QJsonValue::Null)},
        {"source", priced ? QJsonValue("poe_ninja") : QJsonValue(QJsonValue::Null)},
        {"price", priced ? QJsonValue(QJsonObject{{"median", priceValue(9120.0, 43.8)},
                                                 {"low", QJsonValue::Null},
                                                 {"high", QJsonValue::Null},
                                                 {"stack_total", QJsonValue::Null}})
                         : QJsonValue(QJsonValue::Null)},
        {"confidence", priced ? QJsonValue("high") : QJsonValue(QJsonValue::Null)},
        {"listing_count", priced ? QJsonValue(312) : QJsonValue(QJsonValue::Null)},
        {"fetched_at", priced ? QJsonValue("2026-11-23T18:00:00.000Z") : QJsonValue(QJsonValue::Null)},
        {"stale", false},
        {"strong_base", QJsonValue::Null},
        {"trade_url", QJsonValue::Null},
        {"can_check_live", false},
        {"reason", QJsonValue::Null},
        {"message", QJsonValue::Null}};
}

} // namespace qs::test
