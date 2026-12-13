#pragma once
// The Build page's flow (PROTOCOL "Builds: Path of Building"), no widgets:
// - build.list on every welcome and on refreshList();
// - build.load for a saved id or a pasted code / link (one at a time: a new
//   load abandons the previous one);
// - pricing a build's items with the normal price.request {text, mode:"auto"},
//   strictly one request in flight; more presses wait in a queue. It talks to
//   the ProtocolClient directly: no game input, no clipboard, no overlay.

#include "core/build_data.h"
#include "core/price_result.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QPair>
#include <QPointer>

namespace qs {

class ProtocolClient;
struct Reply;
struct WelcomeInfo;

class BuildController : public QObject {
    Q_OBJECT
public:
    enum class ListState { Idle, Loading, Ready, Failed };
    enum class LoadState { Idle, Loading, Loaded, Failed };

    struct ItemPrice {
        enum class Phase { None, Queued, Sending, Pending, Done, Failed };
        Phase phase = Phase::None;
        price::Result result;
        price::Pending pending;
        QString errorCode;
        QString errorMessage;
    };

    explicit BuildController(QObject *parent = nullptr);

    void attach(ProtocolClient *client);

    // --- saved builds ---
    void refreshList();
    ListState listState() const { return m_listState; }
    const build::SavedList &savedList() const { return m_saved; }
    QString listErrorCode() const { return m_listError; }

    // --- loading ---
    void loadSaved(const QString &id);
    // A pasted export code or link. False (nothing sent) when the text is empty.
    bool loadPasted(const QString &text);
    LoadState loadState() const { return m_loadState; }
    const build::Build &build() const { return m_build; }
    bool hasBuild() const { return m_hasBuild; }
    QString loadErrorCode() const { return m_loadError; }
    QString loadErrorMessage() const { return m_loadMessage; }
    QString loadingWhat() const { return m_loadingWhat; }

    // --- pricing (set, item) of the current build ---
    void priceItem(int set, int item);
    // Queues every item of the set that isn't priced, queued or in flight.
    void priceAll(int set);
    ItemPrice price(int set, int item) const { return m_prices.value(key(set, item)); }
    bool pricingBusy() const { return !m_inFlightId.isEmpty() || !m_queue.isEmpty(); }

signals:
    void listChanged();
    void buildChanged();
    void priceChanged(int set, int item);

private:
    static quint64 key(int set, int item) { return (quint64(quint32(set)) << 32) | quint32(item); }
    void load(const QString &source, const QString &value, const QString &what);
    void onWelcome();
    void pump();
    void setPrice(int set, int item, const ItemPrice &p);
    void resetPricing();

    QPointer<ProtocolClient> m_client;
    ListState m_listState = ListState::Idle;
    build::SavedList m_saved;
    QString m_listError;
    QString m_listRequest;

    LoadState m_loadState = LoadState::Idle;
    build::Build m_build;
    bool m_hasBuild = false;
    QString m_loadError;
    QString m_loadMessage;
    QString m_loadingWhat;
    QString m_loadRequest;

    QHash<quint64, ItemPrice> m_prices;
    QList<QPair<int, int>> m_queue;
    QString m_inFlightId;
    QPair<int, int> m_inFlight{-1, -1};
    int m_generation = 0; // bumped on each new build: late price replies are dropped
};

} // namespace qs
