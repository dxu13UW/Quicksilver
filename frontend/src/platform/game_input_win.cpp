#include "platform/game_input.h"

#include "core/chat_shortcuts.h"

#include <QCursor>
#include <QDebug>
#include <QTimer>

#include <algorithm>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace qs::platform {

namespace {
constexpr int kCaptureHotkeyId = 0x5101;
constexpr int kEscapeHotkeyId = 0x5102;
constexpr int kChatHotkeyFirstId = 0x5200; // + index, up to chat::kMaxShortcuts
// Unassigned virtual key, used as the "mask" tap before releasing Alt.
constexpr WORD kMaskVk = 0xE8;
// F10: how often to look for a Path of Exile window (FindWindowW only).
constexpr int kRunningCheckMs = 2000;
const wchar_t *const kWindowClass = L"QuicksilverGameInputWindow";

QString lastErrorText(const char *what)
{
    const DWORD err = GetLastError();
    wchar_t *buf = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, err, 0, reinterpret_cast<wchar_t *>(&buf), 0, nullptr);
    QString text = buf ? QString::fromWCharArray(buf).trimmed() : QString();
    if (buf)
        LocalFree(buf);
    return QStringLiteral("%1 failed (%2): %3").arg(QLatin1String(what)).arg(err).arg(text);
}

QString processImagePath(HWND hwnd)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid)
        return QString();
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc)
        return QString();
    wchar_t buf[MAX_PATH * 2];
    DWORD size = DWORD(std::size(buf));
    QString path;
    if (QueryFullProcessImageNameW(proc, 0, buf, &size))
        path = QString::fromWCharArray(buf, int(size));
    CloseHandle(proc);
    return path;
}

bool windowIsPoe(HWND hwnd)
{
    if (!hwnd)
        return false;
    wchar_t cls[64] = {};
    const int n = GetClassNameW(hwnd, cls, int(std::size(cls)));
    const QString className = QString::fromWCharArray(cls, n);
    // Cheap check first; only open the process for a matching class.
    if (className != QLatin1String("POEWindowClass"))
        return false;
    return capture::isPoeWindow(className, processImagePath(hwnd));
}

bool keyDown(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

UINT modsFor(const capture::HotkeySpec &spec)
{
    UINT mods = 0;
    if (spec.ctrl)
        mods |= MOD_CONTROL;
    if (spec.shift)
        mods |= MOD_SHIFT;
    if (spec.alt)
        mods |= MOD_ALT;
    return mods;
}

UINT virtualKeyFor(int qtKey)
{
    if (qtKey >= Qt::Key_A && qtKey <= Qt::Key_Z)
        return UINT('A' + (qtKey - Qt::Key_A));
    if (qtKey >= Qt::Key_0 && qtKey <= Qt::Key_9)
        return UINT('0' + (qtKey - Qt::Key_0));
    if (qtKey >= Qt::Key_F1 && qtKey <= Qt::Key_F24)
        return UINT(VK_F1 + (qtKey - Qt::Key_F1));
    return 0;
}

INPUT keyInput(WORD vk, bool down, HKL layout, bool extended = false)
{
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = WORD(vk == kMaskVk ? 0 : MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, layout));
    in.ki.dwFlags = (down ? 0 : KEYEVENTF_KEYUP) | (extended ? KEYEVENTF_EXTENDEDKEY : 0);
    return in;
}
} // namespace

struct GameInput::Impl {
    GameInput *q = nullptr;
    HWND hwnd = nullptr;
    HWINEVENTHOOK hook = nullptr;
    QString error;
    std::optional<capture::HotkeySpec> spec;
    bool gameFront = false;
    bool gameRunning = false;
    HWND lastPoeWindow = nullptr; // last window confirmed as PoE (skips reopening its process)
    QTimer *runningTimer = nullptr;
    bool escWanted = false;
    bool captureRegistered = false;
    bool escRegistered = false;
    bool reportedUnavailable = false;
    QList<capture::HotkeySpec> chatKeys;
    std::vector<char> chatRegistered; // per chatKeys index
    std::vector<char> chatReported;   // "unavailable" already reported this visit

    // (Un)registers the hotkeys for the current foreground window, then
    // reports a foreground change. Safe to re-enter from that signal.
    void update();
    // F10: is a PoE window open? Looks the window up by class, then checks
    // the process image. Never sends input or touches the clipboard.
    void checkRunning();
    void setRunning(bool running);
    bool setRegistered(int id, bool want, bool &registered, UINT mods, UINT vk, const QString &label);
};

namespace {
GameInput::Impl *g_instance = nullptr;

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto *impl = reinterpret_cast<GameInput::Impl *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (impl) {
        if (msg == WM_HOTKEY) {
            if (wParam == kCaptureHotkeyId) {
                impl->update(); // drops the hotkey if the game left the front meanwhile
                emit impl->q->hotkeyPressed();
            } else if (wParam == kEscapeHotkeyId) {
                emit impl->q->escapePressed();
            } else if (wParam >= WPARAM(kChatHotkeyFirstId)
                       && wParam < WPARAM(kChatHotkeyFirstId + impl->chatKeys.size())) {
                const capture::HotkeySpec key = impl->chatKeys.at(int(wParam - kChatHotkeyFirstId));
                impl->update(); // drops the keys if the game left the front meanwhile
                emit impl->q->chatShortcutPressed(key);
            }
            return 0;
        }
        if (msg == WM_CLIPBOARDUPDATE) {
            emit impl->q->clipboardChanged();
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void CALLBACK foregroundChanged(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD)
{
    if (g_instance)
        g_instance->update();
}
} // namespace

bool GameInput::Impl::setRegistered(int id, bool want, bool &registered, UINT mods, UINT vk, const QString &label)
{
    if (want == registered)
        return true;
    if (!want) {
        UnregisterHotKey(hwnd, id);
        registered = false;
        return true;
    }
    if (RegisterHotKey(hwnd, id, mods | MOD_NOREPEAT, vk)) {
        registered = true;
        return true;
    }
    const QString why = lastErrorText("RegisterHotKey");
    qWarning().noquote() << "game input: couldn't take" << label << "-" << why;
    if (id == kCaptureHotkeyId && !reportedUnavailable) {
        reportedUnavailable = true;
        emit q->hotkeyUnavailable(QStringLiteral("%1 is already used by another program").arg(label));
    }
    const int chatIndex = id - kChatHotkeyFirstId;
    if (chatIndex >= 0 && chatIndex < int(chatReported.size()) && !chatReported[size_t(chatIndex)]) {
        chatReported[size_t(chatIndex)] = 1;
        emit q->chatShortcutUnavailable(label);
    }
    return false;
}

void GameInput::Impl::update()
{
    if (!hwnd)
        return;
    const bool front = windowIsPoe(GetForegroundWindow());
    if (!front) {
        reportedUnavailable = false; // report again on the next visit
        std::fill(chatReported.begin(), chatReported.end(), char(0));
    }

    if (spec) {
        setRegistered(kCaptureHotkeyId, front, captureRegistered, modsFor(*spec), virtualKeyFor(spec->key),
                      spec->toString());
    } else {
        setRegistered(kCaptureHotkeyId, false, captureRegistered, 0, 0, QString());
    }
    setRegistered(kEscapeHotkeyId, front && escWanted, escRegistered, 0, VK_ESCAPE, QStringLiteral("Esc"));
    for (int i = 0; i < chatKeys.size(); ++i) {
        bool reg = chatRegistered[size_t(i)] != 0;
        const capture::HotkeySpec &k = chatKeys.at(i);
        setRegistered(kChatHotkeyFirstId + i, front, reg, modsFor(k), virtualKeyFor(k.key), k.toString());
        chatRegistered[size_t(i)] = reg ? 1 : 0;
    }

    // In front implies running; report it now rather than on the next check.
    if (front)
        setRunning(true);

    if (front != gameFront) {
        gameFront = front;
        qInfo().noquote() << "game input: Path of Exile" << (front ? "in front, hotkey held" : "not in front, hotkey released");
        emit q->gameForegroundChanged(front);
    }
}

void GameInput::Impl::checkRunning()
{
    // Only looks up a top-level window by class and, for a new window, reads
    // its process image path. Nothing is sent to the game.
    HWND w = FindWindowW(L"POEWindowClass", nullptr);
    bool running = false;
    if (w && w == lastPoeWindow) {
        running = true; // same window as last time, still of class POEWindowClass
    } else if (windowIsPoe(w)) {
        lastPoeWindow = w;
        running = true;
    } else {
        lastPoeWindow = nullptr;
    }
    setRunning(running || gameFront);
}

void GameInput::Impl::setRunning(bool running)
{
    if (running == gameRunning)
        return;
    gameRunning = running;
    qInfo().noquote() << "game input: Path of Exile" << (running ? "is running" : "is not running");
    emit q->gameRunningChanged(running);
}

GameInput::GameInput(QObject *parent) : GamePort(parent), d(std::make_unique<Impl>())
{
    d->q = this;
    if (g_instance) {
        d->error = QStringLiteral("only one GameInput per process");
        qWarning().noquote() << "game input:" << d->error;
        return;
    }
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.lpszClassName = kWindowClass;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        d->error = lastErrorText("RegisterClassExW");
        qWarning().noquote() << "game input:" << d->error;
        return;
    }
    d->hwnd = CreateWindowExW(0, kWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
    if (!d->hwnd) {
        d->error = lastErrorText("CreateWindowExW");
        qWarning().noquote() << "game input:" << d->error;
        return;
    }
    SetWindowLongPtrW(d->hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(d.get()));
    if (!AddClipboardFormatListener(d->hwnd)) {
        d->error = lastErrorText("AddClipboardFormatListener");
        qWarning().noquote() << "game input:" << d->error;
    }
    g_instance = d.get();
    d->hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, foregroundChanged, 0, 0,
                              WINEVENT_OUTOFCONTEXT);
    if (!d->hook) {
        d->error = lastErrorText("SetWinEventHook");
        qWarning().noquote() << "game input:" << d->error;
    }
    d->checkRunning();
    d->update();
    // F10: look for the game window every 2 s. The timer only calls
    // checkRunning(): no input, no clipboard.
    d->runningTimer = new QTimer(this);
    d->runningTimer->setInterval(kRunningCheckMs);
    connect(d->runningTimer, &QTimer::timeout, this, [impl = d.get()] { impl->checkRunning(); });
    d->runningTimer->start();
}

GameInput::~GameInput()
{
    delete d->runningTimer; // its slot uses d
    d->runningTimer = nullptr;
    if (g_instance == d.get())
        g_instance = nullptr;
    if (d->hook)
        UnhookWinEvent(d->hook);
    if (d->hwnd) {
        if (d->captureRegistered)
            UnregisterHotKey(d->hwnd, kCaptureHotkeyId);
        if (d->escRegistered)
            UnregisterHotKey(d->hwnd, kEscapeHotkeyId);
        for (size_t i = 0; i < d->chatRegistered.size(); ++i)
            if (d->chatRegistered[i])
                UnregisterHotKey(d->hwnd, kChatHotkeyFirstId + int(i));
        RemoveClipboardFormatListener(d->hwnd);
        SetWindowLongPtrW(d->hwnd, GWLP_USERDATA, 0);
        DestroyWindow(d->hwnd);
    }
}

bool GameInput::isValid() const { return d->hwnd && d->hook && d->error.isEmpty(); }
QString GameInput::error() const { return d->error; }

bool GameInput::isGameForeground() const { return windowIsPoe(GetForegroundWindow()); }

bool GameInput::isGameRunning() const { return d->gameRunning; }

quint32 GameInput::clipboardSequence() const { return quint32(GetClipboardSequenceNumber()); }

bool GameInput::sendCopyToGame()
{
    // Checked again here, in the same call as SendInput (which always goes to
    // the foreground window), so the copy can only reach Path of Exile.
    HWND fg = GetForegroundWindow();
    if (!windowIsPoe(fg)) {
        qWarning() << "game input: not sending Ctrl+C, Path of Exile isn't in front";
        return false;
    }
    const bool lctrl = keyDown(VK_LCONTROL), rctrl = keyDown(VK_RCONTROL);
    const bool lshift = keyDown(VK_LSHIFT), rshift = keyDown(VK_RSHIFT);
    const bool lalt = keyDown(VK_LMENU), ralt = keyDown(VK_RMENU);
    capture::HeldModifiers held;
    held.ctrl = lctrl || rctrl;
    held.shift = lshift || rshift;
    held.alt = lalt || ralt;

    const HKL layout = GetKeyboardLayout(GetWindowThreadProcessId(fg, nullptr));
    std::vector<INPUT> inputs;
    for (const capture::Stroke &s : capture::copyChord(held)) {
        switch (s.key) {
        case capture::ChordKey::Control:
            inputs.push_back(keyInput(VK_LCONTROL, s.down, layout));
            break;
        case capture::ChordKey::Shift: // only ever released
            if (lshift)
                inputs.push_back(keyInput(VK_LSHIFT, s.down, layout));
            if (rshift)
                inputs.push_back(keyInput(VK_RSHIFT, s.down, layout));
            break;
        case capture::ChordKey::Alt: // only ever released
            if (lalt)
                inputs.push_back(keyInput(VK_LMENU, s.down, layout));
            if (ralt)
                inputs.push_back(keyInput(VK_RMENU, s.down, layout, true));
            break;
        case capture::ChordKey::Mask:
            inputs.push_back(keyInput(kMaskVk, s.down, layout));
            break;
        case capture::ChordKey::C:
            inputs.push_back(keyInput(WORD('C'), s.down, layout));
            break;
        }
    }
    const UINT sent = SendInput(UINT(inputs.size()), inputs.data(), sizeof(INPUT));
    if (sent != inputs.size()) {
        qWarning().noquote() << "game input:" << lastErrorText("SendInput") << "- sent" << sent << "of" << inputs.size();
        return false;
    }
    qInfo().noquote() << QStringLiteral("game input: sent one Ctrl+C (%1 key events; held ctrl=%2 shift=%3 alt=%4)")
                             .arg(inputs.size())
                             .arg(held.ctrl)
                             .arg(held.shift)
                             .arg(held.alt);
    return true;
}

ClipboardRead GameInput::readClipboardText()
{
    // OpenClipboard fails (often with GetLastError 0) while the writer, here
    // Path of Exile, still has the clipboard open: WM_CLIPBOARDUPDATE can
    // arrive before it closes it. That is "busy", not "no text";
    // CaptureController tries to open it again. Not logged per attempt.
    if (!OpenClipboard(d->hwnd))
        return {ClipboardRead::Status::Busy, {}};
    std::optional<QString> text;
    if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto *chars = static_cast<const wchar_t *>(GlobalLock(data))) {
            const SIZE_T maxChars = GlobalSize(data) / sizeof(wchar_t);
            SIZE_T len = 0;
            while (len < maxChars && chars[len])
                ++len;
            text = QString::fromWCharArray(chars, qsizetype(len));
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    if (!text)
        return {ClipboardRead::Status::NoText, {}};
    return {ClipboardRead::Status::Text, *text};
}

bool GameInput::mouseButtonDown() const
{
    return keyDown(VK_LBUTTON) || keyDown(VK_RBUTTON) || keyDown(VK_MBUTTON);
}

QPoint GameInput::cursorPos() const { return QCursor::pos(); }

void GameInput::setCaptureHotkey(const capture::HotkeySpec &spec)
{
    // Re-register with the new key if it is held right now.
    d->setRegistered(kCaptureHotkeyId, false, d->captureRegistered, 0, 0, QString());
    d->spec = spec;
    d->reportedUnavailable = false;
    d->update();
}

void GameInput::setChatShortcutKeys(const QList<capture::HotkeySpec> &keys)
{
    // Release the old set, then take the new one if the game is in front.
    for (size_t i = 0; i < d->chatRegistered.size(); ++i)
        if (d->chatRegistered[i] && d->hwnd)
            UnregisterHotKey(d->hwnd, kChatHotkeyFirstId + int(i));
    d->chatKeys = keys.mid(0, chat::kMaxShortcuts);
    d->chatRegistered.assign(size_t(d->chatKeys.size()), 0);
    d->chatReported.assign(size_t(d->chatKeys.size()), 0);
    d->update();
}

bool GameInput::sendChatToGame(const QString &text)
{
    // Checked again here, in the same call as SendInput (which always goes to
    // the foreground window), so the message can only reach Path of Exile.
    HWND fg = GetForegroundWindow();
    if (!windowIsPoe(fg)) {
        qWarning() << "game input: not sending the chat message, Path of Exile isn't in front";
        return false;
    }
    const bool lctrl = keyDown(VK_LCONTROL), rctrl = keyDown(VK_RCONTROL);
    const bool lshift = keyDown(VK_LSHIFT), rshift = keyDown(VK_RSHIFT);
    const bool lalt = keyDown(VK_LMENU), ralt = keyDown(VK_RMENU);
    capture::HeldModifiers held;
    held.ctrl = lctrl || rctrl;
    held.shift = lshift || rshift;
    held.alt = lalt || ralt;

    const HKL layout = GetKeyboardLayout(GetWindowThreadProcessId(fg, nullptr));
    std::vector<INPUT> inputs;
    for (const chat::ChatStroke &s : chat::messageSequence(held, text)) {
        switch (s.key) {
        case chat::ChatKey::Control: // only ever released
            if (lctrl)
                inputs.push_back(keyInput(VK_LCONTROL, s.down, layout));
            if (rctrl)
                inputs.push_back(keyInput(VK_RCONTROL, s.down, layout, true));
            break;
        case chat::ChatKey::Shift: // only ever released
            if (lshift)
                inputs.push_back(keyInput(VK_LSHIFT, s.down, layout));
            if (rshift)
                inputs.push_back(keyInput(VK_RSHIFT, s.down, layout));
            break;
        case chat::ChatKey::Alt: // only ever released
            if (lalt)
                inputs.push_back(keyInput(VK_LMENU, s.down, layout));
            if (ralt)
                inputs.push_back(keyInput(VK_RMENU, s.down, layout, true));
            break;
        case chat::ChatKey::Mask:
            inputs.push_back(keyInput(kMaskVk, s.down, layout));
            break;
        case chat::ChatKey::Enter:
            inputs.push_back(keyInput(VK_RETURN, s.down, layout));
            break;
        case chat::ChatKey::Unicode: {
            INPUT in{};
            in.type = INPUT_KEYBOARD;
            in.ki.wVk = 0;
            in.ki.wScan = WORD(s.unit);
            in.ki.dwFlags = KEYEVENTF_UNICODE | (s.down ? 0 : KEYEVENTF_KEYUP);
            inputs.push_back(in);
            break;
        }
        }
    }
    const UINT sent = SendInput(UINT(inputs.size()), inputs.data(), sizeof(INPUT));
    if (sent != inputs.size()) {
        qWarning().noquote() << "game input:" << lastErrorText("SendInput") << "- sent" << sent << "of" << inputs.size();
        return false;
    }
    qInfo().noquote() << QStringLiteral("game input: sent one chat message (%1 key events; held ctrl=%2 shift=%3 alt=%4)")
                             .arg(inputs.size())
                             .arg(held.ctrl)
                             .arg(held.shift)
                             .arg(held.alt);
    return true;
}

void GameInput::setEscapeWanted(bool wanted)
{
    if (d->escWanted == wanted)
        return;
    d->escWanted = wanted;
    d->update();
}

} // namespace qs::platform
