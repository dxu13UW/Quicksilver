#include "core/capture_logic.h"

#include <QFileInfo>
#include <QRegularExpression>

namespace qs::capture {

namespace {
QString keyName(int key)
{
    if (key >= Qt::Key_A && key <= Qt::Key_Z)
        return QString(QChar('A' + (key - Qt::Key_A)));
    if (key >= Qt::Key_0 && key <= Qt::Key_9)
        return QString(QChar('0' + (key - Qt::Key_0)));
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24)
        return QStringLiteral("F%1").arg(key - Qt::Key_F1 + 1);
    return QString();
}

// "D" -> Key_D, "7" -> Key_7, "F5" -> Key_F5; 0 if not supported.
int keyFromName(const QString &upper)
{
    if (upper.size() == 1) {
        const QChar c = upper.at(0);
        if (c >= QLatin1Char('A') && c <= QLatin1Char('Z'))
            return Qt::Key_A + (c.unicode() - 'A');
        if (c >= QLatin1Char('0') && c <= QLatin1Char('9'))
            return Qt::Key_0 + (c.unicode() - '0');
        return 0;
    }
    static const QRegularExpression fkey(QStringLiteral("^F([1-9]|1[0-9]|2[0-4])$"));
    const auto m = fkey.match(upper);
    if (m.hasMatch())
        return Qt::Key_F1 + m.captured(1).toInt() - 1;
    return 0;
}

void setError(QString *error, const QString &text)
{
    if (error)
        *error = text;
}
} // namespace

QString HotkeySpec::toString() const
{
    QStringList parts;
    if (ctrl)
        parts << QStringLiteral("Ctrl");
    if (shift)
        parts << QStringLiteral("Shift");
    if (alt)
        parts << QStringLiteral("Alt");
    parts << keyName(key);
    return parts.join(QLatin1Char('+'));
}

QString defaultHotkeyText() { return QStringLiteral("Ctrl+D"); }

std::optional<HotkeySpec> parseHotkey(const QString &text, QString *error)
{
    const QStringList parts = text.split(QLatin1Char('+'));
    HotkeySpec spec;
    for (const QString &raw : parts) {
        const QString part = raw.trimmed().toUpper();
        if (part.isEmpty()) {
            setError(error, QStringLiteral("\"%1\" has an empty part").arg(text));
            return std::nullopt;
        }
        bool *mod = nullptr;
        if (part == QLatin1String("CTRL") || part == QLatin1String("CONTROL"))
            mod = &spec.ctrl;
        else if (part == QLatin1String("SHIFT"))
            mod = &spec.shift;
        else if (part == QLatin1String("ALT"))
            mod = &spec.alt;
        else if (part == QLatin1String("WIN") || part == QLatin1String("META")) {
            setError(error, QStringLiteral("the Windows key can't be part of the hotkey"));
            return std::nullopt;
        }
        if (mod) {
            if (*mod) {
                setError(error, QStringLiteral("\"%1\" names a modifier twice").arg(text));
                return std::nullopt;
            }
            *mod = true;
            continue;
        }
        const int key = keyFromName(part);
        if (!key) {
            setError(error, QStringLiteral("\"%1\" isn't a supported key (use A-Z, 0-9 or F1-F24)").arg(raw.trimmed()));
            return std::nullopt;
        }
        if (spec.key) {
            setError(error, QStringLiteral("\"%1\" names more than one key").arg(text));
            return std::nullopt;
        }
        spec.key = key;
    }
    if (!spec.key) {
        setError(error, QStringLiteral("\"%1\" has no key, only modifiers").arg(text));
        return std::nullopt;
    }
    const bool isFKey = spec.key >= Qt::Key_F1 && spec.key <= Qt::Key_F24;
    if (!isFKey && !spec.ctrl && !spec.alt) {
        setError(error, QStringLiteral("a letter or digit needs Ctrl or Alt, or it would block typing"));
        return std::nullopt;
    }
    if (spec.key == Qt::Key_C && spec.ctrl) {
        setError(error, QStringLiteral("Ctrl+C is the copy the hotkey sends; pick another key"));
        return std::nullopt;
    }
    setError(error, QString());
    return spec;
}

bool isPoeWindow(const QString &windowClass, const QString &exePath)
{
    if (windowClass != QLatin1String("POEWindowClass"))
        return false;
    // Accept either separator so tests and odd paths behave the same.
    QString name = exePath;
    const qsizetype slash = std::max(name.lastIndexOf(QLatin1Char('/')), name.lastIndexOf(QLatin1Char('\\')));
    if (slash >= 0)
        name = name.mid(slash + 1);
    static const QRegularExpression exe(QStringLiteral("^PathOfExile[A-Za-z0-9_]*\\.exe$"),
                                        QRegularExpression::CaseInsensitiveOption);
    return exe.match(name).hasMatch();
}

QList<Stroke> copyChord(const HeldModifiers &held)
{
    QList<Stroke> s;
    if (held.shift)
        s << Stroke{ChordKey::Shift, false};
    if (held.alt)
        s << Stroke{ChordKey::Mask, true} << Stroke{ChordKey::Mask, false} << Stroke{ChordKey::Alt, false};
    if (!held.ctrl)
        s << Stroke{ChordKey::Control, true};
    s << Stroke{ChordKey::C, true} << Stroke{ChordKey::C, false};
    if (!held.ctrl)
        s << Stroke{ChordKey::Control, false};
    return s;
}

ItemTextSummary summarizeItemText(const QString &text)
{
    ItemTextSummary out;
    out.charCount = int(text.size());
    QString normalized = text;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    const QStringList lines = normalized.split(QLatin1Char('\n'));
    for (const QString &l : lines)
        if (!l.trimmed().isEmpty())
            ++out.lineCount;

    static const QString classPrefix = QStringLiteral("Item Class: ");
    static const QString rarityPrefix = QStringLiteral("Rarity: ");
    bool inName = false;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QString line = lines.at(i).trimmed();
        if (inName) {
            if (line.startsWith(QLatin1String("--")) || line.isEmpty())
                break;
            out.nameLines << line;
            continue;
        }
        if (line.startsWith(classPrefix) && out.itemClass.isEmpty() && out.rarity.isEmpty())
            out.itemClass = line.mid(classPrefix.size());
        else if (line.startsWith(rarityPrefix)) {
            out.rarity = line.mid(rarityPrefix.size());
            out.looksLikeItem = true;
            inName = true;
        }
        // Only the first two lines can hold the header.
        if (!inName && i >= 1)
            break;
    }
    return out;
}

} // namespace qs::capture
