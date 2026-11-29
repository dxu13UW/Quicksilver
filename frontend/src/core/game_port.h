#pragma once
// The narrow interface between the game-facing logic (price check F3/F4, chat
// shortcuts F9) and the OS.
// platform/game_input implements it with Win32; tests use a fake. Everything
// that decides *whether* to act lives in core (CaptureController,
// PriceCheckOverlay); everything here just does or reports one thing.
//
// COMPLIANCE.md: the only game input anywhere in the client is
// - sendCopyToGame(), called only by CaptureController, once per hotkey press;
// - sendChatToGame(), called only by ChatShortcutController, once per
//   shortcut press (one chat message).

#include "core/capture_logic.h"

#include <QList>
#include <QObject>
#include <QPoint>
#include <QString>

#include <optional>

namespace qs {

// One attempt to read the clipboard's text.
struct ClipboardRead {
    enum class Status {
        Text,   // opened and read: `text` is the content
        NoText, // opened, but it holds no text
        Busy,   // couldn't be opened (another program, e.g. the game, still
                // has it open); nothing was read
    };
    Status status = Status::Busy;
    QString text;
};

class GamePort : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    ~GamePort() override = default;

    // Is the foreground window Path of Exile right now (capture::isPoeWindow)?
    virtual bool isGameForeground() const = 0;
    // Is a Path of Exile window open at all (F10, game client status)? Found
    // by window class and process image only, the same isPoeWindow check;
    // nothing is read from or sent to the game. In front implies running.
    virtual bool isGameRunning() const = 0;
    // Increases whenever any app writes the clipboard.
    virtual quint32 clipboardSequence() const = 0;
    // Sends one Ctrl+C (capture::copyChord) to the foreground window, after
    // checking once more that it is Path of Exile. False if it wasn't or the
    // send failed; then nothing was sent.
    virtual bool sendCopyToGame() = 0;
    // Opens the clipboard and, if that worked, reads its text (then closes
    // it). Busy means it couldn't be opened and nothing was read.
    virtual ClipboardRead readClipboardText() = 0;
    // A mouse button is down right now (for "click outside closes").
    virtual bool mouseButtonDown() const = 0;
    // The cursor in Qt's logical coordinates.
    virtual QPoint cursorPos() const = 0;

    // The price-check hotkey. It is held (registered) only while the game is
    // the foreground window, so other apps keep their own Ctrl+D.
    virtual void setCaptureHotkey(const capture::HotkeySpec &spec) = 0;
    // While true (overlay panel shown), Esc is also taken while the game is
    // in front, so Esc closes the panel. That Esc doesn't reach the game.
    virtual void setEscapeWanted(bool wanted) = 0;

    // F9: the chat shortcut keys. Held, like the capture hotkey, only while
    // the game is in front (MOD_NOREPEAT); elsewhere the keys work as usual.
    virtual void setChatShortcutKeys(const QList<capture::HotkeySpec> &keys) = 0;
    // Sends ONE chat message (chat::messageSequence: Enter, the text as
    // Unicode characters, Enter) as one SendInput batch, after checking once
    // more, in the same call, that the foreground window is Path of Exile.
    // False if it wasn't or the send failed.
    virtual bool sendChatToGame(const QString &text) = 0;

signals:
    void hotkeyPressed();
    void escapePressed();
    void clipboardChanged();
    void gameForegroundChanged(bool gameInFront);
    // isGameRunning() changed (emitted only on a change).
    void gameRunningChanged(bool running);
    // Registering the hotkey failed, e.g. another app already holds it.
    void hotkeyUnavailable(const QString &reason);
    // A chat shortcut key was pressed (never for auto-repeat).
    void chatShortcutPressed(const qs::capture::HotkeySpec &key);
    // A chat shortcut key couldn't be taken (another program holds it).
    void chatShortcutUnavailable(const QString &keyText);
};

} // namespace qs
