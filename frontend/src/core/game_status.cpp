#include "core/game_status.h"

namespace qs::gamestatus {

State stateFor(bool running, bool foreground)
{
    if (foreground)
        return State::InFront;
    return running ? State::Background : State::NotRunning;
}

View describe(State state, const QString &hotkeyText, bool backendReady)
{
    View v;
    v.state = state;
    switch (state) {
    case State::NotRunning:
        v.tone = Tone::Off;
        v.headline = QStringLiteral("Path of Exile: not running");
        v.detail = QStringLiteral("use Windowed or Windowed Fullscreen");
        break;
    case State::Background:
        v.tone = Tone::Neutral;
        v.headline = QStringLiteral("Path of Exile: running in background");
        v.detail = QStringLiteral("hotkeys off");
        break;
    case State::InFront:
        v.tone = Tone::Good;
        v.headline = QStringLiteral("Path of Exile: in front");
        const QString key = hotkeyText.trimmed();
        if (!backendReady) {
            v.tone = Tone::Neutral;
            v.detail = key.isEmpty() ? QStringLiteral("price check waits for the backend")
                                     : QStringLiteral("%1 waits for the backend").arg(key);
            break;
        }
        v.detail = key.isEmpty() ? QStringLiteral("price check and shortcuts active")
                                 : QStringLiteral("%1 and shortcuts active").arg(key);
        break;
    }
    return v;
}

} // namespace qs::gamestatus
