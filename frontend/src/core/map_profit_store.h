#pragma once
// Map profit sessions on disk (F11; REQUIREMENTS SES-3), per league. An INI
// file read and written with QSettings, like client.ini, in the same folder:
//   %APPDATA%\Quicksilver\map_profit.ini   (next to QUICKSILVER_CLIENT_CONFIG
//                                           when that is set)
//   [General]
//   last_league=Covens                 shown before the backend names a league
//   [league.Covens]                    league id, percent-encoded
//   current\rate=150                   the session in progress (absent if none)
//   current\rate_typed=false
//   current\maps=10
//   current\start\chaos=500 / divines=0 / at=2026-12-05T14:02:00.000Z
//   current\bought\...  current\end\...
//   history\1\...  history\size=N      finished sessions, newest first
//
// Every change is saved first; only when the save works does the state change
// and changed() fire. A refusal or a write error returns a plain message and
// changes nothing. A session in progress survives a restart. Unreadable
// values are read leniently (a checkpoint with a bad time counts as not
// recorded). At most kMaxHistory finished sessions per league are kept.

#include "core/map_profit.h"

#include <QList>
#include <QObject>
#include <QString>

#include <optional>

class QSettings;

namespace qs {

class MapProfitStore : public QObject {
    Q_OBJECT
public:
    static constexpr int kMaxHistory = 500;

    explicit MapProfitStore(const QString &path, QObject *parent = nullptr);

    // map_profit.ini in the folder of clientConfigPath.
    static QString pathNextTo(const QString &clientConfigPath);

    QString path() const { return m_path; }
    // The league whose sessions are shown; empty until set. Loads that
    // league's session in progress and history, and remembers it as
    // lastLeague().
    QString league() const { return m_league; }
    QString lastLeague() const;
    void setLeague(const QString &league);

    const mapprofit::Session &current() const { return m_current; }
    const QList<mapprofit::Session> &history() const { return m_history; } // newest first

    // See mapprofit::record. Also refused when no league is set.
    QString record(mapprofit::Step step, double chaos, double divines, std::optional<double> offeredRate,
                   bool offeredTyped, const QDateTime &now);
    QString setMaps(int maps);
    // Moves a finished session (End recorded) to the top of the history.
    QString finish();
    // Drops the session in progress.
    QString discard();
    QString removeHistory(int index);

signals:
    void changed();

private:
    QString save(const mapprofit::Session &current, const QList<mapprofit::Session> &history);
    QString saveOnce(const mapprofit::Session &current, const QList<mapprofit::Session> &history);
    QString commit(const mapprofit::Session &current, const QList<mapprofit::Session> &history);
    QString group() const;

    QString m_path;
    QString m_league;
    mapprofit::Session m_current;
    QList<mapprofit::Session> m_history;
};

} // namespace qs
