#pragma once
// The command center: a normal top-level window.
// - Top: the backend connection card (F1): status dot, headline, detail, Restart.
//   Next to it, inside the same card, the game client status (F10): whether
//   Path of Exile is running / in front (attachGame).
// - "Dashboard" tab (F2): league selector, currency rates, data source health.
// - "Price checks" tab (F5): this session's price-check history.
// - "Map profit" tab (F11): typed-in map session profit, when a store is
//   given (addMapProfitTab).
// - "Shortcuts" tab (F9): chat command shortcuts, when a store is given
//   (addShortcutsTab).
// - "Backend log" tab: the tail of the backend's log.
// Text size: the first window raises the application font by
// kExtraPointSize, before building its widgets, so every tab, the status bar,
// menus and dialogs follow, and relative sizes (headings) scale from it; the
// log's fixed font gets the same +2; fixed table column widths and row
// heights scale too (applyTextSize). The overlay sets all its text sizes in
// its style sheets, so it is unchanged.

#include "core/backend_connection.h"
#include "core/dashboard.h"
#include "core/game_status.h"
#include "core/price_history_model.h"

#include <QMainWindow>

class QAction;
class QFrame;
class QMenu;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
namespace qs::ui {
class NavRail;
class UpdateBanner;
}

namespace qs {

class BuildController;
class UpdateController;
class BuildPanel;
class PassiveTreeWipPage;
class LeagueSelector;
class RatesPanel;
class HealthPanel;
class PriceHistoryPanel;
class ChatShortcutStore;
class ShortcutsPanel;
class MapProfitStore;
class MapProfitPanel;
class GamePort;

class CommandCenterWindow : public QMainWindow {
    Q_OBJECT
public:
    // Points added to the application's default font size (owner request).
    static constexpr qreal kExtraPointSize = 2.0;
    // The application's font size before the first window raised it.
    static qreal defaultPointSize();
    // (default + kExtraPointSize) / default.
    static qreal textScale();

    explicit CommandCenterWindow(BackendConnection *connection, QWidget *parent = nullptr);
    ~CommandCenterWindow() override;

    Dashboard *dashboard() { return &m_dashboard; }
    // Updates (0.5.0): update.check after each welcome, the banner at the
    // top, Help > Check for updates now. main.cpp sets the installer
    // launcher; tests inject their own.
    UpdateController *updateController() const { return m_updates; }
    ui::UpdateBanner *updateBanner() const { return m_updateBanner; }
    QAction *checkUpdatesAction() const { return m_checkUpdatesAction; }
    LeagueSelector *leagueSelector() const { return m_leagueSelector; }
    RatesPanel *ratesPanel() const { return m_ratesPanel; }
    HealthPanel *healthPanel() const { return m_healthPanel; }
    // Fed by PriceCheck::resultReceived (main.cpp).
    PriceHistoryModel *priceHistory() { return &m_history; }
    PriceHistoryPanel *priceHistoryPanel() const { return m_historyPanel; }
    // The page stack. Its tab bar is hidden; navRail() switches pages.
    QTabWidget *tabs() const { return m_tabs; }
    ui::NavRail *navRail() const { return m_nav; }
    QWidget *dashboardPage() const { return m_dashPage; }
    // Adds the "Shortcuts" tab (before "Backend log").
    ShortcutsPanel *addShortcutsTab(ChatShortcutStore *store);
    ShortcutsPanel *shortcutsPanel() const { return m_shortcutsPanel; }
    // Adds the "Map profit" tab (right after "Price checks"). It follows the
    // dashboard's league and divine rate.
    MapProfitPanel *addMapProfitTab(MapProfitStore *store);
    MapProfitPanel *mapProfitPanel() const { return m_mapProfitPanel; }
    // Adds "Build" and "Passive tree" (after "Map profit", before "Shortcuts"),
    // with a BuildController on this window's backend connection.
    BuildPanel *addBuildTab();
    BuildPanel *buildPanel() const { return m_buildPanel; }
    BuildController *buildController() const { return m_buildController; }
    PassiveTreeWipPage *passiveTreePage() const { return m_treePage; }

    // F10: shows whether Path of Exile is running and in front, following
    // the port's gameRunningChanged / gameForegroundChanged. hotkeyText is
    // the price-check hotkey for the "in front" line ("Ctrl+D"). Hidden
    // until this is called. Only reads state; never sends anything.
    void attachGame(GamePort *port, const QString &hotkeyText);
    const gamestatus::View &gameStatus() const { return m_gameView; }

    // Dev aid: when set, a PNG of the window is saved there after each
    // dashboard change, tab switch, price check and map profit change
    // (QUICKSILVER_SNAPSHOT_DIR in main.cpp). Off by default.
    void setSnapshotDir(const QString &dir);

    // client.ini (QSettings, INI): the window's size and position are restored
    // from [window] geometry here and saved on close / quit (UX H5); the
    // Getting started card's dismissal lives here too. Empty: nothing kept.
    void setSettingsPath(const QString &iniPath);
    QString settingsPath() const { return m_settingsPath; }
    void saveWindowGeometry() const;

    // The first window size: 1100x800, but never more than 90 % of the
    // screen's available area (a 1080p screen at 150 % has 1280x720).
    static QSize defaultSizeFor(const QRect &available);

    // UX H1: the "Getting started" steps (Dashboard card, Help > How to use).
    static QString howToUseText(const QString &hotkey, const QString &settingsPath);
    bool gettingStartedShown() const;
    void showHowToUse();
    // M9: the About text (rich text with two links).
    static QString aboutText();

    // 0.4.0: the menu bar is hidden; the rail's Help / Settings buttons open
    // these, and a lone Alt shows the bar.
    QMenu *railHelpMenu() const { return m_railHelpMenu; }
    QMenu *railSettingsMenu() const { return m_railSettingsMenu; }
    QAction *exitAction() const { return m_exitAction; }

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void showStatus(const BackendConnection::Status &status);
    void appendLog(const QString &line);
    void showAbout();
    void openLogFolder();
    void openSettingsFolder();
    void dismissGettingStarted();
    void refreshGettingStarted();
    void revealMenuBar();
    void hideMenuBarSoon();
    void scheduleSnapshot();
    void showGameStatus();
    // Scales fixed column widths and row heights of the tables under root,
    // once per table.
    void applyTextSize(QWidget *root);

    BackendConnection *m_connection;
    Dashboard m_dashboard;
    PriceHistoryModel m_history;
    QLabel *m_dot = nullptr;
    QLabel *m_headline = nullptr;
    QLabel *m_detail = nullptr;
    QPushButton *m_restart = nullptr;
    QWidget *m_game = nullptr;
    QFrame *m_gettingStarted = nullptr;
    QLabel *m_gettingStartedText = nullptr;
    QLabel *m_gameDot = nullptr;
    QLabel *m_gameHeadline = nullptr;
    QLabel *m_gameDetail = nullptr;
    QString m_gameHotkey;
    bool m_gameRunning = false;
    bool m_gameFront = false;
    bool m_backendReady = false; // the connection is Connected
    gamestatus::View m_gameView;
    QTabWidget *m_tabs = nullptr;
    ui::NavRail *m_nav = nullptr;
    QMenu *m_fileMenu = nullptr;
    QMenu *m_helpMenu = nullptr;
    QMenu *m_railHelpMenu = nullptr;
    QMenu *m_railSettingsMenu = nullptr;
    QAction *m_exitAction = nullptr;
    bool m_altArmed = false;
    BuildController *m_buildController = nullptr;
    UpdateController *m_updates = nullptr;
    ui::UpdateBanner *m_updateBanner = nullptr;
    QAction *m_checkUpdatesAction = nullptr;
    BuildPanel *m_buildPanel = nullptr;
    PassiveTreeWipPage *m_treePage = nullptr;
    QWidget *m_dashPage = nullptr;
    LeagueSelector *m_leagueSelector = nullptr;
    RatesPanel *m_ratesPanel = nullptr;
    HealthPanel *m_healthPanel = nullptr;
    PriceHistoryPanel *m_historyPanel = nullptr;
    ShortcutsPanel *m_shortcutsPanel = nullptr;
    MapProfitPanel *m_mapProfitPanel = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QString m_settingsPath;
    QString m_snapshotDir;
    int m_snapshotCount = 0;
    bool m_snapshotQueued = false;
};

} // namespace qs
