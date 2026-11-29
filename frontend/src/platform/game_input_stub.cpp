#include "platform/game_input.h"

#include <QCursor>

// Non-Windows stub: the game never runs here, so nothing is ever sent.

namespace qs::platform {

struct GameInput::Impl {};

GameInput::GameInput(QObject *parent) : GamePort(parent), d(std::make_unique<Impl>()) {}
GameInput::~GameInput() = default;
bool GameInput::isValid() const { return false; }
QString GameInput::error() const { return QStringLiteral("the game hotkey is Windows-only"); }
bool GameInput::isGameForeground() const { return false; }
bool GameInput::isGameRunning() const { return false; }
quint32 GameInput::clipboardSequence() const { return 0; }
bool GameInput::sendCopyToGame() { return false; }
ClipboardRead GameInput::readClipboardText() { return {ClipboardRead::Status::NoText, {}}; }
bool GameInput::mouseButtonDown() const { return false; }
QPoint GameInput::cursorPos() const { return QCursor::pos(); }
void GameInput::setCaptureHotkey(const capture::HotkeySpec &) {}
void GameInput::setEscapeWanted(bool) {}
void GameInput::setChatShortcutKeys(const QList<capture::HotkeySpec> &) {}
bool GameInput::sendChatToGame(const QString &) { return false; }

} // namespace qs::platform
