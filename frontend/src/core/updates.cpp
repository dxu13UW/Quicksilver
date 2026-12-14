#include "core/updates.h"

#include "core/protocol_client.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QUrl>

Q_LOGGING_CATEGORY(lcUpdate, "qs.update")

namespace qs {

namespace update {

namespace {
QString str(const QJsonObject &o, const char *key)
{
    const QJsonValue v = o.value(QLatin1String(key));
    return v.isString() ? v.toString() : QString();
}
} // namespace

State stateFromString(const QString &text)
{
    if (text == QLatin1String("disabled"))
        return State::Disabled;
    if (text == QLatin1String("checking"))
        return State::Checking;
    if (text == QLatin1String("up_to_date"))
        return State::UpToDate;
    if (text == QLatin1String("available"))
        return State::Available;
    if (text == QLatin1String("ready"))
        return State::Ready;
    if (text == QLatin1String("failed"))
        return State::Failed;
    return State::Unknown;
}

Status Status::fromJson(const QJsonObject &p)
{
    Status s;
    s.state = stateFromString(str(p, "state"));
    s.current = str(p, "current");
    s.latest = str(p, "latest");
    s.releaseUrl = str(p, "release_url");
    s.notes = str(p, "notes");
    s.installerPath = str(p, "installer_path");
    s.sha256 = str(p, "sha256");
    s.downloadError = str(p, "download_error");
    s.checkedAt = str(p, "checked_at");
    return s;
}

bool isSafeReleaseUrl(const QString &url)
{
    const QString prefix = QLatin1String(kReleasesPrefix);
    if (!url.startsWith(prefix) || url.size() > 2048)
        return false;
    for (const QChar c : url)
        if (c.unicode() <= 0x20 || c.unicode() == 0x7f || c == QLatin1Char('\\'))
            return false;
    const QUrl u(url, QUrl::StrictMode);
    if (!u.isValid() || u.scheme() != QLatin1String("https") || u.host() != QLatin1String("github.com") ||
        !u.userInfo().isEmpty() || u.port() != -1)
        return false;
    const QString path = u.path(QUrl::FullyDecoded);
    if (!path.startsWith(QLatin1String("/dxu13UW/Quicksilver/releases/")))
        return false;
    for (const QString &segment : path.split(QLatin1Char('/')))
        if (segment == QLatin1String("..") || segment == QLatin1String("."))
            return false;
    return true;
}

QString downloadPageUrl(const Status &status)
{
    return isSafeReleaseUrl(status.releaseUrl) ? status.releaseUrl
                                               : QLatin1String(kReleasesPrefix) + QStringLiteral("latest");
}

QString defaultUpdatesDir(const QProcessEnvironment &env)
{
    QString base = env.value(QStringLiteral("LOCALAPPDATA"));
    if (base.isEmpty())
        base = QDir::homePath();
    return QDir(base).filePath(QStringLiteral("Quicksilver/updates"));
}

QString verifyInstaller(const QString &path, const QString &sha256, const QString &updatesDir, QString *error)
{
    auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return QString();
    };
    static const QRegularExpression hex(QStringLiteral("^[0-9a-fA-F]{64}$"));
    if (!hex.match(sha256).hasMatch())
        return fail(QStringLiteral("the expected checksum is missing"));
    if (path.isEmpty())
        return fail(QStringLiteral("the installer's location is missing"));
    const QFileInfo file(path);
    const QString canonical = file.canonicalFilePath(); // empty if missing; resolves links
    if (canonical.isEmpty() || !QFileInfo(canonical).isFile())
        return fail(QStringLiteral("the downloaded installer isn't there any more"));
    const QString dir = QDir(updatesDir).canonicalPath();
    if (dir.isEmpty())
        return fail(QStringLiteral("the updates folder doesn't exist"));
    // Directly inside the updates folder (Windows paths compare without case).
    const QString parent = QFileInfo(canonical).absolutePath();
    if (QDir::cleanPath(parent).compare(QDir::cleanPath(dir), Qt::CaseInsensitive) != 0)
        return fail(QStringLiteral("the installer isn't in Quicksilver's updates folder"));
    if (!canonical.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
        return fail(QStringLiteral("the downloaded file isn't an installer (.exe)"));
    QFile f(canonical);
    if (!f.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("the installer couldn't be read"));
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&f))
        return fail(QStringLiteral("the installer couldn't be read"));
    if (QString::fromLatin1(hash.result().toHex()).compare(sha256, Qt::CaseInsensitive) != 0)
        return fail(QStringLiteral("the installer's checksum doesn't match"));
    if (error)
        error->clear();
    return QDir::toNativeSeparators(canonical);
}

QStringList installerArguments()
{
    return {QStringLiteral("/SILENT"), QStringLiteral("/SUPPRESSMSGBOXES"), QStringLiteral("/NORESTART"),
            QStringLiteral("/CLOSEAPPLICATIONS")};
}

QString reasonText(const QString &code)
{
    if (code == QLatin1String("offline"))
        return QStringLiteral("GitHub couldn't be reached (are you offline?)");
    if (code == QLatin1String("rate_limited"))
        return QStringLiteral("GitHub asked us to wait; Quicksilver will try again later");
    if (code == QLatin1String("tls"))
        return QStringLiteral("the download server's certificate was rejected");
    if (code == QLatin1String("bad_release"))
        return QStringLiteral("the latest release is missing its installer or checksum");
    if (code == QLatin1String("hash_mismatch"))
        return QStringLiteral("the downloaded installer didn't match its checksum, so it was deleted");
    if (code == QLatin1String("too_large"))
        return QStringLiteral("the installer was larger than allowed, so it was deleted");
    if (code.isEmpty())
        return QStringLiteral("no reason was given");
    return QStringLiteral("error \"%1\"").arg(code.left(40));
}

bool parseEnabled(const QString &value)
{
    const QString v = value.trimmed().toLower();
    return !(v == QLatin1String("false") || v == QLatin1String("0") || v == QLatin1String("no") ||
             v == QLatin1String("off"));
}

} // namespace update

// ---- UpdateController ----

UpdateController::UpdateController(QObject *parent) : QObject(parent) {}

void UpdateController::attach(ProtocolClient *client)
{
    if (m_client)
        m_client->disconnect(this);
    m_client = client;
    connect(client, &ProtocolClient::ready, this, [this] { sendCheck(m_enabled, false); });
    connect(client, &ProtocolClient::pushReceived, this, [this](const QString &type, const QJsonObject &payload) {
        if (type == QLatin1String("update.status"))
            apply(update::Status::fromJson(payload));
    });
    if (client->isReady())
        sendCheck(m_enabled, false);
}

void UpdateController::setEnabled(bool enabled)
{
    if (enabled == m_enabled)
        return;
    m_enabled = enabled;
    if (m_client && m_client->isReady())
        sendCheck(m_enabled, false);
    emit bannerChanged();
}

void UpdateController::sendCheck(bool enabled, bool manual)
{
    if (!m_client || !m_client->isReady())
        return;
    if (manual)
        m_manualPending = true;
    QPointer<UpdateController> guard(this);
    m_client->request(QStringLiteral("update.check"), QJsonObject{{QStringLiteral("enabled"), enabled}},
                      [guard](const Reply &r) {
                          if (!guard)
                              return;
                          if (r.type == QLatin1String("update.status")) {
                              guard->apply(update::Status::fromJson(r.payload));
                              return;
                          }
                          qCInfo(lcUpdate).noquote() << "update.check:" << (r.isError() ? r.errorCode() : r.type);
                          if (guard->m_manualPending) {
                              guard->m_manualPending = false;
                              const QString code = r.isError() ? r.errorCode() : QStringLiteral("unexpected_reply");
                              emit guard->manualResult(
                                  code == QLatin1String("unknown_type")
                                      ? QStringLiteral("This backend can't check for updates.")
                                  : code == QLatin1String("not_connected") || code == QLatin1String("disconnected")
                                      ? QStringLiteral("Couldn't check for updates: the backend isn't connected.")
                                      : QStringLiteral("Couldn't check for updates (%1).").arg(code.left(40)),
                                  true);
                          }
                      });
}

void UpdateController::apply(const update::Status &status)
{
    using update::State;
    const Banner before = banner();
    m_status = status;
    qCInfo(lcUpdate).noquote() << "update.status:" << int(status.state) << "latest" << status.latest
                               << (status.downloadError.isEmpty() ? QString() : status.downloadError);
    emit statusChanged();
    if (banner() != before || status.state == State::Ready || status.state == State::Available)
        emit bannerChanged();
    if (!m_manualPending || status.state == State::Checking)
        return;
    m_manualPending = false;
    switch (status.state) {
    case State::UpToDate:
        emit manualResult(status.current.isEmpty()
                              ? QStringLiteral("You're up to date.")
                              : QStringLiteral("You're up to date (%1).").arg(status.current),
                          false);
        break;
    case State::Ready:
        emit manualResult(QStringLiteral("Quicksilver %1 is ready to install.").arg(status.latest), false);
        break;
    case State::Available:
        emit manualResult(status.downloadError.isEmpty()
                              ? QStringLiteral("Quicksilver %1 is available and is downloading.").arg(status.latest)
                              : QStringLiteral("Quicksilver %1 is available, but it couldn't be downloaded: %2.")
                                    .arg(status.latest, update::reasonText(status.downloadError)),
                          !status.downloadError.isEmpty());
        break;
    case State::Disabled:
        emit manualResult(QStringLiteral("Update checks are turned off."), false);
        break;
    case State::Failed:
        emit manualResult(
            QStringLiteral("Couldn't check for updates: %1.").arg(update::reasonText(status.downloadError)), true);
        break;
    default:
        emit manualResult(QStringLiteral("Couldn't check for updates: the backend's answer wasn't understood."),
                          true);
        break;
    }
}

UpdateController::Banner UpdateController::banner() const
{
    using update::State;
    if (!m_enabled || m_status.latest.isEmpty() || m_status.latest == m_laterVersion)
        return Banner::None;
    if (m_status.state == State::Ready)
        return Banner::Ready;
    if (m_status.state == State::Available && !m_status.downloadError.isEmpty())
        return Banner::Available;
    return Banner::None;
}

void UpdateController::checkNow()
{
    if (!m_enabled) {
        emit manualResult(QStringLiteral("Update checks are turned off in client.ini ([updates] check=false). "
                                         "Set it to true and restart Quicksilver to turn them on."),
                          false);
        return;
    }
    if (!m_client || !m_client->isReady()) {
        emit manualResult(QStringLiteral("Couldn't check for updates: the backend isn't connected."), true);
        return;
    }
    emit manualResult(QStringLiteral("Checking for updates…"), false);
    sendCheck(true, true);
}

void UpdateController::later()
{
    m_laterVersion = m_status.latest;
    emit bannerChanged();
}

QString UpdateController::install()
{
    if (m_status.state != update::State::Ready)
        return QStringLiteral("No downloaded update is ready to install.");
    QString why;
    const QString path = update::verifyInstaller(m_status.installerPath, m_status.sha256, m_updatesDir, &why);
    if (path.isEmpty()) {
        qCWarning(lcUpdate).noquote() << "install refused:" << why;
        return QStringLiteral("The update wasn't installed: %1. Nothing was run. Use Help (bottom of the sidebar) > "
                              "Check for updates now to try again.")
            .arg(why);
    }
    if (!m_launcher)
        return QStringLiteral("The update wasn't installed: installers can't be started here.");
    qCInfo(lcUpdate).noquote() << "starting installer" << path;
    const update::LaunchResult result = m_launcher(path, update::installerArguments());
    if (result.cancelled) {
        qCInfo(lcUpdate) << "installer start cancelled at the Windows prompt";
        return QStringLiteral("Update cancelled. Quicksilver keeps running; you can install it later from here.");
    }
    if (!result.started) {
        qCWarning(lcUpdate).noquote() << "installer didn't start:" << result.error;
        return QStringLiteral("The installer couldn't be started (%1). Quicksilver keeps running.")
            .arg(result.error.isEmpty() ? QStringLiteral("unknown error") : result.error);
    }
    emit quitRequested();
    return {};
}

} // namespace qs
