#include "core/client_config.h"
#include "core/updates.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>

namespace qs {

namespace {
const char *const kHotkeyKey = "price_check/hotkey";
const char *const kChatArray = "chat_shortcuts";
const char *const kUpdatesKey = "updates/check";

void writeChat(QSettings &ini, const QList<chat::Shortcut> &list)
{
    ini.remove(QLatin1String(kChatArray));
    ini.beginWriteArray(QLatin1String(kChatArray), int(list.size()));
    for (int i = 0; i < list.size(); ++i) {
        ini.setArrayIndex(i);
        ini.setValue(QStringLiteral("key"), list.at(i).key.toString());
        ini.setValue(QStringLiteral("text"), list.at(i).text);
    }
    ini.endArray();
}
} // namespace

QString ClientConfig::defaultPath(const QProcessEnvironment &env)
{
    const QString override = env.value(QStringLiteral("QUICKSILVER_CLIENT_CONFIG"));
    if (!override.isEmpty())
        return override;
    QString base = env.value(QStringLiteral("APPDATA"));
    if (base.isEmpty())
        base = QDir::homePath();
    return QDir(base).filePath(QStringLiteral("Quicksilver/client.ini"));
}

ClientConfig ClientConfig::load(const QString &path)
{
    ClientConfig cfg;
    cfg.path = path;
    cfg.priceCheckHotkey = *capture::parseHotkey(capture::defaultHotkeyText());

    const bool existed = QFileInfo::exists(path);
    if (!existed)
        QDir().mkpath(QFileInfo(path).absolutePath());
    QSettings ini(path, QSettings::IniFormat);
    if (!ini.contains(QLatin1String(kHotkeyKey))) {
        ini.setValue(QLatin1String(kHotkeyKey), capture::defaultHotkeyText());
    } else {
        const QString text = ini.value(QLatin1String(kHotkeyKey)).toString();
        QString error;
        if (const auto spec = capture::parseHotkey(text, &error))
            cfg.priceCheckHotkey = *spec;
        else
            cfg.warnings << QStringLiteral("price_check/hotkey: %1; using %2").arg(error, capture::defaultHotkeyText());
    }

    if (!ini.contains(QStringLiteral("%1/size").arg(QLatin1String(kChatArray)))) {
        // Never set up: the default list (F5 -> /hideout), unless the
        // price-check hotkey took that key.
        for (const chat::Shortcut &s : chat::defaultShortcuts())
            if (!(s.key == cfg.priceCheckHotkey))
                cfg.chatShortcuts << s;
        writeChat(ini, cfg.chatShortcuts);
    } else {
        const int n = ini.beginReadArray(QLatin1String(kChatArray));
        for (int i = 0; i < n; ++i) {
            ini.setArrayIndex(i);
            const QString key = ini.value(QStringLiteral("key")).toString();
            const QString text = ini.value(QStringLiteral("text")).toString();
            chat::Shortcut s;
            const QString why = cfg.chatShortcuts.size() >= chat::kMaxShortcuts
                                    ? QStringLiteral("more than %1 shortcuts").arg(chat::kMaxShortcuts)
                                    : chat::check(key, text, cfg.chatShortcuts, cfg.priceCheckHotkey, &s);
            if (why.isEmpty())
                cfg.chatShortcuts << s;
            else
                cfg.warnings << QStringLiteral("chat_shortcuts %1 (%2): %3 Skipped.").arg(i + 1).arg(key, why);
        }
        ini.endArray();
    }
    if (!ini.contains(QLatin1String(kUpdatesKey)))
        ini.setValue(QLatin1String(kUpdatesKey), true); // so it is easy to find and turn off
    else
        cfg.updatesCheck = update::parseEnabled(ini.value(QLatin1String(kUpdatesKey)).toString());
    ini.sync();
    return cfg;
}

bool ClientConfig::readUpdatesCheck(const QString &path)
{
    if (path.isEmpty())
        return true;
    QSettings ini(path, QSettings::IniFormat);
    return update::parseEnabled(ini.value(QLatin1String(kUpdatesKey), QStringLiteral("true")).toString());
}

bool ClientConfig::saveChatShortcuts(const QString &path, const QList<chat::Shortcut> &list, QString *error)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSettings ini(path, QSettings::IniFormat);
    if (!ini.isWritable()) {
        if (error)
            *error = QStringLiteral("%1 is read-only").arg(QDir::toNativeSeparators(path));
        return false;
    }
    writeChat(ini, list);
    ini.sync();
    if (ini.status() != QSettings::NoError) {
        if (error)
            *error = QStringLiteral("%1 couldn't be written").arg(QDir::toNativeSeparators(path));
        return false;
    }
    return true;
}

} // namespace qs
