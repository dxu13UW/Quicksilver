# Backend release (B6)

A standard `mix release` with ERTS included: a plain folder that runs on a
Windows 10/11 x64 PC without Elixir or Erlang installed, from any location
(paths with spaces are fine, e.g. `C:\Program Files\Quicksilver\backend`).
Config: `releases/0` in `mix.exs`, plus `rel/vm.args.eex` and `rel/env.bat.eex`.

## Build
From `backend/` in Git Bash, with Elixir 1.18 / OTP 27 installed (the build
machine's ERTS is copied into the release):

```sh
MIX_ENV=prod mix deps.get
MIX_ENV=prod mix release --overwrite
```

Output: `backend/_build/prod/rel/quicksilver/` (git-ignored). Set
`MIX_BUILD_ROOT=<dir>` to build somewhere else, e.g. so a release build doesn't
share `_build` with a running `mix test`; the output is then
`<dir>/prod/rel/quicksilver/`. The installer copies that folder's contents to
`<appDir>\backend\`.

Size: about 27 MB (Erlang/OTP 27, ERTS 15.2). The release step
`drop_erts_debug_files/1` in `mix.exs` removes ERTS's `*.pdb` files and
`beam.debug.smp.dll` (about 27 MB more that is never loaded).
It also deletes the ERTS executables the backend never runs (`epmd`, `erl_call`,
`erlc`, `escript`, `erlsrv`, `heart`, `ct_run`, `dialyzer`, `typer`, ...; only
`erl.exe`, `erlexec.dll`, `beam.smp.dll` and `inet_gethost.exe` stay) and
`releases\COOKIE` (distribution is off; `bin\quicksilver.bat` gets a random
per-run cookie from `rel/env.bat.eex`). Security review #10.

There is no `config/runtime.exs`: everything the backend reads at run time
comes from environment variables (`Quicksilver.Launch`), and settings live in
`%APPDATA%\Quicksilver\settings.json` (`Quicksilver.Settings`). `priv/` files
are found with `Application.app_dir/2`, so they work from the release.

## Run (what the client does)
Run `erl.exe` directly; **not** `bin\quicksilver.bat`. A batch file runs under
`cmd.exe`, which sits between the client and the VM: the client's pipes and
`QProcess::kill` then reach `cmd.exe` rather than the backend. With
`<B>` = the release folder, and `<ERTS>` / `<VSN>` read from
`<B>\releases\start_erl.data` (one line, `"15.2 0.1.0"`):

```
program:  <B>\erts-<ERTS>\bin\erl.exe
args:     -config <B>\releases\<VSN>\sys
          -boot <B>\releases\<VSN>\start
          -boot_var RELEASE_LIB <B>\lib
          -args_file <B>\releases\<VSN>\vm.args
          -noshell -s elixir start_cli -mode embedded
          -extra --no-halt
cwd:      <B> (any folder works)
env:      QUICKSILVER_PORT=0, QUICKSILVER_TOKEN=<token>  (PROTOCOL.md "Launch and lifetime")
          (no token = exit 1; QUICKSILVER_ALLOW_NO_TOKEN is ignored in a release)
```

Each path is one argument (no extra quoting needed with `QProcess`). This is
exactly what `bin\quicksilver.bat start` runs, minus `-setcookie` (unused,
because distribution is off) and Elixir's `-elixir_root`/`-pa` (they point at a
folder that doesn't exist in a release). The VM runs in the `erl.exe` process
itself (no separate `beam` process), so the PID `QProcess` reports is the
backend. It may start `inet_gethost.exe` as a child for DNS; that exits with
the VM.

Lifetime: unchanged from dev. stdout carries only the `QUICKSILVER_READY` line,
logs go to stderr, and the backend exits about 1 s after its stdin closes
(`Quicksilver.StdinWatcher`), including when the parent dies without closing it.

For a manual run, `QUICKSILVER_TOKEN=<any> bin\quicksilver.bat start` also works (Ctrl+C to stop, or
close stdin). `remote`, `rpc`, `stop`, `restart`, `pid` and `install` don't:
Erlang distribution is off (`rel/env.bat.eex`) and `epmd` is never started
(`rel/vm.args.eex`), so nothing but the WebSocket listens and no daemon
outlives the backend.

## Runtime dependency: Microsoft Visual C++ runtime
The OTP 27 Windows binaries (`erl.exe`, `beam.smp.dll`, `crypto.dll`, ...)
link against the Visual C++ 2015–2022 x64 runtime (`VCRUNTIME140.dll`,
`VCRUNTIME140_1.dll`, `MSVCP140.dll`). The Erlang installer installs it, so it
is present on any dev machine but not on every clean PC. The installer (F7)
must install `vc_redist.x64.exe` when it's missing; the MSVC-built Qt client
needs the same runtime.
