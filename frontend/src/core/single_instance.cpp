#include "core/single_instance.h"

#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QDir>
#include <QFileInfo>
#include <QLocalSocket>
#include <QLoggingCategory>
#include <QStandardPaths>
#include <QThread>

Q_LOGGING_CATEGORY(lcInstance, "qs.instance")

namespace qs {

SingleInstance::SingleInstance(QString lockPath, QString serverName, QObject *parent)
    : QObject(parent), m_lockPath(std::move(lockPath)), m_serverName(std::move(serverName))
{
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *s = m_server.nextPendingConnection()) {
            s->disconnectFromServer();
            s->deleteLater();
        }
        qCInfo(lcInstance) << "another launch asked for this window";
        emit activateRequested();
    });
}

SingleInstance::~SingleInstance()
{
    m_server.close();
    if (m_lock)
        m_lock->unlock();
}

QString SingleInstance::defaultLockPath()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.isEmpty())
        base = QDir::tempPath();
    return base + QStringLiteral("/Quicksilver/instance.lock");
}

QString SingleInstance::defaultServerName()
{
    // Per user: named pipes are machine-wide on Windows.
    const QByteArray who = QDir::homePath().toLower().toUtf8();
    return QStringLiteral("Quicksilver-instance-")
           + QString::fromLatin1(QCryptographicHash::hash(who, QCryptographicHash::Sha256).toHex().left(16));
}

bool SingleInstance::tryBecomePrimary(int connectTimeoutMs)
{
    QDir().mkpath(QFileInfo(m_lockPath).absolutePath());
    m_lock = std::make_unique<QLockFile>(m_lockPath);
    m_lock->setStaleLockTime(0); // stale only when its process is gone
    if (m_lock->tryLock(0)) {
        QLocalServer::removeServer(m_serverName);
        if (!m_server.listen(m_serverName))
            qCWarning(lcInstance) << "can't listen for second launches:" << m_server.errorString();
        return true;
    }
    m_lock.reset();
    // Another instance: ask it to show itself. It may still be starting, so
    // try for a moment.
    const QDeadlineTimer deadline(connectTimeoutMs);
    while (true) {
        QLocalSocket socket;
        socket.connectToServer(m_serverName);
        if (socket.waitForConnected(qMax(1, int(qMin<qint64>(500, deadline.remainingTime()))))) {
            socket.write("show\n");
            socket.waitForBytesWritten(500);
            socket.disconnectFromServer();
            qCInfo(lcInstance) << "Quicksilver is already running; asked it to show its window";
            return false;
        }
        if (deadline.hasExpired())
            break;
        QThread::msleep(100);
    }
    qCWarning(lcInstance) << "Quicksilver is already running but didn't answer";
    return false;
}

} // namespace qs
