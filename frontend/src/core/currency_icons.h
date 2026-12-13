#pragma once
// Currency icons (Stretch "Currency icons"; PROTOCOL `icons.update`).
//
// - CurrencyIcons: the registry. attach(client) listens for the
//   `icons.update` push (only sent to clients subscribed to rates; receiving
//   it at any other time is harmless). Each push carries the FULL list and
//   replaces the previous one. Entries are looked up by `id` or display
//   `name`, case-insensitively. The image is read from the local `path` the
//   backend names, lazily on first use, and never from anywhere else: no
//   network access (CLAUDE.md rule 1), so relative and UNC paths are refused.
//   A missing or unreadable file means "no icon". changed() tells open views
//   to repaint.
// - currency::split(): finds the currency units in UI text ("145.7 c",
//   "3 div", "1 divine = 200 chaos", "c per divine") so a view can draw an
//   icon in place of the unit. Without an icon the text stays as it is.
//
// No widgets: QImage only (works without a QGuiApplication); the views turn
// images into pixmaps.

#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

namespace qs {

class ProtocolClient;

// Item-model role: QStringList of registry keys (id, name, ...) for an icon
// drawn before the cell's text. Models set it where a cell names a currency.
inline constexpr int kCurrencyKeysRole = Qt::UserRole + 50;

struct CurrencyIcon {
    QString id;
    QString name;
    QString path;
};

class CurrencyIcons : public QObject {
    Q_OBJECT
public:
    static constexpr qint64 kMaxFileBytes = 1 << 20; // an icon is a few kB

    explicit CurrencyIcons(QObject *parent = nullptr);

    void attach(ProtocolClient *client);

    // The `icons.update` payload; nullopt without an "icons" array. Entries
    // without a path or without both id and name are skipped; unknown
    // fields are ignored.
    static std::optional<QVector<CurrencyIcon>> parse(const QJsonObject &payload);
    // An absolute local path (drive letter or root), not UNC or a URL.
    static bool isLocalPath(const QString &path);

    // Applies an `icons.update` payload (malformed: ignored, keeps the list).
    void apply(const QJsonObject &payload);
    // Replaces the whole list and emits changed().
    void setIcons(const QVector<CurrencyIcon> &icons);

    int entryCount() const { return int(m_entries.size()); }
    int generation() const { return m_generation; }

    // The image for the first key that has a readable file; null if none.
    QImage image(const QStringList &keys) const;
    QImage image(const QString &key) const { return image(QStringList{key}); }
    bool has(const QStringList &keys) const { return !image(keys).isNull(); }
    // The currency's name ("Divine Orb", else its id) for the first key that
    // has a readable icon; empty if none. For the hover magnifier's caption.
    QString nameFor(const QStringList &keys) const;
    // Scaled to px logical pixels (square, aspect kept, smooth) for a screen
    // with this device pixel ratio; the result carries the ratio. Cached.
    QImage scaled(const QStringList &keys, int px, qreal dpr) const;
    // The same as a "data:image/png;base64,..." URL, for rich text. Empty if
    // there is no icon. Cached.
    QString dataUrl(const QStringList &keys, int px, qreal dpr) const;

signals:
    void changed();

private:
    struct Entry {
        QString path;
        QString name;
        mutable bool tried = false;
        mutable QImage image;
    };
    const Entry *find(const QString &key) const;

    QPointer<ProtocolClient> m_client;
    QVector<Entry> m_entries;
    QHash<QString, int> m_index; // lower-cased id / name -> entry
    mutable QHash<QString, QImage> m_scaled;
    mutable QHash<QString, QString> m_urls;
    int m_generation = 0;
};

namespace currency {

// The registry keys for the two units the UI writes.
QStringList chaosKeys();
QStringList divineKeys();

// A piece of UI text: plain text, or a currency unit that a view may draw as
// an icon (keys non-empty; text is the fallback, e.g. "c").
struct Segment {
    QString text;
    QStringList keys;
    bool isIcon() const { return !keys.isEmpty(); }
};

// Splits text at the currency units that follow a number ("145.7 c",
// "12.3k c", "3 div", "2 divines", "200 chaos"), at "per divine", and at a
// leading "c" / "chaos" before " per " (the label "c per divine"). The
// concatenated texts always equal the input.
QVector<Segment> split(const QString &text);
// True if split() finds any unit.
bool hasUnits(const QString &text);

} // namespace currency

} // namespace qs
