#pragma once
// Decides which program starts the backend.
// Release builds use resolveInstalled() only: mode 2 below, nothing else.
// Development builds (QS_DEV_BACKEND) use resolve(): three modes, in this order:
//
// 1. Explicit:
//      QUICKSILVER_BACKEND_EXE   program to run (must not be a .bat/.cmd)
//      QUICKSILVER_BACKEND_ARGS  optional arguments, split like a command line
//      QUICKSILVER_BACKEND_DIR   optional working directory (default: the exe's dir)
//
// 2. Release (B6/F7; the installed app): <appDir>\backend is a `mix release`
//    with ERTS included, found by <B>\releases\start_erl.data ("<ERTS> <VSN>",
//    e.g. "15.2 0.1.0"). Runs, with working directory <B>:
//      <B>\erts-<ERTS>\bin\erl.exe -config <B>\releases\<VSN>\sys
//        -boot <B>\releases\<VSN>\start -boot_var RELEASE_LIB <B>\lib
//        -args_file <B>\releases\<VSN>\vm.args -noshell -s elixir start_cli
//        -mode embedded -extra --no-halt
//    Never bin\quicksilver.bat (cmd.exe in between). Skipped when
//    QUICKSILVER_BACKEND_DIR is set (a developer's explicit dev choice). A
//    release folder that is there but unusable (malformed start_erl.data, a
//    missing erl.exe / boot / config / vm.args) falls back to the dev lookup,
//    with the reason in BackendCommand::notes.
//
// 3. Development (default): `mix run --no-halt` in backend/, started as
//    erl.exe directly with the arguments elixir.bat would build (the same way
//    backend/test/e2e/launch_e2e_test.exs does it). cmd.exe is never in
//    between: its AutoRun hook and batch-file stdio handling break the pipes.
//      QUICKSILVER_BACKEND_DIR   backend/ (default: searched upward from the
//                                exe's dir, then the source tree)
//      QUICKSILVER_ERL           erl.exe (default: from PATH)
//      QUICKSILVER_ELIXIR_ROOT   Elixir's lib/ dir (default: <elixir on PATH>/../lib)

#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

namespace qs {

struct BackendCommand {
    QString program;
    QStringList arguments;
    QString workingDirectory;
    QString mode;  // "explicit", "release" or "dev"
    QString error; // non-empty: the command could not be resolved
    QStringList notes; // why a release folder was skipped (logged at start-up)
    bool ok() const { return error.isEmpty(); }
    QString display() const; // for logs and the UI
};

class BackendLocator {
public:
    // Release builds (SECURITY_REVIEW #3): only the bundled release in
    // <appDir>ackend. No environment overrides, no parent-folder search,
    // no build path. A missing or broken release is an error that says to
    // reinstall. Available in every build (tests run it in Debug).
    static BackendCommand resolveInstalled(const QString &appDir);

#ifdef QS_DEV_BACKEND
    // Development builds only (QS_DEV_BACKEND: every config except Release):
    // explicit > release > dev, as described above. `appDir` is where
    // Quicksilver.exe lives; `sourceDir` is the frontend source dir baked in
    // at build time (dev fallback). Both may be empty.
    static BackendCommand resolve(const QProcessEnvironment &env, const QString &appDir,
                                  const QString &sourceDir);
#endif

    // The erl.exe arguments that run `mix <mixArgs>` with Elixir at `elixirLib`.
    static QStringList devErlArguments(const QString &elixirLib, const QStringList &mixArgs);

    // The release command for the backend folder `releaseDir` (<appDir>/backend).
    // ok() false with error set when it isn't a usable release; error is
    // empty and mode is empty when there's no release there at all.
    static BackendCommand releaseCommand(const QString &releaseDir);

    // True for programs that would run through cmd.exe (.bat / .cmd).
    static bool isBatchFile(const QString &program);
};

} // namespace qs
