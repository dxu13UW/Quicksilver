#pragma once
// Game client status (F10): whether Path of Exile is running and whether it
// is in front, as the command center shows it. Pure (no widgets, no Win32),
// so the mapping and wording are unit-tested in one place. The two inputs
// come from GamePort (isGameRunning / isGameForeground and their signals).

#include <QString>

namespace qs::gamestatus {

enum class State {
    NotRunning, // no Path of Exile window
    Background, // running, another window is in front: hotkeys are released
    InFront,    // the foreground window: hotkeys are held
};

// The dot's colour role. The UI picks the actual colour.
enum class Tone {
    Off,     // grey
    Neutral, // amber
    Good,    // green
};

// In front implies running, so (running=false, foreground=true) is InFront.
State stateFor(bool running, bool foreground);

struct View {
    State state = State::NotRunning;
    Tone tone = Tone::Off;
    QString headline; // "Path of Exile: in front"
    QString detail;   // empty when there is nothing to add
};

// hotkeyText: the configured price-check hotkey ("Ctrl+D"); empty gives
// generic wording ("price check and shortcuts active").
// backendReady: false while the backend isn't connected; then "in front"
// doesn't claim the price check works (amber, "Ctrl+D waits for the
// backend"). Not running suggests the supported window modes.
View describe(State state, const QString &hotkeyText = QString(), bool backendReady = true);

} // namespace qs::gamestatus
