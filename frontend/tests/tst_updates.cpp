// In-app updates (0.5.0; PROTOCOL "Updates"), against fake_backend.h
// (offscreen). The installer launcher is always injected: no test starts a
// process, and the real platform::launchInstaller is never called.

#include "core/backend_connection.h"
#include "core/client_config.h"
#include "core/updates.h"
#include "fake_backend.h"
#include "ui/command_center_window.h"
#include "ui/update_banner.h"

#include <QAction>
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace qs;
using namespace qs::test;

namespace {
const QString kUrl = QStringLiteral("https://github.com/dxu13UW/Quicksilver/releases/tag/v0.5.1");

QJsonObject status(const QString &state, const QJsonObject &extra = {})
{
    QJsonObject o{{"state", state}, {"current", "0.5.0"}, {"checked_at", "2026-12-13T21:00:00Z"},
                  {"download_error", QJsonValue::Null}};
    for (auto it = extra.begin(); it != extra.end(); ++it)
        o.insert(it.key(), it.value());
    return o;
}

QJsonObject available(const QString &latest = "0.5.1", const QJsonValue &downloadError = QJsonValue::Null)
{
    return status("available", {{"latest", latest}, {"release_url", kUrl}, {"notes", "Fixes."},
                                {"download_error", downloadError}});
}

QString sha256Of(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

// A fake installer in a temp "updates" folder.
struct Installer {
    QTemporaryDir root;
    QString dir;
    QString path;
    QString sha;
    explicit Installer(const QString &name = "Quicksilver-Setup-0.5.1.exe", const QByteArray &data = "MZ fake")
    {
        dir = root.filePath("updates");
        QDir().mkpath(dir);
        path = QDir(dir).filePath(name);
        QFile f(path);
        f.open(QIODevice::WriteOnly);
        f.write(data);
        f.close();
        sha = sha256Of(data);
    }
    QJsonObject ready(const QString &latest = "0.5.1") const
    {
        return status("ready", {{"latest", latest},
                                {"release_url", kUrl},
                                {"notes", "<b>Bold?</b> No: plain.\nSecond line."},
                                {"installer_path", QDir::toNativeSeparators(path)},
                                {"sha256", sha}});
    }
};

struct WindowRig {
    FakeBackend fake;
    QTemporaryDir dir;
    BackendCommand cmd;
    BackendConnection conn{cmd};
    CommandCenterWindow w{&conn};
    QList<QPair<QString, QStringList>> launched;
    update::LaunchResult launchResult{true, false, {}};
    QList<QUrl> opened;

    explicit WindowRig(const QString &updatesCheck = QString())
    {
        const QString ini = dir.filePath("client.ini");
        if (!updatesCheck.isNull()) {
            QSettings s(ini, QSettings::IniFormat);
            s.setValue("updates/check", updatesCheck);
        }
        w.setSettingsPath(ini);
        // Never quit the test app, never start anything.
        QObject::disconnect(w.updateController(), &UpdateController::quitRequested, qApp, nullptr);
        w.updateController()->setLauncher([this](const QString &p, const QStringList &a) {
            launched.append({p, a});
            return launchResult;
        });
        w.updateBanner()->setUrlOpener([this](const QUrl &u) {
            opened << u;
            return true;
        });
    }
    bool connect()
    {
        conn.client()->open(fake.port(), QStringLiteral("t"));
        return QTest::qWaitFor([&] { return fake.countOf("update.check") == 1; }, 5000);
    }
    QJsonObject lastCheck() const { return fake.requestsOf("update.check").last(); }
    ui::UpdateBanner *banner() const { return w.updateBanner(); }
};
} // namespace

class TestUpdates : public QObject {
    Q_OBJECT
private slots:
    // ---- Pure rules ----

    void releaseUrl_onlyOurReleasesPage_data()
    {
        QTest::addColumn<QString>("url");
        QTest::addColumn<bool>("ok");
        QTest::newRow("tag") << kUrl << true;
        QTest::newRow("latest") << "https://github.com/dxu13UW/Quicksilver/releases/latest" << true;
        QTest::newRow("http") << "http://github.com/dxu13UW/Quicksilver/releases/tag/v1" << false;
        QTest::newRow("other repo") << "https://github.com/someone/Quicksilver/releases/tag/v1" << false;
        QTest::newRow("other host") << "https://github.com.evil.example/dxu13UW/Quicksilver/releases/x" << false;
        QTest::newRow("userinfo") << "https://github.com/dxu13UW/Quicksilver/releases/@evil.example" << true;
        QTest::newRow("dotdot") << "https://github.com/dxu13UW/Quicksilver/releases/../../../evil" << false;
        QTest::newRow("encoded dotdot") << "https://github.com/dxu13UW/Quicksilver/releases/%2e%2e/x" << false;
        QTest::newRow("space") << "https://github.com/dxu13UW/Quicksilver/releases/a b" << false;
        QTest::newRow("backslash") << "https://github.com/dxu13UW/Quicksilver/releases/\\evil" << false;
        QTest::newRow("javascript") << "javascript:alert(1)" << false;
        QTest::newRow("empty") << "" << false;
    }
    void releaseUrl_onlyOurReleasesPage()
    {
        QFETCH(QString, url);
        QFETCH(bool, ok);
        QCOMPARE(update::isSafeReleaseUrl(url), ok);
        if (ok) // whatever passes stays on github.com
            QCOMPARE(QUrl(url).host(), QStringLiteral("github.com"));
    }

    void status_parse_lenient_andWording()
    {
        const update::Status s = update::Status::fromJson(
            QJsonObject{{"state", "ready"}, {"latest", "0.5.1"}, {"sha256", 5}, {"notes", QJsonValue::Null}});
        QCOMPARE(s.state, update::State::Ready);
        QCOMPARE(s.latest, QStringLiteral("0.5.1"));
        QVERIFY(s.sha256.isEmpty());
        QVERIFY(s.notes.isEmpty());
        QCOMPARE(update::Status::fromJson(QJsonObject{{"state", "weird"}}).state, update::State::Unknown);
        QVERIFY(update::reasonText("offline").contains("offline"));
        QVERIFY(update::reasonText("tls").contains("certificate"));
        QCOMPARE(update::installerArguments(),
                 (QStringList{"/SILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/CLOSEAPPLICATIONS"}));
        for (const char *off : {"false", "0", "no", "OFF", " False "})
            QVERIFY2(!update::parseEnabled(QString::fromLatin1(off)), off);
        for (const char *on : {"true", "1", "", "yes", "whatever"})
            QVERIFY2(update::parseEnabled(QString::fromLatin1(on)), on);
        QVERIFY(update::defaultUpdatesDir(QProcessEnvironment())
                    .endsWith(QStringLiteral("Quicksilver/updates")));
    }

    void verifyInstaller_rules()
    {
        Installer inst;
        QString why;
        QCOMPARE(update::verifyInstaller(inst.path, inst.sha, inst.dir, &why), QDir::toNativeSeparators(inst.path));
        QVERIFY(why.isEmpty());
        QVERIFY(!update::verifyInstaller(inst.path, inst.sha.toUpper(), inst.dir, &why).isEmpty()); // hex case

        // Hash mismatch.
        QVERIFY(update::verifyInstaller(inst.path, sha256Of("other"), inst.dir, &why).isEmpty());
        QVERIFY(why.contains("checksum doesn't match"));
        // Bad or missing checksum.
        QVERIFY(update::verifyInstaller(inst.path, "abc", inst.dir, &why).isEmpty());
        QVERIFY(why.contains("checksum is missing"));
        // Outside the updates folder (a file with the right hash elsewhere).
        const QString outside = inst.root.filePath("Quicksilver-Setup-0.5.1.exe");
        QVERIFY(QFile::copy(inst.path, outside));
        QVERIFY(update::verifyInstaller(outside, inst.sha, inst.dir, &why).isEmpty());
        QVERIFY(why.contains("isn't in Quicksilver's updates folder"));
        // ".." that leaves the folder.
        QVERIFY(update::verifyInstaller(QDir(inst.dir).filePath("../Quicksilver-Setup-0.5.1.exe"), inst.sha,
                                        inst.dir, &why)
                    .isEmpty());
        QVERIFY(why.contains("updates folder"));
        // A subfolder isn't "directly inside".
        QDir(inst.dir).mkpath("sub");
        const QString nested = QDir(inst.dir).filePath("sub/Quicksilver-Setup-0.5.1.exe");
        QVERIFY(QFile::copy(inst.path, nested));
        QVERIFY(update::verifyInstaller(nested, inst.sha, inst.dir, &why).isEmpty());
        // Not an .exe.
        Installer msi("Quicksilver-Setup-0.5.1.msi");
        QVERIFY(update::verifyInstaller(msi.path, msi.sha, msi.dir, &why).isEmpty());
        QVERIFY(why.contains(".exe"));
        // Missing file / folder.
        QVERIFY(update::verifyInstaller(QDir(inst.dir).filePath("gone.exe"), inst.sha, inst.dir, &why).isEmpty());
        QVERIFY(why.contains("isn't there"));
        QVERIFY(update::verifyInstaller(inst.path, inst.sha, inst.root.filePath("nope"), &why).isEmpty());
        QVERIFY(update::verifyInstaller(QString(), inst.sha, inst.dir, &why).isEmpty());
    }

    void config_updatesCheck_defaultWritten_andRead()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("client.ini");
        QVERIFY(ClientConfig::load(path).updatesCheck);
        QCOMPARE(QSettings(path, QSettings::IniFormat).value("updates/check").toString(), QStringLiteral("true"));
        QVERIFY(ClientConfig::readUpdatesCheck(path));
        QSettings(path, QSettings::IniFormat).setValue("updates/check", "false");
        QVERIFY(!ClientConfig::load(path).updatesCheck);
        QVERIFY(!ClientConfig::readUpdatesCheck(path));
        QVERIFY(ClientConfig::readUpdatesCheck(dir.filePath("missing.ini")));
    }

    // ---- update.check after welcome ----

    void check_sentAfterWelcome_withIniValue()
    {
        {
            WindowRig rig; // no [updates] key: on
            QVERIFY(rig.connect());
            QCOMPARE(rig.lastCheck().value("payload").toObject(), (QJsonObject{{"enabled", true}}));
        }
        {
            WindowRig rig("false");
            QVERIFY(rig.connect());
            QCOMPARE(rig.lastCheck().value("payload").toObject(), (QJsonObject{{"enabled", false}}));
            // Off: even a ready push shows no banner.
            Installer inst;
            rig.fake.push("update.status", inst.ready());
            QTest::qWait(200);
            QVERIFY(!rig.banner()->bannerShown());
        }
        // Sent again after a reconnect (each welcome).
        WindowRig rig;
        QVERIFY(rig.connect());
        rig.fake.dropConnection();
        QTRY_VERIFY_WITH_TIMEOUT(!rig.conn.client()->isReady(), 5000);
        rig.conn.client()->open(rig.fake.port(), QStringLiteral("t"));
        QTRY_COMPARE_WITH_TIMEOUT(rig.fake.countOf("update.check"), 2, 5000);
    }

    // ---- The banner per state ----

    void banner_perState()
    {
        WindowRig rig;
        QVERIFY(rig.connect());
        Installer inst;
        auto *b = rig.banner();
        // The reply to the welcome check.
        rig.fake.reply(rig.lastCheck(), "update.status", status("checking"));
        QTest::qWait(150);
        QVERIFY(!b->bannerShown());
        for (const QJsonObject &s : {status("up_to_date"), status("failed", {{"download_error", "offline"}}),
                                     status("disabled"), available() /* downloading: no banner yet */}) {
            rig.fake.push("update.status", s);
            QTest::qWait(100);
            QVERIFY2(!b->bannerShown(), qPrintable(s.value("state").toString()));
        }

        rig.fake.push("update.status", inst.ready());
        QTRY_VERIFY_WITH_TIMEOUT(b->bannerShown(), 5000);
        QCOMPARE(b->text(), QStringLiteral("Quicksilver 0.5.1 is ready to install"));
        QVERIFY(b->whatsNewButton()->isVisibleTo(b));
        QVERIFY(b->installButton()->isVisibleTo(b));
        QVERIFY(b->laterButton()->isVisibleTo(b));
        QVERIFY(!b->downloadPageButton()->isVisibleTo(b));
        // At the top of the command center, above the connection card.
        rig.w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&rig.w));
        QVERIFY(b->mapTo(&rig.w, QPoint(0, 0)).y() < rig.w.findChild<QFrame *>("connectionCard")->mapTo(&rig.w, QPoint(0, 0)).y());

        // Available, but the download wasn't possible: the release page instead.
        rig.fake.push("update.status", available("0.5.1", "tls"));
        QTRY_COMPARE_WITH_TIMEOUT(b->text(), QStringLiteral("Quicksilver 0.5.1 is available"), 5000);
        QVERIFY(b->downloadPageButton()->isVisibleTo(b));
        QVERIFY(!b->installButton()->isVisibleTo(b));
        QVERIFY(!b->whatsNewButton()->isVisibleTo(b));
        b->downloadPageButton()->click();
        QCOMPARE(rig.opened, (QList<QUrl>{QUrl(kUrl)}));

        // An unsafe release_url is never opened; the releases page is.
        QJsonObject bad = available("0.5.1", "tls");
        bad["release_url"] = "https://evil.example/dxu13UW/Quicksilver/releases/x";
        rig.fake.push("update.status", bad);
        QTest::qWait(150);
        b->downloadPageButton()->click();
        QCOMPARE(rig.opened.last(), QUrl("https://github.com/dxu13UW/Quicksilver/releases/latest"));

        rig.fake.push("update.status", status("up_to_date"));
        QTRY_VERIFY_WITH_TIMEOUT(!b->bannerShown(), 5000);
        QVERIFY(rig.launched.isEmpty());
    }

    void banner_later_hidesUntilNewerVersion()
    {
        WindowRig rig;
        QVERIFY(rig.connect());
        Installer inst;
        auto *b = rig.banner();
        rig.fake.push("update.status", inst.ready("0.5.1"));
        QTRY_VERIFY_WITH_TIMEOUT(b->bannerShown(), 5000);
        b->laterButton()->click();
        QVERIFY(!b->bannerShown());
        // The same version again (hourly push): still hidden.
        rig.fake.push("update.status", inst.ready("0.5.1"));
        QTest::qWait(200);
        QVERIFY(!b->bannerShown());
        // A newer version: shown again.
        rig.fake.push("update.status", inst.ready("0.5.2"));
        QTRY_COMPARE_WITH_TIMEOUT(b->text(), QStringLiteral("Quicksilver 0.5.2 is ready to install"), 5000);
    }

    void whatsNew_plainText_andSafeLink()
    {
        WindowRig rig;
        QVERIFY(rig.connect());
        Installer inst;
        rig.fake.push("update.status", inst.ready());
        QTRY_VERIFY_WITH_TIMEOUT(rig.banner()->bannerShown(), 5000);
        rig.banner()->whatsNewButton()->click();
        ui::UpdateNotesDialog *d = rig.banner()->notesDialog();
        QVERIFY(d);
        QVERIFY(d->isVisible());
        QVERIFY(!d->isModal());
        QCOMPARE(d->notesView()->toPlainText(), QStringLiteral("<b>Bold?</b> No: plain.\nSecond line."));
        QVERIFY(d->notesView()->isReadOnly());
        QVERIFY(d->windowTitle().contains("0.5.1"));
        QVERIFY(d->openPageButton());
        d->openPageButton()->click();
        QCOMPARE(rig.opened, (QList<QUrl>{QUrl(kUrl)}));
        d->close();

        // An unsafe URL: no button at all.
        update::Status s = update::Status::fromJson(inst.ready());
        s.releaseUrl = QStringLiteral("https://evil.example/x");
        ui::UpdateNotesDialog unsafe(s, {});
        QVERIFY(!unsafe.openPageButton());
        s.notes.clear();
        ui::UpdateNotesDialog empty(s, {});
        QCOMPARE(empty.notesView()->toPlainText(), QStringLiteral("This release has no notes."));
    }

    // ---- Restart and update ----

    void install_verifiesThenLaunchesAndQuits()
    {
        WindowRig rig;
        QVERIFY(rig.connect());
        Installer inst;
        rig.w.updateController()->setUpdatesDir(inst.dir);
        QSignalSpy quit(rig.w.updateController(), &UpdateController::quitRequested);
        rig.fake.push("update.status", inst.ready());
        QTRY_VERIFY_WITH_TIMEOUT(rig.banner()->bannerShown(), 5000);
        rig.banner()->installButton()->click();
        QCOMPARE(rig.launched.size(), 1);
        QCOMPARE(rig.launched.first().first, QDir::toNativeSeparators(inst.path));
        QCOMPARE(rig.launched.first().second, update::installerArguments());
        QCOMPARE(quit.count(), 1);
        QVERIFY(rig.banner()->errorText().isEmpty());
    }

    void install_refused_hashMismatch_orOutsideFolder()
    {
        WindowRig rig;
        QVERIFY(rig.connect());
        Installer inst;
        rig.w.updateController()->setUpdatesDir(inst.dir);
        QSignalSpy quit(rig.w.updateController(), &UpdateController::quitRequested);

        // The file changed after the backend checked it.
        QJsonObject tampered = inst.ready();
        tampered["sha256"] = sha256Of("something else");
        rig.fake.push("update.status", tampered);
        QTRY_VERIFY_WITH_TIMEOUT(rig.banner()->bannerShown(), 5000);
        rig.banner()->installButton()->click();
        QVERIFY(rig.launched.isEmpty());
        QCOMPARE(quit.count(), 0);
        QVERIFY2(rig.banner()->errorText().contains("checksum doesn't match"), qPrintable(rig.banner()->errorText()));
        QVERIFY(rig.banner()->errorText().contains("Nothing was run"));

        // A path outside the updates folder, with a matching hash.
        Installer elsewhere;
        rig.fake.push("update.status", elsewhere.ready("0.5.2"));
        QTRY_COMPARE_WITH_TIMEOUT(rig.banner()->text(), QStringLiteral("Quicksilver 0.5.2 is ready to install"), 5000);
        rig.banner()->installButton()->click();
        QVERIFY(rig.launched.isEmpty());
        QVERIFY(rig.banner()->errorText().contains("isn't in Quicksilver's updates folder"));
        QCOMPARE(quit.count(), 0);
    }

    void install_startFailure_staysRunning()
    {
        WindowRig rig;
        QVERIFY(rig.connect());
        Installer inst;
        rig.w.updateController()->setUpdatesDir(inst.dir);
        QSignalSpy quit(rig.w.updateController(), &UpdateController::quitRequested);
        rig.fake.push("update.status", inst.ready());
        QTRY_VERIFY_WITH_TIMEOUT(rig.banner()->bannerShown(), 5000);

        rig.launchResult = update::LaunchResult{false, true, {}}; // UAC declined
        rig.banner()->installButton()->click();
        QCOMPARE(rig.launched.size(), 1);
        QVERIFY(rig.banner()->errorText().startsWith("Update cancelled"));
        QVERIFY(rig.banner()->installButton()->isEnabled());
        QCOMPARE(quit.count(), 0);

        rig.launchResult = update::LaunchResult{false, false, QStringLiteral("Windows error 2")};
        rig.banner()->installButton()->click();
        QVERIFY(rig.banner()->errorText().contains("couldn't be started (Windows error 2)"));
        QCOMPARE(quit.count(), 0);
        QVERIFY(rig.banner()->bannerShown()); // still offered

        // No launcher at all (never in the app): refused.
        rig.w.updateController()->setLauncher({});
        rig.banner()->installButton()->click();
        QVERIFY(rig.banner()->errorText().contains("can't be started"));
    }

    // ---- Help > Check for updates now ----

    void menu_checkNow()
    {
        WindowRig rig;
        QAction *a = rig.w.checkUpdatesAction();
        QVERIFY(a);
        QVERIFY(rig.w.railHelpMenu()->actions().contains(a));
        QVERIFY(rig.w.findChild<QMenu *>() != nullptr);
        bool inBar = false;
        for (QMenu *m : rig.w.findChildren<QMenu *>())
            if (m != rig.w.railHelpMenu() && m->actions().contains(a))
                inBar = true;
        QVERIFY(inBar);
        QCOMPARE(a->text(), QStringLiteral("Check for &updates now"));

        // Not connected yet: said so, nothing sent.
        a->trigger();
        QVERIFY(rig.banner()->noteText().contains("isn't connected"));
        QVERIFY(rig.banner()->noteIsError());

        QVERIFY(rig.connect());
        a->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(rig.fake.countOf("update.check"), 2, 5000);
        QCOMPARE(rig.lastCheck().value("payload").toObject(), (QJsonObject{{"enabled", true}}));
        QCOMPARE(rig.banner()->noteText(), QStringLiteral("Checking for updates…"));
        rig.fake.reply(rig.lastCheck(), "update.status", status("checking"));
        QTest::qWait(150);
        QCOMPARE(rig.banner()->noteText(), QStringLiteral("Checking for updates…"));
        rig.fake.push("update.status", status("up_to_date"));
        QTRY_COMPARE_WITH_TIMEOUT(rig.banner()->noteText(), QStringLiteral("You're up to date (0.5.0)."), 5000);
        QVERIFY(!rig.banner()->noteIsError());

        // A later hourly push doesn't produce a note.
        rig.banner()->showNote(QString(), false);
        rig.fake.push("update.status", status("up_to_date"));
        QTest::qWait(150);
        QVERIFY(rig.banner()->noteText().isEmpty());

        // Errors in plain words.
        a->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(rig.fake.countOf("update.check"), 3, 5000);
        rig.fake.reply(rig.lastCheck(), "update.status", status("failed", {{"download_error", "rate_limited"}}));
        QTRY_VERIFY_WITH_TIMEOUT(rig.banner()->noteText().contains("GitHub asked us to wait"), 5000);
        QVERIFY(rig.banner()->noteIsError());
        a->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(rig.fake.countOf("update.check"), 4, 5000);
        rig.fake.replyError(rig.lastCheck(), "unknown_type", "no");
        QTRY_VERIFY_WITH_TIMEOUT(rig.banner()->noteText().contains("can't check for updates"), 5000);
    }

    void menu_checkNow_whenTurnedOff_saysSo()
    {
        WindowRig rig("no");
        QVERIFY(rig.connect());
        rig.w.checkUpdatesAction()->trigger();
        QVERIFY(rig.banner()->noteText().contains("turned off in client.ini"));
        QTest::qWait(150);
        QCOMPARE(rig.fake.countOf("update.check"), 1); // only the welcome one, with enabled:false
    }

    void howToUse_mentionsUpdates()
    {
        const QString t = CommandCenterWindow::howToUseText("Ctrl+D", QString());
        QVERIFY(t.contains("Check for updates now"));
        QVERIFY(t.contains("asks before installing"));
    }
};

QTEST_MAIN(TestUpdates)
#include "tst_updates.moc"
