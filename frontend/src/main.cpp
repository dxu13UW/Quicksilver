// Quicksilver.exe: starts the backend, connects to it, shows the command center,
// and runs the price check: hotkey + capture (F4) -> backend -> overlay panel
// and history (F5); chat command shortcuts (F9); the map profit tab (F11).

#include "core/app_log.h"
#include "core/backend_connection.h"
#include "core/backend_locator.h"
#include "core/capture_controller.h"
#include "core/chat_shortcuts.h"
#include "core/client_config.h"
#include "core/map_profit_store.h"
#include "core/price_check.h"
#include "core/single_instance.h"
#include "core/updates.h"
#include "platform/installer_launch.h"
#include "platform/game_input.h"
#include "ui/command_center_window.h"
#include "ui/overlay_window.h"
#include "ui/price_check_overlay.h"
#include "ui/price_history_panel.h"
#include "ui/shortcuts_panel.h"

#include <QApplication>
#include <QIcon>
#include <QLoggingCategory>
#include <QProcessEnvironment>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Quicksilver"));
    QApplication::setApplicationVersion(QStringLiteral(QS_CLIENT_VERSION));

    // Window and taskbar icon (title bar, Alt+Tab, dialogs). The exe's own icon
    // in Explorer comes from resources/quicksilver.rc.
    QIcon appIcon;
    for (int size : {16, 24, 32, 48, 64, 128, 256})
        appIcon.addFile(QStringLiteral(":/icons/quicksilver_%1.png").arg(size), QSize(size, size));
    QApplication::setWindowIcon(appIcon);

    // One Quicksilver per user (UX M5): a second launch asks the first to show
    // its window and exits before it rotates logs or starts a backend.
    qs::SingleInstance instance;
    bool allowSecond = false;
#ifdef QS_DEV_BACKEND
    // Development only: two instances side by side (see frontend/CLAUDE.md).
    allowSecond = qEnvironmentVariableIntValue("QUICKSILVER_ALLOW_SECOND_INSTANCE") == 1;
#endif
    if (!allowSecond && !instance.tryBecomePrimary())
        return 0;

    qs::applog::installClientLog();
    qs::applog::rotateBackendLog();
    qInfo() << "Quicksilver" << QS_CLIENT_VERSION << "starting; logs in" << qs::applog::logDir();

    const auto env = QProcessEnvironment::systemEnvironment();
#ifdef QS_DEV_BACKEND
    // Development build: environment overrides, then the release, then mix.
    const qs::BackendCommand command =
        qs::BackendLocator::resolve(env, QApplication::applicationDirPath(), QStringLiteral(QS_SOURCE_DIR));
#else
    // Release build (SECURITY_REVIEW #3): only the bundled backend release.
    const qs::BackendCommand command = qs::BackendLocator::resolveInstalled(QApplication::applicationDirPath());
#endif
    for (const QString &note : command.notes)
        qWarning().noquote() << "backend locator:" << note;
    qInfo().noquote() << "backend mode:" << command.mode;

    qs::BackendConnection connection(command);
    connection.process()->setLogFilePath(qs::applog::backendLogPath());
    bool okTimeout = false;
    const int readyTimeoutS = env.value(QStringLiteral("QUICKSILVER_READY_TIMEOUT_S")).toInt(&okTimeout);
    if (okTimeout && readyTimeoutS > 0)
        connection.process()->setReadyTimeoutMs(readyTimeoutS * 1000);

    // Map profit sessions (F11), next to client.ini. Declared before the
    // window so it outlives the tab that shows it.
    qs::MapProfitStore mapProfit(qs::MapProfitStore::pathNextTo(qs::ClientConfig::defaultPath(env)));

    qs::CommandCenterWindow window(&connection);
    // Map profit tab (F11): typed-in amounts only; nothing is read from or
    // sent to the game.
    window.addMapProfitTab(&mapProfit);
    window.addBuildTab(); // Build + Passive tree (PROTOCOL "Builds: Path of Building")
    // Dev aid: save a PNG of the window after each dashboard change.
    window.setSnapshotDir(env.value(QStringLiteral("QUICKSILVER_SNAPSHOT_DIR")));
    // Window size and position from the last run (client.ini [window]).
    window.setSettingsPath(qs::ClientConfig::defaultPath(env));
    // Updates (0.5.0): the only place a real installer launcher is set; it
    // runs only on the user's "Restart and update" click, after the checks.
    window.updateController()->setLauncher(qs::platform::launchInstaller);
    window.show();
    QObject::connect(&instance, &qs::SingleInstance::activateRequested, &window, [&window] {
        window.showNormal();
        window.raise();
        window.activateWindow();
    });
    connection.start();

    // Price check: hotkey -> one Ctrl+C -> clipboard (F4) -> price.request ->
    // overlay panel + history (F5). The hotkey is held only while Path of
    // Exile is the foreground window.
    const qs::ClientConfig config = qs::ClientConfig::load(qs::ClientConfig::defaultPath(env));
    for (const QString &warning : config.warnings)
        qWarning().noquote() << "config:" << warning;
    qs::platform::GameInput gameInput;
    if (!gameInput.isValid())
        qWarning().noquote() << "price check hotkey unavailable:" << gameInput.error();
    qs::CaptureController capture(&gameInput);
    capture.setHotkeyText(config.priceCheckHotkey.toString()); // "press Ctrl+D" in failure messages
    qs::PriceCheck priceCheck;
    priceCheck.attach(connection.client());
    priceCheck.connectCapture(&capture);
    QObject::connect(&priceCheck, &qs::PriceCheck::resultReceived, window.priceHistory(),
                     &qs::PriceHistoryModel::add);
    window.priceHistoryPanel()->setHotkeyName(config.priceCheckHotkey.toString());
    qs::OverlayWindow overlay;
    // Currency icons from the backend's local cache (icons.update), the same
    // registry the command center uses.
    overlay.setCurrencyIcons(window.dashboard()->icons());
    qs::PriceCheckOverlay priceOverlay(&gameInput, &priceCheck, &overlay);
    priceOverlay.setConfigPath(config.path); // named in "Hotkey unavailable"
    gameInput.setCaptureHotkey(config.priceCheckHotkey);
    // Game client status in the command center (F10): only reads state.
    window.attachGame(&gameInput, config.priceCheckHotkey.toString());

    // Chat shortcuts (F9): one key -> one chat message, only while the game
    // is in front. Edited in the Shortcuts tab, saved to client.ini.
    qs::ChatShortcutStore shortcuts(config.chatShortcuts, config.priceCheckHotkey,
                                    [path = config.path](const QList<qs::chat::Shortcut> &list, QString *error) {
                                        return qs::ClientConfig::saveChatShortcuts(path, list, error);
                                    });
    qs::ChatShortcutController chatShortcuts(&gameInput, &shortcuts);
    QObject::connect(&shortcuts, &qs::ChatShortcutStore::changed, &gameInput, [&] {
        gameInput.setChatShortcutKeys(shortcuts.keys());
        qInfo().noquote() << "chat shortcuts: saved," << shortcuts.shortcuts().size() << "keys";
    });
    qs::ShortcutsPanel *shortcutsTab = window.addShortcutsTab(&shortcuts);
    QObject::connect(&gameInput, &qs::GamePort::chatShortcutUnavailable, shortcutsTab,
                     &qs::ShortcutsPanel::showKeyUnavailable);
    gameInput.setChatShortcutKeys(shortcuts.keys());
    QStringList keyNames;
    for (const auto &s : shortcuts.shortcuts())
        keyNames << s.key.toString();
    qInfo().noquote() << "chat shortcuts:" << (keyNames.isEmpty() ? QStringLiteral("none") : keyNames.join(", "));
    qInfo().noquote() << "price check hotkey:" << config.priceCheckHotkey.toString() << "(config" << config.path + ")";

    const int rc = app.exec();
    priceOverlay.dismiss(QStringLiteral("exit"));
    window.hide();
    connection.shutdown(); // closes the backend's stdin, waits up to 3 s, then ends its job
    qInfo() << "Quicksilver exiting";
    return rc;
}
