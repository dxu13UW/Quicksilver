#include "core/build_controller.h"

#include "core/price_check.h"
#include "core/protocol_client.h"

#include <QJsonObject>
#include <QLoggingCategory>

Q_LOGGING_CATEGORY(lcBuild, "qs.build")

namespace qs {

namespace {
const QString kPending = QStringLiteral("price.pending");
const QString kResult = QStringLiteral("price.result");
} // namespace

BuildController::BuildController(QObject *parent) : QObject(parent) {}

void BuildController::attach(ProtocolClient *client)
{
    if (m_client)
        m_client->disconnect(this);
    m_client = client;
    connect(client, &ProtocolClient::ready, this, [this] { onWelcome(); });
    if (client->isReady())
        onWelcome();
}

void BuildController::onWelcome() { refreshList(); }

void BuildController::refreshList()
{
    if (!m_client || !m_client->isReady()) {
        m_listState = ListState::Failed;
        m_listError = QStringLiteral("not_connected");
        emit listChanged();
        return;
    }
    if (!m_listRequest.isEmpty())
        m_client->abandon(m_listRequest);
    m_listState = ListState::Loading;
    emit listChanged();
    auto idp = std::make_shared<QString>();
    QPointer<BuildController> guard(this);
    *idp = m_client->request(QStringLiteral("build.list"), QJsonObject{}, [guard, idp](const Reply &r) {
        if (!guard || *idp != guard->m_listRequest)
            return;
        guard->m_listRequest.clear();
        if (r.isError() || r.type != QLatin1String("build.list.result")) {
            guard->m_listState = ListState::Failed;
            guard->m_listError = r.isError() ? r.errorCode() : QStringLiteral("unexpected_reply");
            qCInfo(lcBuild).noquote() << "build.list failed:" << guard->m_listError;
        } else {
            guard->m_saved = build::SavedList::fromJson(r.payload);
            guard->m_listState = ListState::Ready;
            guard->m_listError.clear();
            qCInfo(lcBuild).noquote() << "build.list:" << guard->m_saved.builds.size() << "saved builds"
                                      << (guard->m_saved.hasFolder ? "" : "(no PoB folder)");
        }
        emit guard->listChanged();
    });
    m_listRequest = *idp;
}

void BuildController::loadSaved(const QString &id)
{
    QString what = id;
    for (const build::SavedBuild &s : std::as_const(m_saved.builds))
        if (s.id == id)
            what = s.name;
    load(QStringLiteral("saved"), id, what);
}

bool BuildController::loadPasted(const QString &text)
{
    const auto pasted = build::classifyPaste(text);
    if (!pasted)
        return false;
    load(pasted->source, pasted->value,
         pasted->source == QLatin1String("link") ? pasted->value : QStringLiteral("the pasted code"));
    return true;
}

void BuildController::load(const QString &source, const QString &value, const QString &what)
{
    if (m_client && !m_loadRequest.isEmpty())
        m_client->abandon(m_loadRequest);
    m_loadRequest.clear();
    m_loadingWhat = what;
    if (!m_client || !m_client->isReady()) {
        m_loadState = LoadState::Failed;
        m_loadError = QStringLiteral("not_connected");
        m_loadMessage.clear();
        emit buildChanged();
        return;
    }
    m_loadState = LoadState::Loading;
    m_loadError.clear();
    m_loadMessage.clear();
    emit buildChanged();
    auto idp = std::make_shared<QString>();
    QPointer<BuildController> guard(this);
    *idp = m_client->request(
        QStringLiteral("build.load"), QJsonObject{{QStringLiteral("source"), source}, {QStringLiteral("value"), value}},
        [guard, idp](const Reply &r) {
            if (!guard || *idp != guard->m_loadRequest)
                return;
            guard->m_loadRequest.clear();
            if (r.isError() || r.type != QLatin1String("build.result")) {
                guard->m_loadState = LoadState::Failed;
                guard->m_loadError = r.isError() ? r.errorCode() : QStringLiteral("unexpected_reply");
                guard->m_loadMessage = r.payload.value(QLatin1String("message")).toString();
                qCInfo(lcBuild).noquote() << "build.load failed:" << guard->m_loadError;
            } else {
                guard->resetPricing();
                guard->m_build = build::Build::fromJson(r.payload);
                guard->m_hasBuild = true;
                guard->m_loadState = LoadState::Loaded;
                qCInfo(lcBuild).noquote() << "build.load:" << guard->m_build.stages.size() << "stages,"
                                          << guard->m_build.itemSets.size() << "item sets";
            }
            emit guard->buildChanged();
        });
    m_loadRequest = *idp;
    qCInfo(lcBuild).noquote() << "build.load" << source; // never the code or path itself
}

void BuildController::resetPricing()
{
    if (m_client && !m_inFlightId.isEmpty())
        m_client->abandon(m_inFlightId);
    m_inFlightId.clear();
    m_inFlight = {-1, -1};
    m_queue.clear();
    m_prices.clear();
    ++m_generation;
}

void BuildController::setPrice(int set, int item, const ItemPrice &p)
{
    m_prices.insert(key(set, item), p);
    emit priceChanged(set, item);
}

void BuildController::priceItem(int set, int item)
{
    if (!m_hasBuild || set < 0 || set >= m_build.itemSets.size() || item < 0
        || item >= m_build.itemSets.at(set).items.size())
        return;
    const auto phase = price(set, item).phase;
    if (phase == ItemPrice::Phase::Queued || phase == ItemPrice::Phase::Sending
        || phase == ItemPrice::Phase::Pending)
        return; // already on its way
    ItemPrice p;
    p.phase = ItemPrice::Phase::Queued;
    m_queue.append({set, item});
    setPrice(set, item, p);
    pump();
}

void BuildController::priceAll(int set)
{
    if (!m_hasBuild || set < 0 || set >= m_build.itemSets.size())
        return;
    for (int i = 0; i < m_build.itemSets.at(set).items.size(); ++i)
        if (price(set, i).phase == ItemPrice::Phase::None || price(set, i).phase == ItemPrice::Phase::Failed)
            priceItem(set, i);
}

void BuildController::pump()
{
    while (m_inFlightId.isEmpty() && !m_queue.isEmpty()) {
        const auto [set, item] = m_queue.takeFirst();
        const build::Item &it = m_build.itemSets.at(set).items.at(item);
        ItemPrice p;
        if (it.text.trimmed().isEmpty() || it.text.toUtf8().size() > PriceCheck::kMaxTextBytes) {
            p.phase = ItemPrice::Phase::Failed;
            p.errorCode = QStringLiteral("no_item_text");
            setPrice(set, item, p);
            continue;
        }
        if (!m_client || !m_client->isReady()) {
            p.phase = ItemPrice::Phase::Failed;
            p.errorCode = QStringLiteral("not_connected");
            setPrice(set, item, p);
            continue;
        }
        const int gen = m_generation;
        auto idp = std::make_shared<QString>();
        QPointer<BuildController> guard(this);
        auto live = [guard, idp, gen] {
            return guard && gen == guard->m_generation && *idp == guard->m_inFlightId;
        };
        *idp = m_client->requestWithInterim(
            QStringLiteral("price.request"),
            QJsonObject{{QStringLiteral("text"), it.text}, {QStringLiteral("mode"), QStringLiteral("auto")}},
            {kPending},
            [guard, live, set, item](const Reply &r) {
                if (!live())
                    return;
                ItemPrice q;
                q.phase = ItemPrice::Phase::Pending;
                q.pending = price::Pending::fromJson(r.payload);
                guard->setPrice(set, item, q);
            },
            [guard, live, set, item](const Reply &r) {
                if (!live())
                    return;
                ItemPrice q;
                if (r.isError()) {
                    q.phase = ItemPrice::Phase::Failed;
                    q.errorCode = r.errorCode();
                    q.errorMessage = r.payload.value(QLatin1String("message")).toString();
                } else if (r.type != kResult) {
                    q.phase = ItemPrice::Phase::Failed;
                    q.errorCode = QStringLiteral("unexpected_reply");
                } else {
                    q.phase = ItemPrice::Phase::Done;
                    q.result = price::Result::fromJson(r.payload);
                }
                guard->m_inFlightId.clear();
                guard->m_inFlight = {-1, -1};
                guard->setPrice(set, item, q);
                guard->pump();
            });
        m_inFlightId = *idp;
        m_inFlight = {set, item};
        p.phase = ItemPrice::Phase::Sending;
        setPrice(set, item, p);
        qCInfo(lcBuild).noquote() << "build item price.request" << *idp;
    }
}

} // namespace qs
