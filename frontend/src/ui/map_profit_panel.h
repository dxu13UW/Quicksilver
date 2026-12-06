#pragma once
// The command center's "Map profit" tab (F11; REQUIREMENTS SES-3). The player
// types the chaos and divines they hold at three checkpoints (start, after
// buying maps, end) and the number of maps; "Record" stamps the time. The tab
// shows the investment, net profit, profit per map and per hour, and the
// finished sessions of the selected league, newest first.
//
// The divine rate is the one the dashboard already received (RatesFeed, for
// the same league), or one the player types; it is kept with the session at
// the first recorded step. Nothing is read from the game and nothing is sent
// to it or to the backend; all state lives in MapProfitStore.

#include "core/map_profit.h"

#include <QDateTime>
#include <QPointer>
#include <QWidget>

#include <array>
#include <functional>

class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace qs {

class CurrencyIcons;
class LeagueController;
class MapProfitStore;
class RatesFeed;

class MapProfitPanel : public QWidget {
    Q_OBJECT
public:
    MapProfitPanel(MapProfitStore *store, LeagueController *leagues, RatesFeed *rates, QWidget *parent = nullptr);

    // Currency icons on the amount labels, figures, rate line and history
    // (optional).
    void setCurrencyIcons(CurrencyIcons *icons);

    // Tests: a fixed clock, and an answer for the "are you sure" questions.
    void setClock(std::function<QDateTime()> clock) { m_clock = std::move(clock); }
    void setConfirm(std::function<bool(const QString &)> confirm) { m_confirm = std::move(confirm); }

    QSpinBox *chaosEdit(mapprofit::Step s) const { return m_rows[size_t(s)].chaos; }
    QSpinBox *divinesEdit(mapprofit::Step s) const { return m_rows[size_t(s)].divines; }
    QPushButton *recordButton(mapprofit::Step s) const { return m_rows[size_t(s)].record; }
    QString recordedText(mapprofit::Step s) const;
    QSpinBox *mapsEdit() const { return m_maps; }
    QLineEdit *rateEdit() const { return m_rateEdit; }
    QPushButton *finishButton() const { return m_finish; }
    QPushButton *discardButton() const { return m_discard; }
    QPushButton *removeButton() const { return m_remove; }
    QTableWidget *historyTable() const { return m_history; }
    QString headingText() const;
    QString rateText() const;
    QString investmentText() const;
    QString profitText() const;
    QString perMapText() const;
    QString perHourText() const;
    QString statusText() const;
    QString messageText() const;
    bool messageIsError() const { return m_messageIsError; }
    // The rate a Record press would use now (typed, else the dashboard's).
    std::optional<double> offeredRate(bool *typed = nullptr) const;

private:
    struct Row {
        QSpinBox *chaos = nullptr;
        QSpinBox *divines = nullptr;
        QPushButton *record = nullptr;
        QLabel *recorded = nullptr;
    };

    void followLeague();
    void refresh();
    void refreshRate();
    void onRecord(mapprofit::Step step);
    void onMaps(int maps);
    void onFinish();
    void onDiscard();
    void onRemove();
    void showMessage(const QString &text, bool error);
    QString timeText(const QDateTime &utc) const;

    MapProfitStore *m_store;
    LeagueController *m_leagues;
    RatesFeed *m_rates;
    std::function<QDateTime()> m_clock;
    std::function<bool(const QString &)> m_confirm;

    QPointer<CurrencyIcons> m_icons;
    QLabel *m_heading = nullptr;
    QLabel *m_chaosHead = nullptr;
    QLabel *m_divHead = nullptr;
    QLabel *m_rateUnit = nullptr;
    QLabel *m_rate = nullptr;
    QLineEdit *m_rateEdit = nullptr;
    QWidget *m_rateRow = nullptr;
    std::array<Row, mapprofit::kStepCount> m_rows;
    QSpinBox *m_maps = nullptr;
    QLabel *m_investment = nullptr;
    QLabel *m_profit = nullptr;
    QLabel *m_perMap = nullptr;
    QLabel *m_perHour = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_finish = nullptr;
    QPushButton *m_discard = nullptr;
    QLabel *m_message = nullptr;
    QLabel *m_historyHeading = nullptr;
    QTableWidget *m_history = nullptr;
    QPushButton *m_remove = nullptr;
    bool m_messageIsError = false;
    // Next refresh() clears the inputs of unrecorded steps (new league, saved
    // or discarded session); otherwise typed but unrecorded amounts stay.
    bool m_resetInputs = true;
};

} // namespace qs
