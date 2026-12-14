#pragma once
// In-app updates (0.5.0; PROTOCOL "Updates"). The backend checks GitHub,
// downloads and verifies the installer; the client only shows the result and,
// when the user clicks "Restart and update", checks the file once more and
// runs it. Nothing is installed without that click.
//
// - update::Status: the `update.status` payload (lenient).
// - update::isSafeReleaseUrl: only https://github.com/dxu13UW/Quicksilver/releases/...
// - update::verifyInstaller: the canonical path is directly inside the
//   updates folder, ends in .exe, and its SHA-256 equals the reported one.
// - UpdateController: update.check after every welcome ({enabled} from
//   client.ini [updates] check), status replies and pushes, "Check for updates
//   now", Later, and install() through an injected launcher (tests never start
//   anything; main.cpp passes platform::launchInstaller).
//
// No widgets, no network: everything goes through the backend connection.

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <functional>

namespace qs {

class ProtocolClient;

namespace update {

enum class State { Unknown, Disabled, Checking, UpToDate, Available, Ready, Failed };

struct Status {
    State state = State::Unknown;
    QString current;
    QString latest;
    QString releaseUrl;
    QString notes;
    QString installerPath;
    QString sha256;
    QString downloadError; // empty when null
    QString checkedAt;

    static Status fromJson(const QJsonObject &payload);
};

State stateFromString(const QString &text);

// The only page "What's new" / "Open download page" may open.
inline constexpr const char *kReleasesPrefix = "https://github.com/dxu13UW/Quicksilver/releases/";
bool isSafeReleaseUrl(const QString &url);
// release_url when safe, else the releases/latest page.
QString downloadPageUrl(const Status &status);

// %LOCALAPPDATA%\Quicksilver\updates (the backend's download folder).
QString defaultUpdatesDir(const QProcessEnvironment &env);

// The checks before running a downloaded installer. Returns the canonical
// path to run, or an empty string with a plain reason in *error.
QString verifyInstaller(const QString &path, const QString &sha256, const QString &updatesDir, QString *error);

// The installer's command line (Inno Setup): no wizard, no message boxes, no
// reboot, close a running Quicksilver first.
QStringList installerArguments();

// download_error codes in plain words ("offline" -> "you seem to be offline").
QString reasonText(const QString &code);

// client.ini [updates] check: false / 0 / no / off turn it off; anything
// else (or missing) leaves it on.
bool parseEnabled(const QString &value);

struct LaunchResult {
    bool started = false;
    bool cancelled = false; // the user said no to the Windows (UAC) prompt
    QString error;
};
using Launcher = std::function<LaunchResult(const QString &program, const QStringList &args)>;

} // namespace update

class UpdateController : public QObject {
    Q_OBJECT
public:
    enum class Banner { None, Ready, Available };

    explicit UpdateController(QObject *parent = nullptr);

    void attach(ProtocolClient *client);
    // From client.ini; sent with the next update.check (and at once if
    // connected and it changed).
    void setEnabled(bool enabled);
    bool enabled() const { return m_enabled; }
    void setUpdatesDir(const QString &dir) { m_updatesDir = dir; }
    QString updatesDir() const { return m_updatesDir; }
    void setLauncher(update::Launcher launcher) { m_launcher = std::move(launcher); }

    const update::Status &status() const { return m_status; }
    // What the command center shows (after Later).
    Banner banner() const;

    // "Check for updates now": sends update.check {enabled:true}, unless
    // checks are off or the backend isn't connected (manualResult says so).
    void checkNow();
    // Hides the banner for this version until the next launch.
    void later();
    // "Restart and update": empty when the installer was started (then
    // quitRequested is emitted), else a plain message and nothing ran.
    QString install();

signals:
    void statusChanged();
    void bannerChanged();
    // The result of checkNow, in plain words, for a short note.
    void manualResult(const QString &text, bool error);
    void quitRequested();

private:
    void sendCheck(bool enabled, bool manual);
    void apply(const update::Status &status);

    QPointer<ProtocolClient> m_client;
    bool m_enabled = true;
    bool m_manualPending = false;
    QString m_laterVersion;
    QString m_updatesDir;
    update::Status m_status;
    update::Launcher m_launcher;
};

} // namespace qs
