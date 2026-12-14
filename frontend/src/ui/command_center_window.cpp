#include "ui/command_center_window.h"
#include "ui/text_tone.h"

#include "core/app_log.h"
#include "core/client_config.h"
#include "core/game_port.h"
#include "core/build_controller.h"
#include "ui/build_panel.h"
#include "ui/health_panel.h"
#include "core/map_profit_store.h"
#include "ui/league_selector.h"
#include "ui/map_profit_panel.h"
#include "ui/nav_rail.h"
#include "ui/price_history_panel.h"
#include "ui/rates_panel.h"
#include "ui/shortcuts_panel.h"
#include "ui/update_banner.h"
#include "core/updates.h"

#include <QAction>
#include <QApplication>
#include <QKeyEvent>
#include <QProcessEnvironment>
#include <QFileInfo>
#include <QCloseEvent>
#include <QGuiApplication>
#include <QSettings>
#include <QScreen>
#include <cmath>
#include <QDesktopServices>
#include <QDir>
#include <QFontDatabase>
#include <QFrame>
#include <QHeaderView>
#include <QMenu>
#include <QTableView>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSignalBlocker>
#include <QTabBar>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextOption>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace qs {

namespace {
constexpr int kMarkPx = 16;

// The status mark left of a headline: a 12 px coloured dot. (0.3.0: the
// owner's state-*.png icons were tried here and are unreadable at this size,
// see LOG.md; `kind` / `tone` are kept as properties for tests.)
void setStatusMark(QLabel *mark, const char *kind, ui::Tone tone, const char *dotColor)
{
    const qreal dpr = mark->devicePixelRatioF();
    mark->setProperty("statusKind", QLatin1String(kind));
    mark->setProperty("statusTone", int(tone));
    QPixmap dot(qRound(kMarkPx * dpr), qRound(kMarkPx * dpr));
    dot.setDevicePixelRatio(dpr);
    dot.fill(Qt::transparent);
    QPainter p(&dot);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(QLatin1String(dotColor)));
    p.drawEllipse(QRectF(2, 2, 12, 12));
    p.end();
    mark->setPixmap(dot);
}

// Same colours as the backend dot: idle grey, waiting amber, connected green.
const char *gameDotColor(gamestatus::Tone tone)
{
    switch (tone) {
    case gamestatus::Tone::Off: return "#9aa0a6";
    case gamestatus::Tone::Neutral: return "#e0a800";
    case gamestatus::Tone::Good: return "#2e9d5b";
    }
    return "#9aa0a6";
}
} // namespace

qreal CommandCenterWindow::defaultPointSize()
{
    const QVariant saved = qApp->property("qsDefaultFontPt");
    return saved.isValid() ? saved.toReal() : QApplication::font().pointSizeF();
}

qreal CommandCenterWindow::textScale()
{
    const qreal base = defaultPointSize();
    return base > 0 ? (base + kExtraPointSize) / base : 1.0;
}

void CommandCenterWindow::applyTextSize(QWidget *root)
{
    // Fonts follow the application font by themselves (headings etc. are
    // computed from it). What doesn't: fixed column widths and row heights.
    if (!root)
        return;
    const qreal scale = textScale();
    QList<QTableView *> tables = root->findChildren<QTableView *>();
    if (auto *t = qobject_cast<QTableView *>(root))
        tables.prepend(t);
    for (QTableView *table : tables) {
        if (table->property("qsTextSized").toBool())
            continue;
        table->setProperty("qsTextSized", true);
        QHeaderView *rows = table->verticalHeader();
        rows->setDefaultSectionSize(qMax(rows->defaultSectionSize(), table->fontMetrics().height() + 8));
        QHeaderView *cols = table->horizontalHeader();
        for (int c = 0; c < cols->count(); ++c)
            if (cols->sectionResizeMode(c) == QHeaderView::Interactive
                || cols->sectionResizeMode(c) == QHeaderView::Fixed)
                cols->resizeSection(c, qRound(cols->sectionSize(c) * scale));
    }
}

CommandCenterWindow::CommandCenterWindow(BackendConnection *connection, QWidget *parent)
    : QMainWindow(parent), m_connection(connection)
{
    setWindowTitle(QStringLiteral("Quicksilver"));
    // Bigger text (owner request): the application font + kExtraPointSize,
    // once, before any widget of this window exists, so every tab, the
    // status bar, menus, dialogs and tool tips follow, and relative sizes
    // (headings x1.25, figures x1.35) scale from it. Style-sheet labels are
    // polished with the font at that moment, which is why it has to be the
    // application font and not this window's. The overlay sets every text
    // size in its own style sheets, so it is unchanged.
    if (!qApp->property("qsDefaultFontPt").isValid()) {
        QFont big = QApplication::font();
        qApp->setProperty("qsDefaultFontPt", big.pointSizeF());
        // The platform's own per-class fonts (Windows: menu bar, menus,
        // status bar, tool tips, message boxes) get the same +2.
        for (const char *cls : {"QMenuBar", "QMenu", "QStatusBar", "QTipLabel", "QToolTip", "QMessageBox",
                                "QMessageBoxLabel", "QLabel", "QHeaderView", "QTabBar", "QComboMenuItem"}) {
            QFont own = QApplication::font(cls);
            if (own != big) {
                own.setPointSizeF(own.pointSizeF() + kExtraPointSize);
                QApplication::setFont(own, cls);
            }
        }
        big.setPointSizeF(big.pointSizeF() + kExtraPointSize);
        QApplication::setFont(big);
    }
    // Fits a 1920x1080 screen at 100 %; smaller screens (or 1080p at 150 %)
    // get at most 90 % of their available area (UX H5).
    // (Sized at the end of the constructor, once the minimum size is known.)

    // --- Connection card (compact strip) ---
    m_dot = new QLabel;
    m_dot->setObjectName(QStringLiteral("backendStatusMark"));
    m_dot->setFixedSize(kMarkPx, kMarkPx);
    m_headline = new QLabel;
    m_headline->setTextFormat(Qt::PlainText); // shows server / user strings (SECURITY_REVIEW #5)
    QFont hf = m_headline->font();
    hf.setBold(true);
    m_headline->setFont(hf);
    m_detail = new QLabel;
    m_detail->setTextFormat(Qt::PlainText); // shows server / user strings (SECURITY_REVIEW #5)
    m_detail->setWordWrap(true);
    m_detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_detail->setStyleSheet(ui::toneStyle(ui::Tone::Muted));
    m_restart = new QPushButton(QStringLiteral("Restart backend"));
    m_restart->setToolTip(QStringLiteral("Stop the backend and start a fresh one"));
    connect(m_restart, &QPushButton::clicked, m_connection, &BackendConnection::restart);

    auto *cardText = new QVBoxLayout;
    cardText->setSpacing(1);
    cardText->addWidget(m_headline);
    cardText->addWidget(m_detail);
    auto *card = new QFrame;
    card->setObjectName(QStringLiteral("connectionCard"));
    card->setFrameShape(QFrame::StyledPanel);
    auto *cardLayout = new QHBoxLayout(card);
    cardLayout->setContentsMargins(10, 6, 10, 6);
    cardLayout->addWidget(m_dot, 0, Qt::AlignVCenter);
    cardLayout->addSpacing(4);
    cardLayout->addLayout(cardText, 1);

    // Game client status (F10), same dot / headline / detail pattern. Hidden
    // until attachGame().
    m_gameDot = new QLabel;
    m_gameDot->setObjectName(QStringLiteral("gameStatusMark"));
    m_gameDot->setFixedSize(kMarkPx, kMarkPx);
    m_gameHeadline = new QLabel;
    m_gameHeadline->setTextFormat(Qt::PlainText); // shows server / user strings (SECURITY_REVIEW #5)
    m_gameHeadline->setObjectName(QStringLiteral("gameStatusHeadline"));
    m_gameHeadline->setFont(hf);
    m_gameDetail = new QLabel;
    m_gameDetail->setTextFormat(Qt::PlainText); // shows server / user strings (SECURITY_REVIEW #5)
    m_gameDetail->setObjectName(QStringLiteral("gameStatusDetail"));
    m_gameDetail->setStyleSheet(ui::toneStyle(ui::Tone::Muted));
    auto *gameText = new QVBoxLayout;
    gameText->setSpacing(1);
    gameText->addWidget(m_gameHeadline);
    gameText->addWidget(m_gameDetail);
    m_game = new QWidget;
    m_game->setObjectName(QStringLiteral("gameStatus"));
    auto *gameLayout = new QHBoxLayout(m_game);
    gameLayout->setContentsMargins(0, 0, 0, 0);
    auto *gameSep = new QFrame;
    gameSep->setFrameShape(QFrame::VLine);
    gameSep->setFrameShadow(QFrame::Sunken);
    gameLayout->addWidget(gameSep);
    gameLayout->addSpacing(6);
    gameLayout->addWidget(m_gameDot, 0, Qt::AlignVCenter);
    gameLayout->addSpacing(4);
    gameLayout->addLayout(gameText);
    gameLayout->addSpacing(6);
    m_game->setVisible(false);
    cardLayout->addWidget(m_game, 0, Qt::AlignVCenter);
    cardLayout->addWidget(m_restart, 0, Qt::AlignVCenter);

    // --- Dashboard tab ---
    m_dashboard.attach(m_connection->client());
    m_leagueSelector = new LeagueSelector(m_dashboard.leagues());
    m_ratesPanel = new RatesPanel(m_dashboard.rates());
    m_ratesPanel->setCurrencyIcons(m_dashboard.icons());
    m_healthPanel = new HealthPanel(m_dashboard.health());
    connect(m_ratesPanel, &RatesPanel::restartRequested, m_connection, &BackendConnection::restart);
    connect(m_ratesPanel, &RatesPanel::openLogFolderRequested, this, &CommandCenterWindow::openLogFolder);

    auto *split = new QSplitter(Qt::Vertical);
    split->setChildrenCollapsible(false);
    split->addWidget(m_ratesPanel);
    split->addWidget(m_healthPanel);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    split->setSizes({480, 150});

    auto *dashPage = new QWidget;
    m_dashPage = dashPage;
    // Getting started (UX H1): what to do first, until the user hides it.
    m_gettingStarted = new QFrame;
    m_gettingStarted->setObjectName(QStringLiteral("gettingStarted"));
    m_gettingStarted->setFrameShape(QFrame::StyledPanel);
    {
        auto *title = new QLabel(QStringLiteral("Getting started"));
        QFont tf = title->font();
        tf.setBold(true);
        title->setFont(tf);
        m_gettingStartedText = new QLabel;
        m_gettingStartedText->setObjectName(QStringLiteral("gettingStartedText"));
        m_gettingStartedText->setTextFormat(Qt::PlainText);
        m_gettingStartedText->setWordWrap(true);
        // Wraps to whatever width the window has; never sets the minimum width.
        m_gettingStartedText->setMinimumWidth(200);
        m_gettingStartedText->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        m_gettingStartedText->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto *hide = new QPushButton(QStringLiteral("Hide"));
        hide->setObjectName(QStringLiteral("gettingStartedHide"));
        hide->setToolTip(QStringLiteral("Help (bottom of the sidebar) > How to use Quicksilver shows these steps again"));
        connect(hide, &QPushButton::clicked, this, &CommandCenterWindow::dismissGettingStarted);
        auto *head = new QHBoxLayout;
        head->addWidget(title);
        head->addStretch(1);
        head->addWidget(hide);
        auto *box = new QVBoxLayout(m_gettingStarted);
        box->setContentsMargins(10, 6, 10, 8);
        box->addLayout(head);
        box->addWidget(m_gettingStartedText);
    }
    auto *dashLayout = new QVBoxLayout(dashPage);
    dashLayout->addWidget(m_gettingStarted);
    dashLayout->addWidget(m_leagueSelector);
    dashLayout->addSpacing(4);
    dashLayout->addWidget(split, 1);

    // --- Backend log tab ---
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(500);
    // Wrapped, so a long error line is readable from its start (H4); long
    // paths break anywhere.
    m_log->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_log->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    fixed.setPointSizeF(fixed.pointSizeF() + kExtraPointSize); // not tied to the application font
    m_log->setFont(fixed);
    for (const QString &line : m_connection->process()->recentLog())
        m_log->appendPlainText(line);

    m_tabs = new QTabWidget;
    m_tabs->setDocumentMode(true);
    m_tabs->addTab(dashPage, QStringLiteral("Dashboard"));
    m_historyPanel = new PriceHistoryPanel(&m_history);
    m_historyPanel->setCurrencyIcons(m_dashboard.icons());
    m_tabs->addTab(m_historyPanel, QStringLiteral("Price checks"));
    m_tabs->addTab(m_log, QStringLiteral("Backend log"));

    // 0.3.0: a navigation rail on the left replaces the tab bar. The tab
    // widget stays as the page stack (its bar hidden), so everything that
    // follows the current tab keeps working.
    m_tabs->tabBar()->hide();
    m_nav = new ui::NavRail(m_tabs);
    connect(m_nav, &ui::NavRail::expandedChanged, this, [this](bool expanded) {
        if (m_settingsPath.isEmpty())
            return;
        QSettings ini(m_settingsPath, QSettings::IniFormat);
        ini.setValue(QStringLiteral("ui/nav_expanded"), expanded);
    });

    // Updates (0.5.0; PROTOCOL "Updates"): the backend checks and downloads;
    // this window only shows the result and installs on the user's click.
    m_updates = new UpdateController(this);
    m_updates->setUpdatesDir(update::defaultUpdatesDir(QProcessEnvironment::systemEnvironment()));
    m_updates->attach(m_connection->client());
    connect(m_updates, &UpdateController::quitRequested, qApp, &QApplication::quit, Qt::QueuedConnection);
    m_updateBanner = new ui::UpdateBanner(m_updates);

    auto *content = new QWidget;
    auto *layout = new QVBoxLayout(content);
    layout->addWidget(m_updateBanner);
    layout->addWidget(card);
    layout->addWidget(m_tabs, 1);
    auto *central = new QWidget;
    auto *outer = new QHBoxLayout(central);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    outer->addWidget(m_nav);
    outer->addWidget(content, 1);
    setCentralWidget(central);

    // Ctrl+B: expand / collapse the rail. Ctrl+1 … Ctrl+9: go to page 1 … 9.
    // Window shortcuts only (nothing registered with the OS).
    auto *toggleNav = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_B), this, nullptr, nullptr, Qt::WindowShortcut);
    toggleNav->setObjectName(QStringLiteral("navToggleShortcut"));
    connect(toggleNav, &QShortcut::activated, m_nav, &ui::NavRail::toggle);
    for (int n = 1; n <= ui::NavRail::kMaxPages; ++n) {
        auto *go = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key(Qt::Key_0 + n)), this, nullptr, nullptr,
                                 Qt::WindowShortcut);
        go->setObjectName(QStringLiteral("navPage%1Shortcut").arg(n));
        connect(go, &QShortcut::activated, this, [this, n] {
            if (n - 1 < m_tabs->count())
                m_tabs->setCurrentIndex(n - 1);
        });
    }

    // --- Menus (0.4.0) ---
    // The actions exist once and appear in two places: the pop-up menus on
    // the rail's Help and Settings buttons, and the menu bar, which is
    // hidden until a lone Alt press shows it (see eventFilter).
    auto *openSettings = new QAction(QStringLiteral("Open &settings folder"), this);
    connect(openSettings, &QAction::triggered, this, &CommandCenterWindow::openSettingsFolder);
    auto *openLogs = new QAction(QStringLiteral("Open &log folder"), this);
    connect(openLogs, &QAction::triggered, this, &CommandCenterWindow::openLogFolder);
    m_exitAction = new QAction(QStringLiteral("E&xit"), this);
    m_exitAction->setObjectName(QStringLiteral("exitAction"));
    // QKeySequence::Quit has no binding on Windows; and a hidden menu bar's
    // shortcuts don't fire, so Ctrl+Q lives on the window itself.
    m_exitAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Q));
    m_exitAction->setShortcutContext(Qt::WindowShortcut);
    connect(m_exitAction, &QAction::triggered, qApp, &QApplication::quit, Qt::QueuedConnection);
    addAction(m_exitAction);
    auto *howTo = new QAction(QStringLiteral("&How to use Quicksilver"), this);
    connect(howTo, &QAction::triggered, this, &CommandCenterWindow::showHowToUse);
    m_checkUpdatesAction = new QAction(QStringLiteral("Check for &updates now"), this);
    m_checkUpdatesAction->setObjectName(QStringLiteral("checkUpdatesAction"));
    connect(m_checkUpdatesAction, &QAction::triggered, m_updates, &UpdateController::checkNow);
    auto *about = new QAction(QStringLiteral("&About Quicksilver"), this);
    connect(about, &QAction::triggered, this, &CommandCenterWindow::showAbout);
    auto *aboutQt = new QAction(QStringLiteral("About &Qt"), this);
    connect(aboutQt, &QAction::triggered, qApp, &QApplication::aboutQt);

    m_fileMenu = menuBar()->addMenu(QStringLiteral("&File"));
    m_fileMenu->addActions({openSettings, openLogs});
    m_fileMenu->addSeparator();
    m_fileMenu->addAction(m_exitAction);
    m_helpMenu = menuBar()->addMenu(QStringLiteral("&Help"));
    m_helpMenu->addActions({howTo, m_checkUpdatesAction});
    m_helpMenu->addSeparator();
    m_helpMenu->addActions({about, aboutQt});
    menuBar()->hide();
    for (QMenu *m : {m_fileMenu, m_helpMenu})
        connect(m, &QMenu::aboutToHide, this, &CommandCenterWindow::hideMenuBarSoon);

    m_railHelpMenu = new QMenu(this);
    m_railHelpMenu->setObjectName(QStringLiteral("railHelpMenu"));
    m_railHelpMenu->addActions({howTo, m_checkUpdatesAction});
    m_railHelpMenu->addSeparator();
    m_railHelpMenu->addActions({about, aboutQt});
    m_railSettingsMenu = new QMenu(this);
    m_railSettingsMenu->setObjectName(QStringLiteral("railSettingsMenu"));
    m_railSettingsMenu->addActions({openSettings, openLogs});
    m_railSettingsMenu->addSeparator();
    m_railSettingsMenu->addAction(m_exitAction);
    auto popBeside = [](QMenu *menu, QWidget *button) {
        // To the right of the button, bottom-aligned with it (the buttons
        // sit at the bottom of the rail); Qt keeps it on screen.
        const QSize hint = menu->sizeHint();
        menu->popup(button->mapToGlobal(QPoint(button->width(), button->height() - hint.height())));
    };
    connect(m_nav, &ui::NavRail::helpRequested, this,
            [this, popBeside] { popBeside(m_railHelpMenu, m_nav->helpButton()); });
    connect(m_nav, &ui::NavRail::settingsRequested, this,
            [this, popBeside] { popBeside(m_railSettingsMenu, m_nav->settingsButton()); });
    qApp->installEventFilter(this);

    // Ctrl+F: the rates filter, only on the Dashboard tab. A Qt shortcut of
    // this window only (Qt::WindowShortcut): nothing is registered with the
    // OS, so it never sees keys meant for the game or other programs.
    auto *find = new QShortcut(QKeySequence::Find, this, nullptr, nullptr, Qt::WindowShortcut);
    find->setObjectName(QStringLiteral("findShortcut"));
    connect(find, &QShortcut::activated, this, [this] {
        if (m_tabs->currentWidget() == m_dashPage)
            m_ratesPanel->focusFilter();
    });

    refreshGettingStarted();
    statusBar()->showMessage(QStringLiteral("Client %1").arg(QStringLiteral(QS_CLIENT_VERSION)));
    applyTextSize(this);
    {
        QScreen *scr = QGuiApplication::primaryScreen();
        resize(defaultSizeFor(scr ? scr->availableGeometry() : QRect()).expandedTo(minimumSizeHint()));
    }

    connect(m_connection, &BackendConnection::statusChanged, this, &CommandCenterWindow::showStatus);
    connect(m_connection->process(), &BackendProcess::logLine, this, &CommandCenterWindow::appendLog);
    showStatus(m_connection->status());
}

CommandCenterWindow::~CommandCenterWindow()
{
    // The views use models owned by m_dashboard; remove them before it goes.
    delete takeCentralWidget();
}

void CommandCenterWindow::showStatus(const BackendConnection::Status &status)
{
    using P = BackendConnection::Phase;
    switch (status.phase) {
    case P::Idle: setStatusMark(m_dot, "disconnected", ui::Tone::Muted, "#9aa0a6"); break;
    case P::StartingBackend:
    case P::Connecting: setStatusMark(m_dot, "warning", ui::Tone::Amber, "#e0a800"); break;
    case P::Connected: setStatusMark(m_dot, "connected", ui::Tone::Green, "#2e9d5b"); break;
    case P::Disconnected: setStatusMark(m_dot, "warning", ui::Tone::Amber, "#e07b00"); break;
    case P::Failed: setStatusMark(m_dot, "disconnected", ui::Tone::Red, "#c93c3c"); break;
    }
    m_headline->setText(status.headline.isEmpty() ? QStringLiteral("Not started") : status.headline);
    m_detail->setText(status.detail);
    m_detail->setVisible(!status.detail.isEmpty());
    // A failure's detail is what the user needs to read: full text colour,
    // not the muted grey (H4).
    m_detail->setStyleSheet(status.phase == P::Failed ? QString() : ui::toneStyle(ui::Tone::Muted));
    m_ratesPanel->setBackendFailed(status.phase == P::Failed);
    const bool ready = status.phase == P::Connected;
    if (ready != m_backendReady) {
        m_backendReady = ready;
        showGameStatus(); // "Ctrl+D waits for the backend" while not connected
    }
    // Covers silent closes (Restart, shutdown) the client doesn't signal.
    if (status.phase != P::Connected)
        m_dashboard.connectionLost();
}

void CommandCenterWindow::attachGame(GamePort *port, const QString &hotkeyText)
{
    if (!port)
        return;
    m_gameHotkey = hotkeyText;
    m_gameRunning = port->isGameRunning();
    m_gameFront = port->isGameForeground();
    connect(port, &GamePort::gameRunningChanged, this, [this](bool running) {
        m_gameRunning = running;
        showGameStatus();
    });
    connect(port, &GamePort::gameForegroundChanged, this, [this](bool front) {
        m_gameFront = front;
        showGameStatus();
    });
    m_game->setVisible(true);
    showGameStatus();
    refreshGettingStarted();
}

void CommandCenterWindow::showGameStatus()
{
    m_gameView = gamestatus::describe(gamestatus::stateFor(m_gameRunning, m_gameFront), m_gameHotkey, m_backendReady);
    switch (m_gameView.tone) {
    case gamestatus::Tone::Off:
        setStatusMark(m_gameDot, "disconnected", ui::Tone::Muted, gameDotColor(m_gameView.tone));
        break;
    case gamestatus::Tone::Neutral:
        setStatusMark(m_gameDot, "warning", ui::Tone::Amber, gameDotColor(m_gameView.tone));
        break;
    case gamestatus::Tone::Good:
        setStatusMark(m_gameDot, "connected", ui::Tone::Green, gameDotColor(m_gameView.tone));
        break;
    }
    m_gameHeadline->setText(m_gameView.headline);
    m_gameDetail->setText(m_gameView.detail);
    // Kept even when empty so the card's height doesn't change.
}

ShortcutsPanel *CommandCenterWindow::addShortcutsTab(ChatShortcutStore *store)
{
    if (m_shortcutsPanel)
        return m_shortcutsPanel;
    m_shortcutsPanel = new ShortcutsPanel(store);
    if (!m_settingsPath.isEmpty())
        m_shortcutsPanel->setConfigPath(m_settingsPath);
    m_tabs->insertTab(m_tabs->indexOf(m_log), m_shortcutsPanel, QStringLiteral("Shortcuts"));
    m_nav->syncPages();
    resize(size().expandedTo(minimumSizeHint())); // a new page can need more room
    applyTextSize(m_shortcutsPanel);
    return m_shortcutsPanel;
}

BuildPanel *CommandCenterWindow::addBuildTab()
{
    if (m_buildPanel)
        return m_buildPanel;
    m_buildController = new BuildController(this);
    m_buildController->attach(m_connection->client());
    m_buildPanel = new BuildPanel(m_buildController);
    m_buildPanel->setCurrencyIcons(m_dashboard.icons());
    m_treePage = new PassiveTreeWipPage;
    connect(m_treePage, &PassiveTreeWipPage::goToBuildRequested, this,
            [this] { m_tabs->setCurrentWidget(m_buildPanel); });
    // After Map profit (it's inserted right after Price checks), before Shortcuts.
    const int at = m_shortcutsPanel ? m_tabs->indexOf(m_shortcutsPanel) : m_tabs->indexOf(m_log);
    m_tabs->insertTab(at, m_buildPanel, QStringLiteral("Build"));
    m_tabs->insertTab(at + 1, m_treePage, QStringLiteral("Passive tree"));
    applyTextSize(m_buildPanel);
    applyTextSize(m_treePage);
    m_nav->syncPages();
    resize(size().expandedTo(minimumSizeHint()));
    connect(m_buildController, &BuildController::buildChanged, this, &CommandCenterWindow::scheduleSnapshot);
    connect(m_buildController, &BuildController::priceChanged, this, &CommandCenterWindow::scheduleSnapshot);
    return m_buildPanel;
}

MapProfitPanel *CommandCenterWindow::addMapProfitTab(MapProfitStore *store)
{
    if (m_mapProfitPanel || !store)
        return m_mapProfitPanel;
    m_mapProfitPanel = new MapProfitPanel(store, m_dashboard.leagues(), m_dashboard.rates());
    m_mapProfitPanel->setCurrencyIcons(m_dashboard.icons());
    // In a scroll area, so a small window scrolls instead of squeezing the form.
    auto *scroll = new QScrollArea;
    scroll->setObjectName(QStringLiteral("mapProfitScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(m_mapProfitPanel);
    m_tabs->insertTab(m_tabs->indexOf(m_historyPanel) + 1, scroll, QStringLiteral("Map profit"));
    m_nav->syncPages();
    resize(size().expandedTo(minimumSizeHint())); // a new page can need more room
    applyTextSize(scroll);
    // Snapshot dev aid: also after each recorded step or saved session
    // (scheduleSnapshot does nothing unless a snapshot folder is set).
    connect(store, &MapProfitStore::changed, this, &CommandCenterWindow::scheduleSnapshot);
    return m_mapProfitPanel;
}

QSize CommandCenterWindow::defaultSizeFor(const QRect &available)
{
    QSize size(1100, 800);
    if (available.isValid())
        size = size.boundedTo(QSize(available.width() * 9 / 10, available.height() * 9 / 10));
    return size;
}

void CommandCenterWindow::setSettingsPath(const QString &iniPath)
{
    m_settingsPath = iniPath;
    if (iniPath.isEmpty())
        return;
    QSettings ini(iniPath, QSettings::IniFormat);
    const QByteArray geometry = ini.value(QStringLiteral("window/geometry")).toByteArray();
    if (!geometry.isEmpty())
        restoreGeometry(geometry); // Qt keeps it on a screen that exists
    m_gettingStarted->setVisible(!ini.value(QStringLiteral("ui/getting_started_hidden"), false).toBool());
    {
        const QSignalBlocker quiet(m_nav); // restoring isn't a change to save
        m_nav->setExpanded(ini.value(QStringLiteral("ui/nav_expanded"), false).toBool());
    }
    if (m_shortcutsPanel)
        m_shortcutsPanel->setConfigPath(iniPath);
    m_updates->setEnabled(ClientConfig::readUpdatesCheck(iniPath)); // [updates] check
    refreshGettingStarted();
    connect(qApp, &QCoreApplication::aboutToQuit, this, &CommandCenterWindow::saveWindowGeometry,
            Qt::UniqueConnection);
}

void CommandCenterWindow::saveWindowGeometry() const
{
    if (m_settingsPath.isEmpty())
        return;
    QSettings ini(m_settingsPath, QSettings::IniFormat);
    ini.setValue(QStringLiteral("window/geometry"), saveGeometry());
}

bool CommandCenterWindow::eventFilter(QObject *watched, QEvent *event)
{
    // A lone Alt press and release in this window shows the menu bar with
    // File open (0.4.0). Only Qt key events this window receives count:
    // nothing is registered with the OS, so Alt in the game is untouched.
    const QEvent::Type t = event->type();
    if (watched == this && (t == QEvent::WindowDeactivate || t == QEvent::ActivationChange) && !isActiveWindow()) {
        m_altArmed = false;
        if (!m_fileMenu->isVisible() && !m_helpMenu->isVisible())
            menuBar()->hide();
    }
    if (t == QEvent::KeyPress || t == QEvent::KeyRelease) {
        auto *w = qobject_cast<QWidget *>(watched);
        if (!w || w->window() != this)
            return QMainWindow::eventFilter(watched, event);
        auto *key = static_cast<QKeyEvent *>(event);
        if (t == QEvent::KeyPress) {
            if (key->key() == Qt::Key_Alt && !key->isAutoRepeat())
                m_altArmed = key->modifiers() == Qt::AltModifier || key->modifiers() == Qt::NoModifier;
            else if (key->key() != Qt::Key_Alt)
                m_altArmed = false; // part of a chord (Alt+F4, Alt+Tab, Alt+letter)
            if (key->key() == Qt::Key_Escape && menuBar()->isVisible() && !menuBar()->activeAction()) {
                menuBar()->hide();
                return true;
            }
        } else if (key->key() == Qt::Key_Alt && !key->isAutoRepeat()) {
            const bool lone = m_altArmed;
            m_altArmed = false;
            if (lone) {
                if (menuBar()->isVisible() && !menuBar()->activeAction()) {
                    menuBar()->hide();
                } else if (!menuBar()->isVisible()) {
                    revealMenuBar();
                }
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void CommandCenterWindow::revealMenuBar()
{
    menuBar()->show();
    menuBar()->setActiveAction(m_fileMenu->menuAction()); // opens File
}

void CommandCenterWindow::hideMenuBarSoon()
{
    // After the menu has closed (an action picked, Esc, a click elsewhere):
    // hide the bar unless the user moved on to the other menu.
    QTimer::singleShot(0, this, [this] {
        if (!menuBar()->activeAction() && !m_fileMenu->isVisible() && !m_helpMenu->isVisible())
            menuBar()->hide();
    });
}

void CommandCenterWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::ActivationChange && !isActiveWindow()) {
        m_altArmed = false;
        if (!m_fileMenu->isVisible() && !m_helpMenu->isVisible())
            menuBar()->hide();
    }
    QMainWindow::changeEvent(event);
}

void CommandCenterWindow::closeEvent(QCloseEvent *event)
{
    saveWindowGeometry();
    QMainWindow::closeEvent(event);
}

void CommandCenterWindow::openLogFolder()
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(applog::logDir()));
}

void CommandCenterWindow::appendLog(const QString &line)
{
    m_log->appendPlainText(line);
}

void CommandCenterWindow::setSnapshotDir(const QString &dir)
{
    m_snapshotDir = dir;
    if (dir.isEmpty())
        return;
    QDir().mkpath(dir);
    connect(m_dashboard.rates(), &RatesFeed::changed, this, &CommandCenterWindow::scheduleSnapshot);
    connect(m_dashboard.leagues(), &LeagueController::changed, this, &CommandCenterWindow::scheduleSnapshot);
    connect(m_dashboard.icons(), &CurrencyIcons::changed, this, &CommandCenterWindow::scheduleSnapshot);
    // Also after a tab switch and a new or updated price check, so every tab
    // can be captured (README screenshots). Only this window is rendered.
    connect(m_tabs, &QTabWidget::currentChanged, this, &CommandCenterWindow::scheduleSnapshot);
    connect(&m_history, &QAbstractItemModel::rowsInserted, this, &CommandCenterWindow::scheduleSnapshot);
    connect(&m_history, &QAbstractItemModel::dataChanged, this, &CommandCenterWindow::scheduleSnapshot);
}

void CommandCenterWindow::scheduleSnapshot()
{
    if (m_snapshotQueued || m_snapshotDir.isEmpty())
        return;
    m_snapshotQueued = true;
    // Let the layout settle first.
    QTimer::singleShot(400, this, [this] {
        m_snapshotQueued = false;
        // Named after the visible tab: "price-checks-03.png".
        QString tab = m_tabs ? m_tabs->tabText(m_tabs->currentIndex()).toLower() : QString();
        tab.replace(QLatin1Char(' '), QLatin1Char('-')).remove(QLatin1Char('&'));
        if (tab.isEmpty())
            tab = QStringLiteral("window");
        const QString path = QDir(m_snapshotDir).filePath(
            QStringLiteral("%1-%2.png").arg(tab).arg(++m_snapshotCount, 2, 10, QLatin1Char('0')));
        grab().save(path);
        qInfo().noquote() << "snapshot" << path;
    });
}

QString CommandCenterWindow::howToUseText(const QString &hotkey, const QString &settingsPath)
{
    const QString key = hotkey.trimmed().isEmpty() ? QStringLiteral("Ctrl+D") : hotkey.trimmed();
    const QString settings = settingsPath.isEmpty() ? QStringLiteral("client.ini")
                                                    : QDir::toNativeSeparators(settingsPath);
    return QStringLiteral(
               "1. In Path of Exile, set the display mode to Windowed or Windowed Fullscreen "
               "(Options > Graphics). Quicksilver can't show its panel over exclusive Fullscreen.\n"
               "2. In the game, hover over an item and press %1. A price panel opens beside the cursor; "
               "Esc or a click outside closes it.\n"
               "3. Chat shortcuts send one chat command per key press (F5 sends /hideout unless you changed it). "
               "Add or change them on the Shortcuts tab.\n"
               "4. If Path of Exile runs as administrator, run Quicksilver as administrator too, or its keys "
               "won't reach the game.\n"
               "5. Settings, including the price-check key, are in %2 (Settings at the bottom of the sidebar > Open settings folder). "
               "Restart Quicksilver after editing it.\n"
               "6. Quicksilver downloads new versions in the background and asks before installing one "
               "(Help at the bottom of the sidebar > Check for updates now).")
        .arg(key, settings);
}

void CommandCenterWindow::refreshGettingStarted()
{
    if (m_gettingStartedText)
        m_gettingStartedText->setText(howToUseText(m_gameHotkey, m_settingsPath));
}

bool CommandCenterWindow::gettingStartedShown() const
{
    return m_gettingStarted && !m_gettingStarted->isHidden();
}

void CommandCenterWindow::dismissGettingStarted()
{
    m_gettingStarted->hide();
    if (!m_settingsPath.isEmpty()) {
        QSettings ini(m_settingsPath, QSettings::IniFormat);
        ini.setValue(QStringLiteral("ui/getting_started_hidden"), true);
    }
}

void CommandCenterWindow::showHowToUse()
{
    // Non-modal, so the game and this window stay usable.
    auto *box = new QMessageBox(QMessageBox::Information, QStringLiteral("How to use Quicksilver"),
                                QStringLiteral("How to use Quicksilver"), QMessageBox::Close, this);
    box->setObjectName(QStringLiteral("howToUseBox"));
    box->setTextFormat(Qt::PlainText);
    box->setInformativeText(howToUseText(m_gameHotkey, m_settingsPath));
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setModal(false);
    box->show();
}

void CommandCenterWindow::openSettingsFolder()
{
    const QString path = m_settingsPath.isEmpty()
                             ? ClientConfig::defaultPath(QProcessEnvironment::systemEnvironment())
                             : m_settingsPath;
    const QString dir = QFileInfo(path).absolutePath();
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

QString CommandCenterWindow::aboutText()
{
    return QStringLiteral(
               "<p><b>Quicksilver %1</b><br>A companion app for Path of Exile 1.</p>"
               "<p><a href=\"https://github.com/dxu13UW/Quicksilver\">github.com/dxu13UW/Quicksilver</a><br>"
               "Released under the MIT License.</p>"
               "<p><b>What it reads and sends:</b> when you press the price-check key, it sends the game one "
               "Ctrl+C and reads the clipboard once. A chat shortcut key sends one chat message. It checks "
               "whether the Path of Exile window is running or in front. It never reads game memory, network "
               "traffic or game files.</p>"
               "<p>Prices come from poe.ninja and the official trade site, through Quicksilver's own backend "
               "on this PC.</p>"
               "<p>Built with Qt %2, used under the "
               "<a href=\"https://www.gnu.org/licenses/lgpl-3.0.html\">GNU LGPL v3</a> "
               "(Help at the bottom of the sidebar > About Qt).</p>"
               "<p>This product isn't affiliated with or endorsed by Grinding Gear Games in any way.</p>"
               "<p>Logs are kept in:<br>%3</p>")
        .arg(QStringLiteral(QS_CLIENT_VERSION), QString::fromLatin1(qVersion()),
             QDir::toNativeSeparators(applog::logDir()).toHtmlEscaped());
}

void CommandCenterWindow::showAbout()
{
    auto *box = new QMessageBox(QMessageBox::NoIcon, QStringLiteral("About Quicksilver"), aboutText(),
                                QMessageBox::Close, this);
    box->setObjectName(QStringLiteral("aboutBox"));
    box->setTextFormat(Qt::RichText);
    box->setTextInteractionFlags(Qt::TextBrowserInteraction); // the links open in the browser on click
    box->setIconPixmap(windowIcon().pixmap(64, 64));
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setModal(false);
    box->show();
}

} // namespace qs
