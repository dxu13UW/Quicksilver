#pragma once
// Where logs go: %LOCALAPPDATA%\Quicksilver\logs\
//   client.log   this app's qDebug/qInfo/qWarning output
//   backend.log  the backend's stderr (its logs), plus launch markers
// Each file is rotated to *.prev.log when the app starts, so the last two runs
// are kept.

#include <QString>

class QFile;

namespace qs::applog {

// %LOCALAPPDATA%/Quicksilver/logs, or QUICKSILVER_LOG_DIR when set (dev).
QString logDir();
QString clientLogPath();
QString backendLogPath();

// Rotates client.log and installs a message handler that writes every message
// to client.log (with a timestamp) and to stderr. Call once, after
// QCoreApplication exists.
void installClientLog();

// Rotates backend.log. BackendProcess appends to it.
void rotateBackendLog();

// Size cap for each log file during one run (SECURITY_REVIEW #2: a local
// process could otherwise make the backend print without end and fill the
// disk). Past it, one "log truncated" line is written and later lines are
// dropped until the next start (which rotates the file).
constexpr qint64 kMaxLogBytes = 5 * 1024 * 1024;

// Appends `bytes` to the open `file` unless that would pass `cap`; the first
// refusal writes the truncation line instead. Returns true when written.
bool appendCapped(QFile &file, const QByteArray &bytes, qint64 cap = kMaxLogBytes);

} // namespace qs::applog
