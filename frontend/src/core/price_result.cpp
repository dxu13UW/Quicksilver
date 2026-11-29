#include "core/price_result.h"

#include "core/dashboard_format.h"

#include <QJsonValue>
#include <QLocale>
#include <QStringList>

#include <cmath>

namespace qs::price {

namespace {
const QString kSep = QStringLiteral(" · ");

QString str(const QJsonObject &o, const char *key)
{
    const QJsonValue v = o.value(QLatin1String(key));
    return v.isString() ? v.toString() : QString();
}

// fmt::chaos without trailing zeros: "20", "9.5", "0.25", "9,120".
QString chaosNumber(double v)
{
    QString s = fmt::chaos(v);
    if (s.contains(QLatin1Char('.'))) {
        while (s.endsWith(QLatin1Char('0')))
            s.chop(1);
        if (s.endsWith(QLatin1Char('.')))
            s.chop(1);
    }
    return s;
}

std::optional<int> optInt(const QJsonObject &o, const char *key)
{
    const auto d = fmt::optionalNumber(o.value(QLatin1String(key)));
    if (!d)
        return std::nullopt;
    return int(std::lround(*d));
}
} // namespace

std::optional<ItemSummary> ItemSummary::fromJson(const QJsonValue &value)
{
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject o = value.toObject();
    ItemSummary s;
    s.name = str(o, "name");
    s.baseType = str(o, "base_type");
    s.rarity = str(o, "rarity");
    s.itemClass = str(o, "item_class");
    s.itemLevel = optInt(o, "item_level");
    s.corrupted = o.value(QLatin1String("corrupted")).toBool(false);
    s.links = optInt(o, "links");
    s.stackSize = optInt(o, "stack_size");
    s.gemLevel = optInt(o, "gem_level");
    s.gemQuality = optInt(o, "gem_quality");
    s.mapTier = optInt(o, "map_tier");
    s.variant = str(o, "variant");
    return s;
}

std::optional<Value> Value::fromJson(const QJsonValue &value)
{
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject o = value.toObject();
    const auto c = fmt::optionalNumber(o.value(QLatin1String("chaos")));
    if (!c)
        return std::nullopt;
    const auto d = fmt::optionalNumber(o.value(QLatin1String("divine")));
    return Value{*c, d.value_or(0)};
}

std::optional<StrongBase> StrongBase::fromJson(const QJsonValue &value)
{
    if (!value.isObject())
        return std::nullopt; // missing, null or not an object
    const QJsonObject o = value.toObject();
    StrongBase b;
    b.baseType = str(o, "base_type").trimmed();
    if (b.baseType.isEmpty())
        return std::nullopt; // malformed: never an error, just not shown
    // An item level is 1..100; anything else is left out (the line still shows).
    if (const auto lvl = fmt::optionalNumber(o.value(QLatin1String("min_item_level")));
        lvl && *lvl >= 1 && *lvl <= 100)
        b.minItemLevel = int(std::lround(*lvl));
    b.note = str(o, "note").simplified();
    return b;
}

QUrl safeTradeUrl(const QJsonValue &value)
{
    if (!value.isString())
        return {};
    const QUrl url(value.toString(), QUrl::StrictMode);
    if (!url.isValid() || url.scheme() != QLatin1String("https")
        || url.host().compare(QLatin1String("www.pathofexile.com"), Qt::CaseInsensitive) != 0
        || !url.path().startsWith(QLatin1String("/trade/")) || !url.userInfo().isEmpty() || url.port() != -1)
        return {};
    return url;
}

Result Result::fromJson(const QJsonObject &p)
{
    Result r;
    r.rawStatus = str(p, "status");
    if (r.rawStatus == QLatin1String("priced"))
        r.status = Status::Priced;
    else if (r.rawStatus == QLatin1String("no_matches"))
        r.status = Status::NoMatches;
    else if (r.rawStatus == QLatin1String("trade_link"))
        r.status = Status::TradeLink;
    else if (r.rawStatus == QLatin1String("not_an_item"))
        r.status = Status::NotAnItem;
    else
        r.status = Status::Unsupported; // includes unknown statuses (PROTOCOL)
    r.league = str(p, "league");
    r.item = ItemSummary::fromJson(p.value(QLatin1String("item")));
    r.source = str(p, "source");
    const QJsonObject pr = p.value(QLatin1String("price")).toObject();
    r.median = Value::fromJson(pr.value(QLatin1String("median")));
    r.low = Value::fromJson(pr.value(QLatin1String("low")));
    r.high = Value::fromJson(pr.value(QLatin1String("high")));
    r.stackTotal = Value::fromJson(pr.value(QLatin1String("stack_total")));
    const QString display = pr.value(QLatin1String("display")).toString();
    if (display == QLatin1String("chaos"))
        r.display = Display::Chaos;
    else if (display == QLatin1String("divine"))
        r.display = Display::Divine;
    else
        r.display = Display::Both; // missing or unknown: show both, as before
    r.confidence = str(p, "confidence");
    if (const auto n = fmt::optionalNumber(p.value(QLatin1String("listing_count"))))
        r.listingCount = qint64(std::llround(*n));
    r.fetchedAt = fmt::parseTimestamp(p.value(QLatin1String("fetched_at")));
    r.stale = p.value(QLatin1String("stale")).toBool(false);
    // Anything but "floor" (close, null, missing, unknown) shows as before.
    r.match = str(p, "match") == QLatin1String("floor") ? Match::Floor : Match::Close;
    r.strongBase = StrongBase::fromJson(p.value(QLatin1String("strong_base")));
    r.tradeUrl = safeTradeUrl(p.value(QLatin1String("trade_url")));
    r.canCheckLive = p.value(QLatin1String("can_check_live")).toBool(false);
    r.reason = str(p, "reason");
    r.message = str(p, "message");
    return r;
}

Pending Pending::fromJson(const QJsonObject &p)
{
    Pending out;
    out.reason = str(p, "reason");
    out.waitS = fmt::optionalNumber(p.value(QLatin1String("wait_s")));
    out.position = optInt(p, "position");
    out.league = str(p, "league");
    out.item = ItemSummary::fromJson(p.value(QLatin1String("item")));
    return out;
}

QString rarityName(const QString &rarity)
{
    if (rarity.isEmpty())
        return {};
    if (rarity == QLatin1String("divination_card"))
        return QStringLiteral("Divination card");
    QString s = rarity;
    s.replace(QLatin1Char('_'), QLatin1Char(' '));
    s[0] = s[0].toUpper();
    return s;
}

QString itemTitle(const ItemSummary &item)
{
    if (!item.name.isEmpty())
        return item.name;
    if (!item.baseType.isEmpty())
        return item.baseType;
    return QStringLiteral("Unnamed item");
}

QString itemDetails(const ItemSummary &item)
{
    QStringList parts;
    if (!item.baseType.isEmpty() && item.baseType != itemTitle(item))
        parts << item.baseType;
    if (!item.rarity.isEmpty())
        parts << rarityName(item.rarity);
    else if (!item.itemClass.isEmpty())
        parts << item.itemClass;
    if (!item.variant.isEmpty())
        parts << item.variant;
    if (item.mapTier)
        parts << QStringLiteral("tier %1").arg(*item.mapTier);
    if (item.gemLevel)
        parts << QStringLiteral("level %1").arg(*item.gemLevel);
    if (item.gemQuality && *item.gemQuality > 0)
        parts << QStringLiteral("%1% quality").arg(*item.gemQuality);
    if (item.itemLevel && !item.gemLevel && !item.mapTier && (item.rarity == QLatin1String("rare")
                                                             || item.rarity == QLatin1String("magic")
                                                             || item.rarity == QLatin1String("normal")))
        parts << QStringLiteral("item level %1").arg(*item.itemLevel);
    if (item.links && *item.links >= 5)
        parts << QStringLiteral("%1 links").arg(*item.links);
    if (item.stackSize && *item.stackSize > 1)
        parts << QStringLiteral("stack of %1").arg(*item.stackSize);
    if (item.corrupted)
        parts << QStringLiteral("corrupted");
    return parts.join(kSep);
}

QString chaosText(double chaos) { return chaosNumber(chaos) + QStringLiteral(" c"); }
QString divineText(double divine) { return fmt::divine(divine) + QStringLiteral(" div"); }

QString divineAmount(double divine)
{
    if (divine != 0 && std::fabs(divine) < 0.005)
        return fmt::divine(divine); // would round to 0 with 2 decimals
    QString s = QLocale(QLocale::English, QLocale::UnitedStates).toString(divine, 'f', 2);
    while (s.endsWith(QLatin1Char('0')))
        s.chop(1);
    if (s.endsWith(QLatin1Char('.')))
        s.chop(1);
    return s;
}

QString valueText(const Value &v, Display display)
{
    switch (display) {
    case Display::Chaos: return chaosText(v.chaos);
    case Display::Divine: return divineAmount(v.divine) + QStringLiteral(" div");
    case Display::Both: break;
    }
    return chaosText(v.chaos) + QStringLiteral("  ·  ") + divineText(v.divine);
}

QString estimateText(const Value &v) { return valueText(v, Display::Both); }

bool isFloor(const Result &r) { return r.status == Status::Priced && r.match == Match::Floor; }

QString estimateText(const Result &r)
{
    if (!r.median)
        return {};
    const QString value = valueText(*r.median, r.display);
    return isFloor(r) ? QStringLiteral("≥ ") + value : value;
}

QString rangeValuesText(const Result &r)
{
    if (!r.low || !r.high)
        return {};
    if (r.display == Display::Divine)
        return QStringLiteral("%1 – %2 div").arg(divineAmount(r.low->divine), divineAmount(r.high->divine));
    return QStringLiteral("%1 – %2 c").arg(chaosNumber(r.low->chaos), chaosNumber(r.high->chaos));
}

QString rangeText(const Result &r)
{
    const QString values = rangeValuesText(r);
    return values.isEmpty() ? QString() : QStringLiteral("Range ") + values;
}

QString floorNoteText(const Result &r)
{
    const QString range = rangeValuesText(r);
    if (range.isEmpty())
        return QStringLiteral("No close matches listed. This price comes from weaker similar items, so this is "
                              "likely worth more.");
    return QStringLiteral("No close matches listed. Weaker similar items sell for %1, so this is likely worth more.")
        .arg(range);
}

QString strongBaseText(const Result &r)
{
    if (!r.strongBase || !r.item || r.status == Status::NotAnItem)
        return {};
    QStringList parts;
    if (!r.strongBase->note.isEmpty())
        parts << r.strongBase->note;
    if (r.strongBase->minItemLevel)
        parts << QStringLiteral("ilvl %1+").arg(*r.strongBase->minItemLevel);
    QString s = QStringLiteral("Strong base type!");
    if (!parts.isEmpty())
        s += QLatin1Char(' ') + parts.join(kSep);
    return s;
}

QString stackText(const Result &r)
{
    if (!r.stackTotal || !r.item || !r.item->stackSize || *r.item->stackSize <= 1)
        return {};
    const QString value = r.display == Display::Both
                              ? chaosText(r.stackTotal->chaos) + QStringLiteral(" · ") + divineText(r.stackTotal->divine)
                              : valueText(*r.stackTotal, r.display);
    return QStringLiteral("Whole stack of %1: %2").arg(*r.item->stackSize).arg(value);
}

QString sourceText(const QString &source)
{
    if (source == QLatin1String("poe_ninja"))
        return QStringLiteral("poe.ninja");
    if (source == QLatin1String("trade_api"))
        return QStringLiteral("trade site listings");
    return source;
}

QString confidenceText(const QString &confidence)
{
    if (confidence == QLatin1String("high"))
        return QStringLiteral("High confidence");
    if (confidence == QLatin1String("medium"))
        return QStringLiteral("Medium confidence");
    if (confidence == QLatin1String("low"))
        return QStringLiteral("Low confidence");
    return {};
}

QString listingText(std::optional<qint64> count)
{
    if (!count)
        return {};
    if (*count == 1)
        return QStringLiteral("1 listing");
    return QStringLiteral("%1 listings").arg(QLocale(QLocale::English, QLocale::UnitedStates).toString(*count));
}

QString weakerListingText(std::optional<qint64> count)
{
    if (!count)
        return {};
    if (*count == 1)
        return QStringLiteral("1 weaker listing");
    return QStringLiteral("%1 weaker listings").arg(QLocale(QLocale::English, QLocale::UnitedStates).toString(*count));
}

QString ageText(const QDateTime &fetchedAt, const QDateTime &now)
{
    if (!fetchedAt.isValid())
        return {};
    return QStringLiteral("data from ") + fmt::ago(fetchedAt.secsTo(now));
}

QString tradeLinkReasonText(const QString &reason)
{
    if (reason == QLatin1String("trade_api_disabled"))
        return QStringLiteral("In-app trade searches are switched off, so there's no price here. "
                              "The trade site can still search for it.");
    if (reason == QLatin1String("trade_api_unavailable"))
        return QStringLiteral("The trade site can't be searched from the app right now. "
                              "You can still search it in your browser.");
    return QStringLiteral("No in-app price for this item. The trade site can search for it.");
}

QString pendingText(const Pending &p)
{
    QString s;
    if (p.reason == QLatin1String("rate_limited")) {
        s = QStringLiteral("Queued behind the trade site's rate limit");
        if (p.waitS)
            s += QStringLiteral(", ~%1 s").arg(qMax<qint64>(1, qint64(std::ceil(*p.waitS))));
    } else {
        s = QStringLiteral("Waiting for the trade site");
        if (p.waitS)
            s += QStringLiteral(", ~%1 s").arg(qMax<qint64>(1, qint64(std::ceil(*p.waitS))));
    }
    if (p.position)
        s += QStringLiteral(" (number %1 in the queue)").arg(*p.position);
    return s;
}

ErrorText errorText(const QString &code, const QString &message)
{
    if (code == QLatin1String("not_connected"))
        return {QStringLiteral("Backend not connected"),
                QStringLiteral("Quicksilver's backend isn't running. Check the command center, then press the hotkey "
                               "again.")};
    if (code == QLatin1String("disconnected"))
        return {QStringLiteral("Backend not connected"),
                QStringLiteral("The connection to the backend dropped before the price arrived. Press the hotkey "
                               "again once it's back.")};
    if (code == QLatin1String("upstream_unavailable"))
        return {QStringLiteral("No price data"),
                QStringLiteral("The price source can't be reached and nothing is saved for this item yet.")};
    if (code == QLatin1String("internal"))
        return {QStringLiteral("Price check failed"),
                QStringLiteral("Something went wrong in the backend. Its log has the details.")};
    if (code == QLatin1String("bad_request"))
        return {QStringLiteral("Price check failed"), QStringLiteral("The backend couldn't read this request.")};
    return {QStringLiteral("Price check failed"),
            message.isEmpty() ? QStringLiteral("The backend answered with an error (%1).").arg(code) : message};
}

QString chaosAmount(double chaos) { return chaosNumber(chaos); }

QString statusLabel(Status status)
{
    switch (status) {
    case Status::Priced: return QStringLiteral("Priced");
    case Status::NoMatches: return QStringLiteral("No listings");
    case Status::TradeLink: return QStringLiteral("Trade site link");
    case Status::NotAnItem: return QStringLiteral("Not an item");
    case Status::Unsupported: return QStringLiteral("Not supported");
    }
    return {};
}

} // namespace qs::price
