// The Build page (0.3.0; PROTOCOL "Builds: Path of Building"): parsing and
// wording, the list / load flows against fake_backend.h (saved, code, link,
// every error, tree data missing), stages and "new in this stage", item
// sets, pricing (one request per press, "Price all" strictly one at a time,
// trade link), Open in Path of Building (found / not found, injected),
// Copy PoB code, the Passive tree work-in-progress page and the page order.

#include "core/backend_connection.h"
#include "core/backend_locator.h"
#include "core/build_controller.h"
#include "core/build_data.h"
#include "core/chat_shortcuts.h"
#include "core/map_profit_store.h"
#include "core/protocol_client.h"
#include "ui/build_panel.h"
#include "ui/command_center_window.h"
#include "ui/nav_rail.h"
#include "ui/text_tone.h"

#include "fake_backend.h"

#include <QClipboard>
#include <QComboBox>
#include <QGuiApplication>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>

using namespace qs;
using namespace qs::test;
using Phase = BuildController::ItemPrice::Phase;

namespace {

QJsonObject savedEntry(const QString &id, const QString &name, const QString &folder, const QJsonValue &cls,
                       const QJsonValue &asc, const QJsonValue &level)
{
    return {{"id", id}, {"name", name}, {"folder", folder}, {"modified", "2026-11-30T12:00:00Z"},
            {"class", cls}, {"ascendancy", asc}, {"level", level}};
}

QJsonObject listPayload(bool folder = true)
{
    if (!folder)
        return {{"folder", QJsonValue::Null}, {"builds", QJsonArray{}}};
    return {{"folder", "C:\\Users\\me\\Documents\\Path of Building\\Builds"},
            {"builds", QJsonArray{savedEntry("AFFLICTION/hexblast.xml", "hexblast", "AFFLICTION", "Shadow", "Trickster", 94),
                                  savedEntry("rf.xml", "rf", "", QJsonValue::Null, QJsonValue::Null, QJsonValue::Null)}}};
}

QJsonObject item(const QString &slot, const QString &name, const QString &base, const QString &rarity,
                 const QString &text = QString())
{
    return {{"slot", slot}, {"name", name}, {"base_type", base}, {"rarity", rarity}, {"item_level", 84},
            {"text", text.isEmpty() ? QStringLiteral("Item Class: X\r\nRarity: Rare\r\n%1\r\n%2").arg(name, base) : text}};
}

QJsonObject buildPayload(bool treeData = true)
{
    auto names = [&](const QStringList &l) { return treeData ? QJsonArray::fromStringList(l) : QJsonArray{}; };
    return {
        {"name", "hexblast"}, {"class", "Shadow"}, {"ascendancy", "Trickster"}, {"level", 94},
        {"tree_version", "3_23"}, {"tree_data", treeData ? "ok" : "missing"}, {"main_skill", "Hexblast"},
        {"stages", QJsonArray{
            QJsonObject{{"title", "Lvl 30"}, {"points", 38}, {"keystones", names({})},
                        {"notables", names({"Arcane Capacitor"})}, {"ascendancy", names({})},
                        {"added", QJsonObject{{"points", 38}, {"keystones", names({})}, {"notables", names({"Arcane Capacitor"})}}}},
            QJsonObject{{"title", "Final Tree lvl 100"}, {"points", 123}, {"keystones", names({"Elemental Overload"})},
                        {"notables", names({"Arcane Capacitor", "Heart of Thunder"})}, {"ascendancy", names({"Polymath"})},
                        {"added", QJsonObject{{"points", 85}, {"keystones", names({"Elemental Overload"})},
                                              {"notables", names({"Heart of Thunder"})}}}}}},
        {"item_sets", QJsonArray{
            QJsonObject{{"title", "Endgame"}, {"items", QJsonArray{item("Gloves", "Doom Grip", "Sorcerer Gloves", "rare"),
                                                                    item("Belt", "Headhunter", "Leather Belt", "unique"),
                                                                    item("Ring 1", "Ruby Ring", "Ruby Ring", "magic")}}},
            QJsonObject{{"title", ""}, {"items", QJsonArray{item("Helmet", "Hubris Circlet", "Hubris Circlet", "normal")}}}}},
        {"notes", "Level with <b>Freezing Pulse</b>."},
        {"export_code", "eNrtCODE"}};
}

struct Rig {
    FakeBackend fake;
    ProtocolClient client{QStringLiteral("0.3.0")};
    BuildController ctl;
    Rig() { ctl.attach(&client); }
    bool connect()
    {
        client.open(fake.port(), QStringLiteral("t"));
        return QTest::qWaitFor([&] { return fake.countOf("build.list") > 0; }, 5000);
    }
    QJsonObject last(const QString &type) const { return fake.requestsOf(type).last(); }
    bool loaded(bool treeData = true)
    {
        const int before = fake.countOf("build.load");
        ctl.loadSaved(QStringLiteral("AFFLICTION/hexblast.xml"));
        if (!QTest::qWaitFor([&] { return fake.countOf("build.load") > before; }, 3000))
            return false;
        fake.reply(last("build.load"), "build.result", buildPayload(treeData));
        return QTest::qWaitFor([&] { return ctl.loadState() == BuildController::LoadState::Loaded; }, 3000);
    }
};

} // namespace

class TestBuild : public QObject {
    Q_OBJECT
private slots:
    // ---- data and wording ----
    void parse_andWording()
    {
        const build::Build b = build::Build::fromJson(buildPayload());
        QCOMPARE(b.stages.size(), 2);
        QCOMPARE(b.stages.at(1).added.points, 85);
        QCOMPARE(b.itemSets.at(1).title, QStringLiteral("Item set 2")); // fallback
        QCOMPARE(build::headerLine(b), QStringLiteral("Trickster (Shadow) · Level 94 · Hexblast"));
        QCOMPARE(build::stageLabel(b.stages.at(0)), QStringLiteral("Lvl 30 · 38 points"));
        const build::SavedList l = build::SavedList::fromJson(listPayload());
        QVERIFY(l.hasFolder);
        QCOMPARE(build::savedLabel(l.builds.at(0)), QStringLiteral("hexblast · Trickster, level 94 · in AFFLICTION"));
        QCOMPARE(build::savedLabel(l.builds.at(1)), QStringLiteral("rf"));
        QVERIFY(!build::SavedList::fromJson(listPayload(false)).hasFolder);

        QCOMPARE(build::classifyPaste("  eNrtABC  ")->source, QStringLiteral("code"));
        QCOMPARE(build::classifyPaste("eNrtABC")->value, QStringLiteral("eNrtABC"));
        QCOMPARE(build::classifyPaste("https://pobb.in/abc")->source, QStringLiteral("link"));
        QCOMPARE(build::classifyPaste("pobb.in/abc")->value, QStringLiteral("https://pobb.in/abc"));
        QCOMPARE(build::classifyPaste("pastebin.com/xyz")->value, QStringLiteral("https://pastebin.com/xyz"));
        QVERIFY(!build::classifyPaste("   "));
        for (const char *code : {"build_not_found", "bad_build", "unsupported_link", "upstream_unavailable",
                                 "not_connected", "weird"}) {
            const auto e = build::errorText(QLatin1String(code), QString());
            QVERIFY(!e.title.isEmpty() && !e.body.isEmpty());
        }
        QVERIFY(build::errorText("unsupported_link", {}).body.contains("pobb.in"));
    }

    void findPathOfBuilding_order()
    {
        QProcessEnvironment env;
        env.insert("APPDATA", "C:\\Users\\me\\AppData\\Roaming");
        env.insert("ProgramFiles", "C:\\Program Files");
        env.insert("LOCALAPPDATA", "C:\\Users\\me\\AppData\\Local");
        QStringList asked;
        auto none = [&](const QString &p) { asked << p; return false; };
        QVERIFY(build::findPathOfBuilding(env, none).isEmpty());
        QCOMPARE(asked, (QStringList{"C:/Users/me/AppData/Roaming/Path of Building Community/Path of Building.exe",
                                     "C:/Program Files/Path of Building Community/Path of Building.exe",
                                     "C:/Users/me/AppData/Local/Programs/Path of Building Community/Path of Building.exe"}));
        auto local = [](const QString &p) { return p.contains("Programs"); };
        QCOMPARE(build::findPathOfBuilding(env, local),
                 QStringLiteral("C:\\Users\\me\\AppData\\Local\\Programs\\Path of Building Community\\Path of Building.exe"));
    }

    void rarityColours_readable()
    {
        for (const char *r : {"unique", "rare", "magic", "gem", "currency", "divination_card"}) {
            for (const QColor &bg : {QColor("#ffffff"), QColor("#f0f0f0"), QColor("#e5e5e5")})
                QVERIFY2(ui::contrastRatio(ui::rarityColor(r, false), bg) >= 4.5, r);
            for (const QColor &bg : {QColor("#1e1e1e"), QColor("#2b2b2b"), QColor("#323232")})
                QVERIFY2(ui::contrastRatio(ui::rarityColor(r, true), bg) >= 4.5, r);
        }
        QVERIFY(!ui::rarityColor("normal", true).isValid());
    }

    // ---- list ----
    void list_onWelcome_andRefresh_andNoFolder()
    {
        Rig rig;
        BuildPanel panel(&rig.ctl);
        QVERIFY(rig.connect());
        QCOMPARE(rig.ctl.listState(), BuildController::ListState::Loading);
        rig.fake.reply(rig.last("build.list"), "build.list.result", listPayload());
        QVERIFY(QTest::qWaitFor([&] { return panel.savedCombo()->count() == 2; }, 3000));
        QCOMPARE(panel.savedCombo()->itemData(0).toString(), QStringLiteral("AFFLICTION/hexblast.xml"));
        QVERIFY(panel.savedCombo()->itemText(0).contains("in AFFLICTION"));
        QVERIFY(panel.noFolderLabel()->isHidden());

        panel.refreshButton()->click();
        QTRY_COMPARE(rig.fake.countOf("build.list"), 2);
        rig.fake.reply(rig.last("build.list"), "build.list.result", listPayload(false));
        QVERIFY(QTest::qWaitFor([&] { return !panel.noFolderLabel()->isHidden(); }, 3000));
        QVERIFY(panel.noFolderLabel()->text().contains("Paste an export code or a pobb.in link instead"));
        QCOMPARE(panel.noFolderLabel()->textFormat(), Qt::PlainText);
    }

    // ---- load: saved, code, link ----
    void load_saved_showsHeaderStagesGearNotes()
    {
        Rig rig;
        BuildPanel panel(&rig.ctl);
        QVERIFY(rig.connect());
        rig.fake.reply(rig.last("build.list"), "build.list.result", listPayload());
        QTRY_COMPARE(panel.savedCombo()->count(), 2);
        panel.loadSavedButton()->click();
        QTRY_COMPARE(rig.fake.countOf("build.load"), 1);
        QCOMPARE(rig.last("build.load").value("payload").toObject(),
                 (QJsonObject{{"source", "saved"}, {"value", "AFFLICTION/hexblast.xml"}}));
        QVERIFY(panel.statusTitle().startsWith("Loading hexblast"));
        rig.fake.reply(rig.last("build.load"), "build.result", buildPayload());
        QTRY_VERIFY(panel.contentShown());
        QVERIFY(panel.statusTitle().isEmpty());
        QCOMPARE(panel.nameLabel()->text(), QStringLiteral("hexblast"));
        QCOMPARE(panel.headerLabel()->text(), QStringLiteral("Trickster (Shadow) · Level 94 · Hexblast"));
        for (QLabel *l : {panel.nameLabel(), panel.headerLabel(), panel.stageSummaryLabel()})
            QCOMPARE(l->textFormat(), Qt::PlainText);
        QCOMPARE(panel.stageList()->count(), 2);
        QCOMPARE(panel.stageList()->currentRow(), 1); // the final tree first
        QCOMPARE(panel.gearTable()->rowCount(), 3);
        QCOMPARE(panel.gearTable()->item(0, BuildPanel::ItemCol)->text(), QStringLiteral("Doom Grip, Sorcerer Gloves"));
        QCOMPARE(panel.gearTable()->item(2, BuildPanel::ItemCol)->text(), QStringLiteral("Ruby Ring"));
        const bool dark = ui::isDarkPalette(panel.palette());
        QCOMPARE(panel.gearTable()->item(1, BuildPanel::ItemCol)->foreground().color(), ui::rarityColor("unique", dark));
        // Notes: collapsed, plain text (markup shown as typed).
        QVERIFY(panel.notesView()->isHidden());
        panel.notesToggle()->click();
        QVERIFY(!panel.notesView()->isHidden());
        QCOMPARE(panel.notesView()->toPlainText(), QStringLiteral("Level with <b>Freezing Pulse</b>."));
    }

    void load_codeAndLink_sources()
    {
        Rig rig;
        BuildPanel panel(&rig.ctl);
        QVERIFY(rig.connect());
        panel.pasteEdit()->setText("  eNrtXYZ  ");
        panel.loadPastedButton()->click();
        QTRY_COMPARE(rig.fake.countOf("build.load"), 1);
        QCOMPARE(rig.last("build.load").value("payload").toObject(), (QJsonObject{{"source", "code"}, {"value", "eNrtXYZ"}}));
        panel.pasteEdit()->setText("pobb.in/AbC");
        QTest::keyClick(panel.pasteEdit(), Qt::Key_Return);
        QTRY_COMPARE(rig.fake.countOf("build.load"), 2);
        QCOMPARE(rig.last("build.load").value("payload").toObject(),
                 (QJsonObject{{"source", "link"}, {"value", "https://pobb.in/AbC"}}));
        // The first load was abandoned: its late reply changes nothing.
        rig.fake.reply(rig.fake.requestsOf("build.load").first(), "build.result", buildPayload());
        QTest::qWait(100);
        QCOMPARE(rig.ctl.loadState(), BuildController::LoadState::Loading);
        // Empty paste: nothing sent, a plain message.
        panel.pasteEdit()->clear();
        panel.loadPastedButton()->click();
        QCOMPARE(rig.fake.countOf("build.load"), 2);
        QCOMPARE(panel.statusTitle(), QStringLiteral("Nothing to load"));
    }

    void load_errors_plainMessages_data()
    {
        QTest::addColumn<QString>("code");
        QTest::addColumn<QString>("title");
        QTest::newRow("build_not_found") << "build_not_found" << "Build not found";
        QTest::newRow("bad_build") << "bad_build" << "Not a Path of Building build";
        QTest::newRow("unsupported_link") << "unsupported_link" << "Link not supported";
        QTest::newRow("upstream_unavailable") << "upstream_unavailable" << "Couldn't fetch the link";
        QTest::newRow("other") << "internal" << "Couldn't load the build";
    }
    void load_errors_plainMessages()
    {
        QFETCH(QString, code);
        QFETCH(QString, title);
        Rig rig;
        BuildPanel panel(&rig.ctl);
        QVERIFY(rig.connect());
        panel.pasteEdit()->setText("https://example.com/x");
        panel.loadPastedButton()->click();
        QTRY_COMPARE(rig.fake.countOf("build.load"), 1);
        rig.fake.replyError(rig.last("build.load"), code, "<i>detail</i>");
        QTRY_COMPARE(panel.statusTitle(), title);
        QVERIFY(!panel.statusBody().isEmpty());
        QVERIFY(!panel.contentShown());
    }

    void load_notConnected_sendsNothing()
    {
        Rig rig;
        BuildPanel panel(&rig.ctl);
        rig.ctl.loadPasted("eNrt");
        QCOMPARE(panel.statusTitle(), QStringLiteral("Backend not connected"));
        QCOMPARE(rig.fake.countOf("build.load"), 0);
    }

    // ---- stages ----
    void stages_switch_andNewInStage()
    {
        Rig rig;
        BuildPanel panel(&rig.ctl);
        QVERIFY(rig.connect());
        QVERIFY(rig.loaded());
        auto top = [&](int i) { return panel.stageDetails()->topLevelItem(i); };
        QVERIFY(panel.stageSummaryLabel()->text().startsWith("123 points · +85 since the previous stage"));
        QVERIFY(top(0)->text(0).startsWith(BuildPanel::newInStageTitle() + ": +85 points"));
        QCOMPARE(top(0)->childCount(), 2);
        QCOMPARE(top(0)->child(0)->text(0), QStringLiteral("+ Elemental Overload (keystone)"));
        QCOMPARE(top(0)->child(1)->text(0), QStringLiteral("+ Heart of Thunder"));
        QVERIFY(top(0)->font(0).bold());
        QCOMPARE(top(0)->foreground(0).color(), ui::toneColor(ui::Tone::Green, ui::isDarkPalette(panel.palette())));
        QCOMPARE(top(1)->text(0), QStringLiteral("Keystones (1)"));
        QCOMPARE(top(2)->text(0), QStringLiteral("Notables (2)"));
        QCOMPARE(top(3)->text(0), QStringLiteral("Ascendancy (1)"));
        QCOMPARE(top(3)->child(0)->text(0), QStringLiteral("Polymath"));

        panel.stageList()->setCurrentRow(0);
        QVERIFY(panel.stageSummaryLabel()->text().startsWith("38 points"));
        QVERIFY(top(0)->text(0).endsWith("+38 points"));
        QCOMPARE(top(0)->child(0)->text(0), QStringLiteral("+ Arcane Capacitor"));
        QCOMPARE(top(1)->text(0), QStringLiteral("Keystones (0)"));
        QVERIFY(panel.treeNote()->isHidden());
    }

    void stages_treeDataMissing_pointsOnly()
    {
        Rig rig;
        BuildPanel panel(&rig.ctl);
        QVERIFY(rig.connect());
        QVERIFY(rig.loaded(false));
        QVERIFY(!panel.treeNote()->isHidden());
        QVERIFY(panel.treeNote()->text().contains("Node names unavailable (passive tree data couldn't be downloaded)"));
        QVERIFY(panel.stageDetails()->isHidden());
        QCOMPARE(panel.stageSummaryLabel()->text(), QStringLiteral("123 points · +85 since the previous stage"));
    }

    // ---- gear and pricing ----
    void itemSets_switch()
    {
        Rig rig;
        BuildPanel panel(&rig.ctl);
        QVERIFY(rig.connect());
        QVERIFY(rig.loaded());
        QCOMPARE(panel.itemSetCombo()->count(), 2);
        QVERIFY(panel.itemSetCombo()->isEnabled());
        panel.itemSetCombo()->setCurrentIndex(1);
        QCOMPARE(panel.gearTable()->rowCount(), 1);
        QCOMPARE(panel.gearTable()->item(0, BuildPanel::SlotCol)->text(), QStringLiteral("Helmet"));
        QCOMPARE(panel.gearTable()->item(0, BuildPanel::ItemCol)->text(), QStringLiteral("Hubris Circlet"));
    }

    void price_oneRequest_resultInline_tradeLink()
    {
        Rig rig;
        BuildPanel panel(&rig.ctl);
        QList<QUrl> opened;
        panel.setUrlOpener([&](const QUrl &u) { opened << u; return true; });
        QVERIFY(rig.connect());
        QVERIFY(rig.loaded());
        panel.priceButton(0)->click();
        panel.priceButton(0)->click(); // disabled while in flight: still one request
        QTRY_COMPARE(rig.fake.countOf("price.request"), 1);
        QTest::qWait(50);
        QCOMPARE(rig.fake.countOf("price.request"), 1);
        const QJsonObject p = rig.last("price.request").value("payload").toObject();
        QCOMPARE(p.value("mode").toString(), QStringLiteral("auto"));
        QVERIFY(p.value("text").toString().contains("Doom Grip"));
        QCOMPARE(panel.gearTable()->item(0, BuildPanel::PriceCol)->text(), QStringLiteral("Checking…"));
        QVERIFY(!panel.priceButton(0)->isEnabled());
        rig.fake.pricePending(rig.last("price.request"), 9, 2);
        QTRY_COMPARE(panel.gearTable()->item(0, BuildPanel::PriceCol)->text(), QStringLiteral("Queued…"));
        QJsonObject result = priceResultPayload("priced");
        result.insert("trade_url", "https://www.pathofexile.com/trade/search/Covens/abc");
        rig.fake.priceResult(rig.last("price.request"), result);
        QTRY_COMPARE(rig.ctl.price(0, 0).phase, Phase::Done);
        QCOMPARE(panel.gearTable()->item(0, BuildPanel::PriceCol)->text(), price::estimateText(rig.ctl.price(0, 0).result));
        QVERIFY(panel.gearTable()->item(0, BuildPanel::PriceCol)->text().contains("9,120"));
        QVERIFY(panel.priceButton(0)->isEnabled());
        QCOMPARE(panel.priceButton(0)->toolTip(), QStringLiteral("Price this item again"));
        QVERIFY(!panel.tradeButton(0)->isHidden());
        panel.tradeButton(0)->click();
        QCOMPARE(opened, (QList<QUrl>{QUrl("https://www.pathofexile.com/trade/search/Covens/abc")}));
        QVERIFY(panel.tradeButton(1)->isHidden());
        // Never the overlay's price.cancel or anything else.
        QCOMPARE(rig.fake.countOf("price.cancel"), 0);
    }

    void price_errorShown_andUnsafeTradeUrlIgnored()
    {
        Rig rig;
        BuildPanel panel(&rig.ctl);
        QVERIFY(rig.connect());
        QVERIFY(rig.loaded());
        panel.priceButton(1)->click();
        QTRY_COMPARE(rig.fake.countOf("price.request"), 1);
        rig.fake.replyError(rig.last("price.request"), "upstream_unavailable", "x");
        QTRY_COMPARE(panel.gearTable()->item(1, BuildPanel::PriceCol)->text(), QStringLiteral("No price data"));
        panel.priceButton(2)->click();
        QTRY_COMPARE(rig.fake.countOf("price.request"), 2);
        QJsonObject result = priceResultPayload("trade_link");
        result.insert("trade_url", "https://evil.example/trade");
        rig.fake.priceResult(rig.last("price.request"), result);
        QTRY_COMPARE(rig.ctl.price(0, 2).phase, Phase::Done);
        QVERIFY(panel.tradeButton(2)->isHidden());
    }

    void priceAll_sequential()
    {
        Rig rig;
        BuildPanel panel(&rig.ctl);
        QVERIFY(rig.connect());
        QVERIFY(rig.loaded());
        panel.priceAllButton()->click();
        QTRY_COMPARE(rig.fake.countOf("price.request"), 1);
        QTest::qWait(100);
        QCOMPARE(rig.fake.countOf("price.request"), 1); // one in flight, two waiting
        QCOMPARE(rig.ctl.price(0, 1).phase, Phase::Queued);
        QCOMPARE(panel.gearTable()->item(1, BuildPanel::PriceCol)->text(), QStringLiteral("In line…"));
        panel.priceAllButton()->click(); // nothing new to queue
        for (int n = 1; n <= 3; ++n) {
            QTRY_COMPARE(rig.fake.countOf("price.request"), n);
            QTest::qWait(30);
            QCOMPARE(rig.fake.countOf("price.request"), n);
            rig.fake.priceResult(rig.last("price.request"), priceResultPayload("priced"));
        }
        QTRY_VERIFY(!rig.ctl.pricingBusy());
        QCOMPARE(rig.fake.countOf("price.request"), 3);
        const auto reqs = rig.fake.requestsOf("price.request");
        QVERIFY(reqs.at(0).value("payload").toObject().value("text").toString().contains("Doom Grip"));
        QVERIFY(reqs.at(1).value("payload").toObject().value("text").toString().contains("Headhunter"));
        QVERIFY(reqs.at(2).value("payload").toObject().value("text").toString().contains("Ruby Ring"));
    }

    void newBuild_dropsPricing()
    {
        Rig rig;
        BuildPanel panel(&rig.ctl);
        QVERIFY(rig.connect());
        QVERIFY(rig.loaded());
        panel.priceAllButton()->click();
        QTRY_COMPARE(rig.fake.countOf("price.request"), 1);
        const QJsonObject first = rig.last("price.request");
        QVERIFY(rig.loaded()); // load again
        QVERIFY(!rig.ctl.pricingBusy());
        rig.fake.priceResult(first, priceResultPayload("priced")); // late: ignored
        QTest::qWait(100);
        QCOMPARE(rig.ctl.price(0, 0).phase, Phase::None);
        QCOMPARE(rig.fake.countOf("price.request"), 1);
    }

    // ---- Path of Building, copy ----
    void openPob_foundAndNotFound()
    {
        Rig rig;
        BuildPanel panel(&rig.ctl);
        QStringList launched;
        panel.setLauncher([&](const QString &exe) { launched << exe; return true; });
        panel.setExeFinder([] { return QString(); });
        QVERIFY(!panel.openPobButton()->isEnabled());
        QCOMPARE(panel.openPobButton()->toolTip(), QStringLiteral("Path of Building isn't installed"));
        panel.setExeFinder([] { return QStringLiteral("C:\\PoB\\Path of Building.exe"); });
        QVERIFY(panel.openPobButton()->isEnabled());
        QVERIFY(rig.connect());
        QVERIFY(rig.loaded());
        panel.openPobButton()->click();
        QCOMPARE(launched, QStringList{"C:\\PoB\\Path of Building.exe"});
    }

    void copyCode()
    {
        Rig rig;
        BuildPanel panel(&rig.ctl);
        QVERIFY(rig.connect());
        QVERIFY(rig.loaded());
        QGuiApplication::clipboard()->setText("before");
        panel.copyCodeButton()->click();
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("eNrtCODE"));
        QVERIFY(!panel.copiedLabel()->isHidden());
        QCOMPARE(rig.fake.countOf("price.request"), 0);
    }

    // ---- window: page order, WIP page ----
    void window_pageOrder_shortcuts_andWipPage()
    {
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        QTemporaryDir dir;
        MapProfitStore profit(dir.filePath("map_profit.ini"));
        ChatShortcutStore chat(QList<chat::Shortcut>{}, capture::HotkeySpec{},
                               [](const QList<chat::Shortcut> &, QString *) { return true; });
        // Any order of adding gives the same page order.
        w.addShortcutsTab(&chat);
        w.addBuildTab();
        w.addMapProfitTab(&profit);
        const QStringList want{"Dashboard", "Price checks", "Map profit", "Build", "Passive tree", "Shortcuts", "Backend log"};
        QStringList got;
        for (int i = 0; i < w.tabs()->count(); ++i)
            got << w.tabs()->tabText(i);
        QCOMPARE(got, want);
        ui::NavRail *rail = w.navRail();
        QCOMPARE(rail->pageCount(), 7);
        QCOMPARE(rail->pageButton(3)->monogram(), QStringLiteral("B"));
        QCOMPARE(rail->pageButton(3)->iconName(), QStringLiteral("nav-build.png"));
        QCOMPARE(rail->pageButton(4)->monogram(), QStringLiteral("T"));
        QCOMPARE(rail->pageButton(4)->iconName(), QStringLiteral("nav-tree.png"));
        QCOMPARE(rail->pageButton(3)->toolTip(), QStringLiteral("Build (Ctrl+4)"));
        QCOMPARE(rail->pageButton(6)->toolTip(), QStringLiteral("Backend log (Ctrl+7)"));
        emit w.findChild<QShortcut *>("navPage4Shortcut")->activated();
        QCOMPARE(w.tabs()->currentWidget(), w.buildPanel());
        emit w.findChild<QShortcut *>("navPage5Shortcut")->activated();
        QCOMPARE(w.tabs()->currentWidget(), w.passiveTreePage());

        // WIP page: the message and the button to the Build page.
        auto *body = w.passiveTreePage()->findChild<QLabel *>("treeWipBody");
        QVERIFY(body);
        QCOMPARE(body->text(), PassiveTreeWipPage::message());
        QVERIFY(body->text().startsWith("A drawn passive tree with your path for each stage is coming in a later version."));
        QCOMPARE(w.passiveTreePage()->findChild<QLabel *>("treeWipTitle")->text(), QStringLiteral("Work in progress"));
        QVERIFY(body->minimumHeight() >= body->heightForWidth(body->width())); // never clipped
        w.passiveTreePage()->goToBuildButton()->click();
        QCOMPARE(w.tabs()->currentWidget(), w.buildPanel());
        QCOMPARE(w.addBuildTab(), w.buildPanel()); // once
        QCOMPARE(w.tabs()->count(), 7);
    }
};

QTEST_MAIN(TestBuild)
#include "tst_build.moc"
