#include "core/currency_icons.h"

#include "core/protocol_client.h"

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QLoggingCategory>
#include <QRegularExpression>

#include <cmath>

Q_LOGGING_CATEGORY(lcIcons, "qs.icons")

namespace qs {

namespace {
QString norm(const QString &key) { return key.trimmed().toLower(); }

QString cacheKey(const QStringList &keys, int px, qreal dpr)
{
    return keys.join(QLatin1Char('\x1f')).toLower() + QLatin1Char('|') + QString::number(px) + QLatin1Char('|')
           + QString::number(dpr, 'f', 3);
}
} // namespace

CurrencyIcons::CurrencyIcons(QObject *parent) : QObject(parent) {}

void CurrencyIcons::attach(ProtocolClient *client)
{
    if (m_client)
        m_client->disconnect(this);
    m_client = client;
    if (!client)
        return;
    // A push: whether or not anything subscribed, it only replaces the list.
    connect(client, &ProtocolClient::pushReceived, this, [this](const QString &type, const QJsonObject &payload) {
        if (type == QLatin1String("icons.update"))
            apply(payload);
    });
}

bool CurrencyIcons::isLocalPath(const QString &path)
{
    if (path.isEmpty())
        return false;
    // UNC (\\server\share, //server/share, \\?\UNC\...) would reach the network.
    if (path.startsWith(QLatin1String("\\\\")) || path.startsWith(QLatin1String("//"))
        || path.startsWith(QLatin1String("\\/")) || path.startsWith(QLatin1String("/\\")))
        return false;
    if (path.contains(QLatin1String("://")))
        return false;
    return QDir::isAbsolutePath(path);
}

std::optional<QVector<CurrencyIcon>> CurrencyIcons::parse(const QJsonObject &payload)
{
    const QJsonValue icons = payload.value(QLatin1String("icons"));
    if (!icons.isArray())
        return std::nullopt;
    QVector<CurrencyIcon> out;
    for (const QJsonValue &v : icons.toArray()) {
        const QJsonObject o = v.toObject();
        CurrencyIcon icon;
        icon.id = o.value(QLatin1String("id")).toString();
        icon.name = o.value(QLatin1String("name")).toString();
        icon.path = o.value(QLatin1String("path")).toString();
        if (icon.path.isEmpty() || (icon.id.trimmed().isEmpty() && icon.name.trimmed().isEmpty()))
            continue;
        out.append(icon);
    }
    return out;
}

void CurrencyIcons::apply(const QJsonObject &payload)
{
    const auto icons = parse(payload);
    if (!icons) {
        qCWarning(lcIcons) << "ignoring malformed icons.update";
        return;
    }
    qCInfo(lcIcons) << "icons.update:" << icons->size() << "icons";
    setIcons(*icons);
}

void CurrencyIcons::setIcons(const QVector<CurrencyIcon> &icons)
{
    m_entries.clear();
    m_index.clear();
    m_scaled.clear();
    m_urls.clear();
    for (const CurrencyIcon &icon : icons) {
        const int at = int(m_entries.size());
        m_entries.append(Entry{icon.path, icon.name.isEmpty() ? icon.id : icon.name});
        // The first entry for a key wins (a later duplicate doesn't override).
        for (const QString &k : {norm(icon.id), norm(icon.name)})
            if (!k.isEmpty() && !m_index.contains(k))
                m_index.insert(k, at);
    }
    ++m_generation;
    emit changed();
}

const CurrencyIcons::Entry *CurrencyIcons::find(const QString &key) const
{
    const auto it = m_index.constFind(norm(key));
    if (it == m_index.constEnd())
        return nullptr;
    const Entry &e = m_entries.at(*it);
    if (!e.tried) {
        e.tried = true;
        // Local files only; nothing else is ever read.
        if (!isLocalPath(e.path)) {
            qCWarning(lcIcons) << "icon path is not a local absolute path; no icon";
        } else {
            const QFileInfo info(e.path);
            if (!info.isFile() || info.size() > kMaxFileBytes) {
                qCInfo(lcIcons) << "icon file missing or too large:" << e.path;
            } else {
                QImageReader reader(e.path);
                QImage img = reader.read();
                if (img.isNull())
                    qCInfo(lcIcons) << "icon file unreadable:" << e.path << reader.errorString();
                else
                    e.image = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            }
        }
    }
    return e.image.isNull() ? nullptr : &e;
}

QImage CurrencyIcons::image(const QStringList &keys) const
{
    for (const QString &k : keys)
        if (const Entry *e = find(k))
            return e->image;
    return {};
}

QString CurrencyIcons::nameFor(const QStringList &keys) const
{
    for (const QString &k : keys)
        if (const Entry *e = find(k); e && !e->image.isNull())
            return e->name;
    return {};
}

QImage CurrencyIcons::scaled(const QStringList &keys, int px, qreal dpr) const
{
    if (px <= 0)
        return {};
    if (!(dpr > 0))
        dpr = 1.0;
    const QString ck = cacheKey(keys, px, dpr);
    const auto hit = m_scaled.constFind(ck);
    if (hit != m_scaled.constEnd())
        return *hit;
    const QImage src = image(keys);
    if (src.isNull())
        return {};
    const int device = qMax(1, int(std::lround(px * dpr)));
    // Square canvas; a non-square source is fitted and centred.
    QImage fitted = src.scaled(device, device, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QImage out(device, device, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    {
        // Copy without QPainter (no font/paint engine needed): place centred.
        const int ox = (device - fitted.width()) / 2;
        const int oy = (device - fitted.height()) / 2;
        fitted = fitted.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < fitted.height(); ++y) {
            const QRgb *from = reinterpret_cast<const QRgb *>(fitted.constScanLine(y));
            QRgb *to = reinterpret_cast<QRgb *>(out.scanLine(y + oy));
            for (int x = 0; x < fitted.width(); ++x)
                to[x + ox] = from[x];
        }
    }
    out.setDevicePixelRatio(dpr);
    m_scaled.insert(ck, out);
    return out;
}

QString CurrencyIcons::dataUrl(const QStringList &keys, int px, qreal dpr) const
{
    const QString ck = cacheKey(keys, px, dpr);
    const auto hit = m_urls.constFind(ck);
    if (hit != m_urls.constEnd())
        return *hit;
    QImage img = scaled(keys, px, dpr);
    if (img.isNull())
        return {};
    img.setDevicePixelRatio(1.0); // the <img> width/height give the logical size
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    const QString url = QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
    m_urls.insert(ck, url);
    return url;
}

namespace currency {

QStringList chaosKeys() { return {QStringLiteral("chaos"), QStringLiteral("Chaos Orb")}; }
QStringList divineKeys() { return {QStringLiteral("divine"), QStringLiteral("Divine Orb")}; }

QVector<Segment> split(const QString &text)
{
    // A number (1,234.5 / 12.3k / 4.56M), one space, a unit that isn't the
    // start of a longer word; "per divine"; a leading "c per ..." (the unit
    // label "c per divine").
    static const QRegularExpression re(QStringLiteral(
        "(?:(?:(?<=\\d)|(?<=\\d[kM])) (c|div|divines?|chaos)(?![\\p{L}\\p{N}_]))|(?:(?<![\\p{L}])per (divine)(?![\\p{L}\\p{N}_]))|(?:^(c|chaos)(?= per ))"));
    QVector<Segment> out;
    int pos = 0;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        int group = 1;
        while (group < 3 && m.capturedStart(group) < 0)
            ++group;
        const int start = m.capturedStart(group);
        const QString unit = m.captured(group);
        if (start > pos)
            out.append(Segment{text.mid(pos, start - pos), {}});
        out.append(Segment{unit, unit.startsWith(QLatin1Char('c')) ? chaosKeys() : divineKeys()});
        pos = start + int(unit.size());
    }
    if (pos < text.size())
        out.append(Segment{text.mid(pos), {}});
    return out;
}

bool hasUnits(const QString &text)
{
    for (const Segment &s : split(text))
        if (s.isIcon())
            return true;
    return false;
}

} // namespace currency

} // namespace qs
