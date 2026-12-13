#pragma once
// Path of Building builds (PROTOCOL "Builds: Path of Building") as plain
// structs, plus the Build page's wording. No widgets, no state. Parsing is
// lenient like the rest of the client: a missing or mistyped field is empty.

#include <QJsonObject>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace qs::build {

// One saved build in PoB's folder (build.list.result `builds[]`).
struct SavedBuild {
    QString id;     // "AFFLICTION/hexblast.xml": the only name build.load accepts
    QString name;
    QString folder; // "" at the top level
    QString modified;
    QString className;
    QString ascendancy;
    std::optional<int> level;
};

struct SavedList {
    QString folder;      // empty = PoB's folder doesn't exist
    bool hasFolder = false;
    QList<SavedBuild> builds;
    static SavedList fromJson(const QJsonObject &payload);
};

struct Added {
    int points = 0;
    QStringList keystones;
    QStringList notables;
};

struct Stage {
    QString title;
    int points = 0;
    QStringList keystones;
    QStringList notables;
    QStringList ascendancy;
    Added added;
};

struct Item {
    QString slot;
    QString name;
    QString baseType;
    QString rarity; // price.result's values
    std::optional<int> itemLevel;
    QString text;   // the game's Ctrl+C format, for price.request
};

struct ItemSet {
    QString title;
    QList<Item> items;
};

struct Build {
    QString name;
    QString className;
    QString ascendancy;
    std::optional<int> level;
    QString treeVersion;
    bool treeDataMissing = false; // tree_data "missing": only points are known
    QString mainSkill;
    QList<Stage> stages;
    QList<ItemSet> itemSets;
    QString notes;
    QString exportCode;
    static Build fromJson(const QJsonObject &payload);
};

// "Trickster (Shadow)", "Shadow", or "".
QString classText(const QString &className, const QString &ascendancy);
// "Trickster (Shadow) · Level 94 · Hexblast" (parts left out when unknown).
QString headerLine(const Build &b);
// Combo label: "hexblast · Trickster, level 94 · in AFFLICTION".
QString savedLabel(const SavedBuild &s);
// "Final Tree lvl 100 · 123 points".
QString stageLabel(const Stage &s);
// "38 points · 2 keystones · 5 notables"-style summary for a stage.
QString stageSummary(const Stage &s, bool treeDataMissing);
// "Doom Grip, Sorcerer Gloves" (name and base when they differ).
QString itemText(const Item &i);

// Pasted text → build.load source and value. "link" for http(s) URLs and
// bare pobb.in / pastebin.com addresses (https:// added), else "code".
// Empty text → nullopt.
struct Pasted {
    QString source;
    QString value;
};
std::optional<Pasted> classifyPaste(const QString &text);

// Title + sentence for a build.load / build.list error code (and the
// client's own not_connected / disconnected).
struct ErrorText {
    QString title;
    QString body;
};
ErrorText errorText(const QString &code, const QString &message);

// Path of Building Community's exe, the first that exists of:
// %APPDATA%\Path of Building Community\Path of Building.exe,
// %ProgramFiles%\…, %LOCALAPPDATA%\Programs\…. Empty when none.
QString findPathOfBuilding(const QProcessEnvironment &env,
                           const std::function<bool(const QString &)> &exists);

} // namespace qs::build
