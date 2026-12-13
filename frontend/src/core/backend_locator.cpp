#include "core/backend_locator.h"

#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

namespace qs {

QString BackendCommand::display() const
{
    QStringList parts{QDir::toNativeSeparators(program)};
    for (const QString &a : arguments)
        parts << (a.contains(QLatin1Char(' ')) ? QStringLiteral("\"%1\"").arg(a) : a);
    return parts.join(QLatin1Char(' '));
}

bool BackendLocator::isBatchFile(const QString &program)
{
    const QString suffix = QFileInfo(program).suffix().toLower();
    return suffix == QLatin1String("bat") || suffix == QLatin1String("cmd");
}

QStringList BackendLocator::devErlArguments(const QString &elixirLib, const QStringList &mixArgs)
{
    const QString lib = QDir::cleanPath(elixirLib);
    const QString mixScript = QDir::cleanPath(lib + QStringLiteral("/../bin/mix"));
    QStringList args{
        QStringLiteral("-noshell"),
        QStringLiteral("-elixir_root"), QDir::toNativeSeparators(lib),
        QStringLiteral("-pa"), QDir::toNativeSeparators(lib + QStringLiteral("/elixir/ebin")),
        QStringLiteral("-s"), QStringLiteral("elixir"), QStringLiteral("start_cli"),
        QStringLiteral("-extra"), QDir::toNativeSeparators(mixScript),
    };
    args << mixArgs;
    return args;
}

BackendCommand BackendLocator::releaseCommand(const QString &releaseDir)
{
    BackendCommand cmd;
    const QDir b(QDir::cleanPath(releaseDir));
    const QString dataPath = b.filePath(QStringLiteral("releases/start_erl.data"));
    if (releaseDir.isEmpty() || !QFileInfo::exists(dataPath))
        return cmd; // not a release: no mode, no error
    cmd.mode = QStringLiteral("release");
    const QString shown = QDir::toNativeSeparators(dataPath);

    QFile f(dataPath);
    if (!f.open(QIODevice::ReadOnly)) {
        cmd.error = QStringLiteral("%1 can't be read").arg(shown);
        return cmd;
    }
    const QString text = QString::fromUtf8(f.read(256)).trimmed();
    const QStringList parts = text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    // Plain version tokens only, so nothing can point outside the folder.
    static const QRegularExpression token(QStringLiteral("^[0-9A-Za-z][0-9A-Za-z._+-]*$"));
    if (parts.size() != 2 || !token.match(parts[0]).hasMatch() || !token.match(parts[1]).hasMatch()
        || parts[0].contains(QStringLiteral("..")) || parts[1].contains(QStringLiteral(".."))) {
        cmd.error = QStringLiteral("%1 should hold \"<ERTS version> <release version>\" but holds \"%2\"")
                        .arg(shown, text.left(80));
        return cmd;
    }
    const QString erts = parts[0];
    const QString vsn = parts[1];
    const QString erl = b.filePath(QStringLiteral("erts-%1/bin/erl.exe").arg(erts));
    const QString rel = b.filePath(QStringLiteral("releases/%1").arg(vsn));
    const struct {
        QString path;
        const char *what;
    } needed[] = {
        {erl, "erl.exe"},
        {rel + QStringLiteral("/start.boot"), "start.boot"},
        {rel + QStringLiteral("/sys.config"), "sys.config"},
        {rel + QStringLiteral("/vm.args"), "vm.args"},
        {b.filePath(QStringLiteral("lib")), "lib folder"},
    };
    for (const auto &n : needed) {
        if (!QFileInfo::exists(n.path)) {
            cmd.error = QStringLiteral("the backend release is incomplete: %1 is missing (%2)")
                            .arg(QLatin1String(n.what), QDir::toNativeSeparators(n.path));
            return cmd;
        }
    }
    const auto native = [](const QString &p) { return QDir::toNativeSeparators(QDir::cleanPath(p)); };
    cmd.program = native(erl);
    cmd.workingDirectory = native(b.path());
    cmd.arguments = {
        QStringLiteral("-config"), native(rel + QStringLiteral("/sys")),
        QStringLiteral("-boot"), native(rel + QStringLiteral("/start")),
        QStringLiteral("-boot_var"), QStringLiteral("RELEASE_LIB"), native(b.filePath(QStringLiteral("lib"))),
        QStringLiteral("-args_file"), native(rel + QStringLiteral("/vm.args")),
        QStringLiteral("-noshell"),
        QStringLiteral("-s"), QStringLiteral("elixir"), QStringLiteral("start_cli"),
        QStringLiteral("-mode"), QStringLiteral("embedded"),
        QStringLiteral("-extra"), QStringLiteral("--no-halt"),
    };
    return cmd;
}

BackendCommand BackendLocator::resolveInstalled(const QString &appDir)
{
    const QString dir = appDir.isEmpty() ? QString() : QDir(appDir).filePath(QStringLiteral("backend"));
    BackendCommand cmd = releaseCommand(dir);
    if (cmd.mode == QLatin1String("release")) {
        if (!cmd.ok())
            cmd.error = QStringLiteral("The backend that came with Quicksilver can't start: %1. Reinstall "
                                       "Quicksilver.")
                            .arg(cmd.error);
        return cmd;
    }
    cmd.mode = QStringLiteral("release");
    cmd.error = QStringLiteral("The backend that came with Quicksilver is missing (%1). Reinstall Quicksilver.")
                    .arg(QDir::toNativeSeparators(dir.isEmpty() ? QStringLiteral("backend") : dir));
    return cmd;
}

#ifdef QS_DEV_BACKEND
namespace {

// Searches only the PATH of `env` (QStandardPaths::findExecutable would fall
// back to this process's PATH when the list is empty).
QString findOnPath(const QProcessEnvironment &env, const QString &name)
{
    const QStringList path = env.value(QStringLiteral("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts);
    return path.isEmpty() ? QString() : QStandardPaths::findExecutable(name, path);
}

QString findBackendDir(const QString &appDir, const QString &sourceDir)
{
    QDir dir(appDir);
    for (int i = 0; i < 8 && !appDir.isEmpty(); ++i) {
        if (QFileInfo::exists(dir.filePath(QStringLiteral("backend/mix.exs"))))
            return dir.filePath(QStringLiteral("backend"));
        if (!dir.cdUp())
            break;
    }
    if (!sourceDir.isEmpty()) {
        const QString candidate = QDir::cleanPath(sourceDir + QStringLiteral("/../backend"));
        if (QFileInfo::exists(candidate + QStringLiteral("/mix.exs")))
            return candidate;
    }
    return {};
}

QString findElixirLib(const QProcessEnvironment &env)
{
    const QString fromEnv = env.value(QStringLiteral("QUICKSILVER_ELIXIR_ROOT"));
    if (!fromEnv.isEmpty())
        return fromEnv;
    for (const QString &name : {QStringLiteral("elixir.bat"), QStringLiteral("elixir")}) {
        const QString exe = findOnPath(env, name);
        if (!exe.isEmpty())
            return QDir::cleanPath(QFileInfo(exe).absolutePath() + QStringLiteral("/../lib"));
    }
    return {};
}

} // namespace

BackendCommand BackendLocator::resolve(const QProcessEnvironment &env, const QString &appDir,
                                       const QString &sourceDir)
{
    BackendCommand cmd;

    const QString explicitExe = env.value(QStringLiteral("QUICKSILVER_BACKEND_EXE"));
    if (!explicitExe.isEmpty()) {
        cmd.mode = QStringLiteral("explicit");
        cmd.program = explicitExe;
        cmd.arguments = QProcess::splitCommand(env.value(QStringLiteral("QUICKSILVER_BACKEND_ARGS")));
        cmd.workingDirectory = env.value(QStringLiteral("QUICKSILVER_BACKEND_DIR"));
        if (cmd.workingDirectory.isEmpty())
            cmd.workingDirectory = QFileInfo(explicitExe).absolutePath();
        if (isBatchFile(explicitExe))
            cmd.error = QStringLiteral("QUICKSILVER_BACKEND_EXE points at a batch file (%1). "
                                       "Batch files run through cmd.exe, which breaks the backend's pipes; "
                                       "point it at an .exe instead.")
                            .arg(QDir::toNativeSeparators(explicitExe));
        else if (!QFileInfo(explicitExe).isFile())
            cmd.error = QStringLiteral("QUICKSILVER_BACKEND_EXE not found: %1")
                            .arg(QDir::toNativeSeparators(explicitExe));
        return cmd;
    }

    // Release mode: <appDir>/backend is a mix release (the installed app),
    // unless a developer chose a backend folder.
    QString releaseProblem;
    if (!appDir.isEmpty() && env.value(QStringLiteral("QUICKSILVER_BACKEND_DIR")).isEmpty()) {
        BackendCommand rel = releaseCommand(QDir(appDir).filePath(QStringLiteral("backend")));
        if (rel.mode == QLatin1String("release")) {
            if (rel.ok())
                return rel;
            releaseProblem = rel.error;
            cmd.notes << QStringLiteral("Backend release skipped, trying the development backend instead: %1.")
                             .arg(rel.error);
        }
    }

    cmd.mode = QStringLiteral("dev");
    QString backendDir = env.value(QStringLiteral("QUICKSILVER_BACKEND_DIR"));
    if (backendDir.isEmpty())
        backendDir = findBackendDir(appDir, sourceDir);
    if (backendDir.isEmpty() || !QFileInfo::exists(backendDir + QStringLiteral("/mix.exs"))) {
        // An installed app with a damaged release: say that, not the dev hint.
        cmd.error = releaseProblem.isEmpty()
                        ? QStringLiteral("Can't find the backend. Set QUICKSILVER_BACKEND_DIR to the backend folder "
                                         "(the one with mix.exs), or QUICKSILVER_BACKEND_EXE to a backend executable.")
                        : QStringLiteral("The backend that came with Quicksilver can't start: %1. Reinstall "
                                         "Quicksilver.")
                              .arg(releaseProblem);
        return cmd;
    }
    cmd.workingDirectory = QDir::cleanPath(backendDir);

    QString erl = env.value(QStringLiteral("QUICKSILVER_ERL"));
    if (erl.isEmpty())
        erl = findOnPath(env, QStringLiteral("erl"));
    if (erl.isEmpty() || isBatchFile(erl)) {
        cmd.error = QStringLiteral("Can't find erl.exe (Erlang/OTP). Put it on PATH or set QUICKSILVER_ERL.");
        return cmd;
    }

    const QString elixirLib = findElixirLib(env);
    if (elixirLib.isEmpty() || !QFileInfo::exists(elixirLib + QStringLiteral("/elixir/ebin"))) {
        cmd.error = QStringLiteral("Can't find Elixir. Put elixir on PATH or set QUICKSILVER_ELIXIR_ROOT "
                                   "to Elixir's lib folder.");
        return cmd;
    }

    cmd.program = erl;
    cmd.arguments = devErlArguments(elixirLib, {QStringLiteral("run"), QStringLiteral("--no-halt")});
    return cmd;
}
#endif // QS_DEV_BACKEND

} // namespace qs
