#pragma once
// Map profit tracker math and wording (F11; REQUIREMENTS SES-3). Pure: no
// widgets, no files, no clock. The player types the chaos and divines they
// hold at three checkpoints; nothing is read from the game.
//
//   1. Start:        before buying maps.
//   2. After buying: maps (and anything else for the run) bought.
//   3. End:          all maps run and the loot sold.
//
// A checkpoint's value is chaos + divines x the session's divine rate (chaos
// per divine). The rate is taken from the dashboard's rates (or typed by the
// player) at the first checkpoint recorded while one is available, and then
// kept with the session, so later rate updates never rewrite it.
//
//   investment      = start - after buying
//   net profit      = end - start
//   profit per map  = net profit / maps            (maps > 0)
//   profit per hour = net profit / hours(after buying -> end)   (> 0 s)
//
// Anything that can't be worked out yet is nullopt, never a division by zero.

#include <QDateTime>
#include <QString>

#include <array>
#include <optional>

namespace qs::mapprofit {

enum class Step { Start = 0, Bought = 1, End = 2 };
constexpr int kStepCount = 3;

struct Checkpoint {
    bool recorded = false;
    double chaos = 0;
    double divines = 0;
    QDateTime at; // UTC, when "Record" was pressed
};

struct Session {
    std::optional<double> divineRate; // chaos per divine; kept once set
    bool rateTyped = false;           // typed by the player, not from poe.ninja
    std::array<Checkpoint, kStepCount> points;
    int maps = 0; // 0 = not entered yet

    const Checkpoint &point(Step s) const { return points[size_t(s)]; }
    Checkpoint &point(Step s) { return points[size_t(s)]; }
    bool isEmpty() const; // nothing recorded and no maps typed
    bool isComplete() const { return point(Step::End).recorded; }
};

struct Summary {
    std::optional<double> startValue;
    std::optional<double> boughtValue;
    std::optional<double> endValue;
    std::optional<double> investment;
    std::optional<double> profit;
    std::optional<double> perMap;
    std::optional<double> perHour;
    std::optional<qint64> seconds; // after buying -> end
};

// A usable rate: finite and above zero.
bool isValidRate(double rate);
// Chaos + divines x rate; nullopt if not recorded, or divines held but no rate.
std::optional<double> valueOf(const Checkpoint &point, std::optional<double> rate);
Summary summarize(const Session &session);

// Steps go in order. A step can be recorded (again) only while the one after
// it isn't: Start until After buying is recorded; After buying once Start is
// and until End is; End once After buying is.
bool canRecord(const Session &session, Step step);

// Records a checkpoint at `now`. offeredRate is the rate available right now
// (typed, else the dashboard's; nullopt if none); it is kept with the session
// if the session has no rate yet. Returns an empty string on success, else a
// plain reason and leaves the session unchanged.
QString record(Session &session, Step step, double chaos, double divines, std::optional<double> offeredRate,
               bool offeredTyped, const QDateTime &now);

// "150", "150.5", "1,234", " 98 c " -> the rate; nullopt for anything else
// (empty, zero, negative, not a number).
std::optional<double> parseRate(const QString &text);

// ---- Wording ----
QString stepTitle(Step step);       // "1. Start"
QString stepHint(Step step);        // "before buying maps"
QString chaosAmount(double chaos);  // "1,234 c", "4.5 c"
QString signedChaos(double chaos);  // "+50 c", "−20 c" (true minus), "0 c"
QString holdingText(const Checkpoint &point); // "400 c + 1 div"
QString rateText(double rate);      // "150 c per divine"
// What the results area says under the numbers: the time span, or what is
// still missing ("Record the end to see the profit.").
QString statusLine(const Session &session, const Summary &summary);

} // namespace qs::mapprofit
