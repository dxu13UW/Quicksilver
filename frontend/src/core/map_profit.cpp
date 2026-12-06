#include "core/map_profit.h"

#include "core/dashboard_format.h"

#include <QRegularExpression>

#include <cmath>

namespace qs::mapprofit {

namespace {
// fmt::chaos without trailing zeros: "5", "4.5", "1,234".
QString number(double v)
{
    QString s = fmt::chaos(v);
    if (s.contains(QLatin1Char('.'))) {
        while (s.endsWith(QLatin1Char('0')))
            s.chop(1);
        if (s.endsWith(QLatin1Char('.')))
            s.chop(1);
    }
    if (s == QLatin1String("-0"))
        s = QStringLiteral("0");
    return s;
}
} // namespace

bool Session::isEmpty() const
{
    for (const Checkpoint &p : points)
        if (p.recorded)
            return false;
    return maps <= 0;
}

bool isValidRate(double rate) { return std::isfinite(rate) && rate > 0; }

std::optional<double> valueOf(const Checkpoint &point, std::optional<double> rate)
{
    if (!point.recorded)
        return std::nullopt;
    if (point.divines == 0)
        return point.chaos;
    if (!rate || !isValidRate(*rate))
        return std::nullopt;
    return point.chaos + point.divines * *rate;
}

Summary summarize(const Session &s)
{
    Summary out;
    out.startValue = valueOf(s.point(Step::Start), s.divineRate);
    out.boughtValue = valueOf(s.point(Step::Bought), s.divineRate);
    out.endValue = valueOf(s.point(Step::End), s.divineRate);
    if (out.startValue && out.boughtValue)
        out.investment = *out.startValue - *out.boughtValue;
    if (out.startValue && out.endValue)
        out.profit = *out.endValue - *out.startValue;
    if (out.profit && s.maps > 0)
        out.perMap = *out.profit / s.maps;
    const Checkpoint &bought = s.point(Step::Bought);
    const Checkpoint &end = s.point(Step::End);
    if (bought.recorded && end.recorded && bought.at.isValid() && end.at.isValid()) {
        const qint64 secs = bought.at.secsTo(end.at);
        if (secs >= 0)
            out.seconds = secs;
        if (out.profit && secs > 0)
            out.perHour = *out.profit * 3600.0 / double(secs);
    }
    return out;
}

bool canRecord(const Session &s, Step step)
{
    switch (step) {
    case Step::Start: return !s.point(Step::Bought).recorded;
    case Step::Bought: return s.point(Step::Start).recorded && !s.point(Step::End).recorded;
    case Step::End: return s.point(Step::Bought).recorded;
    }
    return false;
}

QString record(Session &s, Step step, double chaos, double divines, std::optional<double> offeredRate,
               bool offeredTyped, const QDateTime &now)
{
    if (!canRecord(s, step)) {
        switch (step) {
        case Step::Start: return QStringLiteral("The start can't change once maps are bought. Discard the session to begin again.");
        case Step::Bought:
            return s.point(Step::Start).recorded
                       ? QStringLiteral("\"After buying\" can't change once the end is recorded.")
                       : QStringLiteral("Record the start first.");
        case Step::End: return QStringLiteral("Record \"after buying\" first.");
        }
    }
    if (!std::isfinite(chaos) || !std::isfinite(divines) || chaos < 0 || divines < 0)
        return QStringLiteral("Amounts can't be negative.");
    if (offeredRate && !isValidRate(*offeredRate))
        offeredRate.reset();
    const bool needRate = divines > 0 && !s.divineRate;
    if (needRate && !offeredRate)
        return QStringLiteral("There is no divine rate yet, so divines can't be counted. Type the chaos value of one "
                              "divine in the rate box, then record again.");
    if (!s.divineRate && offeredRate) {
        s.divineRate = offeredRate;
        s.rateTyped = offeredTyped;
    }
    Checkpoint &p = s.point(step);
    p.recorded = true;
    p.chaos = chaos;
    p.divines = divines;
    p.at = now.toUTC();
    return {};
}

std::optional<double> parseRate(const QString &text)
{
    QString t = text.trimmed();
    if (t.endsWith(QLatin1Char('c'), Qt::CaseInsensitive))
        t.chop(1);
    t = t.trimmed();
    t.remove(QLatin1Char(','));
    static const QRegularExpression re(QStringLiteral("^\\d+(\\.\\d+)?$"));
    if (!re.match(t).hasMatch())
        return std::nullopt;
    bool ok = false;
    const double v = t.toDouble(&ok);
    if (!ok || !isValidRate(v))
        return std::nullopt;
    return v;
}

QString stepTitle(Step step)
{
    switch (step) {
    case Step::Start: return QStringLiteral("1. Start");
    case Step::Bought: return QStringLiteral("2. After buying");
    case Step::End: return QStringLiteral("3. End");
    }
    return {};
}

QString stepHint(Step step)
{
    switch (step) {
    case Step::Start: return QStringLiteral("before buying maps");
    case Step::Bought: return QStringLiteral("maps and supplies bought");
    case Step::End: return QStringLiteral("maps run, loot sold");
    }
    return {};
}

QString chaosAmount(double chaos) { return number(chaos) + QStringLiteral(" c"); }

QString signedChaos(double chaos)
{
    const QString num = number(std::fabs(chaos));
    // What prints as zero is zero, so there is no "+0 c" / "−0 c".
    if (num == QLatin1String("0"))
        return QStringLiteral("0 c");
    return (chaos > 0 ? QStringLiteral("+") : QStringLiteral("−")) + num + QStringLiteral(" c");
}

QString holdingText(const Checkpoint &p)
{
    if (p.divines == 0)
        return chaosAmount(p.chaos);
    return QStringLiteral("%1 + %2 div").arg(chaosAmount(p.chaos), fmt::divine(p.divines));
}

QString rateText(double rate) { return QStringLiteral("%1 c per divine").arg(number(rate)); }

QString statusLine(const Session &s, const Summary &sum)
{
    const bool start = s.point(Step::Start).recorded;
    const bool bought = s.point(Step::Bought).recorded;
    const bool end = s.point(Step::End).recorded;
    if (!start)
        return QStringLiteral("Record the start before you buy maps.");
    if (!bought)
        return QStringLiteral("Buy your maps, then record what you hold.");
    if (!end)
        return QStringLiteral("Run the maps and sell the loot, then record the end.");
    QStringList parts;
    if (sum.seconds)
        parts << QStringLiteral("%1 from buying to the end").arg(fmt::duration(*sum.seconds));
    if (!sum.profit)
        parts << QStringLiteral("divines can't be counted without a divine rate");
    else if (sum.seconds && *sum.seconds == 0)
        parts << QStringLiteral("no time passed, so there is no hourly figure");
    if (s.maps <= 0)
        parts << QStringLiteral("enter the number of maps to see profit per map");
    QString line = parts.join(QStringLiteral(" · "));
    if (!line.isEmpty())
        line[0] = line[0].toUpper();
    return line.isEmpty() ? line : line + QLatin1Char('.');
}

} // namespace qs::mapprofit
