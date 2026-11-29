#pragma once
// Chat command shortcuts (F9; REQUIREMENTS CMD-1...CMD-4): a key that, while
// Path of Exile is the foreground window, sends one fixed chat message or
// command (default F5 -> "/hideout").
//
// COMPLIANCE.md "Our rules" (F9): one key press sends exactly one chat
// message: open chat (Enter), the text, send (Enter), as ONE SendInput batch.
// Nothing else is sent, a held key doesn't repeat (MOD_NOREPEAT, and repeats
// are ignored here too), and text with a line break is refused, so one press
// can never become two messages.
//
// This file is pure logic (validation, the keystroke sequence) plus the
// list's owner (ChatShortcutStore) and the press handler
// (ChatShortcutController). No Win32, no widgets.

#include "core/capture_logic.h"

#include <QList>
#include <QObject>
#include <QString>

#include <functional>
#include <optional>

namespace qs {

class GamePort;

namespace chat {

struct Shortcut {
    capture::HotkeySpec key;
    QString text;
    bool operator==(const Shortcut &o) const { return key == o.key && text == o.text; }
};

// Our limit for one shortcut's text, in characters. Whispers and commands are
// short; 200 keeps a message comfortably inside the game's chat box so it is
// never cut off, and keeps the one SendInput batch small (2 events per
// character).
constexpr int kMaxTextLength = 200;
// Hotkey ids are a fixed block in the platform layer.
constexpr int kMaxShortcuts = 50;

QList<Shortcut> defaultShortcuts(); // F5 -> "/hideout"

// The text rules (CMD-4). Returns the cleaned text (surrounding spaces
// trimmed) or nullopt with a plain reason in *error: empty, a line break
// (CR/LF/U+2028/U+2029, anywhere, even at the end), another control character, or longer than
// kMaxTextLength.
std::optional<QString> cleanText(const QString &text, QString *error = nullptr);

// Validates one entry for the list `others` (every other shortcut) and the
// price-check hotkey. The key follows the same rules as the price-check hotkey
// (capture::parseHotkey: no Win, letters/digits need Ctrl or Alt, not Ctrl+C),
// must not be used by another shortcut, and must differ from the price-check
// hotkey. On success *out is the entry to store.
QString check(const QString &keyText, const QString &text, const QList<Shortcut> &others,
              const capture::HotkeySpec &priceHotkey, Shortcut *out);

// ---- The keystrokes of one message ----
enum class ChatKey { Control, Shift, Alt, Mask, Enter, Unicode };
struct ChatStroke {
    ChatKey key;
    bool down;
    char16_t unit = 0; // ChatKey::Unicode: one UTF-16 code unit
    bool operator==(const ChatStroke &o) const { return key == o.key && down == o.down && unit == o.unit; }
};

// The whole message as one sequence, sent as a single SendInput batch:
// 1. Modifiers the user still holds from the shortcut are released first, so
//    the game sees a plain Enter (Ctrl+Enter would start a reply to the last
//    whisper, Alt+Enter toggles fullscreen). Shift, then Alt behind a Mask
//    tap (a lone Alt tap can open a window menu), then Ctrl. They are not
//    pressed again; the user's own key-up later is harmless.
// 2. Enter down/up: opens the chat box.
// 3. The text as Unicode characters (KEYEVENTF_UNICODE): independent of the
//    keyboard layout and Caps Lock, never touches the clipboard, and these
//    VK_PACKET events can't trigger any game key binding.
// 4. Enter down/up: sends it.
QList<ChatStroke> messageSequence(const capture::HeldModifiers &held, const QString &text);

} // namespace chat

// The shortcut list: loaded from client.ini, edited from the Shortcuts tab.
// Every edit is validated (chat::check) and saved before it takes effect; on
// any refusal or save error the list and the file stay as they were.
class ChatShortcutStore : public QObject {
    Q_OBJECT
public:
    // Writes the list; false (with *error) if the file can't be written.
    using Saver = std::function<bool(const QList<chat::Shortcut> &, QString *error)>;

    ChatShortcutStore(QList<chat::Shortcut> initial, capture::HotkeySpec priceHotkey, Saver saver,
                      QObject *parent = nullptr);

    const QList<chat::Shortcut> &shortcuts() const { return m_list; }
    capture::HotkeySpec priceHotkey() const { return m_priceHotkey; }
    QList<capture::HotkeySpec> keys() const;
    // The text for a key, or nullopt.
    std::optional<QString> textFor(const capture::HotkeySpec &key) const;

    // Each returns an empty string on success, else a plain refusal.
    QString add(const QString &keyText, const QString &text);
    QString update(int index, const QString &keyText, const QString &text);
    QString remove(int index);

signals:
    void changed();

private:
    QString commit(const QList<chat::Shortcut> &next);

    QList<chat::Shortcut> m_list;
    capture::HotkeySpec m_priceHotkey;
    Saver m_saver;
};

// A press of a shortcut key -> at most one chat message (CMD-2).
// Ignored: auto-repeat, the game not in front, a key that isn't a shortcut
// (any more). One client.log line per press.
class ChatShortcutController : public QObject {
    Q_OBJECT
public:
    ChatShortcutController(GamePort *port, ChatShortcutStore *store, QObject *parent = nullptr);

public slots:
    void onPressed(const qs::capture::HotkeySpec &key, bool autoRepeat = false);

signals:
    void sent(const QString &keyText, const QString &text);
    void ignored(const QString &keyText, const QString &reason);

private:
    GamePort *m_port;
    ChatShortcutStore *m_store;
};

} // namespace qs

