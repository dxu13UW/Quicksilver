#pragma once
// A scriptable GamePort for tests: no Win32, no real input. Counts every call
// that would touch the game or the clipboard, so tests can assert "exactly one
// Ctrl+C", "read once" and "one chat message per press". Nothing here
// touches the real keyboard, clipboard or game.

#include "core/game_port.h"

namespace qs::test {

class FakeGamePort : public GamePort {
public:
    using GamePort::GamePort;

    // Scripted state.
    bool front = true;          // Path of Exile is the foreground window
    bool running = true;        // a Path of Exile window exists (F10)
    bool sendSucceeds = true;
    quint32 seq = 100;          // clipboard sequence number
    std::optional<QString> clip;
    int busyOpens = 0;          // the next N opens fail (the game still holds it)
    bool mouseDown = false;
    QPoint cursor{400, 300};

    // Observed calls.
    int sendAttempts = 0;
    int copiesSent = 0;
    int reads = 0;              // content reads (successful opens)
    int openAttempts = 0;       // every open, busy ones included
    bool escWanted = false;
    std::optional<capture::HotkeySpec> hotkey;
    QList<capture::HotkeySpec> chatKeys;
    QStringList chatSent;   // every text sendChatToGame() let through
    int chatAttempts = 0;
    bool chatSendSucceeds = true;

    bool isGameForeground() const override { return front; }
    bool isGameRunning() const override { return running; }
    quint32 clipboardSequence() const override { return seq; }
    bool sendCopyToGame() override
    {
        ++sendAttempts;
        if (!front || !sendSucceeds)
            return false;
        ++copiesSent;
        return true;
    }
    ClipboardRead readClipboardText() override
    {
        ++openAttempts;
        if (busyOpens > 0) {
            --busyOpens;
            return {ClipboardRead::Status::Busy, {}};
        }
        ++reads;
        if (!clip)
            return {ClipboardRead::Status::NoText, {}};
        return {ClipboardRead::Status::Text, *clip};
    }
    bool mouseButtonDown() const override { return mouseDown; }
    QPoint cursorPos() const override { return cursor; }
    void setCaptureHotkey(const capture::HotkeySpec &spec) override { hotkey = spec; }
    void setEscapeWanted(bool wanted) override { escWanted = wanted; }
    void setChatShortcutKeys(const QList<capture::HotkeySpec> &keys) override { chatKeys = keys; }
    bool sendChatToGame(const QString &text) override
    {
        ++chatAttempts;
        if (!front || !chatSendSucceeds)
            return false;
        chatSent << text;
        return true;
    }
    // The user pressing a chat shortcut key (only registered keys fire).
    void pressChatKey(const QString &keyText)
    {
        const auto spec = capture::parseHotkey(keyText);
        if (spec && chatKeys.contains(*spec))
            emit chatShortcutPressed(*spec);
    }

    // The game answering our Ctrl+C: the clipboard changes, then notifies.
    void gameCopies(const std::optional<QString> &text)
    {
        ++seq;
        clip = text;
        emit clipboardChanged();
    }
    void pressHotkey() { emit hotkeyPressed(); }
    void setFront(bool inFront)
    {
        front = inFront;
        emit gameForegroundChanged(inFront);
    }
    // Like the real port: emits only on a change.
    void setRunning(bool isRunning)
    {
        if (running == isRunning)
            return;
        running = isRunning;
        emit gameRunningChanged(isRunning);
    }
};

inline QString sampleRareItemText()
{
    return QStringLiteral("Item Class: Rings\r\n"
                          "Rarity: Rare\r\n"
                          "Storm Loop\r\n"
                          "Two-Stone Ring\r\n"
                          "--------\r\n"
                          "Requirements:\r\n"
                          "Level: 52\r\n"
                          "--------\r\n"
                          "Item Level: 84\r\n"
                          "--------\r\n"
                          "+12% to Fire and Lightning Resistances (implicit)\r\n"
                          "--------\r\n"
                          "+38 to maximum Life\r\n"
                          "+41% to Cold Resistance\r\n");
}

} // namespace qs::test
