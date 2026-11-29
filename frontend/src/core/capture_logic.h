#pragma once
// Pure decision logic for the price-check hotkey (F4, capture half). No Win32
// and no widgets, so every rule here is unit-tested:
// - which hotkeys the config may name (parseHotkey),
// - which window counts as Path of Exile (isPoeWindow),
// - the exact keystrokes of the single Ctrl+C we send (copyChord),
// - a short summary of the copied text for the overlay placeholder.
// COMPLIANCE.md: one game action per manual keypress. The platform layer
// (platform/game_input) turns these into Win32 calls.

#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>

#include <optional>

namespace qs::capture {

// The price-check hotkey from the config file. Default "Ctrl+D"
// (OPEN_QUESTIONS #6).
struct HotkeySpec {
    bool ctrl = false;
    bool shift = false;
    bool alt = false;
    int key = 0; // a Qt::Key: Key_A..Key_Z, Key_0..Key_9 or Key_F1..Key_F24

    bool operator==(const HotkeySpec &o) const
    {
        return ctrl == o.ctrl && shift == o.shift && alt == o.alt && key == o.key;
    }
    QString toString() const; // "Ctrl+D", "Ctrl+Shift+F5"
};

QString defaultHotkeyText(); // "Ctrl+D"

// Accepts "Ctrl+D", "ctrl + shift + d", "Alt+F3", "F7" (case and spaces don't
// matter). Rules, each with a reason in *error:
// - the key is a letter, a digit or F1..F24, and appears once;
// - modifiers are Ctrl, Shift, Alt (Win is refused: releasing it for the copy
//   would open the Start menu);
// - a letter or digit needs Ctrl or Alt (Shift+letter is typing in chat);
// - Ctrl+C itself is refused (our own Ctrl+C would trigger it again).
std::optional<HotkeySpec> parseHotkey(const QString &text, QString *error = nullptr);

// True for the Path of Exile game window: window class "POEWindowClass" AND an
// executable named PathOfExile*.exe (standalone "PathOfExile.exe" /
// "PathOfExile_x64.exe", Steam "PathOfExileSteam.exe" /
// "PathOfExile_x64Steam.exe", and other publisher builds). Both must match,
// because this decides where our Ctrl+C goes. exePath may be a full path.
bool isPoeWindow(const QString &windowClass, const QString &exePath);

// Modifier keys physically held when the hotkey fires.
struct HeldModifiers {
    bool ctrl = false;
    bool shift = false;
    bool alt = false;
};

enum class ChordKey {
    Control,
    Shift,
    Alt,
    Mask, // an unassigned key, sent before releasing Alt so the Alt release
          // isn't seen as a lone Alt tap (which some windows treat as "menu")
    C,
};
struct Stroke {
    ChordKey key;
    bool down;
    bool operator==(const Stroke &o) const { return key == o.key && down == o.down; }
};

// The keystrokes for one clean Ctrl+C, given what the user is holding (they
// are still holding the hotkey's modifiers when it fires). Sent as a single
// SendInput batch:
// - Shift / Alt held: released first, so the game sees Ctrl+C and not
//   Ctrl+Shift+C or Ctrl+Alt+C (Alt behind a Mask tap). They are not pressed
//   again; the user's own key-up later is harmless.
// - Ctrl held: left alone (the game already sees it down); otherwise pressed
//   around the C and released again.
// Always exactly one C down and one C up.
QList<Stroke> copyChord(const HeldModifiers &held);

// A short description of copied text for the overlay placeholder (F5 replaces
// it with the price). PoE item text looks like:
//   Item Class: Rings / Rarity: Rare / <name> / <base> / -------- / ...
struct ItemTextSummary {
    bool looksLikeItem = false; // has a "Rarity:" line
    QString itemClass;          // "Rings", or empty
    QString rarity;             // "Rare", or empty
    QStringList nameLines;      // the lines after Rarity up to the first separator
    int lineCount = 0;
    int charCount = 0;
};
ItemTextSummary summarizeItemText(const QString &text);

} // namespace qs::capture

Q_DECLARE_METATYPE(qs::capture::HotkeySpec)
