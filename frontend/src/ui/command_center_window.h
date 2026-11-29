#pragma once
// The command center: a normal top-level window.
// - Top: the backend connection card (F1): status dot, headline, detail, Restart.
//   Next to it, inside the same card, the game client status (F10): whether
//   Path of Exile is running / in front (attachGame).
// - "Dashboard" tab (F2): league selector, currency rates, data source health.
// - "Price checks" tab (F5): this session's price-check history.
// - "Shortcuts" tab (F9): chat command shortcuts, when a store is given
//   (addShortcutsTab).
// - "Backend log" tab: the tail of the backend's log.

#include "core/backend_connection.h"
#include "core/dashboard.h"
#include "core/game_status.h"
#include "core/price_history_model.h"

#include <QMainWindow>

class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;

namespace qs {

class LeagueSelector;
class RatesPanel;
class HealthPanel;
class PriceHistoryPanel;
class ChatShortcutStore;
class ShortcutsPanel;
class GamePort;

class CommandCenterWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit CommandCenterWindow(BackendConnection *connection, QWidget *parent = nullptr);
    ~CommandCenterWindow() override;

    Dashboard *dashboard() { return &m_dashboard; }
    LeagueSelector *leagueSelector() const { return m_leagueSelector; }
    RatesPanel *ratesPanel() const { return m_ratesPanel; }
    HealthPanel *healthPanel() const { return m_healthPanel; }
    // Fed by PriceCheck::resultReceived (main.cpp).
    PriceHistoryModel *priceHistory() { return &m_history; }
    PriceHistoryPanel *priceHistoryPanel() const { return m_historyPanel; }
    QTabWidget *tabs() const { return m_tabs; }
    // Adds the "Shortcuts" tab (before "Backend log").
    ShortcutsPanel *addShortcutsTab(ChatShortcutStore *store);
    ShortcutsPanel *shortcutsPanel() const { return m_shortcutsPanel; }

    // F10: shows whether Path of Exile is running and in front, following
    // the port's gameRunningChanged / gameForegroundChanged. hotkeyText is
    // the price-check hotkey for the "in front" line ("Ctrl+D"). Hidden
    // until this is called. Only reads state; never sends anything.
    void attachGame(GamePort *port, const QString &hotkeyText);
    const gamestatus::View &gameStatus() const { return m_gameView; }

    // Dev aid: when set, a PNG of the window is saved there after each
    // dashboard change (QUICKSILVER_SNAPSHOT_DIR in main.cpp). Off by default.
    void setSnapshotDir(const QString &dir);

private:
    void showStatus(const BackendConnection::Status &status);
    void appendLog(const QString &line);
    void showAbout();
    void scheduleSnapshot();
    void showGameStatus();

    BackendConnection *m_connection;
    Dashboard m_dashboard;
    PriceHistoryModel m_history;
    QLabel *m_dot = nullptr;
    QLabel *m_headline = nullptr;
    QLabel *m_detail = nullptr;
    QPushButton *m_restart = nullptr;
    QWidget *m_game = nullptr;
    QLabel *m_gameDot = nullptr;
    QLabel *m_gameHeadline = nullptr;
    QLabel *m_gameDetail = nullptr;
    QString m_gameHotkey;
    bool m_gameRunning = false;
    bool m_gameFront = false;
    gamestatus::View m_gameView;
    QTabWidget *m_tabs = nullptr;
    LeagueSelector *m_leagueSelector = nullptr;
    RatesPanel *m_ratesPanel = nullptr;
    HealthPanel *m_healthPanel = nullptr;
    PriceHistoryPanel *m_historyPanel = nullptr;
    ShortcutsPanel *m_shortcutsPanel = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QString m_snapshotDir;
    int m_snapshotCount = 0;
    bool m_snapshotQueued = false;
};

} // namespace qs
