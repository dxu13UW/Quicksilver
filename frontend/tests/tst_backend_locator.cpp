// BackendLocator: which program starts the backend.
// Requirements: CON-1 (the client starts the backend), INS-2 (the installed
// backend release runs without Elixir). Also the LOG handoff
// rule: never launch the backend through a .bat via cmd.exe.

#include "core/backend_locator.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace qs;

namespace {
void touch(const QString &path)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
}

// A mix release layout under <appDir>/backend; returns that folder.
QString makeRelease(const QString &appDir, const QByteArray &startErlData = "15.2 0.1.0\r\n")
{
    const QString b = appDir + "/backend";
    touch(b + "/erts-15.2/bin/erl.exe");
    touch(b + "/bin/quicksilver.bat");
    for (const char *f : {"start.boot", "sys.config", "vm.args"})
        touch(b + "/releases/0.1.0/" + f);
    QDir().mkpath(b + "/lib/quicksilver-0.1.0/ebin");
    QFile data(b + "/releases/start_erl.data");
    if (data.open(QIODevice::WriteOnly))
        data.write(startErlData);
    return b;
}
} // namespace

class TestBackendLocator : public QObject {
    Q_OBJECT
private:
    QTemporaryDir m_tmp;
    QString m_erl, m_elixirBin, m_backend;

private slots:
    void initTestCase()
    {
        QVERIFY(m_tmp.isValid());
        // A fake Erlang + Elixir install and repo layout.
        m_erl = m_tmp.filePath("erl/bin/erl.exe");
        touch(m_erl);
        m_elixirBin = m_tmp.filePath("elixir/bin");
        touch(m_elixirBin + "/elixir.bat");
        touch(m_elixirBin + "/mix");
        QDir().mkpath(m_tmp.filePath("elixir/lib/elixir/ebin"));
        m_backend = m_tmp.filePath("repo/backend");
        touch(m_backend + "/mix.exs");
        QDir().mkpath(m_tmp.filePath("repo/frontend/build"));
    }

    QProcessEnvironment devEnv()
    {
        QProcessEnvironment env;
        env.insert("PATH", QDir::toNativeSeparators(QFileInfo(m_erl).absolutePath()) + QDir::listSeparator() +
                               QDir::toNativeSeparators(m_elixirBin));
        return env;
    }

    void dev_findsBackendUpwardFromExeDir()
    {
        const auto cmd = BackendLocator::resolve(devEnv(), m_tmp.filePath("repo/frontend/build"), {});
        QVERIFY2(cmd.ok(), qPrintable(cmd.error));
        QCOMPARE(cmd.mode, QStringLiteral("dev"));
        QCOMPARE(QFileInfo(cmd.program).fileName().toLower(), QStringLiteral("erl.exe"));
        QCOMPARE(QDir::cleanPath(cmd.workingDirectory), QDir::cleanPath(m_backend));
        // erl args mirror elixir.bat + backend/test/e2e/launch_e2e_test.exs.
        const QStringList a = cmd.arguments;
        QCOMPARE(a.first(), QStringLiteral("-noshell"));
        QVERIFY(a.contains("-elixir_root"));
        QCOMPARE(QDir::cleanPath(QDir::fromNativeSeparators(a[a.indexOf("-elixir_root") + 1])),
                 QDir::cleanPath(m_tmp.filePath("elixir/lib")));
        QCOMPARE(QDir::fromNativeSeparators(a[a.indexOf("-pa") + 1]),
                 QDir::cleanPath(m_tmp.filePath("elixir/lib/elixir/ebin")));
        const int s = a.indexOf("-s");
        QCOMPARE(a.mid(s, 3), (QStringList{"-s", "elixir", "start_cli"}));
        const int extra = a.indexOf("-extra");
        QVERIFY(extra > s);
        QCOMPARE(QDir::fromNativeSeparators(a[extra + 1]), QDir::cleanPath(m_tmp.filePath("elixir/bin/mix")));
        QCOMPARE(a.mid(extra + 2), (QStringList{"run", "--no-halt"}));
    }

    void dev_sourceDirFallback()
    {
        const auto cmd = BackendLocator::resolve(devEnv(), m_tmp.path(), m_tmp.filePath("repo/frontend"));
        QVERIFY2(cmd.ok(), qPrintable(cmd.error));
        QCOMPARE(QDir::cleanPath(cmd.workingDirectory), QDir::cleanPath(m_backend));
    }

    void dev_envOverrides()
    {
        QProcessEnvironment env; // empty PATH: everything from overrides
        env.insert("QUICKSILVER_BACKEND_DIR", m_backend);
        env.insert("QUICKSILVER_ERL", m_erl);
        env.insert("QUICKSILVER_ELIXIR_ROOT", m_tmp.filePath("elixir/lib"));
        const auto cmd = BackendLocator::resolve(env, {}, {});
        QVERIFY2(cmd.ok(), qPrintable(cmd.error));
        QCOMPARE(cmd.program, m_erl);
    }

    void dev_missingPieces()
    {
        QProcessEnvironment env;
        auto cmd = BackendLocator::resolve(env, {}, {});
        QVERIFY(!cmd.ok());
        QVERIFY(cmd.error.contains("backend"));

        env.insert("QUICKSILVER_BACKEND_DIR", m_backend);
        cmd = BackendLocator::resolve(env, {}, {});
        QVERIFY(!cmd.ok());
        QVERIFY(cmd.error.contains("erl.exe"));

        env.insert("QUICKSILVER_ERL", m_erl);
        cmd = BackendLocator::resolve(env, {}, {});
        QVERIFY(!cmd.ok());
        QVERIFY(cmd.error.contains("Elixir"));
    }

    void explicit_exe()
    {
        const QString exe = m_tmp.filePath("rel/bin/quicksilver_backend.exe");
        touch(exe);
        QProcessEnvironment env = devEnv();
        env.insert("QUICKSILVER_BACKEND_EXE", exe);
        env.insert("QUICKSILVER_BACKEND_ARGS", R"(start --flag "a b")");
        const auto cmd = BackendLocator::resolve(env, {}, {});
        QVERIFY2(cmd.ok(), qPrintable(cmd.error));
        QCOMPARE(cmd.mode, QStringLiteral("explicit"));
        QCOMPARE(cmd.program, exe);
        QCOMPARE(cmd.arguments, (QStringList{"start", "--flag", "a b"}));
        QCOMPARE(QDir::cleanPath(cmd.workingDirectory), QDir::cleanPath(m_tmp.filePath("rel/bin")));
    }

    void explicit_batchFileRejected_data()
    {
        QTest::addColumn<QString>("name");
        QTest::newRow("bat") << "quicksilver.bat";
        QTest::newRow("cmd") << "quicksilver.cmd";
        QTest::newRow("BAT upper") << "QUICKSILVER.BAT";
    }
    void explicit_batchFileRejected()
    {
        QFETCH(QString, name);
        const QString path = m_tmp.filePath("rel/bin/" + name);
        touch(path);
        QProcessEnvironment env;
        env.insert("QUICKSILVER_BACKEND_EXE", path);
        const auto cmd = BackendLocator::resolve(env, {}, {});
        QVERIFY(!cmd.ok());
        QVERIFY(cmd.error.contains("batch file"));
    }

    void explicit_missing()
    {
        QProcessEnvironment env;
        env.insert("QUICKSILVER_BACKEND_EXE", m_tmp.filePath("nope.exe"));
        const auto cmd = BackendLocator::resolve(env, {}, {});
        QVERIFY(!cmd.ok());
        QVERIFY(cmd.error.contains("not found"));
    }

    // ---- Release mode (B6/F7): <appDir>/backend is a mix release ----

    void release_exactCommand()
    {
        // Spaces in the path, like C:\Program Files\Quicksilver.
        const QString app = m_tmp.filePath("Program Files/Quicksilver");
        const QString b = makeRelease(app);
        const auto cmd = BackendLocator::resolve(devEnv(), app, {});
        QVERIFY2(cmd.ok(), qPrintable(cmd.error));
        QCOMPARE(cmd.mode, QStringLiteral("release"));
        QVERIFY(cmd.notes.isEmpty());
        const auto n = [&](const QString &rel) { return QDir::toNativeSeparators(QDir::cleanPath(b + "/" + rel)); };
        QCOMPARE(cmd.program, n("erts-15.2/bin/erl.exe"));
        QCOMPARE(cmd.workingDirectory, n("."));
        // Each path is one argument (QProcess quotes it); never a .bat.
        QCOMPARE(cmd.arguments, (QStringList{"-config", n("releases/0.1.0/sys"),
                                             "-boot", n("releases/0.1.0/start"),
                                             "-boot_var", "RELEASE_LIB", n("lib"),
                                             "-args_file", n("releases/0.1.0/vm.args"),
                                             "-noshell", "-s", "elixir", "start_cli",
                                             "-mode", "embedded", "-extra", "--no-halt"}));
        QVERIFY(!BackendLocator::isBatchFile(cmd.program));
        QVERIFY(cmd.display().contains("\"" + n("lib") + "\""));
    }

    void release_beforeDevLookup()
    {
        // The app sits inside a repo whose backend/ the dev lookup would find.
        const QString app = m_tmp.filePath("repo/app");
        makeRelease(app);
        const auto cmd = BackendLocator::resolve(devEnv(), app, m_tmp.filePath("repo/frontend"));
        QVERIFY2(cmd.ok(), qPrintable(cmd.error));
        QCOMPARE(cmd.mode, QStringLiteral("release"));
    }

    void release_overrides()
    {
        const QString app = m_tmp.filePath("ov/app");
        makeRelease(app);
        // QUICKSILVER_BACKEND_EXE still wins.
        const QString exe = m_tmp.filePath("ov/other/backend.exe");
        touch(exe);
        QProcessEnvironment env = devEnv();
        env.insert("QUICKSILVER_BACKEND_EXE", exe);
        QCOMPARE(BackendLocator::resolve(env, app, {}).mode, QStringLiteral("explicit"));
        // A developer's QUICKSILVER_BACKEND_DIR means the dev backend.
        env = devEnv();
        env.insert("QUICKSILVER_BACKEND_DIR", m_backend);
        const auto cmd = BackendLocator::resolve(env, app, {});
        QVERIFY2(cmd.ok(), qPrintable(cmd.error));
        QCOMPARE(cmd.mode, QStringLiteral("dev"));
        QVERIFY(cmd.notes.isEmpty());
    }

    void release_noFolder_noNote()
    {
        const auto cmd = BackendLocator::resolve(devEnv(), m_tmp.filePath("repo/frontend/build"), {});
        QCOMPARE(cmd.mode, QStringLiteral("dev"));
        QVERIFY(cmd.notes.isEmpty());
        QVERIFY(BackendLocator::releaseCommand(m_tmp.filePath("nowhere")).mode.isEmpty());
        QVERIFY(BackendLocator::releaseCommand({}).mode.isEmpty());
    }

    void release_malformed_fallsBackToDev_data()
    {
        QTest::addColumn<QByteArray>("data");
        QTest::addColumn<QString>("remove"); // a file to delete from the release
        QTest::addColumn<QString>("reason"); // in the note
        QTest::newRow("empty") << QByteArray() << "" << "start_erl.data";
        QTest::newRow("one word") << QByteArray("15.2\n") << "" << "start_erl.data";
        QTest::newRow("three words") << QByteArray("15.2 0.1.0 x") << "" << "start_erl.data";
        QTest::newRow("dotdot erts") << QByteArray("../x 0.1.0") << "" << "start_erl.data";
        QTest::newRow("dotdot vsn") << QByteArray("15.2 ..") << "" << "start_erl.data";
        QTest::newRow("slash") << QByteArray("15.2 a/b") << "" << "start_erl.data";
        QTest::newRow("other erts") << QByteArray("99.9 0.1.0") << "" << "erl.exe";
        QTest::newRow("no vm.args") << QByteArray("15.2 0.1.0") << "releases/0.1.0/vm.args" << "vm.args";
        QTest::newRow("no boot") << QByteArray("15.2 0.1.0") << "releases/0.1.0/start.boot" << "start.boot";
        QTest::newRow("no sys.config") << QByteArray("15.2 0.1.0") << "releases/0.1.0/sys.config" << "sys.config";
    }
    void release_malformed_fallsBackToDev()
    {
        QFETCH(QByteArray, data);
        QFETCH(QString, remove);
        QFETCH(QString, reason);
        // Inside the repo, so the dev lookup still finds repo/backend.
        const QString app = m_tmp.filePath(QStringLiteral("repo/bad-%1").arg(QTest::currentDataTag()).replace(' ', '_'));
        const QString b = makeRelease(app, data);
        if (!remove.isEmpty())
            QVERIFY(QFile::remove(b + "/" + remove));
        const auto cmd = BackendLocator::resolve(devEnv(), app, {});
        QVERIFY2(cmd.ok(), qPrintable(cmd.error));
        QCOMPARE(cmd.mode, QStringLiteral("dev"));
        QCOMPARE(cmd.notes.size(), 1);
        QVERIFY2(cmd.notes.first().startsWith("Backend release skipped, trying the development backend instead"),
                 qPrintable(cmd.notes.first()));
        QVERIFY2(cmd.notes.first().contains(reason), qPrintable(cmd.notes.first()));
    }

    void release_malformed_noDev_saysReinstall()
    {
        const QString app = m_tmp.filePath("alone/Quicksilver");
        makeRelease(app, "garbage");
        const auto cmd = BackendLocator::resolve(QProcessEnvironment(), app, {});
        QVERIFY(!cmd.ok());
        QVERIFY2(cmd.error.contains("Reinstall Quicksilver"), qPrintable(cmd.error));
        QVERIFY(cmd.error.contains("start_erl.data"));
    }

    // ---- Release builds (SECURITY_REVIEW #3): resolveInstalled ----

    void devBuild_hasDevLookup()
    {
        // Tests build in Debug, where the dev lookup is compiled in.
#ifndef QS_DEV_BACKEND
        QFAIL("QS_DEV_BACKEND should be defined in non-Release builds");
#endif
    }

    void installed_sameCommandAsRelease()
    {
        const QString app = m_tmp.filePath("inst/Program Files/Quicksilver");
        makeRelease(app);
        const auto cmd = BackendLocator::resolveInstalled(app);
        QVERIFY2(cmd.ok(), qPrintable(cmd.error));
        QCOMPARE(cmd.mode, QStringLiteral("release"));
        const auto viaResolve = BackendLocator::resolve(devEnv(), app, {});
        QCOMPARE(cmd.program, viaResolve.program);
        QCOMPARE(cmd.arguments, viaResolve.arguments);
        QCOMPARE(cmd.workingDirectory, viaResolve.workingDirectory);
    }

    void installed_noRelease_saysReinstall_neverDev()
    {
        // Inside the repo: the dev lookup would find repo/backend, but a
        // release build never looks there.
        const auto cmd = BackendLocator::resolveInstalled(m_tmp.filePath("repo/frontend/build"));
        QVERIFY(!cmd.ok());
        QCOMPARE(cmd.mode, QStringLiteral("release"));
        QVERIFY(cmd.program.isEmpty());
        QVERIFY2(cmd.error.contains("is missing") && cmd.error.contains("Reinstall Quicksilver"), qPrintable(cmd.error));
        QVERIFY(!BackendLocator::resolveInstalled({}).ok());
    }

    void installed_malformed_saysReinstall()
    {
        const QString app = m_tmp.filePath("repo/inst-bad");
        const QString b = makeRelease(app);
        QVERIFY(QFile::remove(b + "/releases/0.1.0/vm.args"));
        const auto cmd = BackendLocator::resolveInstalled(app);
        QVERIFY(!cmd.ok());
        QVERIFY(cmd.program.isEmpty());
        QVERIFY2(cmd.error.startsWith("The backend that came with Quicksilver can't start") && cmd.error.contains("vm.args")
                     && cmd.error.contains("Reinstall Quicksilver"),
                 qPrintable(cmd.error));
    }
};

QTEST_GUILESS_MAIN(TestBackendLocator)
#include "tst_backend_locator.moc"
