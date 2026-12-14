#pragma once
// The client's own config file (PC-1: the hotkey is set in a config file; a
// settings screen is stretch). An INI file, separate from the backend's
// settings.json:
//   %APPDATA%\Quicksilver\client.ini      (QUICKSILVER_CLIENT_CONFIG overrides)
//   [price_check]
//   hotkey=Ctrl+D
//   [chat_shortcuts]            (F9; QSettings array, edited from the Shortcuts tab)
//   1\key=F5
//   1	ext=/hideout
//   size=1
//   [updates]                   (0.5.0; PROTOCOL "Updates")
//   check=true                  (false / 0 / no / off: no update checks)
// A missing file or section is created with the defaults so it is easy to
// find and edit. An invalid hotkey falls back to the default; an invalid
// shortcut (chat::check against the ones before it and the hotkey) is skipped;
// each with the reason in warnings. An empty list (size=0) stays empty.

#include "core/capture_logic.h"
#include "core/chat_shortcuts.h"

#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

namespace qs {

struct ClientConfig {
    QString path;
    capture::HotkeySpec priceCheckHotkey;
    QList<chat::Shortcut> chatShortcuts;
    bool updatesCheck = true;
    QStringList warnings;

    static QString defaultPath(const QProcessEnvironment &env);
    // Reads path (creating it with defaults when missing).
    static ClientConfig load(const QString &path);
    // Replaces the [chat_shortcuts] section; the rest of the file is kept.
    // False with *error if the file can't be written.
    // [updates] check from the file at path (true when missing).
    static bool readUpdatesCheck(const QString &path);
    static bool saveChatShortcuts(const QString &path, const QList<chat::Shortcut> &list, QString *error);
};

} // namespace qs
