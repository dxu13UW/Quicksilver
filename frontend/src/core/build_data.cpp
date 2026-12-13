#include "core/build_data.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>

namespace qs::build {

namespace {
QString str(const QJsonObject &o, const char *key) { return o.value(QLatin1String(key)).toString(); }

std::optional<int> optInt(const QJsonObject &o, const char *key)
{
    const QJsonValue v = o.value(QLatin1String(key));
    if (!v.isDouble())
        return std::nullopt;
    return v.toInt();
}

QStringList strings(const QJsonValue &v)
{
    QStringList out;
    for (const QJsonValue &e : v.toArray())
        if (e.isString() && !e.toString().isEmpty())
            out << e.toString();
    return out;
}

QString plural(int n, const QString &one, const QString &many)
{
    return QStringLiteral("%1 %2").arg(n).arg(n == 1 ? one : many);
}
} // namespace

SavedList SavedList::fromJson(const QJsonObject &payload)
{
    SavedList l;
    const QJsonValue folder = payload.value(QLatin1String("folder"));
    l.hasFolder = folder.isString() && !folder.toString().isEmpty();
    l.folder = l.hasFolder ? folder.toString() : QString();
    for (const QJsonValue &v : payload.value(QLatin1String("builds")).toArray()) {
        const QJsonObject o = v.toObject();
        SavedBuild s;
        s.id = str(o, "id");
        if (s.id.isEmpty())
            continue;
        s.name = str(o, "name");
        if (s.name.isEmpty())
            s.name = s.id;
        s.folder = str(o, "folder");
        s.modified = str(o, "modified");
        s.className = str(o, "class");
        s.ascendancy = str(o, "ascendancy");
        s.level = optInt(o, "level");
        l.builds << s;
    }
    return l;
}

Build Build::fromJson(const QJsonObject &p)
{
    Build b;
    b.name = str(p, "name");
    b.className = str(p, "class");
    b.ascendancy = str(p, "ascendancy");
    b.level = optInt(p, "level");
    b.treeVersion = str(p, "tree_version");
    b.treeDataMissing = str(p, "tree_data") == QLatin1String("missing");
    b.mainSkill = str(p, "main_skill");
    int n = 0;
    for (const QJsonValue &v : p.value(QLatin1String("stages")).toArray()) {
        const QJsonObject o = v.toObject();
        Stage s;
        ++n;
        s.title = str(o, "title");
        if (s.title.isEmpty())
            s.title = QStringLiteral("Tree %1").arg(n);
        s.points = o.value(QLatin1String("points")).toInt();
        s.keystones = strings(o.value(QLatin1String("keystones")));
        s.notables = strings(o.value(QLatin1String("notables")));
        s.ascendancy = strings(o.value(QLatin1String("ascendancy")));
        const QJsonObject a = o.value(QLatin1String("added")).toObject();
        s.added.points = a.value(QLatin1String("points")).toInt();
        s.added.keystones = strings(a.value(QLatin1String("keystones")));
        s.added.notables = strings(a.value(QLatin1String("notables")));
        b.stages << s;
    }
    n = 0;
    for (const QJsonValue &v : p.value(QLatin1String("item_sets")).toArray()) {
        const QJsonObject o = v.toObject();
        ItemSet set;
        ++n;
        set.title = str(o, "title");
        if (set.title.isEmpty())
            set.title = QStringLiteral("Item set %1").arg(n);
        for (const QJsonValue &iv : o.value(QLatin1String("items")).toArray()) {
            const QJsonObject io = iv.toObject();
            Item it;
            it.slot = str(io, "slot");
            it.name = str(io, "name");
            it.baseType = str(io, "base_type");
            it.rarity = str(io, "rarity");
            it.itemLevel = optInt(io, "item_level");
            it.text = str(io, "text");
            set.items << it;
        }
        b.itemSets << set;
    }
    b.notes = str(p, "notes");
    b.exportCode = str(p, "export_code");
    return b;
}

QString classText(const QString &className, const QString &ascendancy)
{
    if (!ascendancy.isEmpty() && !className.isEmpty())
        return QStringLiteral("%1 (%2)").arg(ascendancy, className);
    return ascendancy.isEmpty() ? className : ascendancy;
}

QString headerLine(const Build &b)
{
    QStringList parts;
    const QString cls = classText(b.className, b.ascendancy);
    if (!cls.isEmpty())
        parts << cls;
    if (b.level)
        parts << QStringLiteral("Level %1").arg(*b.level);
    if (!b.mainSkill.isEmpty())
        parts << b.mainSkill;
    return parts.join(QStringLiteral(" · "));
}

QString savedLabel(const SavedBuild &s)
{
    QStringList parts{s.name};
    QString who = s.ascendancy.isEmpty() ? s.className : s.ascendancy;
    if (s.level)
        who = who.isEmpty() ? QStringLiteral("level %1").arg(*s.level) : QStringLiteral("%1, level %2").arg(who).arg(*s.level);
    if (!who.isEmpty())
        parts << who;
    if (!s.folder.isEmpty())
        parts << QStringLiteral("in %1").arg(s.folder);
    return parts.join(QStringLiteral(" · "));
}

QString stageLabel(const Stage &s)
{
    return QStringLiteral("%1 · %2").arg(s.title, plural(s.points, QStringLiteral("point"), QStringLiteral("points")));
}

QString stageSummary(const Stage &s, bool treeDataMissing)
{
    QStringList parts{plural(s.points, QStringLiteral("point"), QStringLiteral("points"))};
    if (s.added.points > 0)
        parts << QStringLiteral("+%1 since the previous stage").arg(s.added.points);
    if (!treeDataMissing) {
        parts << plural(int(s.keystones.size()), QStringLiteral("keystone"), QStringLiteral("keystones"));
        parts << plural(int(s.notables.size()), QStringLiteral("notable"), QStringLiteral("notables"));
    }
    return parts.join(QStringLiteral(" · "));
}

QString itemText(const Item &i)
{
    if (i.name.isEmpty())
        return i.baseType;
    if (i.baseType.isEmpty() || i.baseType == i.name)
        return i.name;
    return QStringLiteral("%1, %2").arg(i.name, i.baseType);
}

std::optional<Pasted> classifyPaste(const QString &text)
{
    const QString t = text.trimmed();
    if (t.isEmpty())
        return std::nullopt;
    const QString lower = t.toLower();
    if (lower.startsWith(QLatin1String("https://")) || lower.startsWith(QLatin1String("http://")))
        return Pasted{QStringLiteral("link"), t};
    for (const char *host : {"pobb.in/", "www.pobb.in/", "pastebin.com/", "www.pastebin.com/"})
        if (lower.startsWith(QLatin1String(host)))
            return Pasted{QStringLiteral("link"), QStringLiteral("https://") + t};
    return Pasted{QStringLiteral("code"), t};
}

ErrorText errorText(const QString &code, const QString &message)
{
    if (code == QLatin1String("build_not_found"))
        return {QStringLiteral("Build not found"),
                QStringLiteral("That saved build isn't in Path of Building's folder any more. Press Refresh to "
                               "update the list.")};
    if (code == QLatin1String("bad_build"))
        return {QStringLiteral("Not a Path of Building build"),
                QStringLiteral("This file or code couldn't be read as a Path of Building build. Copy the export "
                               "code again in Path of Building (Import/Export Build) and paste it here.")};
    if (code == QLatin1String("unsupported_link"))
        return {QStringLiteral("Link not supported"),
                QStringLiteral("Quicksilver can load pobb.in and pastebin.com links. For other sites, paste the "
                               "export code itself.")};
    if (code == QLatin1String("upstream_unavailable"))
        return {QStringLiteral("Couldn't fetch the link"),
                QStringLiteral("The site didn't answer. Try again in a moment, or paste the export code instead.")};
    if (code == QLatin1String("not_connected") || code == QLatin1String("disconnected"))
        return {QStringLiteral("Backend not connected"),
                QStringLiteral("Quicksilver's backend isn't connected. Try again once the status at the top says "
                               "Connected.")};
    return {QStringLiteral("Couldn't load the build"),
            message.isEmpty() ? QStringLiteral("The backend answered with an error (%1).").arg(code) : message};
}

QString findPathOfBuilding(const QProcessEnvironment &env, const std::function<bool(const QString &)> &exists)
{
    const QString tail = QStringLiteral("/Path of Building Community/Path of Building.exe");
    QStringList candidates;
    for (const char *var : {"APPDATA", "ProgramFiles"}) {
        const QString base = env.value(QLatin1String(var));
        if (!base.isEmpty())
            candidates << QDir::fromNativeSeparators(base) + tail;
    }
    const QString local = env.value(QStringLiteral("LOCALAPPDATA"));
    if (!local.isEmpty())
        candidates << QDir::fromNativeSeparators(local) + QStringLiteral("/Programs") + tail;
    for (const QString &c : candidates)
        if (exists(c))
            return QDir::toNativeSeparators(c);
    return {};
}

} // namespace qs::build
