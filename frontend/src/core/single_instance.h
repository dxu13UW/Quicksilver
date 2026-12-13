#pragma once
// One Quicksilver per Windows user (UX M5). A second launch (often a double
// click while the window is hidden behind the game) would start a second
// backend and fight the first over the price-check hotkey. Instead it pokes
// the first instance, which brings its window to the front, and exits
// before starting anything (no backend, no log rotation, no hotkeys).
//
// - A QLockFile (%LOCALAPPDATA%\Quicksilver\instance.lock) decides who is
//   first; a stale lock from a crashed run is taken over (QLockFile checks
//   whether its process still lives).
// - The first instance listens on a per-user QLocalServer (a named pipe;
//   UserAccessOption: only this user can connect). Any connection means
//   "show yourself"; nothing is read from it.
// Local only: no network.

#include <QLockFile>
#include <QLocalServer>
#include <QObject>

#include <memory>

namespace qs {

class SingleInstance : public QObject {
    Q_OBJECT
public:
    // Defaults: the per-user lock file and server name.
    SingleInstance(QString lockPath = defaultLockPath(), QString serverName = defaultServerName(),
                   QObject *parent = nullptr);
    ~SingleInstance() override;

    // True: this is the only instance (it now holds the lock and listens).
    // False: another instance runs; it has been asked to show its window.
    bool tryBecomePrimary(int connectTimeoutMs = 2000);

    static QString defaultLockPath();
    static QString defaultServerName();

signals:
    // A second launch asked this (first) instance to show its window.
    void activateRequested();

private:
    QString m_lockPath;
    QString m_serverName;
    std::unique_ptr<QLockFile> m_lock;
    QLocalServer m_server;
};

} // namespace qs
