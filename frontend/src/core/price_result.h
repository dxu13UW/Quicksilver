#pragma once
// The price-check payloads (PROTOCOL "Price check", final for v1) as plain
// structs, plus the wording the overlay and the history show for them. No
// widgets, no state: parsed and formatted here so it's unit-tested in one place.
//
// Parsing is lenient, as PROTOCOL asks: unknown fields are ignored, a missing
// or mistyped optional field becomes "not set", and an unknown `status` is
// treated like `unsupported`.

#include <QDateTime>
#include <QJsonObject>
#include <QString>
#include <QUrl>

#include <optional>

namespace qs::price {

struct ItemSummary {
    QString name;
    QString baseType;
    QString rarity;    // "normal", "magic", "rare", "unique", "currency", "gem", "divination_card", "other"
    QString itemClass; // "Rings"
    std::optional<int> itemLevel;
    bool corrupted = false;
    std::optional<int> links;
    std::optional<int> stackSize;
    std::optional<int> gemLevel;
    std::optional<int> gemQuality;
    std::optional<int> mapTier;
    QString variant;

    static std::optional<ItemSummary> fromJson(const QJsonValue &value);
};

struct Value {
    double chaos = 0;
    double divine = 0;
    static std::optional<Value> fromJson(const QJsonValue &value);
};

enum class Status { Priced, NoMatches, TradeLink, NotAnItem, Unsupported };

// price.display: the one currency to show (PROTOCOL, decided 2026-11-23).
// Both = no (or an unknown) `display`, i.e. an older backend: chaos and divine.
enum class Display { Both, Chaos, Divine };

// price.result `match` (PROTOCOL, added 2026-11-24): how close the listings
// behind a trade price are to the item. Floor = the strict search found too
// few, so the price comes from weaker items and the item is likely worth more.
// Close = "close", null, missing or unknown: shown as before.
enum class Match { Close, Floor };

// price.result `strong_base` (PROTOCOL, added 2026-11-26): the item is a
// strong crafting base at a high enough item level. Optional: missing, null
// or malformed (not an object, no non-empty string `base_type`) = not set.
struct StrongBase {
    QString baseType;               // "Leviathan Gauntlets"
    std::optional<int> minItemLevel; // 85
    QString note;                   // "Highest pure Armour"; may be empty

    static std::optional<StrongBase> fromJson(const QJsonValue &value);
};

struct Result {
    Status status = Status::Unsupported;
    QString rawStatus; // as sent (for the log)
    QString league;
    std::optional<ItemSummary> item;
    QString source; // "poe_ninja", "trade_api" or empty
    std::optional<Value> median;
    std::optional<Value> low;
    std::optional<Value> high;
    std::optional<Value> stackTotal;
    Display display = Display::Both;
    QString confidence; // "high", "medium", "low" or empty
    std::optional<qint64> listingCount;
    QDateTime fetchedAt; // invalid when not sent
    bool stale = false;
    Match match = Match::Close;
    std::optional<StrongBase> strongBase;
    QUrl tradeUrl;       // only set when it's a pathofexile.com trade link (see safeTradeUrl)
    bool canCheckLive = false;
    QString reason;
    QString message;

    static Result fromJson(const QJsonObject &payload);
};

struct Pending {
    QString reason; // "rate_limited"; others shown as a generic wait
    std::optional<double> waitS;
    std::optional<int> position;
    QString league;
    std::optional<ItemSummary> item;

    static Pending fromJson(const QJsonObject &payload);
};

// `trade_url` only if it is an https link on www.pathofexile.com/trade/,
// so a click can never open anything else. Otherwise an empty QUrl.
QUrl safeTradeUrl(const QJsonValue &value);

// ---- Wording (one place; tests pin it) ----

// Name line: the item name, or its base type when there is no name
// ("Unnamed item" if neither).
QString itemTitle(const ItemSummary &item);
// Second line: base type (when different from the name), rarity, and the
// facts that change the price: "Two-Stone Ring · Rare · item level 84 · 6 links
// · corrupted". Empty parts are left out.
QString itemDetails(const ItemSummary &item);
// "Unique", "Divination card", ... (empty for an empty id).
QString rarityName(const QString &rarity);

// A chaos amount without trailing zeros: "9,120", "20", "9.5", "0.25".
QString chaosAmount(double chaos);
// "9,120 c" / "43.8 div" (per unit; divine with 4 significant digits).
QString chaosText(double chaos);
QString divineText(double divine);
// A divine amount when divine is THE currency shown: up to 2 decimals,
// trailing zeros trimmed, thousands grouped ("3", "43.8", "1,234.57"); values
// that would round to 0 keep their significant digits ("0.0046").
QString divineAmount(double divine);
// One value in the result's display currency: "9,120 c", "43.8 div", or both
// "9,120 c  ·  43.8 div" (Display::Both).
QString valueText(const Value &v, Display display);
// Main estimate line: both currencies (older backends).
QString estimateText(const Value &v);
// Main estimate line for a result: the median in its display currency, as a
// floor for a floor match ("≥ 40 c").
QString estimateText(const Result &r);
// "Range 80 – 140 c" / "Range 2 – 5 div" (chaos for Display::Both), or empty
// when low/high are missing.
QString rangeText(const Result &r);
// The same without the word: "80 – 140 c", or empty.
QString rangeValuesText(const Result &r);
// A priced result whose price is a floor (match "floor").
bool isFloor(const Result &r);
// The floor explanation: "No close matches listed. Weaker similar items sell
// for 15 – 250 c, so this is likely worth more." (range left out if missing).
QString floorNoteText(const Result &r);
// The strong-base line: "Strong base type! Highest pure Armour · ilvl 85+"
// (parts left out when missing: "Strong base type! ilvl 85+"), or empty when
// the result has no strong_base or no item (PROTOCOL: shown alongside the
// price, for every status that has an item).
QString strongBaseText(const Result &r);
// "Whole stack of 20: 58.7 c" in the display currency (both for
// Display::Both), or empty.
QString stackText(const Result &r);

// "poe.ninja", "trade site listings", or the id itself.
QString sourceText(const QString &source);
// "High confidence" / "Medium confidence" / "Low confidence", or empty.
QString confidenceText(const QString &confidence);
// "312 listings" / "1 listing", or empty.
QString listingText(std::optional<qint64> count);
// For a floor: "12 weaker listings" / "1 weaker listing", or empty.
QString weakerListingText(std::optional<qint64> count);
// "data from 14 min ago" relative to now; empty when fetchedAt is invalid.
QString ageText(const QDateTime &fetchedAt, const QDateTime &now);

// Plain explanation for a trade_link `reason`.
QString tradeLinkReasonText(const QString &reason);
// The waiting line (PC-6): "Queued behind the trade site's rate limit, ~9 s"
// plus " (2nd in line)" when the position is known.
QString pendingText(const Pending &p);
// Short title + sentence for an `error` reply (by code, never by message),
// including the client's own "disconnected" / "not_connected".
struct ErrorText {
    QString title;
    QString body;
};
ErrorText errorText(const QString &code, const QString &message);

// One-word-ish label for a status, for the history list.
QString statusLabel(Status status);

} // namespace qs::price
