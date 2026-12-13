#include "core/map_profit_store.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QThread>
#include <QUrl>

#include <cmath>

namespace qs {

using mapprofit::Checkpoint;
using mapprofit::Session;
using mapprofit::Step;

namespace {
const char *const kLastLeague = "last_league";
const char *const kStepKeys[mapprofit::kStepCount] = {"start", "bought", "end"};

double readAmount(const QSettings &ini, const QString &key, bool *ok)
{
    bool good = false;
    const double v = ini.value(key).toDouble(&good);
    if (!good || !std::isfinite(v) || v < 0) {
        *ok = false;
        return 0;
    }
    return v;
}

void writeSession(QSettings &ini, const Session &s)
{
    if (s.divineRate)
        ini.setValue(QStringLiteral("rate"), *s.divineRate);
    ini.setValue(QStringLiteral("rate_typed"), s.rateTyped);
    ini.setValue(QStringLiteral("maps"), s.maps);
    for (int i = 0; i < mapprofit::kStepCount; ++i) {
        const Checkpoint &p = s.points[size_t(i)];
        if (!p.recorded)
            continue;
        ini.beginGroup(QLatin1String(kStepKeys[i]));
        ini.setValue(QStringLiteral("chaos"), p.chaos);
        ini.setValue(QStringLiteral("divines"), p.divines);
        ini.setValue(QStringLiteral("at"), p.at.toUTC().toString(Qt::ISODateWithMs));
        ini.endGroup();
    }
}

Session readSession(QSettings &ini)
{
    Session s;
    bool ok = false;
    const double rate = ini.value(QStringLiteral("rate")).toDouble(&ok);
    if (ok && mapprofit::isValidRate(rate))
        s.divineRate = rate;
    s.rateTyped = s.divineRate && ini.value(QStringLiteral("rate_typed")).toBool();
    const int maps = ini.value(QStringLiteral("maps")).toInt(&ok);
    s.maps = ok && maps > 0 ? maps : 0;
    for (int i = 0; i < mapprofit::kStepCount; ++i) {
        ini.beginGroup(QLatin1String(kStepKeys[i]));
        if (ini.contains(QStringLiteral("at"))) {
            Checkpoint p;
            bool good = true;
            p.chaos = readAmount(ini, QStringLiteral("chaos"), &good);
            p.divines = readAmount(ini, QStringLiteral("divines"), &good);
            p.at = QDateTime::fromString(ini.value(QStringLiteral("at")).toString(), Qt::ISODateWithMs);
            // Divines without a rate can't be valued; still kept as typed.
            p.recorded = good && p.at.isValid();
            if (p.recorded)
                p.at = p.at.toUTC();
            s.points[size_t(i)] = p;
        }
        ini.endGroup();
    }
    // Steps go in order: drop anything recorded after a gap.
    for (int i = 1; i < mapprofit::kStepCount; ++i)
        if (!s.points[size_t(i - 1)].recorded)
            s.points[size_t(i)] = Checkpoint{};
    return s;
}
} // namespace

MapProfitStore::MapProfitStore(const QString &path, QObject *parent) : QObject(parent), m_path(path) {}

QString MapProfitStore::pathNextTo(const QString &clientConfigPath)
{
    return QFileInfo(clientConfigPath).absoluteDir().filePath(QStringLiteral("map_profit.ini"));
}

QString MapProfitStore::lastLeague() const
{
    QSettings ini(m_path, QSettings::IniFormat);
    return ini.value(QLatin1String(kLastLeague)).toString();
}

QString MapProfitStore::group() const
{
    return QStringLiteral("league.") + QString::fromLatin1(QUrl::toPercentEncoding(m_league));
}

void MapProfitStore::setLeague(const QString &league)
{
    if (league.isEmpty() || league == m_league)
        return;
    m_league = league;
    m_current = Session{};
    m_history.clear();
    QSettings ini(m_path, QSettings::IniFormat);
    ini.beginGroup(group());
    ini.beginGroup(QStringLiteral("current"));
    m_current = readSession(ini);
    ini.endGroup();
    const int n = ini.beginReadArray(QStringLiteral("history"));
    for (int i = 0; i < n && m_history.size() < kMaxHistory; ++i) {
        ini.setArrayIndex(i);
        const Session s = readSession(ini);
        if (s.isComplete())
            m_history << s;
    }
    ini.endArray();
    ini.endGroup();
    if (ini.value(QLatin1String(kLastLeague)).toString() != league) {
        QDir().mkpath(QFileInfo(m_path).absolutePath());
        ini.setValue(QLatin1String(kLastLeague), league);
        ini.sync(); // best effort; a read-only file only loses this hint
    }
    emit changed();
}

QString MapProfitStore::save(const Session &current, const QList<Session> &history)
{
    // Windows can briefly refuse to replace a file that was just written (a
    // virus scanner or the indexer has it open), so QSettings' atomic rename
    // fails now and then on quick successive saves. Try again a couple of
    // times before reporting it; a read-only file fails at once.
    QString error;
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (attempt > 0)
            QThread::msleep(40 * attempt);
        error = saveOnce(current, history);
        if (error.isEmpty() || error.contains(QLatin1String("read-only")))
            break;
    }
    return error;
}

QString MapProfitStore::saveOnce(const Session &current, const QList<Session> &history)
{
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSettings ini(m_path, QSettings::IniFormat);
    if (!ini.isWritable())
        return QStringLiteral("%1 is read-only, so nothing was saved.").arg(QDir::toNativeSeparators(m_path));
    ini.remove(group());
    ini.beginGroup(group());
    if (!current.isEmpty()) {
        ini.beginGroup(QStringLiteral("current"));
        writeSession(ini, current);
        ini.endGroup();
    }
    ini.beginWriteArray(QStringLiteral("history"), int(history.size()));
    for (int i = 0; i < history.size(); ++i) {
        ini.setArrayIndex(i);
        writeSession(ini, history.at(i));
    }
    ini.endArray();
    ini.endGroup();
    ini.setValue(QLatin1String(kLastLeague), m_league);
    ini.sync();
    if (ini.status() != QSettings::NoError)
        return QStringLiteral("%1 couldn't be written, so nothing was saved.").arg(QDir::toNativeSeparators(m_path));
    return {};
}

QString MapProfitStore::commit(const Session &current, const QList<Session> &history)
{
    const QString error = save(current, history);
    if (!error.isEmpty())
        return error;
    m_current = current;
    m_history = history;
    emit changed();
    return {};
}

QString MapProfitStore::record(Step step, double chaos, double divines, std::optional<double> offeredRate,
                               bool offeredTyped, const QDateTime &now)
{
    if (m_league.isEmpty())
        return QStringLiteral("No league yet. Wait for the backend to connect.");
    Session next = m_current;
    const QString why = mapprofit::record(next, step, chaos, divines, offeredRate, offeredTyped, now);
    if (!why.isEmpty())
        return why;
    return commit(next, m_history);
}

QString MapProfitStore::setMaps(int maps)
{
    if (m_league.isEmpty())
        return QStringLiteral("No league yet. Wait for the backend to connect.");
    maps = qMax(0, maps);
    if (maps == m_current.maps)
        return {};
    Session next = m_current;
    next.maps = maps;
    return commit(next, m_history);
}

QString MapProfitStore::finish()
{
    if (!m_current.isComplete())
        return QStringLiteral("Record the end first.");
    QList<Session> history = m_history;
    history.prepend(m_current);
    while (history.size() > kMaxHistory)
        history.removeLast();
    return commit(Session{}, history);
}

QString MapProfitStore::discard()
{
    if (m_current.isEmpty())
        return {};
    return commit(Session{}, m_history);
}

QString MapProfitStore::removeHistory(int index)
{
    if (index < 0 || index >= m_history.size())
        return QStringLiteral("Select a saved session first.");
    QList<Session> history = m_history;
    history.removeAt(index);
    return commit(m_current, history);
}

} // namespace qs
