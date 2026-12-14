// Chat command shortcuts (F9), with the fake game port: nothing here touches
// the real keyboard, clipboard or game.
// Requirements: CMD-1 (list, add/edit/remove, saved in client.ini, default
// F5 -> /hideout), CMD-2 + COMPLIANCE.md F9 rule (one press -> exactly one
// message; the exact key sequence; repeat ignored), CMD-3 (only while the game
// is in front), CMD-4 (single line, length limit, no duplicate keys, no clash
// with the price-check hotkey, hotkey rules; refused with a plain message and
// nothing saved).

#include "core/backend_connection.h"
#include "core/chat_shortcuts.h"
#include "core/client_config.h"
#include "fake_game_port.h"
#include "ui/command_center_window.h"
#include "ui/shortcuts_panel.h"

#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>

using namespace qs;
using namespace qs::chat;
using namespace qs::test;

namespace {
capture::HotkeySpec key(const char *text) { return *capture::parseHotkey(QString::fromLatin1(text)); }
const capture::HotkeySpec kCtrlD = key("Ctrl+D");

// A store whose "file" is a list in memory.
struct StoreRig {
    QList<QList<Shortcut>> saves;
    bool saveWorks = true;
    ChatShortcutStore store{defaultShortcuts(), kCtrlD, [this](const QList<Shortcut> &l, QString *error) {
                                if (!saveWorks) {
                                    *error = QStringLiteral("disk full");
                                    return false;
                                }
                                saves << l;
                                return true;
                            }};
};

ChatStroke K(ChatKey k, bool down) { return ChatStroke{k, down}; }
ChatStroke U(char16_t c, bool down) { return ChatStroke{ChatKey::Unicode, down, c}; }
} // namespace

class TestChatShortcuts : public QObject {
    Q_OBJECT
private slots:
    // ---- Validation (CMD-4) ----

    void defaults() { QCOMPARE(defaultShortcuts(), (QList<Shortcut>{Shortcut{key("F5"), "/hideout"}})); }

    void text_refused_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("why");
        QTest::newRow("empty") << "" << "Enter the chat text";
        QTest::newRow("spaces") << "   " << "Enter the chat text";
        QTest::newRow("LF") << "/hideout\n/kick me" << "single line";
        QTest::newRow("CRLF") << "/hideout\r\n" "x" << "single line";
        QTest::newRow("CR") << "a\rb" << "single line";
        QTest::newRow("U+2028") << QStringLiteral("a b") << "single line";
        QTest::newRow("tab") << "a\tb" << "control character";
        QTest::newRow("too long") << QString(kMaxTextLength + 1, QLatin1Char('a')) << "the limit is 200";
    }
    void text_refused()
    {
        QFETCH(QString, text);
        QFETCH(QString, why);
        QString error;
        QVERIFY(!cleanText(text, &error));
        QVERIFY2(error.contains(why), qPrintable(error));
    }

    void text_accepted()
    {
        QCOMPARE(cleanText("  /hideout  ").value_or(""), QStringLiteral("/hideout")); // trimmed
        QCOMPARE(cleanText(QString(kMaxTextLength, QLatin1Char('x')))->size(), kMaxTextLength);
        // A trailing line break is refused too, not trimmed away.
        QVERIFY(!cleanText("/hideout\n"));
        QCOMPARE(cleanText(QStringLiteral("@Ünïcode_Name ty, 50% \"ok\"")).value_or(""),
                 QStringLiteral("@Ünïcode_Name ty, 50% \"ok\""));
    }

    void key_refused_data()
    {
        QTest::addColumn<QString>("keyText");
        QTest::addColumn<QString>("why");
        QTest::newRow("empty") << "" << "Enter a key";
        QTest::newRow("bare letter") << "H" << "needs Ctrl or Alt";
        QTest::newRow("win") << "Win+F5" << "Windows key";
        QTest::newRow("ctrl+c") << "Ctrl+C" << "Ctrl+C";
        QTest::newRow("modifiers only") << "Ctrl+Shift" << "no key";
        QTest::newRow("unsupported") << "Enter" << "isn't a supported key";
        QTest::newRow("price hotkey") << "ctrl + d" << "price-check hotkey";
        QTest::newRow("duplicate") << "f5" << "F5 already sends \"/hideout\"";
    }
    void key_refused()
    {
        QFETCH(QString, keyText);
        QFETCH(QString, why);
        Shortcut out{key("F9"), "unchanged"};
        const QString error = check(keyText, "/menagerie", defaultShortcuts(), kCtrlD, &out);
        QVERIFY2(error.contains(why), qPrintable(error));
        QCOMPARE(out.text, QStringLiteral("unchanged"));
    }

    void key_accepted()
    {
        Shortcut out;
        QCOMPARE(check("shift+f6", " /menagerie ", defaultShortcuts(), kCtrlD, &out), QString());
        QCOMPARE(out.key.toString(), QStringLiteral("Shift+F6"));
        QCOMPARE(out.text, QStringLiteral("/menagerie"));
        QCOMPARE(check("Ctrl+Alt+H", "/hideout", defaultShortcuts(), kCtrlD, &out), QString()); // same text is fine
    }

    // ---- The keystrokes of one message (CMD-2) ----

    void sequence_nothingHeld()
    {
        const QList<ChatStroke> expected{K(ChatKey::Enter, true), K(ChatKey::Enter, false), U(u'/', true),
                                         U(u'/', false),          U(u'h', true),            U(u'h', false),
                                         U(u'i', true),           U(u'i', false),           K(ChatKey::Enter, true),
                                         K(ChatKey::Enter, false)};
        QCOMPARE(messageSequence({}, "/hi"), expected);
    }

    void sequence_heldModifiersReleasedFirst_neverPressed()
    {
        capture::HeldModifiers held;
        held.ctrl = held.shift = held.alt = true;
        const QList<ChatStroke> s = messageSequence(held, "/x");
        const QList<ChatStroke> head{K(ChatKey::Shift, false), K(ChatKey::Mask, true), K(ChatKey::Mask, false),
                                     K(ChatKey::Alt, false), K(ChatKey::Control, false), K(ChatKey::Enter, true)};
        QCOMPARE(s.mid(0, head.size()), head);
        for (const ChatStroke &c : s) {
            if (c.key == ChatKey::Control || c.key == ChatKey::Shift || c.key == ChatKey::Alt)
                QVERIFY(!c.down); // released only, never pressed
        }
        held = {};
        held.ctrl = true; // e.g. a Ctrl+F5 shortcut: Ctrl+Enter would reply to a whisper
        QCOMPARE(messageSequence(held, "/x").first(), K(ChatKey::Control, false));
    }

    void sequence_exactlyOneMessage()
    {
        // Two Enters (open, send), each pressed once; one down/up per character;
        // nothing else (no Ctrl+V, no clipboard).
        const QString text = QStringLiteral("@Friend omw 😀");
        const QList<ChatStroke> s = messageSequence({}, text);
        int enterDowns = 0, unicodeDowns = 0;
        for (const ChatStroke &c : s) {
            if (c.key == ChatKey::Enter && c.down)
                ++enterDowns;
            if (c.key == ChatKey::Unicode && c.down)
                ++unicodeDowns;
            QVERIFY(c.key == ChatKey::Enter || c.key == ChatKey::Unicode);
        }
        QCOMPARE(enterDowns, 2);
        QCOMPARE(unicodeDowns, int(text.size())); // the emoji is a surrogate pair: two units
        QCOMPARE(s.size(), 4 + 2 * int(text.size()));
        QCOMPARE(s.first(), K(ChatKey::Enter, true));
        QCOMPARE(s.last(), K(ChatKey::Enter, false));
        QVERIFY(QChar::isHighSurrogate(s.at(s.size() - 6).unit));
        QVERIFY(QChar::isLowSurrogate(s.at(s.size() - 4).unit));
    }

    // ---- Store: edit, validate, save ----

    void store_addUpdateRemove_savesEachTime()
    {
        StoreRig rig;
        QSignalSpy changed(&rig.store, &ChatShortcutStore::changed);
        QCOMPARE(rig.store.add("F6", "/menagerie"), QString());
        QCOMPARE(rig.store.shortcuts().size(), 2);
        QCOMPARE(rig.saves.size(), 1);
        QCOMPARE(rig.saves.last(), rig.store.shortcuts());
        QCOMPARE(rig.store.update(1, "F7", "/delve"), QString());
        QCOMPARE(rig.store.shortcuts().at(1), (Shortcut{key("F7"), "/delve"}));
        // Updating an entry to its own key is not a duplicate.
        QCOMPARE(rig.store.update(0, "F5", "/hideout  "), QString());
        QCOMPARE(rig.saves.size(), 2); // unchanged after trimming: nothing written
        QCOMPARE(rig.store.remove(0), QString());
        QCOMPARE(rig.store.shortcuts(), (QList<Shortcut>{Shortcut{key("F7"), "/delve"}}));
        QCOMPARE(rig.store.keys(), QList<capture::HotkeySpec>{key("F7")});
        QCOMPARE(rig.store.textFor(key("F7")).value_or(""), QStringLiteral("/delve"));
        QVERIFY(!rig.store.textFor(key("F5")));
        QCOMPARE(changed.count(), 3);
    }

    void store_refusal_changesNothing()
    {
        StoreRig rig;
        QSignalSpy changed(&rig.store, &ChatShortcutStore::changed);
        QVERIFY(rig.store.add("F6", "line one\nline two").contains("single line"));
        QVERIFY(rig.store.add("F5", "/menagerie").contains("already sends"));
        QVERIFY(rig.store.add("Ctrl+D", "/menagerie").contains("price-check hotkey"));
        QVERIFY(rig.store.add("F6", QString(201, 'a')).contains("limit is 200"));
        QVERIFY(rig.store.update(0, "F5", "").contains("Enter the chat text"));
        QVERIFY(rig.store.update(3, "F5", "/x").contains("Select a shortcut"));
        QVERIFY(rig.store.remove(-1).contains("Select a shortcut"));
        QCOMPARE(rig.store.shortcuts(), defaultShortcuts());
        QVERIFY(rig.saves.isEmpty());
        QCOMPARE(changed.count(), 0);
    }

    void store_saveFailure_changesNothing()
    {
        StoreRig rig;
        rig.saveWorks = false;
        QSignalSpy changed(&rig.store, &ChatShortcutStore::changed);
        const QString error = rig.store.add("F6", "/menagerie");
        QVERIFY2(error.contains("Couldn't save") && error.contains("disk full"), qPrintable(error));
        QCOMPARE(rig.store.shortcuts(), defaultShortcuts());
        QCOMPARE(changed.count(), 0);
    }

    void store_capped()
    {
        StoreRig rig;
        QStringList keys;
        for (int f = 1; f <= 24; ++f)
            keys << QStringLiteral("Ctrl+Alt+F%1").arg(f) << QStringLiteral("Ctrl+Shift+F%1").arg(f);
        keys << QStringLiteral("Alt+Shift+F1");
        for (const QString &k : keys) // 49 + the default = 50
            QCOMPARE(rig.store.add(k, "/m"), QString());
        QCOMPARE(rig.store.shortcuts().size(), kMaxShortcuts);
        QVERIFY(rig.store.add("Alt+F1", "/x").contains("up to 50"));
    }

    // ---- Press -> message (CMD-2, CMD-3) ----

    void press_sendsOneMessage()
    {
        StoreRig rig;
        FakeGamePort port;
        ChatShortcutController ctl(&port, &rig.store);
        port.setChatShortcutKeys(rig.store.keys());
        QSignalSpy sent(&ctl, &ChatShortcutController::sent);
        port.pressChatKey("F5");
        QCOMPARE(port.chatSent, QStringList{"/hideout"});
        QCOMPARE(sent.count(), 1);
        QCOMPARE(sent.at(0).at(0).toString(), QStringLiteral("F5"));
        // Three presses, three messages: one each, never more.
        port.pressChatKey("F5");
        port.pressChatKey("F5");
        QCOMPARE(port.chatSent.size(), 3);
        QCOMPARE(port.chatAttempts, 3);
        // Nothing else reaches the game or the clipboard.
        QCOMPARE(port.sendAttempts, 0);
        QCOMPARE(port.reads, 0);
    }

    void press_ignored_repeat_background_unknown_failed()
    {
        StoreRig rig;
        FakeGamePort port;
        ChatShortcutController ctl(&port, &rig.store);
        QSignalSpy ignored(&ctl, &ChatShortcutController::ignored);

        ctl.onPressed(key("F5"), /*autoRepeat=*/true);
        QCOMPARE(port.chatAttempts, 0);

        port.front = false; // a browser in front: no message
        ctl.onPressed(key("F5"));
        QCOMPARE(port.chatAttempts, 0);
        port.front = true;

        ctl.onPressed(key("F6")); // not a shortcut
        QCOMPARE(port.chatAttempts, 0);

        QCOMPARE(rig.store.remove(0), QString()); // removed meanwhile
        ctl.onPressed(key("F5"));
        QCOMPARE(port.chatAttempts, 0);

        QCOMPARE(rig.store.add("F5", "/hideout"), QString());
        port.chatSendSucceeds = false; // e.g. the game left the front at the last moment
        QSignalSpy sent(&ctl, &ChatShortcutController::sent);
        ctl.onPressed(key("F5"));
        QCOMPARE(port.chatAttempts, 1); // tried once, not retried
        QCOMPARE(sent.count(), 0);
        QCOMPARE(ignored.count(), 5);
    }

    // ---- client.ini (CMD-1) ----

    void config_defaultCreated_roundTrip()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("client.ini");
        ClientConfig cfg = ClientConfig::load(path);
        QCOMPARE(cfg.chatShortcuts, defaultShortcuts());
        QVERIFY(cfg.warnings.isEmpty());
        QCOMPARE(ClientConfig::load(path).chatShortcuts, defaultShortcuts()); // written to the file

        const QList<Shortcut> list{Shortcut{key("F5"), "/hideout"},
                                   Shortcut{key("Ctrl+Alt+H"), QStringLiteral("@Some_Player hi; \"quoted\" é, 50%")},
                                   Shortcut{key("Shift+F6"), "  /menagerie"}};
        QString error;
        QVERIFY(ClientConfig::saveChatShortcuts(path, list, &error));
        cfg = ClientConfig::load(path);
        QCOMPARE(cfg.chatShortcuts.size(), 3);
        QCOMPARE(cfg.chatShortcuts.at(1), list.at(1));
        QCOMPARE(cfg.chatShortcuts.at(2).text, QStringLiteral("/menagerie")); // trimmed on load
        QCOMPARE(cfg.priceCheckHotkey, kCtrlD); // the rest of the file is kept

        // Removing everything stays empty (no default added back).
        QVERIFY(ClientConfig::saveChatShortcuts(path, {}, &error));
        QVERIFY(ClientConfig::load(path).chatShortcuts.isEmpty());
    }

    void config_badEntriesSkipped()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("client.ini");
        {
            QSettings ini(path, QSettings::IniFormat);
            ini.setValue("price_check/hotkey", "F5");
            ini.beginWriteArray("chat_shortcuts", 5);
            const QStringList keys{"F6", "F6", "F5", "H", "F7"};
            const QStringList texts{"/menagerie", "/delve", "/hideout", "/x", "two\nlines"};
            for (int i = 0; i < 5; ++i) {
                ini.setArrayIndex(i);
                ini.setValue("key", keys[i]);
                ini.setValue("text", texts[i]);
            }
            ini.endArray();
        }
        const ClientConfig cfg = ClientConfig::load(path);
        QCOMPARE(cfg.chatShortcuts, (QList<Shortcut>{Shortcut{key("F6"), "/menagerie"}}));
        QCOMPARE(cfg.warnings.size(), 4); // duplicate, price hotkey clash, bare letter, line break
        QVERIFY(cfg.warnings.at(0).startsWith("chat_shortcuts 2 (F6)"));
    }

    void config_defaultSkippedWhenPriceHotkeyIsF5()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("client.ini");
        {
            QSettings ini(path, QSettings::IniFormat);
            ini.setValue("price_check/hotkey", "F5");
        }
        QVERIFY(ClientConfig::load(path).chatShortcuts.isEmpty());
    }

    // ---- The Shortcuts tab (offscreen) ----

    void panel_addEditRemove_andRefusals()
    {
        StoreRig rig;
        ShortcutsPanel panel(&rig.store);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QTableWidget *t = panel.table();
        QCOMPARE(t->rowCount(), 1);
        QCOMPARE(t->item(0, 0)->text(), QStringLiteral("F5"));
        QCOMPARE(t->item(0, 1)->text(), QStringLiteral("/hideout"));
        QVERIFY(!panel.saveButton()->isEnabled());
        QVERIFY(!panel.removeButton()->isEnabled());

        // Refused: duplicate key. Shown in plain words; nothing saved.
        panel.keyEdit()->setText("F5");
        panel.textEdit()->setText("/menagerie");
        panel.addButton()->click();
        QVERIFY(panel.messageIsError());
        QVERIFY(panel.messageText().contains("F5 already sends"));
        QCOMPARE(t->rowCount(), 1);
        QVERIFY(rig.saves.isEmpty());

        // Refused: too long.
        panel.keyEdit()->setText("F6");
        panel.textEdit()->setText(QString(250, 'a'));
        panel.addButton()->click();
        QVERIFY(panel.messageText().contains("limit is 200"));
        QVERIFY(rig.saves.isEmpty());

        // Added.
        panel.textEdit()->setText("/menagerie");
        panel.addButton()->click();
        QVERIFY(!panel.messageIsError());
        QCOMPARE(panel.messageText(), QStringLiteral("Added: F6 sends \"/menagerie\"."));
        QCOMPARE(t->rowCount(), 2);
        QCOMPARE(rig.saves.size(), 1);

        // Select row 0: the form shows it; edit it.
        t->selectRow(0);
        QCOMPARE(panel.keyEdit()->text(), QStringLiteral("F5"));
        QCOMPARE(panel.textEdit()->text(), QStringLiteral("/hideout"));
        QVERIFY(panel.saveButton()->isEnabled());
        panel.keyEdit()->setText("ctrl+d");
        panel.saveButton()->click();
        QVERIFY(panel.messageText().contains("price-check hotkey"));
        QCOMPARE(t->item(0, 0)->text(), QStringLiteral("F5"));
        panel.keyEdit()->setText("f8");
        panel.saveButton()->click();
        QCOMPARE(panel.messageText(), QStringLiteral("Saved: F8 sends \"/hideout\"."));
        QCOMPARE(t->item(0, 0)->text(), QStringLiteral("F8"));
        QCOMPARE(rig.store.shortcuts().at(0).key, key("F8"));

        // Remove it.
        t->selectRow(0);
        panel.removeButton()->click();
        QCOMPARE(panel.messageText(), QStringLiteral("Removed the F8 shortcut."));
        QCOMPARE(t->rowCount(), 1);
        QCOMPARE(t->item(0, 0)->text(), QStringLiteral("F6"));
        QCOMPARE(rig.saves.size(), 3);

        // A save failure is reported and changes nothing.
        rig.saveWorks = false;
        panel.keyEdit()->setText("F9");
        panel.textEdit()->setText("/delve");
        panel.addButton()->click();
        QVERIFY(panel.messageIsError());
        QVERIFY(panel.messageText().contains("Couldn't save"));
        QCOMPARE(t->rowCount(), 1);

        panel.showKeyUnavailable("F6");
        QVERIFY(panel.unavailableText().contains("F6 is held by another program"));
        QVERIFY(!panel.grab().isNull());
    }

    void commandCenter_hasShortcutsTab()
    {
        StoreRig rig;
        BackendCommand cmd;
        BackendConnection conn(cmd);
        CommandCenterWindow w(&conn);
        ShortcutsPanel *p = w.addShortcutsTab(&rig.store);
        QVERIFY(p);
        QCOMPARE(w.addShortcutsTab(&rig.store), p); // once
        auto *tabs = w.tabs();
        QCOMPARE(tabs->count(), 4);
        QCOMPARE(tabs->tabText(2), QStringLiteral("Shortcuts"));
        QCOMPARE(tabs->tabText(3), QStringLiteral("Backend log"));
    }

    // ---- The read-only price-check row (0.4.1) ----

    void panel_priceCheckRow_showsConfiguredKey_readOnly()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("client.ini");
        {
            QSettings ini(path, QSettings::IniFormat);
            ini.setValue("price_check/hotkey", "Alt+F2"); // a user's own key, read as before
        }
        const ClientConfig cfg = ClientConfig::load(path);
        QList<QList<Shortcut>> saves;
        ChatShortcutStore store(cfg.chatShortcuts, cfg.priceCheckHotkey, [&](const QList<Shortcut> &l, QString *) {
            saves << l;
            return true;
        });
        ShortcutsPanel panel(&store);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));

        QTableWidget *row = panel.priceCheckTable();
        QVERIFY(row);
        QCOMPARE(row->rowCount(), 1);
        QCOMPARE(row->item(0, 0)->text(), QStringLiteral("Alt+F2"));
        QCOMPARE(row->item(0, 1)->text(), QStringLiteral("Price-checks the item under the cursor"));
        QCOMPARE(row->horizontalHeaderItem(1)->text(), QStringLiteral("Price check"));
        // Above the chat shortcuts table.
        QVERIFY(row->mapTo(&panel, QPoint(0, 0)).y() < panel.table()->mapTo(&panel, QPoint(0, 0)).y());
        // Not editable or selectable, no focus, no editor.
        for (int c = 0; c < 2; ++c) {
            QVERIFY(!(row->item(0, c)->flags() & Qt::ItemIsEditable));
            QVERIFY(!(row->item(0, c)->flags() & Qt::ItemIsSelectable));
        }
        QCOMPARE(row->editTriggers(), QAbstractItemView::NoEditTriggers);
        QCOMPARE(row->selectionMode(), QAbstractItemView::NoSelection);
        QCOMPARE(row->focusPolicy(), Qt::NoFocus);
        row->editItem(row->item(0, 0));
        QTest::mouseDClick(row->viewport(), Qt::LeftButton, {}, row->visualItemRect(row->item(0, 0)).center());
        QVERIFY(row->findChildren<QLineEdit *>().isEmpty());
        QCOMPARE(row->item(0, 0)->text(), QStringLiteral("Alt+F2"));
        // The whole row is visible (header + one row, no scroll bar).
        QVERIFY(row->visualItemRect(row->item(0, 0)).bottom() <= row->viewport()->height());

        // The clash check still holds: a chat shortcut can't use the price-check key.
        panel.keyEdit()->setText("alt+f2");
        panel.textEdit()->setText("/delve");
        panel.addButton()->click();
        QVERIFY(panel.messageIsError());
        QVERIFY2(panel.messageText().contains("Alt+F2 is the price-check hotkey"), qPrintable(panel.messageText()));
        QVERIFY(saves.isEmpty());
        QCOMPARE(panel.table()->rowCount(), 1);
        // Nothing about the key was written back.
        QCOMPARE(QSettings(path, QSettings::IniFormat).value("price_check/hotkey").toString(), QStringLiteral("Alt+F2"));
    }
};

QTEST_MAIN(TestChatShortcuts)
#include "tst_chat_shortcuts.moc"
