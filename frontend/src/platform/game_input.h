#pragma once
// Platform layer for the price-check hotkey (F4) and overlay (F3): the Win32
// side of GamePort. Decisions live in core (capture_logic, CaptureController);
// this only performs and reports.
//
// Windows:
// - A message-only window receives WM_HOTKEY and WM_CLIPBOARDUPDATE
//   (AddClipboardFormatListener). Qt's event loop dispatches to it.
// - SetWinEventHook(EVENT_SYSTEM_FOREGROUND) tracks the foreground window. The
//   capture hotkey is registered (RegisterHotKey, MOD_NOREPEAT) only while
//   Path of Exile is in front and unregistered as soon as it isn't, so Ctrl+D
//   keeps working in every other app. Esc is registered the same way, only
//   while the overlay panel is shown.
// - PoE is identified by window class POEWindowClass and a PathOfExile*.exe
//   process image (capture::isPoeWindow).
// - Chat shortcut keys (F9) are registered the same way (ids 0x5200 + n,
//   MOD_NOREPEAT), only while Path of Exile is in front, so F5 still reloads a
//   browser. sendChatToGame(): re-checks the foreground window, then ONE
//   SendInput batch from chat::messageSequence (held modifiers released,
//   Enter, the text as KEYEVENTF_UNICODE characters, Enter).
// - Game client status (F10): every 2 s a QTimer looks up the top-level
//   window of class POEWindowClass (FindWindowW) and checks its process image
//   the same way (isPoeWindow). It only looks; it never sends input, reads
//   game memory or touches the clipboard. The foreground hook also marks the
//   game running at once when PoE comes to the front.
// - sendCopyToGame(): re-checks the foreground window, then one SendInput
//   batch built by capture::copyChord from the modifiers physically held.
//   Never targets anything but the foreground PoE window (SendInput goes to
//   the foreground window; we verify it is PoE in the same call).
//
// Elsewhere: a stub that never sees the game.
//
// One instance per process (the WinEvent hook callback has no user pointer).

#include "core/game_port.h"

#include <memory>

namespace qs::platform {

class GameInput : public GamePort {
    Q_OBJECT
public:
    explicit GameInput(QObject *parent = nullptr);
    ~GameInput() override;

    // False if the message window or hooks couldn't be set up; error() says why.
    bool isValid() const;
    QString error() const;

    bool isGameForeground() const override;
    bool isGameRunning() const override;
    quint32 clipboardSequence() const override;
    bool sendCopyToGame() override;
    ClipboardRead readClipboardText() override;
    bool mouseButtonDown() const override;
    QPoint cursorPos() const override;
    void setCaptureHotkey(const capture::HotkeySpec &spec) override;
    void setEscapeWanted(bool wanted) override;
    void setChatShortcutKeys(const QList<capture::HotkeySpec> &keys) override;
    bool sendChatToGame(const QString &text) override;

    struct Impl;

private:
    std::unique_ptr<Impl> d;
};

} // namespace qs::platform
