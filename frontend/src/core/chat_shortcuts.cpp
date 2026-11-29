#include "core/chat_shortcuts.h"

#include "core/game_port.h"

#include <QDebug>

namespace qs {

namespace chat {

QList<Shortcut> defaultShortcuts()
{
    return {Shortcut{*capture::parseHotkey(QStringLiteral("F5")), QStringLiteral("/hideout")}};
}

std::optional<QString> cleanText(const QString &text, QString *error)
{
    auto fail = [error](const QString &why) -> std::optional<QString> {
        if (error)
            *error = why;
        return std::nullopt;
    };
    // Line breaks are refused anywhere, even at the end, rather than trimmed.
    for (const QChar c : text) {
        const char16_t u = c.unicode();
        if (u == u'\r' || u == u'\n' || u == 0x2028 || u == 0x2029 || u == 0x0085)
            return fail(QStringLiteral("The text must be a single line. A line break would make it more than one "
                                       "message."));
    }
    const QString t = text.trimmed();
    if (t.isEmpty())
        return fail(QStringLiteral("Enter the chat text or command to send, for example /hideout."));
    for (const QChar c : t) {
        if (c.category() == QChar::Other_Control)
            return fail(QStringLiteral("The text contains a control character (such as a tab) that chat can't take."));
    }
    if (t.size() > kMaxTextLength)
        return fail(QStringLiteral("The text is %1 characters long; the limit is %2.").arg(t.size()).arg(kMaxTextLength));
    if (error)
        error->clear();
    return t;
}

QString check(const QString &keyText, const QString &text, const QList<Shortcut> &others,
              const capture::HotkeySpec &priceHotkey, Shortcut *out)
{
    if (keyText.trimmed().isEmpty())
        return QStringLiteral("Enter a key for the shortcut, for example F5 or Ctrl+Alt+H.");
    QString why;
    const auto key = capture::parseHotkey(keyText, &why);
    if (!key)
        return QStringLiteral("That key can't be used: %1.").arg(why);
    if (*key == priceHotkey)
        return QStringLiteral("%1 is the price-check hotkey. Pick another key.").arg(key->toString());
    for (const Shortcut &s : others) {
        if (s.key == *key)
            return QStringLiteral("%1 already sends \"%2\". Pick another key, or edit that shortcut.")
                .arg(key->toString(), s.text);
    }
    const auto clean = cleanText(text, &why);
    if (!clean)
        return why;
    if (out)
        *out = Shortcut{*key, *clean};
    return {};
}

QList<ChatStroke> messageSequence(const capture::HeldModifiers &held, const QString &text)
{
    QList<ChatStroke> s;
    if (held.shift)
        s << ChatStroke{ChatKey::Shift, false};
    if (held.alt)
        s << ChatStroke{ChatKey::Mask, true} << ChatStroke{ChatKey::Mask, false} << ChatStroke{ChatKey::Alt, false};
    if (held.ctrl)
        s << ChatStroke{ChatKey::Control, false};
    s << ChatStroke{ChatKey::Enter, true} << ChatStroke{ChatKey::Enter, false};
    for (const QChar c : text) // UTF-16 units; surrogate pairs go as two, as Windows expects
        s << ChatStroke{ChatKey::Unicode, true, c.unicode()} << ChatStroke{ChatKey::Unicode, false, c.unicode()};
    s << ChatStroke{ChatKey::Enter, true} << ChatStroke{ChatKey::Enter, false};
    return s;
}

} // namespace chat

// ---- ChatShortcutStore ----

ChatShortcutStore::ChatShortcutStore(QList<chat::Shortcut> initial, capture::HotkeySpec priceHotkey, Saver saver,
                                     QObject *parent)
    : QObject(parent), m_list(std::move(initial)), m_priceHotkey(priceHotkey), m_saver(std::move(saver))
{
    qRegisterMetaType<qs::capture::HotkeySpec>();
}

QList<capture::HotkeySpec> ChatShortcutStore::keys() const
{
    QList<capture::HotkeySpec> out;
    for (const chat::Shortcut &s : m_list)
        out << s.key;
    return out;
}

std::optional<QString> ChatShortcutStore::textFor(const capture::HotkeySpec &key) const
{
    for (const chat::Shortcut &s : m_list)
        if (s.key == key)
            return s.text;
    return std::nullopt;
}

QString ChatShortcutStore::commit(const QList<chat::Shortcut> &next)
{
    QString error;
    if (m_saver && !m_saver(next, &error))
        return QStringLiteral("Couldn't save the shortcuts: %1. Nothing was changed.").arg(error);
    m_list = next;
    emit changed();
    return {};
}

QString ChatShortcutStore::add(const QString &keyText, const QString &text)
{
    if (m_list.size() >= chat::kMaxShortcuts)
        return QStringLiteral("You can have up to %1 shortcuts.").arg(chat::kMaxShortcuts);
    chat::Shortcut s;
    const QString error = chat::check(keyText, text, m_list, m_priceHotkey, &s);
    if (!error.isEmpty())
        return error;
    QList<chat::Shortcut> next = m_list;
    next << s;
    return commit(next);
}

QString ChatShortcutStore::update(int index, const QString &keyText, const QString &text)
{
    if (index < 0 || index >= m_list.size())
        return QStringLiteral("Select a shortcut to change first.");
    QList<chat::Shortcut> others = m_list;
    others.removeAt(index);
    chat::Shortcut s;
    const QString error = chat::check(keyText, text, others, m_priceHotkey, &s);
    if (!error.isEmpty())
        return error;
    if (s == m_list.at(index))
        return {};
    QList<chat::Shortcut> next = m_list;
    next[index] = s;
    return commit(next);
}

QString ChatShortcutStore::remove(int index)
{
    if (index < 0 || index >= m_list.size())
        return QStringLiteral("Select a shortcut to remove first.");
    QList<chat::Shortcut> next = m_list;
    next.removeAt(index);
    return commit(next);
}

// ---- ChatShortcutController ----

ChatShortcutController::ChatShortcutController(GamePort *port, ChatShortcutStore *store, QObject *parent)
    : QObject(parent), m_port(port), m_store(store)
{
    connect(port, &GamePort::chatShortcutPressed, this,
            [this](const capture::HotkeySpec &key) { onPressed(key, false); });
}

void ChatShortcutController::onPressed(const capture::HotkeySpec &key, bool autoRepeat)
{
    const QString keyText = key.toString();
    auto ignore = [&](const QString &why) {
        qInfo().noquote() << "chat shortcut:" << keyText << "ignored," << why;
        emit ignored(keyText, why);
    };
    if (autoRepeat)
        return ignore(QStringLiteral("key held (repeat)"));
    const std::optional<QString> text = m_store->textFor(key);
    if (!text)
        return ignore(QStringLiteral("not a shortcut any more"));
    if (!m_port->isGameForeground())
        return ignore(QStringLiteral("Path of Exile isn't the foreground window"));
    if (!m_port->sendChatToGame(*text))
        return ignore(QStringLiteral("not sent (the game left the front, or the send failed)"));
    // The user's own command, so it is fine in the log.
    qInfo().noquote() << QStringLiteral("chat shortcut: %1 sent \"%2\"").arg(keyText, *text);
    emit sent(keyText, *text);
}

} // namespace qs
